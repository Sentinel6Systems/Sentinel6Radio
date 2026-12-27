// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// One file for every Sentinel6 radio, the same everywhere below this head. Change it on all radios
// together or not at all; tests/host/spdrMicTest.c holds the number every radio must give
/*
 * Sentinel6 SPDR: the microphone sound before Codec 2, one standard for all radios: a low cut at
 * 250 Hz, the radio's fixed gain, a limiter. No automatic level and no pre-emphasis. DMR and FM do
 * not use it.
 * Our own code, no radio parts in it: 32-bit whole numbers, one division a block, none for a sample.
 */
#ifndef _S6_SPDR_MIC_H_
#define _S6_SPDR_MIC_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_SPDR_MIC_CUT        184     // of 1024: 250 Hz at 8000 samples a second
#define S6_SPDR_MIC_CEILING    28000   // the loudest sample that goes out (-1.4 dBFS)
#define S6_SPDR_MIC_GAIN_6DB   2048U   // gain, 1024 = as it came. At most 16384 (24 dB)

typedef struct
{
	int32_t cutY;    // the low cut: the last sample out, 16 = 1
	int16_t cutX;    // and the last sample in
	uint16_t gain;   // the radio's fixed gain
	uint16_t now;    // the gain at the last sample (the limiter)
	bool fresh;      // the next open block is the first
} s6SpdrMic_t;

void s6SpdrMicOpen(s6SpdrMic_t *m, uint16_t gain); // at the start of each over
// One block of n samples (80 or 160), in place. A block of zeros is one that the radio held silent: it stays silent, and the
// next one starts afresh, so the converter's constant offset makes no click.
void s6SpdrMicBlock(s6SpdrMic_t *m, int16_t *pcm, int n);

#endif /* _S6_SPDR_MIC_H_ */
