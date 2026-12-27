// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// SPDR voice: frame pairs between the call stack and the coder (spdr_voice.h)

#include <string.h>
#include "spdr/spdr_core.h"
#include "spdr/spdr_32.h"
#include "spdr/spdr_voice.h"
#include "dmr/ambe/ambeFec.h"
#include "dmr/dmrAes.h"

static uint8_t bit_of(const uint8_t *c2, unsigned n)
{
	return (uint8_t)((c2[n >> 3] >> (7u - (n & 7u))) & 1u);
}

static void set_bit(uint8_t *c2, unsigned n, uint8_t v)
{
	if (v & 1u)
		c2[n >> 3] |= (uint8_t)(0x80u >> (n & 7u));
}

// Which Codec 2 bit is in each of a frame's first places (4.3, 4.5, 4.6)
#define NO_BIT	0xFFu
// 1200, places 0-23. F1: b0-b11 (v1, v2, WoE1, v3, v4), b24-b35 (Q1 bits 5-9, Q2 bits 1-7). F2: b12-b23 (WoE2, Q1 bits
// 1-4), b36-b46 (Q2 bits 8-9, Q3), then a fixed 0
static const uint8_t map_1200[2][24] = {
	{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35 },
	{ 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, NO_BIT },
};
#define Q1_AT		36u	// places 36-44: b20-b28 (Q1) again, in both frames
#define Q1_BIT		20u
// 1600, places 0-31. F1: v1, v2, Wo1, E1, then the first bit of L1-L10, the third of L1-L8. F2: v3, v4, Wo2, E2, the second
// bit of L1-L10, L9's third, the fourth of L1-L7
static const uint8_t map_1600[2][32] = {
	{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 28, 32, 36, 40, 44, 48, 52, 56, 59, 62, 30, 34, 38, 42, 46, 50, 54, 58 },
	{ 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 29, 33, 37, 41, 45, 49, 53, 57, 60, 63, 61, 31, 35, 39, 43, 47, 51, 55 },
};
#define PARITY_AT	44u	// 1600: even parity over the copy, places 32-43
// 2400, places 0-44: v1, v2, WoE, then the first bits of L1-L10, the second ones, the third of L1-L9, the fourth of L1-L6
static const uint8_t map_2400[45] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 14, 18, 22, 26, 30, 34, 38, 41, 44, 11, 15, 19, 23, 27, 31, 35, 39, 42, 45,
	12, 16, 20, 24, 28, 32, 36, 40, 43, 13, 17, 21, 25, 29, 33,
};
#define COPY		12u	// 1600 and 1200: the other frame's places 0-11, behind the frame's own

static void put_places(const uint8_t *map, unsigned n, const uint8_t *c2, uint8_t p[SPDR_PLACES])
{
	for (unsigned i = 0; i < n; i++)
		p[i] = map[i] == NO_BIT ? 0 : bit_of(c2, map[i]);
}

static void take_places(const uint8_t *map, unsigned n, const uint8_t *p, uint8_t *c2)
{
	for (unsigned i = 0; i < n; i++)
		if (map[i] != NO_BIT)
			set_bit(c2, map[i], p[i]);
}

static uint8_t parity(const uint8_t *p, unsigned n)
{
	uint8_t x = 0;

	while (n-- > 0)
		x ^= p[n] & 1u;
	return x;
}

