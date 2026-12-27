// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// SPDR: the bit builder (spdr_core.h). Pure C: no RTOS calls, no allocation, no radio parts

#include <string.h>
#include "spdr/spdr_core.h"
#include "dmr/ambe/ambeFec.h"	// the extended Golay(24,12) code
#include "dmr/dmrPrivacy.h"	// the 49 places of an AMBE+2 air frame

#define P_ROUNDS	8

static void put_be64(uint8_t *p, uint64_t v)
{
	for (int i = 0; i < 8; i++)
		p[i] = (uint8_t)(v >> (56 - 8 * i));
}

static uint64_t get_be64(const uint8_t *p)
{
	uint64_t v = 0;

	for (int i = 0; i < 8; i++)
		v = (v << 8) | p[i];
	return v;
}

static uint32_t get_be24(const uint8_t *p)
{
	return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
}

// A block of the domain table whose bytes 1-8 are c0
static void c0_block(uint8_t domain, uint64_t c0, uint8_t b[16])
{
	memset(b, 0, 16);
	b[0] = domain;
	put_be64(&b[1], c0);
}

void spdr_key_init(spdr_key_t *k, const uint8_t key[DMR_AES_KEY_BYTES])
{
	aes256Init(&k->aes, key);
}

void spdr_key_wipe(spdr_key_t *k)
{
	dmrAesWipe(k, sizeof(*k));
}

// The round function: the first 32 bits of AES-256(key, 1 | half | 0 0 0 0 | round | 0...)
static uint32_t p_round(const spdr_key_t *k, uint32_t half, uint8_t round)
{
	uint8_t b[16] = { SPDR_DOMAIN_P_ROUND, (uint8_t)(half >> 24), (uint8_t)(half >> 16), (uint8_t)(half >> 8),
			  (uint8_t)half };
	uint8_t o[16];
	uint32_t f;

	b[9] = round;
	aes256Encrypt(&k->aes, b, o);
	f = ((uint32_t)o[0] << 24) | ((uint32_t)o[1] << 16) | ((uint32_t)o[2] << 8) | o[3];
	dmrAesWipe(o, sizeof(o));
	return f;
}

// L is the upper half. Round r = 0..7: (L, R) = (R, L ^ F(R, r)).
// No swap after the last round. V0 = L | R
uint64_t spdr_p(const spdr_key_t *k, uint64_t c0)
{
	uint32_t l = (uint32_t)(c0 >> 32), r = (uint32_t)c0;

	for (uint8_t i = 0; i < P_ROUNDS; i++) {
		uint32_t n = l ^ p_round(k, r, i);

		l = r;
		r = n;
	}
	return ((uint64_t)l << 32) | r;
}

uint64_t spdr_p_inv(const spdr_key_t *k, uint64_t v0)
{
	uint32_t l = (uint32_t)(v0 >> 32), r = (uint32_t)v0;

	for (uint8_t i = P_ROUNDS; i-- > 0;) {
		uint32_t n = r ^ p_round(k, l, i);

		r = l;
		l = n;
	}
	return ((uint64_t)l << 32) | r;
}

void spdr_e(const spdr_key_t *k, uint64_t c0, uint8_t e[16])
{
	uint8_t b[16];

	c0_block(SPDR_DOMAIN_E, c0, b);
	aes256Encrypt(&k->aes, b, e);
}

void spdr_voice_iv(uint64_t c0, uint16_t l, uint8_t iv[16])
{
	c0_block(SPDR_DOMAIN_VOICE_IV, c0, iv);
	iv[9] = (uint8_t)(l >> 8);
	iv[10] = (uint8_t)l;
}

void spdr_gps_x(const spdr_key_t *k, uint64_t c0, uint8_t x[16])
{
	uint8_t b[16];

	c0_block(SPDR_DOMAIN_GPS_X, c0, b);
	aes256Encrypt(&k->aes, b, x);
}

void spdr_gps_mac(const spdr_key_t *k, uint64_t c0, const uint8_t position[7], uint8_t mac[16])
{
	uint8_t b[16];

	c0_block(SPDR_DOMAIN_GPS_MAC, c0, b);
	memcpy(&b[9], position, 7);
	aes256Encrypt(&k->aes, b, mac);
	dmrAesWipe(b, sizeof(b));	// it held the plain position
}

void spdr_lc_build(const uint8_t e[16], uint32_t dst, uint32_t src, uint8_t lc[SPDR_LC_BYTES])
{
	lc[0] = SPDR_LC_FLCO;
	lc[1] = SPDR_FID;
	lc[2] = SPDR_LC_SVC;
	lc[3] = (uint8_t)(dst >> 16) ^ e[0];
	lc[4] = (uint8_t)(dst >> 8) ^ e[1];
	lc[5] = (uint8_t)dst ^ e[2];
	lc[6] = (uint8_t)(src >> 16) ^ e[3];
	lc[7] = (uint8_t)(src >> 8) ^ e[4];
	lc[8] = (uint8_t)src ^ e[5];
}

bool spdr_lc_is_spdr(const uint8_t lc[SPDR_LC_BYTES])
{
	return lc[0] == SPDR_LC_FLCO && lc[1] == SPDR_FID && lc[2] == SPDR_LC_SVC;
}

