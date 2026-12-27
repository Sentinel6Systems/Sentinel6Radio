// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
#include "config.h"
#if CONFIG_S6_CODEPLUG
#include <string.h>
#include "board.h"
#include "codeplug/s6_keystore.h"
#include "dmr/dmrAes.h"
#include "storage/storage.h"

#define TRAILER_MAGIC	0x544B3653u	// "S6KT", behind the table, then the table's CRC-32
#define STORED_LEN	(S6_KEYSTORE_TABLE + 8u)
#define VALUE_AT	36u

// SHA-256 of "Sentinel6 key table 1"
static const uint8_t wrap_key[32] = {
	0xec, 0x7b, 0x0a, 0x0b, 0xd0, 0x4c, 0xd9, 0x82, 0xc0, 0x3a, 0x5c, 0xcb, 0x38, 0x22, 0xfe, 0x6f,
	0xd9, 0xf1, 0xc9, 0xc5, 0xac, 0x3c, 0x39, 0x15, 0x87, 0xa4, 0xf7, 0x80, 0x42, 0x8d, 0x59, 0x76,
};

static uint32_t serial;

uint32_t s6_keystore_serial(void)
{
	return serial;
}

static bool all(const uint8_t *p, uint32_t len, uint8_t v)
{
	uint8_t d = 0;

	for (uint32_t i = 0; i < len; i++) {
		d |= p[i] ^ v;
	}
	return d == 0;
}

static void wrap(const uint8_t value[32], uint8_t out[32])
{
	aes256_ctx_t c;
	uint8_t b[16];

	aes256Init(&c, wrap_key);
	aes256Encrypt(&c, value, out);		// CBC, the start vector is 0
	for (int i = 0; i < 16; i++) {
		b[i] = value[16 + i] ^ out[i];
	}
	aes256Encrypt(&c, b, out + 16);
	dmrAesWipe(&c, sizeof(c));	// the key is public; its work area held the traffic key's words
	dmrAesWipe(b, sizeof(b));
}

static void unwrap(const uint8_t in[32], uint8_t value[32])
{
	aes256_ctx_t c;

	aes256Init(&c, wrap_key);
	aes256Decrypt(&c, in, value);
	aes256Decrypt(&c, in + 16, value + 16);
	for (int i = 0; i < 16; i++) {
		value[16 + i] ^= in[i];
	}
	dmrAesWipe(&c, sizeof(c));
}

static bool key_ok(const uint8_t v[32])
{
	return !all(v, 32, 0) && !all(v, 32, 0xFF);
}

static uint32_t sector(void)
{
	const hal_flash_map_t *m = storage_map();

	return m == NULL ? 0 : m->s6_keys_addr;
}

// Bytes [off, off + len) of the table; all FF without one (blank, cut in the middle, or another firmware's data).
// False: the flash can't be read
static bool table_read(uint32_t off, void *buf, uint32_t len)
{
	uint8_t b[60];		// divides the table
	uint32_t a = sector(), crc = 0, t[2];

	if (a == 0) {
		return false;
	}
	for (uint32_t i = 0; i < S6_KEYSTORE_TABLE; i += sizeof(b)) {
		if (!board.flash->read(a + i, b, sizeof(b))) {
			return false;
		}
		crc = storage_crc32(crc, b, sizeof(b));
	}
	if (!board.flash->read(a + S6_KEYSTORE_TABLE, t, sizeof(t))) {
		return false;
	}
	if (t[0] != TRAILER_MAGIC || t[1] != crc) {
		memset(buf, 0xFF, len);
		return true;
	}
	return board.flash->read(a + off, buf, len);
}

static bool sector_blank(uint32_t a)
{
	uint8_t b[64];

	for (uint32_t off = 0; off < STORAGE_SECTOR; off += sizeof(b)) {
		if (!board.flash->read(a + off, b, sizeof(b)) || !all(b, sizeof(b), 0xFF)) {
			return false;
		}
	}
	return true;
}