void spdr_places_pair(uint8_t rate, const uint8_t c2[SPDR_C2_BYTES], uint8_t f1[SPDR_PLACES], uint8_t f2[SPDR_PLACES])
{
	memset(f1, 0, SPDR_PLACES);
	memset(f2, 0, SPDR_PLACES);
	if (rate == SPDR_RATE_2400) {
		put_places(map_2400, 45, c2, f1);
		put_places(map_2400, 45, c2 + SPDR_C2_HALF, f2);
	} else if (rate == SPDR_RATE_1600) {
		put_places(map_1600[0], 32, c2, f1);
		put_places(map_1600[1], 32, c2, f2);
		memcpy(&f1[32], f2, COPY);
		memcpy(&f2[32], f1, COPY);
		f1[PARITY_AT] = parity(&f1[32], COPY);
		f2[PARITY_AT] = parity(&f2[32], COPY);
	} else {
		put_places(map_1200[0], 24, c2, f1);
		put_places(map_1200[1], 24, c2, f2);
		memcpy(&f1[24], f2, COPY);
		memcpy(&f2[24], f1, COPY);
		for (unsigned i = 0; i < 9; i++)
			f1[Q1_AT + i] = f2[Q1_AT + i] = bit_of(c2, Q1_BIT + i);
	}
}

bool spdr_unplaces_pair(uint8_t rate, const uint8_t f1[SPDR_PLACES], bool f1_ok, const uint8_t f2[SPDR_PLACES], bool f2_ok,
			uint8_t c2[SPDR_C2_BYTES])
{
	const bool r1600 = rate == SPDR_RATE_1600;
	const unsigned n = r1600 ? 32 : 24;	// a frame's own places; the copy of the other one's first 12 follows
	uint8_t a[32], b[32];

	memset(c2, 0, SPDR_C2_BYTES);
	if (!f1_ok && !f2_ok)
		return false;
	if (r1600 && ((!f1_ok && parity(&f2[n], COPY) != f2[PARITY_AT]) || (!f2_ok && parity(&f1[n], COPY) != f1[PARITY_AT])))
		return false;
	memcpy(a, f1, n);
	memcpy(b, f2, n);
	if (!f1_ok)
		memcpy(a, &f2[n], COPY);
	if (!f2_ok)
		memcpy(b, &f1[n], COPY);
	take_places(r1600 ? map_1600[0] : map_1200[0], n, a, c2);
	take_places(r1600 ? map_1600[1] : map_1200[1], n, b, c2);
	return true;
}

void spdr_unplaces_2400(const uint8_t p[SPDR_PLACES], uint8_t c2[SPDR_C2_HALF])
{
	memset(c2, 0, SPDR_C2_HALF);
	take_places(map_2400, 45, p, c2);
}

// The parameter bits of AMBE's silence frame (air form B9 E8 81 52 61 73 00 2A 6B): the shared vectors' "silence"
static const uint8_t silence_places[SPDR_PLACES] = {
	1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 1, 0, 1, 0, 0, 1, 1,
	0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1
};

bool spdr_places_silence(const uint8_t p[SPDR_PLACES])
{
	return memcmp(p, silence_places, 45) == 0;	// places 45-48 are never part of a decision (7.2)
}

// --- The coder and the two ends (call task) ---

static const spdr_coder_t *coder;

void spdr_voice_set_coder(const spdr_coder_t *c)
{
	coder = c;
}

bool spdr_voice_has_coder(void)
{
	return coder != NULL;
}

// Receiving
enum { F_VOICE, F_C0_LOST, F_SILENCE, F_LOST };
static struct {
	bool open;
	uint8_t rate;		// SPDR_RATE_*
	bool odd;		// the next frame is an F2
	uint8_t f1[SPDR_PLACES];
	uint8_t f1_kind;
	uint8_t last[8];	// the last good coder frame
	bool have_last;
	uint8_t erasures;
} rx;

static void rx_reset(void)
{
	dmrAesWipe(&rx, sizeof(rx));
}

static void sink_begin(const dmr_caller_t *caller, void *ctx)
{
	(void)ctx;
	rx_reset();
	rx.open = true;
	rx.rate = spdr_rate_or_standard(caller != NULL ? caller->voice_rate : 0);
	if (coder != NULL && coder->start != NULL)
		coder->start(false, rx.rate, coder->ctx);
}

