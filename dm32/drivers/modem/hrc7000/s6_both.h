// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// A transmission in both time slots with no pause (SPDR 3200), sent through the chip's physical layer: the chip
// only modulates, so every bit is made here. A burst is 264 bits: 108, the middle 48, 108. The two outer parts are the 27 payload
// bytes of a dmr_tx_burst_t: a voice burst has them as they are, a control burst gets its code and its slot type (task level).
// The middle is the sync, or in the voice bursts B to F the EMB with a quarter of the call header (none in F).
#ifndef S6_BOTH_H
#define S6_BOTH_H

#include <stdint.h>
#include "hal_dmr_modem.h"

#define S6_BOTH_BYTES	36u	// 24 bits of the gap before the burst, then the burst
#define S6_BOTH_GAP	0x22u	// the gap: symbols +1, -1, +1 ..., the smallest deviation, average 0

// A control burst's 12 bytes, check bytes included, into the 216 outer bits. A voice burst stays
void s6_both_pack(dmr_tx_burst_t *b, uint8_t cc);
// The middles of B to F
void s6_both_middles(uint8_t mid[5][6], uint8_t cc, const uint8_t lc[9]);
// A packed burst as the chip sends it
void s6_both_raw(const dmr_tx_burst_t *b, const uint8_t mid[5][6], uint8_t out[S6_BOTH_BYTES]);

#endif
