// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * Codec 2 for SPDR: the whole-number coder of spdr_c2fix.h, held as the UV390 holds its own: one
 * coder at a time, sender or receiver, in one fixed area that is wiped when it closes. It works in units of 320 samples
 * (40 ms at 8 kHz) at every rate, so all around it stays the same for all: 1200: one frame of 6 bytes; 1600: one
 * of 8; 2400: two of 6, the second one from byte 6 on; 3200: two of 8, the second one from byte 8 on. Bytes a rate does not use are 0.
 *
 * No task and no lock here: every call is the coder task's (spdr_c2_voice.h).
 */
#ifndef S6_SPDR_C2_H
#define S6_SPDR_C2_H

#include <stdbool.h>
#include <stdint.h>

#define SPDR_C2_SAMPLES		320	// a unit: 40 ms at 8 kHz
#define SPDR_C2_FRAME_BYTES	16	// ... coded (spdr_voice.h SPDR_C2_BYTES)

// A fresh coder for one direction and rate (SPDR_RATE_*); the one before it is closed first
void spdr_c2_open(bool send, uint8_t rate);
bool spdr_c2_is_open(void);
// Wipes the area: no sound of a call stays in memory
void spdr_c2_close(void);
// Not open for this direction: the frame is all zero, and decode gives silence
void spdr_c2_encode(uint8_t c2[SPDR_C2_FRAME_BYTES], const int16_t pcm[SPDR_C2_SAMPLES]);
// gain_q8, of the first and of the second 20 ms (the same twice when they are one frame): 256: as decoded; less: the sound
// times gain_q8 / 256 (the repeat of a lost frame, spdr_voice.h); 0: silence, and the decoder is not run
void spdr_c2_decode(int16_t pcm[SPDR_C2_SAMPLES], const uint8_t c2[SPDR_C2_FRAME_BYTES], const uint16_t gain_q8[2]);

#endif
