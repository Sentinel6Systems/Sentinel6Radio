// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR: where the call counter of the start numbers is kept.
 * The value is the one spdr_start.h works with: the number of the first block of 1,024 counters not given out yet.
 *
 * Two copies, each one erase unit (4 KB) of the data flash, nothing else in them. A copy is a row of 16-byte records,
 * written one behind the other:
 *
 *   0  u32 "S6C0"    4  u32 value    8  u32 value inverted    12  u32 CRC-32 of bytes 0-11       (little-endian)
 *
 * A new value goes into the copy that does NOT hold the highest one, so a power cut in the middle of a write, or of
 * the erase before it when that copy is full, leaves the highest value whole in the other. The record is read back
 * before the caller may use it.
 *
 * At power-on the highest good record of both copies counts. One block is skipped (value + 1) unless both copies hold
 * good records and nothing else: a copy that is damaged, torn or empty may have held a value one higher than the
 * other's, never more, because the copies take turns and end every save one apart (after a skipped block the save
 * writes the value before it into one copy first). So the counter never goes down.
 *
 * Nothing found:
 *   - both copies erased: a new radio, the counter starts at 0;
 *   - both copies erased but for a torn first record: the very first save was cut, nothing was ever given out;
 *   - anything else, or a copy that cannot be read: NO counter. The radio does not send SPDR ("SPDR Error"). It never
 *     starts again from 0: the numbers already used under the keys in the radio would come again.
 *
 * Wear: a copy is erased once for every 256 records written to it, that is once for every 512 saves, and a save is one
 * power-on or one block of 1,024 overs (two records at a power-on after a cut or a damaged copy).
 *
 * Pure logic over a hal_flash_t; the caller holds the flash lock.
 */
#ifndef S6_SPDR_COUNTER_H
#define S6_SPDR_COUNTER_H

#include <stdbool.h>
#include <stdint.h>
#include "hal_flash.h"

#define SPDR_COUNTER_UNIT	4096u
#define SPDR_COUNTER_RECORD	16u
#define SPDR_COUNTER_RECORDS	(SPDR_COUNTER_UNIT / SPDR_COUNTER_RECORD)
#define SPDR_COUNTER_MAX	0xFFFFFFFEu	// SPDR_START_LAST: the value never passes this

typedef struct {
	const hal_flash_t *flash;
	uint32_t addr[2];
	bool ok;		// a counter was found (spdr_counter_load); false: nothing is ever saved
	uint32_t value;		// what the radio goes on from
	struct {
		bool clean;	// good records from the start, erased behind them, nothing else
		bool has;	// at least one good record
		uint32_t top;	// its highest value
		uint16_t used;	// records in a clean copy
	} copy[2];
} spdr_counter_t;

// Reads both copies. False: no counter (see above); nothing may be sent and nothing is written
bool spdr_counter_load(spdr_counter_t *c, const hal_flash_t *flash, const uint32_t addr[2]);
// Writes value (above every value in the flash) and reads it back. False: it is not in the flash, or not for sure
bool spdr_counter_save(spdr_counter_t *c, uint32_t value);

#endif
