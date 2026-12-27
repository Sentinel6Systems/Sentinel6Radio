// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the radio's 12 AES-256 keys. The CPS writes and reads them over the cable;
// nothing on the radio shows one.
//
// The table is 12 entries of 100 bytes. An entry: the key type, 35 zero bytes, the 32-byte key wrapped, 32 zero bytes.
// Wrapped is AES-256-CBC under the fixed key of the S6 key table format.
//
// One copy, in the sector at hal_flash_map_t.s6_keys_addr, with a CRC behind it. A power cut while a key is stored can
// lose the keys: the radio then has none, and the CPS, which reads them back, says so. The table never goes through the
// storage journal, which would keep a copy of it.
#ifndef S6_KEYSTORE_H
#define S6_KEYSTORE_H

#include <stdbool.h>
#include <stdint.h>

#define S6_KEYSTORE_KEYS	12u
#define S6_KEYSTORE_ENTRY	100u
#define S6_KEYSTORE_TABLE	(S6_KEYSTORE_KEYS * S6_KEYSTORE_ENTRY)	// 1,200 bytes
#define S6_KEYSTORE_VALUE	32u

#define S6_KEYTYPE_AES256	0x04u
#define S6_KEYTYPE_NONE		0xFFu	// as a type to store: the slot is empty

// Store key n (1-12), or empty its slot (S6_KEYTYPE_NONE and 32 zero bytes). True once it is in the flash and reads back
// the same. False: refused and nothing changed, or the flash failed
bool s6_keystore_store(uint8_t n, uint8_t type, const uint8_t value[S6_KEYSTORE_VALUE]);
// Key n. False: the slot is empty. The caller wipes the value after use
bool s6_keystore_get(uint8_t n, uint8_t value[S6_KEYSTORE_VALUE]);
// Which keys are there: bit n-1 = Key n. Read from the flash only after a store or a wipe. Any task
uint16_t s6_keystore_present(void);
// Wipe Radio: true only when nothing of the table is left; else run it again
bool s6_keystore_wipe(void);
// Counts every store and wipe that reached the flash, whether it worked or not: a channel that holds a key takes it
// again when this has moved
uint32_t s6_keystore_serial(void);

// The table's sector as the CPS reads it: the table, FF around it, never another firmware's bytes. touches: whether the
// range reaches into the sector. overlay puts the part it covers into buf; false: the flash can't be read now
bool s6_keystore_touches(uint32_t addr, uint32_t len);
bool s6_keystore_overlay(uint32_t addr, uint8_t *buf, uint32_t len);

#endif
