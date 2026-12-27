// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR at 3200, in both time slots: the bits of a round. Slot 2 has the voice, slot 1 the bits that repair
 * it, two blocks (240 ms) later. Pure C, no radio parts. This file knows no time and no slot: it makes a block's four
 * bursts and gets a block back from what was heard of them.
 *
 * A block is 120 ms: two bursts of each slot, 6 codec frames of 8 bytes, encrypted before anything here sees them:
 *
 *   slot 2 burst, in order j = 0..215   0-191 three frames | 192-209 late join | 210-212 CRC-6 half | 213-215 closing bits
 *   the repair code                     432 steps: bit 0 of the first burst, bit 0 of the second, bit 1 of the first, ...
 *                                       a = in + a2 + a3 + a5 + a6, repair = a + a1 + a2 + a3 + a6 (a1 the newest)
 *   on the air                          bit j at 77 j (slot 2) or 77 j + 31 (slot 1), modulo 216
 */
#ifndef S6_SPDR_32_H
#define S6_SPDR_32_H

#include "spdr/spdr_core.h"

#define SPDR32_FRAME		8	// a codec frame: 20 ms, 64 bits
#define SPDR32_ROUND_FRAMES	18
#define SPDR32_KS_BYTES		(SPDR32_ROUND_FRAMES * SPDR32_FRAME)
#define SPDR32_BURST		27	// 216 bits
#define SPDR32_BITS		216
#define SPDR32_BLOCK_VOICE	48	// a block's 6 frames
#define SPDR32_LATER		2	// the repair bits come this many blocks after their voice
#define SPDR32_LATE_BYTES	14	// a round's 108 late join bits

// The key block's countdown in slot 1 (slot 2 has SPDR_PI_60MS and the others of spdr_core.h).
#define SPDR32_PI_120MS		0x59u
#define SPDR32_PI_240MS		0x5Au
#define SPDR32_PI_360MS		0x5Bu
#define SPDR32_PI_480MS		0x5Cu
// The voice starts this long after a key block with this byte, in either slot. 0: not one of ours
uint16_t spdr_pi_ms(uint8_t countdown);

#define SPDR32_SILENCE	{ 0x01, 0x00, 0x09, 0x43, 0x9C, 0xE4, 0x21, 0x08 }	// never a frame of zeros: that is loud
extern const uint8_t spdr32_silence[SPDR32_FRAME];

// A round's 144 stream bytes: frame f takes 8f to 8f + 7
void spdr32_ks(const spdr_key_t *k, uint64_t c0, uint16_t l, uint8_t ks[SPDR32_KS_BYTES]);

// A round's late join bits, bit 0 first (the last 4 of the 14 bytes' bits are 0): l, V0, the encrypted flags, CRC-24
void spdr32_late(uint64_t v0, uint8_t flags_enc, uint16_t l, uint8_t late[SPDR32_LATE_BYTES]);
// The 18 bits of burst 0-5, the first one in bit 17
uint32_t spdr32_late_burst(const uint8_t late[SPDR32_LATE_BYTES], uint8_t burst);
// And back from the six bursts. False: the CRC says no
bool spdr32_late_open(const uint32_t part[6], uint16_t *l, uint64_t *v0, uint8_t *flags_enc);

// Block 0-2 of a round, its 48 bytes encrypted: the two slot 2 bursts and their two repair bursts, as on the air
void spdr32_make(const uint8_t enc[SPDR32_BLOCK_VOICE], const uint8_t late[SPDR32_LATE_BYTES], uint8_t block,
		 uint8_t voice[2][SPDR32_BURST], uint8_t repair[2][SPDR32_BURST]);

// How sure each air bit of a burst is: above 0 it is a 1, below 0 a 0, 0 = not known. One byte a bit, in the air's order
typedef int8_t spdr32_soft_t[SPDR32_BITS];
#define SPDR32_SURE	16	// a hard bit's value
void spdr32_hard(const uint8_t air[SPDR32_BURST], spdr32_soft_t soft);

typedef struct {
	uint32_t way[432][2];	// the best path's memory
} spdr32_work_t;
typedef struct {
	uint8_t enc[SPDR32_BLOCK_VOICE];
	uint32_t late[2];	// the 18 late join bits of each burst, repaired
	bool good;		// the CRC-6 is right
	uint16_t seen, wrong;	// repair bits known, and how many of them do not fit the result
} spdr32_block_t;
// The best path over a block. NULL: that burst was not heard
void spdr32_open(const int8_t *const voice[2], const int8_t *const repair[2], spdr32_work_t *w, spdr32_block_t *out);
// What a slot 2 burst says by itself, not repaired: its 18 late join bits
uint32_t spdr32_late_raw(const int8_t *voice);

#endif
