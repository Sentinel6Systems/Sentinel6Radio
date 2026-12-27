// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// Codec 2 for SPDR: see spdr_c2.h
#include "spdr/spdr_c2.h"
#include <string.h>
#include "dmr/dmrAes.h"
#include "spdr/spdr_c2fix.h"
#include "spdr/spdr_core.h"

// SPDR's rate numbers are the coder's
_Static_assert((int)C2FIX_2400 == SPDR_RATE_2400 && (int)C2FIX_1600 == SPDR_RATE_1600 && (int)C2FIX_1200 == SPDR_RATE_1200 &&
	       (int)C2FIX_3200 == SPDR_RATE_3200, "rates");

// Where a unit's second frame starts, 0: a unit is one frame
static unsigned second(int rate)
{
	return rate == C2FIX_2400 ? 6u : rate == C2FIX_3200 ? 8u : 0u;
}

// The sender's or the receiver's, all of it: what it keeps between frames and its work areas (clear speech)
static union {
	c2fix_enc_t enc;
	c2fix_dec_t dec;
} area;
static enum { CLOSED, SEND, RECEIVE } open_for;

// What the last frame left on the stack below here (line frequencies, codebook numbers, filter taps). STACK_USED: at
// least as deep as the coder goes. make stack-check then shows this function, not the coder, as the deepest of task c2
#define STACK_USED	800
static void __attribute__((noinline)) wipe_stack(void)
{
	uint8_t below[STACK_USED];
	dmrAesWipe(below, sizeof(below));
}

void spdr_c2_close(void)
{
	wipe_stack();
	open_for = CLOSED;
	memset(&area, 0, sizeof(area));
}

void spdr_c2_open(bool send, uint8_t rate)
{
	spdr_c2_close();
	if (send)
		c2fix_enc_init(&area.enc, rate);
	else
		c2fix_dec_init(&area.dec, rate);
	open_for = send ? SEND : RECEIVE;
}

bool spdr_c2_is_open(void)
{
	return open_for != CLOSED;
}

void spdr_c2_encode(uint8_t c2[SPDR_C2_FRAME_BYTES], const int16_t pcm[SPDR_C2_SAMPLES])
{
	memset(c2, 0, SPDR_C2_FRAME_BYTES);
	if (open_for != SEND)
		return;
	c2fix_encode(&area.enc, c2, pcm);
	if (second(area.enc.rate) != 0)
		c2fix_encode(&area.enc, c2 + second(area.enc.rate), pcm + SPDR_C2_SAMPLES / 2);
}

static void decode_one(int16_t *pcm, const uint8_t *c2, uint16_t gain_q8, int samples)
{
	if (open_for != RECEIVE || gain_q8 == 0) {
		memset(pcm, 0, (size_t)samples * sizeof(int16_t));
		return;
	}
	c2fix_decode(&area.dec, pcm, c2);
	if (gain_q8 != 256u) {
		for (int i = 0; i < samples; i++)
			pcm[i] = (int16_t)(((int32_t)pcm[i] * (int32_t)gain_q8) / 256);
	}
}

void spdr_c2_decode(int16_t pcm[SPDR_C2_SAMPLES], const uint8_t c2[SPDR_C2_FRAME_BYTES], const uint16_t gain_q8[2])
{
	const unsigned two = second(area.dec.rate);	// (closed: 0; both structures begin with it)

	decode_one(pcm, c2, gain_q8[0], two ? SPDR_C2_SAMPLES / 2 : SPDR_C2_SAMPLES);
	if (two != 0)
		decode_one(pcm + SPDR_C2_SAMPLES / 2, c2 + two, gain_q8[1], SPDR_C2_SAMPLES / 2);
}