// One coder frame to play, n bytes: ok: it is in c2; else an erasure, c2 gets what plays in its place. Returns the gain
static uint16_t judge(uint8_t *c2, size_t n, bool ok)
{
	if (ok) {
		memcpy(rx.last, c2, n);
		rx.have_last = true;
		rx.erasures = 0;
		return 256;
	}
	if (rx.erasures < 255)
		rx.erasures++;
	if (!rx.have_last || rx.erasures > SPDR_ERASURE_REPEATS) {
		memset(c2, 0, n);
		return 0;
	}
	memcpy(c2, rx.last, n);
	return (uint16_t)(256u >> rx.erasures);
}

// 2400: a DMR frame's own coder frame. A lost C0 has no copy anywhere
static uint16_t half_2400(const uint8_t *p, uint8_t kind, uint8_t c2[SPDR_C2_HALF])
{
	if (kind == F_VOICE)
		spdr_unplaces_2400(p, c2);
	return judge(c2, SPDR_C2_HALF, kind == F_VOICE);
}

// 3200: a frame is a whole coder frame, repaired already or lost
static void rx_frame_32(const uint8_t *frame)
{
	uint8_t c2[SPDR_C2_BYTES] = { 0 };
	uint16_t gain[2];

	if (!rx.odd) {
		rx.f1_kind = frame != NULL ? F_VOICE : F_LOST;
		if (frame != NULL)
			memcpy(rx.f1, frame, SPDR32_FRAME);
		rx.odd = true;
		return;
	}
	rx.odd = false;
	if (rx.f1_kind == F_VOICE)
		memcpy(c2, rx.f1, SPDR32_FRAME);
	if (frame != NULL)
		memcpy(&c2[SPDR32_FRAME], frame, SPDR32_FRAME);
	gain[0] = judge(c2, SPDR32_FRAME, rx.f1_kind == F_VOICE);
	gain[1] = judge(&c2[SPDR32_FRAME], SPDR32_FRAME, frame != NULL);
	if (coder != NULL && coder->play != NULL)
		coder->play(c2, gain, coder->ctx);
	dmrAesWipe(c2, sizeof(c2));
	dmrAesWipe(rx.f1, sizeof(rx.f1));
}

static void rx_frame(const uint8_t p[SPDR_PLACES], uint8_t kind)
{
	uint8_t c2[SPDR_C2_BYTES] = { 0 };
	uint16_t gain[2];

	if (!rx.open)
		sink_begin(NULL, NULL);
	if (!rx.odd) {
		if (p != NULL)
			memcpy(rx.f1, p, SPDR_PLACES);
		rx.f1_kind = kind;
		rx.odd = true;
		return;
	}
	rx.odd = false;
	if (rx.rate == SPDR_RATE_2400) {
		gain[0] = half_2400(rx.f1, rx.f1_kind, c2);
		gain[1] = half_2400(p, kind, c2 + SPDR_C2_HALF);
	} else {
		bool ok = rx.f1_kind != F_LOST && kind != F_LOST && rx.f1_kind != F_SILENCE && kind != F_SILENCE &&
			  spdr_unplaces_pair(rx.rate, rx.f1, rx.f1_kind == F_VOICE, p, kind == F_VOICE, c2);
		gain[0] = gain[1] = judge(c2, rx.rate == SPDR_RATE_1600 ? 8 : 6, ok);
	}
	if (coder != NULL && coder->play != NULL)
		coder->play(c2, gain, coder->ctx);
	dmrAesWipe(c2, sizeof(c2));
	dmrAesWipe(rx.f1, sizeof(rx.f1));
}

static void sink_frame(const uint8_t ambe72[DMR_AMBE_FRAME_BYTES], void *ctx)
{
	uint8_t p[SPDR_PLACES];
	ambe_fec_result_t res;

	(void)ctx;
	if (rx.open && rx.rate == SPDR_RATE_3200) {
		rx_frame_32(ambe72);
		return;
	}
	ambeFecDecode(ambe72, p, &res);
	rx_frame(p, res.c0_failed || p[SPDR_PLACE_C0_LOST] ? F_C0_LOST : spdr_places_silence(p) ? F_SILENCE : F_VOICE);
	dmrAesWipe(p, sizeof(p));
}