void spdr_lc_open(const uint8_t e[16], const uint8_t lc[SPDR_LC_BYTES], uint32_t *dst, uint32_t *src)
{
	uint8_t p[6];

	for (int i = 0; i < 6; i++)
		p[i] = lc[3 + i] ^ e[i];
	*dst = get_be24(&p[0]);
	*src = get_be24(&p[3]);
}

bool spdr_id_reserved(uint32_t id24)
{
	id24 &= 0xFFFFFFu;
	return id24 == 0 || id24 >= 0xFFFC00u;
}

bool spdr_lc_air_ok(const uint8_t lc[SPDR_LC_BYTES])
{
	return !spdr_id_reserved(get_be24(&lc[3])) && !spdr_id_reserved(get_be24(&lc[6]));
}

// Rate bits 0-2, call type bit 3 (1 = private), emergency bit 4, 5-7 zero
bool spdr_flags_pack(const spdr_flags_t *f, uint8_t *plain)
{
	if (f->rate < SPDR_RATE_2400 || f->rate > SPDR_RATE_3200)
		return false;
	*plain = (uint8_t)(f->rate | (f->private_call ? 0x08u : 0u) | (f->emergency ? 0x10u : 0u));
	return true;
}

// A rate we don't know or a spare bit set: not played (a later rate must not be decoded as one of ours)
bool spdr_flags_unpack(uint8_t plain, spdr_flags_t *f)
{
	uint8_t rate = plain & 0x07u;

	if ((plain & 0xE0u) != 0 || rate < SPDR_RATE_2400 || rate > SPDR_RATE_3200)
		return false;
	f->rate = rate;
	f->private_call = (plain & 0x08u) != 0;
	f->emergency = (plain & 0x10u) != 0;
	return true;
}

bool spdr_pi_build(const uint8_t e[16], uint64_t v0, const spdr_flags_t *f, uint8_t pi[SPDR_PI_BYTES])
{
	uint8_t plain;

	if (!spdr_flags_pack(f, &plain))
		return false;
	pi[0] = plain ^ e[6];
	pi[1] = SPDR_FID;
	put_be64(&pi[2], v0);
	return true;
}

bool spdr_pi_parse(const uint8_t pi[SPDR_PI_BYTES], uint64_t *v0, uint8_t *flags_enc)
{
	if (pi[1] != SPDR_FID)
		return false;
	*flags_enc = pi[0];
	*v0 = get_be64(&pi[2]);
	return true;
}

bool spdr_pi_flags_open(const uint8_t e[16], uint8_t flags_enc, spdr_flags_t *f)
{
	return spdr_flags_unpack(flags_enc ^ e[6], f);
}

bool spdr_over_make(const spdr_key_t *k, uint64_t c0, uint32_t dst, uint32_t src, spdr_over_t *o)
{
	o->c0 = c0;
	spdr_e(k, c0, o->e);
	spdr_lc_build(o->e, dst, src, o->lc);
	if (!spdr_lc_air_ok(o->lc)) {
		dmrAesWipe(o, sizeof(*o));
		return false;
	}
	o->v0 = spdr_p(k, c0);
	return true;
}

bool spdr_over_draw(const spdr_key_t *k, spdr_rng_t *rng, uint32_t dst, uint32_t src, spdr_over_t *o)
{
	uint64_t c0;

	dmrAesWipe(o, sizeof(*o));
	for (int i = 0; i < SPDR_DRAWS; i++) {
		if (!spdr_rng_c0(rng, &c0))
			return false;
		if (spdr_over_make(k, c0, dst, src, o))
			return true;
	}
	return false;
}

// The 24 bits of piece n: V0 and the encrypted flags byte are 9 bytes, 3 to a piece
static uint32_t le_piece(uint64_t v0, uint8_t flags_enc, unsigned n)
{
	return n == 0 ? (uint32_t)(v0 >> 40) : n == 1 ? (uint32_t)(v0 >> 16) & 0xFFFFFFu :
	       ((uint32_t)(v0 & 0xFFFFu) << 8) | flags_enc;
}

void spdr_le_words(uint64_t v0, uint8_t flags_enc, uint16_t l, uint16_t w[SPDR_LE_WORDS])
{
	uint32_t piece;

	l %= SPDR_L_MOD;
	piece = le_piece(v0, flags_enc, l % 3u);
	w[0] = l;
	w[1] = (uint16_t)(piece >> 12);
	w[2] = (uint16_t)(piece & 0xFFFu);
}

void spdr_le_reset(spdr_le_rx_t *r)
{
	memset(r, 0, sizeof(*r));
}

