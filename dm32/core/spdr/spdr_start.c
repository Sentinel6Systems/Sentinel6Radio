// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// SPDR: the start number from the serial number and a saved call counter (spdr_start.h)

#include <string.h>
#include "spdr/spdr_start.h"
#include "dmr/dmrAes.h"

// SHA-256 of the ASCII text "Sentinel6 SPDR start number 1"
static const uint8_t mix_key[32] = {
	0x9f, 0x4c, 0x50, 0x21, 0xc0, 0xdc, 0x25, 0xe8, 0x5a, 0x26, 0xf0, 0x25, 0x78, 0x10, 0xd6, 0x7a,
	0x72, 0xe7, 0xf4, 0xfc, 0x0a, 0x81, 0x2e, 0x98, 0xdc, 0x13, 0x81, 0x5f, 0x76, 0x09, 0x87, 0xeb,
};

// Times x in GF(2^128), the CMAC subkey step (NIST SP 800-38B 6.1)
static void dbl(uint8_t b[16])
{
	uint8_t carry = b[0] >> 7;

	for (int i = 0; i < 15; i++)
		b[i] = (uint8_t)(b[i] << 1 | b[i + 1] >> 7);
	b[15] = (uint8_t)(b[15] << 1) ^ (carry ? 0x87u : 0u);
}

#define MIX_BYTES	(SPDR_START_SERIAL + 8u + SPDR_START_NOISE)	// 56: three whole blocks and 8 bytes

uint64_t spdr_start_mix(const uint8_t serial[SPDR_START_SERIAL], uint64_t counter, const uint8_t noise[SPDR_START_NOISE])
{
	aes256_ctx_t aes;
	uint8_t m[64], k2[16] = { 0 }, x[16] = { 0 };
	uint64_t c0 = 0;

	memcpy(m, serial, SPDR_START_SERIAL);
	for (int i = 0; i < 8; i++)
		m[SPDR_START_SERIAL + i] = (uint8_t)(counter >> (56 - 8 * i));
	memcpy(&m[SPDR_START_SERIAL + 8], noise, SPDR_START_NOISE);
	m[MIX_BYTES] = 0x80;	// the last block is not whole: padded, and the second subkey
	memset(&m[MIX_BYTES + 1], 0, sizeof(m) - MIX_BYTES - 1);
	aes256Init(&aes, mix_key);
	aes256Encrypt(&aes, k2, k2);
	dbl(k2);
	dbl(k2);
	for (int b = 0; b < 4; b++) {
		for (int i = 0; i < 16; i++)
			x[i] ^= m[16 * b + i] ^ (b == 3 ? k2[i] : 0u);
		aes256Encrypt(&aes, x, x);
	}
	for (int i = 0; i < 8; i++)
		c0 = c0 << 8 | x[i];
	dmrAesWipe(&aes, sizeof(aes));
	dmrAesWipe(m, sizeof(m));
	dmrAesWipe(x, sizeof(x));
	return c0;
}

void spdr_start_init(spdr_start_t *s, const uint8_t serial[SPDR_START_SERIAL], uint32_t saved)
{
	uint8_t all0 = 0, all1 = 0xFF;

	memset(s, 0, sizeof(*s));
	s->end = saved;
	if (serial == NULL)
		return;
	for (unsigned i = 0; i < SPDR_START_SERIAL; i++) {
		all0 |= serial[i];
		all1 &= serial[i];
	}
	if (all0 == 0 || all1 == 0xFF)
		return;		// a chip that did not answer: "no Hardware ID"
	memcpy(s->serial, serial, SPDR_START_SERIAL);
	s->have_serial = true;
}

void spdr_start_boot(spdr_start_t *s, uint32_t saved_before)
{
	if (s->end != saved_before + 1u || saved_before >= SPDR_START_LAST)
		return;		// not what the flash holds now: wait for a save of our own
	s->have = true;
	s->block = saved_before;
	s->used = 0;
	s->have_next = false;
}

uint32_t spdr_start_reserve(spdr_start_t *s)
{
	if (!s->have_serial || s->pending != 0 || s->have_next || s->end >= SPDR_START_LAST)
		return 0;
	if (s->have && SPDR_START_BLOCK - s->used >= SPDR_START_LOW)
		return 0;
	s->pending = s->end + 1u;	// block number end becomes usable
	return s->pending;
}

static void take_next(spdr_start_t *s)
{
	if (s->have || !s->have_next)
		return;
	s->have = true;
	s->block = s->end - 1u;
	s->used = 0;
	s->have_next = false;
}

void spdr_start_saved(spdr_start_t *s, uint32_t value)
{
	if (s->pending == 0 || value != s->pending)
		return;
	s->pending = 0;
	s->end = value;
	s->have_next = true;
	take_next(s);
}

void spdr_start_drop(spdr_start_t *s)
{
	s->pending = 0;
}

bool spdr_start_ready(const spdr_start_t *s)
{
	return s->have_serial && (s->have || s->have_next);
}

bool spdr_start_c0(spdr_start_t *s, uint64_t *c0)
{
	uint8_t noise[SPDR_START_NOISE] = { 0 };

	*c0 = 0;
	take_next(s);
	if (!s->have_serial || !s->have)
		return false;
	uint64_t counter = (uint64_t)s->block * SPDR_START_BLOCK + s->used;

	if (++s->used >= SPDR_START_BLOCK)
		s->have = false;	// used up: the block saved ahead is next, or none
	if (s->noise != NULL)
		s->noise(noise, s->ctx);
	*c0 = spdr_start_mix(s->serial, counter, noise);
	dmrAesWipe(noise, sizeof(noise));
	return true;
}
