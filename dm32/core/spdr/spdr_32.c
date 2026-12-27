// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// SPDR at 3200: the bits of a round (spdr_32.h)

#include <string.h>
#include "spdr/spdr_32.h"

#define DOMAIN_VOICE_32	6	// the first byte for AES (8b.6): never the stream of another rate
#define STEPS		432
#define STATES		64
#define LATE_AT		192
#define LATE_BITS	18
#define CRC_AT		210
#define CLOSE_AT	213

const uint8_t spdr32_silence[SPDR32_FRAME] = SPDR32_SILENCE;

uint16_t spdr_pi_ms(uint8_t countdown)
{
	switch (countdown) {
	case SPDR_PI_60MS:	return 60;
	case SPDR_PI_180MS:	return 180;
	case SPDR_PI_300MS:	return 300;
	case SPDR32_PI_120MS:	return 120;
	case SPDR32_PI_240MS:	return 240;
	case SPDR32_PI_360MS:	return 360;
	case SPDR32_PI_480MS:	return 480;
	default:		return 0;
	}
}

static unsigned bit(const uint8_t *b, unsigned n)
{
	return (b[n >> 3] >> (7u - (n & 7u))) & 1u;
}

static void put(uint8_t *b, unsigned n, unsigned v)
{
	b[n >> 3] |= (uint8_t)((v & 1u) << (7u - (n & 7u)));
}

static unsigned odd(uint32_t v)
{
	v ^= v >> 4;
	return (0x6996u >> ((v ^ (v >> 8)) & 15u)) & 1u;
}

// High bit first, not inverted, nothing added at the end
static uint32_t crc(uint32_t r, const uint8_t *b, unsigned n, unsigned width, uint32_t poly)
{
	for (unsigned i = 0; i < n; i++) {
		unsigned top = ((r >> (width - 1u)) & 1u) ^ bit(b, i);

		r = (r << 1) & ((1u << width) - 1u);
		if (top)
			r ^= poly;
	}
	return r;
}

static uint32_t crc6(const uint8_t enc[SPDR32_BLOCK_VOICE])
{
	return crc(0x3F, enc, 8 * SPDR32_BLOCK_VOICE, 6, 0x03);
}

void spdr32_ks(const spdr_key_t *k, uint64_t c0, uint16_t l, uint8_t ks[SPDR32_KS_BYTES])
{
	uint8_t o[16] = { DOMAIN_VOICE_32 };

	for (int i = 0; i < 8; i++)
		o[1 + i] = (uint8_t)(c0 >> (56 - 8 * i));
	o[9] = (uint8_t)(l >> 8);
	o[10] = (uint8_t)l;
	aes256Encrypt(&k->aes, o, o);		// O1 is not used
	for (unsigned n = 0; n < SPDR32_KS_BYTES; n += 16) {
		aes256Encrypt(&k->aes, o, o);
		memcpy(&ks[n], o, 16);
	}
	dmrAesWipe(o, sizeof(o));
}

void spdr32_late(uint64_t v0, uint8_t flags_enc, uint16_t l, uint8_t late[SPDR32_LATE_BYTES])
{
	uint32_t c;

	memset(late, 0, SPDR32_LATE_BYTES);
	for (unsigned i = 0; i < 12; i++)
		put(late, i, (unsigned)l >> (11 - i));
	for (unsigned i = 0; i < 64; i++)
		put(late, 12 + i, (unsigned)(v0 >> (63 - i)));
	for (unsigned i = 0; i < 8; i++)
		put(late, 76 + i, (unsigned)flags_enc >> (7 - i));
	c = crc(0xB704CEu, late, 84, 24, 0x864CFBu);
	for (unsigned i = 0; i < 24; i++)
		put(late, 84 + i, c >> (23 - i));
}

uint32_t spdr32_late_burst(const uint8_t late[SPDR32_LATE_BYTES], uint8_t burst)
{
	uint32_t v = 0;

	for (unsigned i = 0; i < LATE_BITS; i++)
		v = v << 1 | bit(late, LATE_BITS * burst + i);
	return v;
}

bool spdr32_late_open(const uint32_t part[6], uint16_t *l, uint64_t *v0, uint8_t *flags_enc)
{
	uint8_t b[SPDR32_LATE_BYTES] = { 0 };

	for (unsigned i = 0; i < 6 * LATE_BITS; i++)
		put(b, i, part[i / LATE_BITS] >> (LATE_BITS - 1u - i % LATE_BITS));
	if (crc(0xB704CEu, b, 108, 24, 0x864CFBu) != 0)
		return false;
	*l = (uint16_t)(b[0] << 4 | b[1] >> 4);
	*v0 = 0;
	for (unsigned i = 0; i < 64; i++)
		*v0 = *v0 << 1 | bit(b, 12 + i);
	*flags_enc = (uint8_t)(b[9] << 4 | b[10] >> 4);
	return true;
}

// The next air place after p, for bit j + 1
static unsigned next_place(unsigned p)
{
	p += 77;
	return p >= SPDR32_BITS ? p - SPDR32_BITS : p;
}
#define PLACE_VOICE	0
#define PLACE_REPAIR	31