uint16_t spdr_le_push(spdr_le_rx_t *r, const uint16_t w[SPDR_LE_WORDS], bool *complete)
{
	uint16_t l = w[0] & 0xFFFu;
	unsigned n = l % 3u;
	uint32_t piece = ((uint32_t)(w[1] & 0xFFFu) << 12) | (w[2] & 0xFFFu);

	if (r->have & (1u << n)) {
		if (le_piece(r->v0, r->flags_enc, n) != piece)
			r->conflict = true;	// every later piece must agree
	} else {
		if (n == 2)
			r->flags_enc = (uint8_t)piece;
		r->v0 |= n == 0 ? (uint64_t)piece << 40 : n == 1 ? (uint64_t)piece << 16 : (uint64_t)(piece >> 8);
		r->have |= (uint8_t)(1u << n);
	}
	*complete = r->have == 0x07u && !r->conflict;
	return l;
}

uint32_t spdr_le_golay(uint16_t data12)
{
	return ambeGolay24Encode(data12 & 0xFFFu);
}

void spdr_le_air(uint64_t v0, uint8_t flags_enc, uint16_t l, uint8_t burst, uint8_t nib[SPDR_LE_WORDS])
{
	uint16_t w[SPDR_LE_WORDS];

	spdr_le_words(v0, flags_enc, l, w);
	for (int f = 0; f < SPDR_LE_WORDS; f++)
		nib[f] = (uint8_t)((spdr_le_golay(w[f]) >> (4 * (5 - burst % 6))) & 0xFu);
}

void spdr_le_air_reset(spdr_le_air_rx_t *r)
{
	memset(r, 0, sizeof(*r));
}

void spdr_le_air_push(spdr_le_air_rx_t *r, uint8_t burst, const uint8_t nib[SPDR_LE_WORDS])
{
	unsigned shift = 4 * (5 - burst % 6);

	for (int f = 0; f < SPDR_LE_WORDS; f++)
		r->word[f] = (r->word[f] & ~((uint32_t)0xFu << shift)) | ((uint32_t)(nib[f] & 0xFu) << shift);
	r->bursts |= (uint8_t)(1u << (burst % 6));
}

bool spdr_le_air_words(const spdr_le_air_rx_t *r, uint16_t w[SPDR_LE_WORDS])
{
	if (r->bursts != 0x3Fu)
		return false;
	for (int f = 0; f < SPDR_LE_WORDS; f++) {
		int errors = ambeGolay24Decode(r->word[f], &w[f]);

		if (errors < 0 || errors > SPDR_LE_MAX_ERRORS)
			return false;
	}
	return true;
}

void spdr_voice_ks(const spdr_key_t *k, uint64_t c0, uint16_t l, uint8_t burst, uint8_t ks[DMR_AES_BURST_KS_BYTES])
{
	uint8_t iv[16];

	spdr_voice_iv(c0, l, iv);
	dmrAesBurstKeystream(&k->aes, iv, burst, ks);
}

static void frame_xor(const uint8_t frame[SPDR_FRAME_BYTES], const uint8_t *ks, uint8_t bits[DMR_PRIVACY_AMBE_FRAME_BITS])
{
	dmrPrivacyAmbeExtract(frame, bits);
	for (int i = 0; i < SPDR_VOICE_PLACES; i++)
		bits[i] ^= (uint8_t)((ks[i >> 3] >> (7 - (i & 7))) & 1u);
}

void spdr_frame_seal(uint8_t frame[SPDR_FRAME_BYTES], const uint8_t ks[DMR_AES_FRAME_KS_BYTES], uint8_t nib)
{
	uint8_t bits[DMR_PRIVACY_AMBE_FRAME_BITS];

	frame_xor(frame, ks, bits);
	for (int i = 0; i < 4; i++)
		bits[SPDR_VOICE_PLACES + i] = (uint8_t)((nib >> i) & 1u);	// nibble bit 0 = place 45
	dmrPrivacyAmbeEncode(bits, frame);
	dmrAesWipe(bits, sizeof(bits));
}

void spdr_frame_open(uint8_t frame[SPDR_FRAME_BYTES], const uint8_t ks[DMR_AES_FRAME_KS_BYTES])
{
	uint8_t bits[DMR_PRIVACY_AMBE_FRAME_BITS];

	ambe_fec_result_t res;

	// The frame's error correction first (4.1), as the UV390 does: up to 3 bit errors in each of C0 and C1 are put
	// right before the keystream is taken off, and a C0 past correcting is told on
	ambeFecDecode(frame, bits, &res);
	for (int i = 0; i < SPDR_VOICE_PLACES; i++)
		bits[i] ^= (uint8_t)((ks[i >> 3] >> (7 - (i & 7))) & 1u);
	memset(&bits[SPDR_VOICE_PLACES], 0, DMR_PRIVACY_AMBE_FRAME_BITS - SPDR_VOICE_PLACES);
	bits[SPDR_PLACE_C0_LOST] = res.c0_failed;
	dmrPrivacyAmbeEncode(bits, frame);
	dmrAesWipe(bits, sizeof(bits));
}

spdr_le_flags_t spdr_le_flags(const uint8_t e[16], uint8_t flags_enc, int pi0, spdr_flags_t *f)
{
	if (pi0 >= 0 && (uint8_t)pi0 != flags_enc)
		return SPDR_LE_FLAGS_DISAGREE;
	return spdr_pi_flags_open(e, flags_enc, f) ? SPDR_LE_FLAGS_OK : SPDR_LE_FLAGS_REFUSED;
}
