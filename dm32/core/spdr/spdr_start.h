// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR: the start number c0 of a radio whose chip has no hardware random generator: the
 * DM-32 and the DB25 (HR_C7000). Pure logic; the saving is the caller's (radio/radio_spdr.c).
 *
 *   c0 = the first 8 bytes of AES-256-CMAC(K, serial | counter | noise)
 *
 * K is fixed and public (the SHA-256 of "Sentinel6 SPDR start number 1"), never a channel key. serial is the radio's
 * Hardware ID, 16 bytes. counter is 8 bytes, big-endian, one more for every c0. noise is 32 bytes of whatever the
 * radio has.
 *
 * The counter never goes back. It is used in blocks of SPDR_START_BLOCK numbers; the saved value is the number of the
 * first block NOT yet given out. A block is used only once the value past it is in the flash and read back, so after a
 * power cut at any point the radio goes on past every number it used: numbers are skipped, none is used twice. The
 * next block is saved ahead while the one in use still has numbers left, so a press of PTT never waits for the flash.
 *
 * No serial number (all 00 or all FF), or no saved block: no start number, the over is refused ("SPDR Error").
 */
#ifndef S6_SPDR_START_H
#define S6_SPDR_START_H

#include <stdbool.h>
#include <stdint.h>

#define SPDR_START_SERIAL	16u
#define SPDR_START_NOISE	32u
#define SPDR_START_BLOCK	1024u	// numbers in a block
#define SPDR_START_LOW		128u	// fewer left in the block in use: the next one is saved ahead
#define SPDR_START_LAST		0xFFFFFFFEu	// the saved value never passes this: then no more blocks

typedef struct {
	uint8_t serial[SPDR_START_SERIAL];
	bool have_serial;
	// Raw samples or whatever else differs from over to over; NULL: 32 zero bytes
	void (*noise)(uint8_t n[SPDR_START_NOISE], void *ctx);
	void *ctx;
	bool have;		// a saved block is in use
	uint32_t block;		// its number: the counters block * 1024 ... block * 1024 + 1023
	uint16_t used;		// numbers of it given out
	bool have_next;		// the block after it is saved too
	uint32_t end;		// the value the flash holds: the first block not given out
	uint32_t pending;	// a value the caller is saving (spdr_start_reserve), 0 = none
} spdr_start_t;

// serial NULL, all 00 or all FF: this radio has no serial number and never sends SPDR. saved: the value in the flash
// (0: none yet). No block is usable until one is saved past it
void spdr_start_init(spdr_start_t *s, const uint8_t serial[SPDR_START_SERIAL], uint32_t saved);
// At power-on the caller saved saved + 1 and read it back: block number saved is usable at once
void spdr_start_boot(spdr_start_t *s, uint32_t saved_before);
// Between overs. Returns a value to save (not 0) when another block is needed; the caller stores it and, once it is
// in the flash and read back, calls spdr_start_saved with it. A save that failed or was dropped: spdr_start_drop
uint32_t spdr_start_reserve(spdr_start_t *s);
void spdr_start_saved(spdr_start_t *s, uint32_t value);
void spdr_start_drop(spdr_start_t *s);
// A start number can be made now
bool spdr_start_ready(const spdr_start_t *s);
// The next start number; the counter moves whether or not the caller uses it. False: *c0 is 0, nothing may be sent
bool spdr_start_c0(spdr_start_t *s, uint64_t *c0);

// The mix alone (the tests' way in): AES-256-CMAC over the 56 bytes, cut to 8
uint64_t spdr_start_mix(const uint8_t serial[SPDR_START_SERIAL], uint64_t counter, const uint8_t noise[SPDR_START_NOISE]);

#endif
