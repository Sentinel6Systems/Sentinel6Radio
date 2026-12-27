/*
 * Sentinel6 SPDR: the bit builder. See include/crypto/spdr_core.h and the SPDR protocol (draft 2).
 * Own code of the UV390 firmware; written from the spec, not copied from the DM32 side. The two
 * agree through the shared vectors.
 */
#if defined(ENABLE_SPDR)

#include <string.h>
#include "crypto/spdr_core.h"
#include "crypto/dmr_aes.h"

#if defined(SPDR_HOST_LEAK_TEST)
// The negative control of the host leak test: the source ID goes on the air in clear. The leak
// test must then fail. Never in a radio image.
#if defined(__arm__)
#error SPDR_HOST_LEAK_TEST is for the host test only
#endif
#endif

static void spdr_wipe(void *p, size_t n)
{
	volatile uint8_t *v = (volatile uint8_t *)p;
	while (n--)
	{
		*v++ = 0;
	}
}

// One AES input block: byte 0 the domain, bytes 1-8, bytes 9-15; bytes not given are 0.
static void spdr_block(uint8_t blk[16], uint8_t domain, const uint8_t *b1to8, size_t n1, const uint8_t *b9to15, size_t n2)
{
	memset(blk, 0, 16);
	blk[0] = domain;
	if (n1 > 0)
	{
		memcpy(&blk[1], b1to8, n1);
	}
	if (n2 > 0)
	{
		memcpy(&blk[9], b9to15, n2);
	}
}

static void put24(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 16);
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)v;
}