bool s6_keystore_get(uint8_t n, uint8_t value[S6_KEYSTORE_VALUE])
{
	uint8_t e[VALUE_AT + S6_KEYSTORE_VALUE];
	bool ok = false;

	memset(value, 0, S6_KEYSTORE_VALUE);
	if (n < 1 || n > S6_KEYSTORE_KEYS || !storage_ready()) {
		return false;
	}
	storage_lock();
	bool read = table_read((n - 1u) * S6_KEYSTORE_ENTRY, e, sizeof(e));
	storage_unlock();
	if (read && e[0] == S6_KEYTYPE_AES256) {
		unwrap(e + VALUE_AT, value);
		ok = key_ok(value);
	}
	dmrAesWipe(e, sizeof(e));
	if (!ok) {
		dmrAesWipe(value, S6_KEYSTORE_VALUE);
	}
	return ok;
}

uint16_t s6_keystore_present(void)
{
	static volatile uint32_t have_serial = UINT32_MAX;
	static volatile uint16_t have;
	uint8_t value[S6_KEYSTORE_VALUE];
	uint32_t now = serial;
	uint16_t m = 0;

	if (have_serial == now) {
		return have;
	}
	if (!storage_ready()) {
		return 0;
	}
	for (uint8_t n = 1; n <= S6_KEYSTORE_KEYS; n++) {
		if (s6_keystore_get(n, value)) {
			m |= (uint16_t)(1u << (n - 1u));
		}
	}
	for (volatile uint8_t *p = value; p < value + sizeof(value); p++) {
		*p = 0;
	}
	have = m;
	have_serial = now;
	return m;
}

bool s6_keystore_store(uint8_t n, uint8_t type, const uint8_t value[S6_KEYSTORE_VALUE])
{
	bool empty = type == S6_KEYTYPE_NONE;

	if (n < 1 || n > S6_KEYSTORE_KEYS || !(empty ? all(value, 32, 0) : type == S6_KEYTYPE_AES256 && key_ok(value)) ||
	    !storage_ready()) {
		return false;
	}
	storage_lock();
	serial++;
	uint8_t *b = storage_buffer_acquire();	// NULL while a block of the codeplug is being written
	bool ok = b != NULL && table_read(0, b, S6_KEYSTORE_TABLE);
	if (ok) {
		uint8_t *e = b + (n - 1u) * S6_KEYSTORE_ENTRY;
		memset(e, empty ? 0xFF : 0, S6_KEYSTORE_ENTRY);
		if (!empty) {
			e[0] = type;
			wrap(value, e + VALUE_AT);
		}
		uint32_t t[2] = { TRAILER_MAGIC, storage_crc32(0, b, S6_KEYSTORE_TABLE) };
		memcpy(b + S6_KEYSTORE_TABLE, t, sizeof(t));
		ok = board.flash->erase(sector()) && board.flash->write(sector(), b, STORED_LEN);
	}
	if (b != NULL) {
		dmrAesWipe(b, STORED_LEN);
		storage_buffer_release();
	}
	if (ok) {
		uint8_t back[S6_KEYSTORE_VALUE];
		bool there = s6_keystore_get(n, back);
		ok = empty ? !there : there && memcmp(back, value, sizeof(back)) == 0;
		dmrAesWipe(back, sizeof(back));
	}
	storage_unlock();
	return ok;
}

bool s6_keystore_wipe(void)
{
	uint32_t a = sector();

	if (a == 0) {
		return true;		// a radio without a place for keys has none
	}
	storage_lock();
	serial++;
	bool ok = sector_blank(a) || (board.flash->erase(a) && sector_blank(a));
	storage_unlock();
	return ok;
}

bool s6_keystore_touches(uint32_t addr, uint32_t len)
{
	uint32_t a = sector();

	return a != 0 && addr < a + STORAGE_SECTOR && a < addr + len;
}

bool s6_keystore_overlay(uint32_t addr, uint8_t *buf, uint32_t len)
{
	uint32_t a = sector(), from = addr > a ? addr : a;
	uint32_t to = addr + len < a + STORAGE_SECTOR ? addr + len : a + STORAGE_SECTOR;

	if (!s6_keystore_touches(addr, len)) {
		return true;
	}
	memset(buf + (from - addr), 0xFF, to - from);
	if (from >= a + S6_KEYSTORE_TABLE) {
		return true;
	}
	uint32_t n = (to < a + S6_KEYSTORE_TABLE ? to : a + S6_KEYSTORE_TABLE) - from;
	storage_lock();
	bool ok = table_read(from - a, buf + (from - addr), n);
	storage_unlock();
	return ok;
}
#endif