static void sink_lost(void *ctx)
{
	(void)ctx;
	if (rx.open && rx.rate == SPDR_RATE_3200)
		rx_frame_32(NULL);
	else
		rx_frame(NULL, F_LOST);
}

static void sink_end(void *ctx)
{
	(void)ctx;
	if (rx.open && coder != NULL && coder->stop != NULL)
		coder->stop(false, coder->ctx);
	rx_reset();
}

// Sending
const uint8_t *spdr_voice_silence(uint8_t rate)
{
	static const uint8_t s32[DMR_AMBE_FRAME_BYTES] = SPDR32_SILENCE;

	return rate == SPDR_RATE_3200 ? s32 : dmr_ambe_silence;
}

static uint8_t tx_rate = SPDR_RATE_STANDARD;	// the next over's
static struct {
	uint8_t rate;		// this over's
	bool odd;		// the next frame is an F2
	uint8_t f2[DMR_AMBE_FRAME_BYTES];
} tx;

void spdr_voice_set_tx_rate(uint8_t rate)
{
	tx_rate = spdr_rate_or_standard(rate);
}

static void source_begin(void *ctx)
{
	(void)ctx;
	dmrAesWipe(&tx, sizeof(tx));
	tx.rate = tx_rate;
	if (coder != NULL && coder->start != NULL)
		coder->start(true, tx.rate, coder->ctx);
}

static bool source_next(uint8_t ambe72[DMR_AMBE_FRAME_BYTES], void *ctx)
{
	uint8_t c2[SPDR_C2_BYTES], f1[SPDR_PLACES], f2[SPDR_PLACES];

	(void)ctx;
	if (tx.odd) {
		memcpy(ambe72, tx.f2, DMR_AMBE_FRAME_BYTES);
		tx.odd = false;
		return true;
	}
	tx.odd = true;
	if (coder != NULL && coder->pull != NULL && coder->pull(c2, coder->ctx)) {
		if (tx.rate == SPDR_RATE_3200) {
			memset(ambe72, 0, DMR_AMBE_FRAME_BYTES);
			memcpy(ambe72, c2, SPDR32_FRAME);
			memcpy(tx.f2, &c2[SPDR32_FRAME], SPDR32_FRAME);
			tx.f2[SPDR32_FRAME] = 0;
			dmrAesWipe(c2, sizeof(c2));
			return true;
		}
		spdr_places_pair(tx.rate, c2, f1, f2);	// (the spare bits have no place)
		ambeFecEncode(f1, ambe72);
		ambeFecEncode(f2, tx.f2);
		dmrAesWipe(c2, sizeof(c2));
		dmrAesWipe(f1, sizeof(f1));
		dmrAesWipe(f2, sizeof(f2));
	} else {
		// No frame ready (the first 40 ms of every over, or a slow coder): both places of the pair are silence
		memcpy(ambe72, spdr_voice_silence(tx.rate), DMR_AMBE_FRAME_BYTES);
		memcpy(tx.f2, ambe72, DMR_AMBE_FRAME_BYTES);
	}
	return true;
}

static void source_end(void *ctx)
{
	(void)ctx;
	if (coder != NULL && coder->stop != NULL)
		coder->stop(true, coder->ctx);
	dmrAesWipe(&tx, sizeof(tx));
}

static void source_mute(bool mute, void *ctx)
{
	(void)ctx;
	if (coder != NULL && coder->mute != NULL)
		coder->mute(mute, coder->ctx);
}

static const dmr_voice_sink_t sink = { .begin = sink_begin, .frame = sink_frame, .lost = sink_lost, .end = sink_end };
static const dmr_voice_source_t source = { .begin = source_begin, .next = source_next, .end = source_end, .mute = source_mute };

const dmr_voice_sink_t *spdr_voice_sink(void)
{
	return &sink;
}

const dmr_voice_source_t *spdr_voice_source(void)
{
	return &source;
}
