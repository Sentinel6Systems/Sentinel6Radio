// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// The DM32's own correction of its microphone for SPDR: see spdr_mic_dm32.h
#include "spdr_mic_dm32.h"

// Two second-order filters in a row (R. Bristow-Johnson's formulas, 8000 samples a second) in 32-bit whole numbers:
// coefficients Q13, samples in half steps. tests/host/spdrMicDm32Test.c works the curve out again from the decibels
typedef struct { int16_t b0, b1, b2, a1, a2; } biquad_t;
static const biquad_t peak = { 7854, -14655, 6984, -14654, 6645 };	// 200 Hz, -5 dB, Q 1.0
static const biquad_t shelf = { 11021, -5133, 2316, -2222, 1512 };	// 1600 Hz, +3 dB; + 0.8 dB
#define LEVEL_Q13	8983	// the constant part's gain: the 0.8 dB

static struct {
	int32_t x1, x2, w1, w2, y1, y2;	// before, between and after the two
	uint32_t r1, r2;		// what the first filter's rounding left over, the last sample and the one before
} st;	// audio task only

// The sum of the five products can pass 32 bits on its way, its end cannot: no input makes the first filter louder than
// 1.51 times full scale and the second more than 1.71 times that, 2^30.4 here. So it is made without a sign, where passing
// the end is defined and falls out again
static inline uint32_t step(const biquad_t *f, int32_t in, int32_t in1, int32_t in2, int32_t out1, int32_t out2, uint32_t add)
{
	return add + (uint32_t)(f->b0 * in) + (uint32_t)(f->b1 * in1) + (uint32_t)(f->b2 * in2) - (uint32_t)(f->a1 * out1) - (uint32_t)(f->a2 * out2);
}

void dm32_spdr_mic(int16_t *pcm, uint16_t n, bool first)
{
	if (n == 0)
		return;
	if (first) {
		st.x1 = st.x2 = st.w1 = st.w2 = pcm[0] * 2;
		st.y1 = st.y2 = (pcm[0] * 2 * LEVEL_Q13) >> 13;
		st.r1 = st.r2 = 4096;
	}
	for (uint16_t i = 0; i < n; i++) {
		int32_t x = pcm[i] * 2;
		// The cut's poles lie low and close to the circle and would make its rounding loud there: the last two rests
		// go back in (2, -1), which takes the rounding out of the low end
		uint32_t s = step(&peak, x, st.x1, st.x2, st.w1, st.w2, 2 * st.r1 - st.r2);
		int32_t w = (int32_t)s >> 13;
		int32_t y = (int32_t)step(&shelf, w, st.w1, st.w2, st.y1, st.y2, 4096) >> 13;

		st.r2 = st.r1;
		st.r1 = s & 8191u;
		st.x2 = st.x1;
		st.x1 = x;
		st.w2 = st.w1;
		st.w1 = w;
		st.y2 = st.y1;
		st.y1 = y;
		y = (y + (y >= 0)) >> 1;
		pcm[i] = (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
	}
}