void spdr32_make(const uint8_t enc[SPDR32_BLOCK_VOICE], const uint8_t late[SPDR32_LATE_BYTES], uint8_t block,
		 uint8_t voice[2][SPDR32_BURST], uint8_t repair[2][SPDR32_BURST])
{
	uint32_t check = crc6(enc), part[2];
	unsigned state = 0, pv = PLACE_VOICE, pr = PLACE_REPAIR;	// state: bit 0 = a1, bit 5 = a6

	part[0] = spdr32_late_burst(late, (uint8_t)(2 * block));
	part[1] = spdr32_late_burst(late, (uint8_t)(2 * block + 1));
	memset(voice, 0, 2 * SPDR32_BURST);
	memset(repair, 0, 2 * SPDR32_BURST);
	for (unsigned j = 0; j < SPDR32_BITS; j++) {
		for (unsigned b = 0; b < 2; b++) {
			unsigned fb = odd(state & 0x36u), in, a;

			if (j < LATE_AT)
				in = bit(enc, LATE_AT * b + j);
			else if (j < CRC_AT)
				in = part[b] >> (LATE_BITS - 1u - (j - LATE_AT)) & 1u;
			else if (j < CLOSE_AT)
				in = check >> (5u - 3u * b - (j - CRC_AT)) & 1u;
			else
				in = fb;	// brings the state to 0
			a = in ^ fb;
			put(voice[b], pv, in);
			put(repair[b], pr, a ^ odd(state & 0x27u));
			state = (state << 1 & 63u) | a;
		}
		pv = next_place(pv);
		pr = next_place(pr);
	}
}

void spdr32_hard(const uint8_t air[SPDR32_BURST], spdr32_soft_t soft)
{
	for (unsigned i = 0; i < SPDR32_BITS; i++)
		soft[i] = bit(air, i) ? SPDR32_SURE : -SPDR32_SURE;
}

uint32_t spdr32_late_raw(const int8_t *voice)
{
	uint32_t v = 0;

	for (unsigned j = LATE_AT; j < CRC_AT; j++)
		v = v << 1 | (voice[77 * j % SPDR32_BITS] > 0);
	return v;
}

void spdr32_open(const int8_t *const voice[2], const int8_t *const repair[2], spdr32_work_t *w, spdr32_block_t *out)
{
	static const int8_t none[SPDR32_BITS];
	const int8_t *v[2] = { voice[0] ? voice[0] : none, voice[1] ? voice[1] : none };
	const int8_t *r[2] = { repair[0] ? repair[0] : none, repair[1] ? repair[1] : none };
	int32_t m[2][STATES];
	uint8_t sym[STATES / 2];	// of the way from the lower one of a pair of old states: bit 1 its input, bit 0 its repair bit
	unsigned pv = PLACE_VOICE, pr = PLACE_REPAIR, step = 0, state;
	uint32_t check = 0;

	// New state t comes from old states t >> 1 and (t >> 1) | 32; a = t & 1. The second one's feedback and repair bit are both
	// the first one's turned over. So both new states of a pair (a = 0, 1) need one table of 32: a turns the input and the repair bit
	for (unsigned s = 0; s < STATES / 2; s++)
		sym[s] = (uint8_t)(odd(s & 0x36u) << 1 | odd(s & 0x27u));
	for (unsigned s = 0; s < STATES; s++)
		m[0][s] = s == 0 ? 0 : -0x1000000;
	for (unsigned j = 0; j < SPDR32_BITS; j++) {
		for (unsigned b = 0; b < 2; b++, step++) {
			const int32_t lu = v[b][pv], lp = r[b][pr];
			const int32_t bm[4] = { -lu - lp, -lu + lp, lu - lp, lu + lp };
			const int32_t *from = m[step & 1u];
			int32_t *to = m[(step & 1u) ^ 1u];
			uint32_t way[2] = { 0, 0 };

			for (unsigned s = 0; s < STATES / 2; s++) {
				const int32_t x = bm[sym[s]], lo = from[s], hi = from[s + 32];
				const int32_t a0 = lo + x, a1 = hi - x, b0 = lo - x, b1 = hi + x;
				const uint32_t t = 2u * s;

				if (a1 > a0) {
					to[t] = a1;
					way[t >> 5] |= 1u << (t & 31u);
				} else {
					to[t] = a0;
				}
				if (b1 > b0) {
					to[t + 1] = b1;
					way[t >> 5] |= 2u << (t & 31u);
				} else {
					to[t + 1] = b0;
				}
			}
			w->way[step][0] = way[0];
			w->way[step][1] = way[1];
		}
		pv = next_place(pv);
		pr = next_place(pr);
	}

	// Back from state 0. The places run backwards: -77 is +139
	memset(out, 0, sizeof(*out));
	state = 0;
	for (unsigned i = STEPS; i-- > 0;) {
		const unsigned a = state & 1u, b = i & 1u, j = i >> 1, old = state >> 1 | (w->way[i][state >> 5] >> (state & 31u) & 1u) << 5;
		const unsigned in = a ^ odd(old & 0x36u), rep = a ^ odd(old & 0x27u);
		int8_t heard;

		if (b == 1) {
			pv = pv >= 77 ? pv - 77 : pv + 139;
			pr = pr >= 77 ? pr - 77 : pr + 139;
		}
		heard = r[b][pr];
		if (heard != 0) {
			out->seen++;
			out->wrong += (heard > 0) != (rep != 0);
		}
		if (j < LATE_AT)
			put(out->enc, LATE_AT * b + j, in);
		else if (j < CRC_AT)
			out->late[b] |= (uint32_t)in << (LATE_BITS - 1u - (j - LATE_AT));
		else if (j < CLOSE_AT)
			check |= (uint32_t)in << (5u - 3u * b - (j - CRC_AT));
		state = old;
	}
	out->good = check == crc6(out->enc);
}
