// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (c) 2026 Sentinel6 Systems
/*
 * Codec 2 at 2400, 1600 and 1200 bit/s in whole numbers, 8 kHz sound to packed bits and back. Derived from
 * Codec 2 1.2.0 (LGPL-2.1, Copyright David Rowe and others): see spdr_c2fix.c. SPDR's calls come through spdr_c2.h.
 *
 * Everything a coder keeps and works in lies in its structure (the caller's; it holds clear speech: wipe it after use).
 * On the stack stay single values and the few numbers of a spectral envelope. No other static data that changes.
 */
#ifndef S6_SPDR_C2FIX_H
#define S6_SPDR_C2FIX_H

#include <stdint.h>

// The four rates (the numbers are SPDR's): one frame is	2400: 160 samples (20 ms), 48 bits (b46, b47 spare)
//	1600: 320 samples (40 ms), 64 bits			1200: 320 samples, 48 bits (b47 spare)
//	3200: 160 samples, 64 bits (both time slots)
enum { C2FIX_2400 = 1, C2FIX_1600 = 2, C2FIX_1200 = 3, C2FIX_3200 = 4 };
#define C2FIX_FRAME_SAMPLES(rate)	((rate) == C2FIX_2400 || (rate) == C2FIX_3200 ? 160 : 320)
#define C2FIX_FRAME_BYTES(rate)		((rate) == C2FIX_1600 || (rate) == C2FIX_3200 ? 8 : 6)

// One 10 ms step of the encoder
typedef struct {
	int16_t v[278], vl[278];	// windowed speech, times 2^g, and what its rounding left (256ths)
	int g;
	int32_t xk[2 * 257];	// its transform X, times 2^-ex
	int ex;
	uint32_t p[360];	// |X|^2, times 2^-ps; mirrored over 256
	int ps;
	uint32_t step;		// harmonic spacing, Q22 bins
	uint32_t per;		// pitch in samples, Q16
	int L, voiced;
} c2fix_frame_t;

typedef struct {
	int rate;
	// kept from frame to frame
	int16_t sn[320];	// the last 40 ms of microphone samples
	int32_t y[48 + 80];	// pitch: squared speech behind the DC filter
	int32_t mem_x, mem_y;
	int32_t sq[64];		// ... low passed, every 5th
	int q;			// ... both times 2^q
	int prev_bin;
	int32_t xq[2];		// Q16
	// work areas
	c2fix_frame_t f;
	int32_t z[512], x[514];	// the transforms
} c2fix_enc_t;

// The decoder's work areas
typedef struct {
	int32_t a[514], w[514], z[512];	// transforms of the filter and of the weighted filter
	int32_t lp[256];
	int32_t la[81], ph[81];		// the harmonics' levels and phases
	int32_t y[80];			// 10 ms of sound, Q4
} c2fix_synth_t;

typedef struct {
	int rate;
	// kept from frame to frame
	int32_t xq[2];		// Q16
	int32_t lsp[10];	// Q16 radians
	int32_t lg_e;		// log2, Q16
	uint32_t step;		// harmonic spacing in 512ths of 8 kHz, Q22
	int voiced;
	uint32_t ex_phase;	// 2^32 a turn
	int32_t bg;		// dB, Q16
	uint32_t rnd;
	int32_t ola[80];	// Q4
	c2fix_synth_t work;
} c2fix_dec_t;

// A fresh coder: nothing of what the structure held before is used
void c2fix_enc_init(c2fix_enc_t *s, int rate);
void c2fix_dec_init(c2fix_dec_t *s, int rate);
// One frame of the coder's rate
void c2fix_encode(c2fix_enc_t *s, uint8_t *bits, const int16_t *pcm);
void c2fix_decode(c2fix_dec_t *s, int16_t *pcm, const uint8_t *bits);

#endif