static uint32_t get24(const uint8_t *p)
{
	return (((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2]);
}

void spdr_c0_time(uint32_t radioId, uint32_t t, uint8_t noise, uint8_t c0[8])
{
	put24(&c0[0], radioId & 0xFFFFFFU);
	c0[3] = (uint8_t)(t >> 24);
	c0[4] = (uint8_t)(t >> 16);
	c0[5] = (uint8_t)(t >> 8);
	c0[6] = (uint8_t)t;
	c0[7] = noise;
}

void spdr_c0_fallback(uint32_t radioId, uint32_t counter, uint32_t noise, uint8_t c0[8])
{
	uint64_t v = (((uint64_t)(radioId & 0xFFFFFFU)) << 40) | (((uint64_t)(counter & 0xFFFFFU)) << 20) | (uint64_t)(noise & 0xFFFFFU);
	for (int i = 0; i < 8; i++)
	{
		c0[i] = (uint8_t)(v >> (56 - (8 * i)));
	}
}

uint32_t spdr_c0_radio_id(const uint8_t c0[8])
{
	return get24(&c0[0]);
}

// F(half, round): the first 4 bytes of AES(key, 01 | half | 00 00 00 00 | round | 0...).
static void spdr_p_round(const uint8_t key[32], const uint8_t half[4], uint8_t rnd, uint8_t f[4])
{
	uint8_t blk[16];
	spdr_block(blk, SPDR_DOMAIN_P, half, 4, &rnd, 1);
	aes256_ecb_encrypt(key, blk);
	memcpy(f, blk, 4);
	spdr_wipe(blk, sizeof(blk));
}

void spdr_p_forward(const uint8_t key[32], const uint8_t c0[8], uint8_t v0[8])
{
	uint8_t l[4], r[4], f[4], n[4];
	memcpy(l, &c0[0], 4);
	memcpy(r, &c0[4], 4);
	for (uint8_t rnd = 0; rnd < 8; rnd++)
	{
		spdr_p_round(key, r, rnd, f);
		for (int i = 0; i < 4; i++)
		{
			n[i] = l[i] ^ f[i];
		}
		memcpy(l, r, 4);
		memcpy(r, n, 4);
	}
	memcpy(&v0[0], l, 4);
	memcpy(&v0[4], r, 4);
	spdr_wipe(l, 4);
	spdr_wipe(r, 4);
	spdr_wipe(f, 4);
	spdr_wipe(n, 4);
}

void spdr_p_inverse(const uint8_t key[32], const uint8_t v0[8], uint8_t c0[8])
{
	uint8_t l[4], r[4], f[4], n[4];
	memcpy(l, &v0[0], 4);
	memcpy(r, &v0[4], 4);
	for (int rnd = 7; rnd >= 0; rnd--)
	{
		spdr_p_round(key, l, (uint8_t)rnd, f);
		for (int i = 0; i < 4; i++)
		{
			n[i] = r[i] ^ f[i];
		}
		memcpy(r, l, 4);
		memcpy(l, n, 4);
	}
	memcpy(&c0[0], l, 4);
	memcpy(&c0[4], r, 4);
	spdr_wipe(l, 4);
	spdr_wipe(r, 4);
	spdr_wipe(f, 4);
	spdr_wipe(n, 4);
}

void spdr_lc_block(const uint8_t key[32], const uint8_t c0[8], uint8_t e[16])
{
	spdr_block(e, SPDR_DOMAIN_LC, c0, 8, NULL, 0);
	aes256_ecb_encrypt(key, e);
}

void spdr_lc_build(const uint8_t e[16], uint32_t dst, uint32_t src, uint8_t lc9[9])
{
	lc9[0] = SPDR_LC_BYTE0;
	lc9[1] = SPDR_FID;
	lc9[2] = SPDR_LC_BYTE2;
	put24(&lc9[3], dst & 0xFFFFFFU);
	put24(&lc9[6], src & 0xFFFFFFU);
	for (int i = 0; i < 3; i++)
	{
		lc9[3 + i] ^= e[i];
#if !defined(SPDR_HOST_LEAK_TEST)
		lc9[6 + i] ^= e[3 + i];
#endif
	}
}

bool spdr_lc_open(const uint8_t e[16], const uint8_t lc9[9], uint32_t *dst, uint32_t *src)
{
	if ((lc9[0] != SPDR_LC_BYTE0) || (lc9[1] != SPDR_FID) || (lc9[2] != SPDR_LC_BYTE2))
	{
		return false;
	}
	*dst = get24(&lc9[3]) ^ get24(&e[0]);
	*src = get24(&lc9[6]) ^ get24(&e[3]);
	return true;
}

bool spdr_id_reserved(uint32_t id24)
{
	return ((id24 == 0U) || (id24 >= 0xFFFC00U));
}

bool spdr_lc_reserved(const uint8_t lc9[9])
{
	return (spdr_id_reserved(get24(&lc9[3])) || spdr_id_reserved(get24(&lc9[6])));
}

uint8_t spdr_flags_make(uint8_t rate, bool privateCall, bool emergency)
{
	return (uint8_t)((rate & 7U) | (privateCall ? 0x08U : 0U) | (emergency ? 0x10U : 0U));
}

bool spdr_flags_read(uint8_t flags, uint8_t *rate, bool *privateCall, bool *emergency)
{
	uint8_t r = flags & 7U;
	if (((flags & 0xE0U) != 0U) || (spdr_rate_ok(r) == false))
	{
		return false;
	}
	*rate = r;
	*privateCall = ((flags & 0x08U) != 0U);
	*emergency = ((flags & 0x10U) != 0U);
	return true;
}

void spdr_pi_build(const uint8_t e[16], const uint8_t v0[8], uint8_t flags, uint8_t pi10[10])
{
	pi10[0] = flags ^ e[6];
	pi10[1] = SPDR_FID;
	memcpy(&pi10[2], v0, 8);
}

uint32_t spdr_pi_unmark(const uint8_t in10[10], uint8_t out10[10])
{
	uint32_t toVoiceMs;

	switch (in10[1])
	{
		case SPDR_PI_60MS:  toVoiceMs = 60U;  break;
		case SPDR_PI_180MS: toVoiceMs = 180U; break;
		case SPDR_PI_300MS: toVoiceMs = 300U; break;
		default: return 0U;
	}
	memcpy(out10, in10, 10);
	out10[1] = SPDR_FID;
	return toVoiceMs;
}

bool spdr_pi_v0(const uint8_t pi10[10], uint8_t v0[8])
{
	if (pi10[1] != SPDR_FID)
	{
		return false;
	}
	memcpy(v0, &pi10[2], 8);
	return true;
}

uint8_t spdr_pi_flags(const uint8_t e[16], const uint8_t pi10[10])
{
	return (uint8_t)(pi10[0] ^ e[6]);
}

void spdr_voice_iv(const uint8_t c0[8], uint16_t l, uint8_t iv[16])
{
	uint8_t lb[2] = { (uint8_t)(l >> 8), (uint8_t)l };
	spdr_block(iv, SPDR_DOMAIN_VOICE, c0, 8, lb, 2);
}

void spdr_voice_keystream(const uint8_t key[32], const uint8_t c0[8], uint16_t l, uint8_t ks[SPDR_KEYSTREAM_BYTES])
{
	uint8_t iv[16];
	uint8_t out[16 * 9]; // O1 ... O9; O1 is skipped
	spdr_voice_iv(c0, l, iv);
	aes256_ofb_keystream(iv, key, out, 9);
	memcpy(ks, &out[16], SPDR_KEYSTREAM_BYTES);
	spdr_wipe(out, sizeof(out));
	spdr_wipe(iv, sizeof(iv));
}

void spdr_le_words(const uint8_t v0[8], uint8_t flagsEnc, uint16_t l, uint16_t words12[SPDR_LE_WORDS])
{
	uint16_t l12 = (uint16_t)(l % 4096U);
	unsigned k = l12 % 3U;
	uint8_t piece[3] = { 0, 0, 0 };
	for (unsigned i = 0; i < 3U; i++)
	{
		unsigned idx = (3U * k) + i;
		piece[i] = (idx < 8U) ? v0[idx] : flagsEnc; // piece 2 ends with the encrypted flags byte (T4)
	}
	uint32_t p24 = get24(piece);
	words12[0] = l12;
	words12[1] = (uint16_t)((p24 >> 12) & 0xFFFU);
	words12[2] = (uint16_t)(p24 & 0xFFFU);
}

spdrLeFlags_t spdr_le_flags(const uint8_t e[16], uint8_t flagsEnc, const uint8_t *pi10,
		uint8_t *rate, bool *privateCall, bool *emergency)
{
	if ((pi10 != NULL) && (pi10[0] != flagsEnc))
	{
		return SPDR_LE_FLAGS_DISAGREES;
	}
	if (spdr_flags_read((uint8_t)(flagsEnc ^ e[6]), rate, privateCall, emergency) == false)
	{
		return SPDR_LE_FLAGS_REFUSED;
	}
	return SPDR_LE_FLAGS_PLAY;
}

// AMBE's silence frame B9 E8 81 52 61 73 00 2A 6B read through the FEC of protocol 4.1 (checked by the
// shared vectors, section "silence", and by the generator against the air form).
const uint8_t spdr_silence_places[49] = {
	1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 1, 0, 1, 0, 0, 1, 1,
	0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1
};

void spdr_frame_places(const uint8_t ks[SPDR_KEYSTREAM_BYTES], int frame, const uint8_t in49[49], uint8_t nibble,
		uint8_t out49[49])
{
	for (int i = 0; i < 45; i++)
	{
		out49[i] = (uint8_t)((in49[i] ^ spdr_keystream_bit(ks, frame, i)) & 1U);
	}
	for (int b = 0; b < 4; b++)
	{
		out49[45 + b] = (uint8_t)((nibble >> b) & 1U);
	}
}

bool spdr_frame_is_silence(const uint8_t places49[49])
{
	return (memcmp(places49, spdr_silence_places, 45) == 0);
}

uint16_t spdr_crc_ccitt(const uint8_t *buf, size_t n, uint16_t mask)
{
	uint16_t crc = 0;
	for (size_t i = 0; i < n; i++)
	{
		crc ^= (uint16_t)(buf[i] << 8);
		for (int k = 0; k < 8; k++)
		{
			crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
		}
	}
	return (uint16_t)(~crc ^ mask);
}

uint32_t spdr_crc32(const uint8_t *buf, size_t n)
{
	uint32_t crc = 0U;
	size_t all = n + (n & 1U);

	for (size_t i = 0; i < all; i++)
	{
		size_t j = (i ^ 1U); // octet 1, octet 0, octet 3, octet 2, ...

		crc ^= (uint32_t)((j < n) ? buf[j] : 0U) << 24;
		for (int k = 0; k < 8; k++)
		{
			crc = (crc & 0x80000000U) ? ((crc << 1) ^ 0x04C11DB7U) : (crc << 1);
		}
	}
	return crc;
}

void spdr_position_blocks(const uint8_t content20[20], uint8_t blocks24[24])
{
	uint32_t crc = spdr_crc32(content20, 20U);

	memcpy(blocks24, content20, 20U);
	blocks24[20] = (uint8_t)crc;
	blocks24[21] = (uint8_t)(crc >> 8);
	blocks24[22] = (uint8_t)(crc >> 16);
	blocks24[23] = (uint8_t)(crc >> 24);
}

bool spdr_position_blocks_ok(const uint8_t blocks24[24])
{
	uint32_t crc = spdr_crc32(blocks24, 20U);

	return ((blocks24[20] == (uint8_t)crc) && (blocks24[21] == (uint8_t)(crc >> 8)) && (blocks24[22] == (uint8_t)(crc >> 16)) &&
			(blocks24[23] == (uint8_t)(crc >> 24)));
}

void spdr_data_header(const uint8_t lc9[9], uint8_t hdr12[12])
{
	hdr12[0] = 0x82U;                  // G/I 1 (group, as LC byte 0), A 0, HC 0, POC bit 4 = 0, DPF 0010 unconfirmed
	hdr12[1] = 0x90U;                  // SAP 1001 proprietary | POC 0 (20 bytes + CRC-32 = two whole blocks)
	memcpy(&hdr12[2], &lc9[3], 3);     // destination as on the air
	memcpy(&hdr12[5], &lc9[6], 3);     // source as on the air
	hdr12[8] = 0x82U;                  // F 1 | 2 blocks to follow
	hdr12[9] = 0x00U;                  // FSN 0
	uint16_t crc = spdr_crc_ccitt(hdr12, 10, 0xCCCCU);
	hdr12[10] = (uint8_t)(crc >> 8);
	hdr12[11] = (uint8_t)crc;
}

uint32_t spdr_golay24(uint16_t data12)
{
	uint32_t d = data12 & 0xFFFU;
	uint32_t r = d << 11;
	for (int i = 22; i >= 11; i--)
	{
		if ((r >> i) & 1U)
		{
			r ^= (0xC75U << (i - 11));
		}
	}
	uint32_t w = (d << 11) | (r & 0x7FFU);
	uint32_t par = 0;
	for (uint32_t x = w; x != 0U; x >>= 1)
	{
		par ^= (x & 1U);
	}
	return ((w << 1) | par);
}

uint8_t spdr_le_nibble(const uint32_t words24[SPDR_LE_WORDS], int burst, int frame)
{
	return (uint8_t)((words24[frame] >> (20 - (4 * burst))) & 0xFU);
}

void spdr_position_content(const uint8_t key[32], const uint8_t c0[8], const uint8_t v0[8],
		const uint8_t pos7[7], uint8_t content20[20])
{
	uint8_t x[16], mac[16];
	spdr_block(x, SPDR_DOMAIN_GPS_X, c0, 8, NULL, 0);
	aes256_ecb_encrypt(key, x);
	spdr_block(mac, SPDR_DOMAIN_GPS_MAC, c0, 8, pos7, 7);
	aes256_ecb_encrypt(key, mac);
	memcpy(content20, v0, 8);
	for (int i = 0; i < 7; i++)
	{
		content20[8 + i] = pos7[i] ^ x[i];
	}
	for (int i = 0; i < 5; i++)
	{
		content20[15 + i] = mac[i] ^ x[7 + i];
	}
	spdr_wipe(x, sizeof(x));
	spdr_wipe(mac, sizeof(mac));
}

// Degrees in 1e-7 units to a two's complement field of 'bits': x 2^24 / 180, rounded half away
// from zero, clamped.
static int32_t spdr_pos_field(int32_t e7, int bits)
{
	uint64_t mag = (uint64_t)((e7 < 0) ? -(int64_t)e7 : (int64_t)e7);
	int64_t v = (int64_t)(((mag << 24) + 900000000ULL) / 1800000000ULL);
	if (e7 < 0)
	{
		v = -v;
	}
	int64_t lo = -((int64_t)1 << (bits - 1));
	int64_t hi = ((int64_t)1 << (bits - 1)) - 1;
	if (v < lo)
	{
		v = lo;
	}
	if (v > hi)
	{
		v = hi;
	}
	return (int32_t)v;
}

void spdr_position_encode(int32_t latE7, int32_t lonE7, uint8_t accuracy, uint8_t age, uint8_t pos7[7])
{
	uint64_t lat = (uint64_t)((uint32_t)spdr_pos_field(latE7, 24) & 0xFFFFFFU);
	uint64_t lon = (uint64_t)((uint32_t)spdr_pos_field(lonE7, 25) & 0x1FFFFFFU);
	if (age > 5U)
	{
		memset(pos7, 0, 7); // older than 5 min: sent as "no fix" (ages 6 and 7 are never sent)
		return;
	}
	uint64_t v = (lat << 32) | (lon << 7) | 0x40U | ((uint64_t)(accuracy & 7U) << 3) | (uint64_t)age;
	for (int i = 0; i < 7; i++)
	{
		pos7[i] = (uint8_t)(v >> (48 - (8 * i)));
	}
}

int spdr_position_check(const uint8_t pos7[7])
{
	uint64_t v = 0;
	for (int i = 0; i < 7; i++)
	{
		v = (v << 8) | pos7[i];
	}
	if (v == 0U)
	{
		return 0;
	}
	if (((v & 0x40U) == 0U) || ((v & 7U) >= 6U))
	{
		return -1;
	}
	return 1;
}

bool spdr_call_setup(const uint8_t key[32], uint32_t radioId, uint32_t t, uint8_t noise,
		uint32_t dst, uint32_t src, int maxSteps, spdrCall_t *call, uint32_t *tUsed)
{
	for (int step = 0; step < maxSteps; step++, t++)
	{
		spdr_c0_time(radioId, t, noise, call->c0);
		spdr_lc_block(key, call->c0, call->e);
		spdr_lc_build(call->e, dst, src, call->lc9);
		if (spdr_lc_reserved(call->lc9) == false)
		{
			spdr_p_forward(key, call->c0, call->v0);
			*tUsed = t;
			return true;
		}
	}
	spdr_call_clear(call);
	return false;
}

spdrSetup_t spdr_call_setup_draw(const uint8_t key[32], spdrDraw_t draw, void *ctx, int maxDraws,
		uint32_t dst, uint32_t src, spdrCall_t *call)
{
	for (int n = 0; n < maxDraws; n++)
	{
		if (draw(ctx, call->c0) == false)
		{
			spdr_call_clear(call);
			return SPDR_SETUP_NO_RANDOM;
		}
		spdr_lc_block(key, call->c0, call->e);
		spdr_lc_build(call->e, dst, src, call->lc9);
		if (spdr_lc_reserved(call->lc9) == false)
		{
			spdr_p_forward(key, call->c0, call->v0);
			return SPDR_SETUP_OK;
		}
	}
	spdr_call_clear(call);
	return SPDR_SETUP_RESERVED;
}

void spdr_call_clear(spdrCall_t *call)
{
	spdr_wipe(call, sizeof(*call));
}

#endif /* ENABLE_SPDR */
