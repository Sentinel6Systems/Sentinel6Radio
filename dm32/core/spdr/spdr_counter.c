// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// SPDR: the call counter's own place in the data flash, two copies (spdr_counter.h)

#include <string.h>
#include "spdr/spdr_counter.h"

#define MAGIC	0x30433653u	// "S6C0" in the flash

enum { R_BLANK, R_GOOD, R_BAD };

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

// CRC-32 (IEEE 802.3, reflected), bit by bit: 12 bytes at a time, no table
static uint32_t crc32(const uint8_t *p, unsigned n)
{
	uint32_t c = 0xFFFFFFFFu;

	while (n-- > 0) {
		c ^= *p++;
		for (int k = 0; k < 8; k++)
			c = c >> 1 ^ (c & 1u ? 0xEDB88320u : 0u);
	}
	return ~c;
}

static void record(uint32_t value, uint8_t r[SPDR_COUNTER_RECORD])
{
	put32(&r[0], MAGIC);
	put32(&r[4], value);
	put32(&r[8], ~value);
	put32(&r[12], crc32(r, 12));
}

static int record_kind(const uint8_t r[SPDR_COUNTER_RECORD], uint32_t *value)
{
	uint8_t all = 0xFF;

	for (unsigned i = 0; i < SPDR_COUNTER_RECORD; i++)
		all &= r[i];
	if (all == 0xFF)
		return R_BLANK;
	*value = get32(&r[4]);
	return get32(&r[0]) == MAGIC && get32(&r[8]) == ~*value && get32(&r[12]) == crc32(r, 12) &&
	       *value <= SPDR_COUNTER_MAX ? R_GOOD : R_BAD;
}

// One copy read through. first_torn: nothing in it but a first record that is not good (the first save ever, cut).
// False: it cannot be read
static bool scan(spdr_counter_t *c, int i, bool *blank, bool *first_torn)
{
	uint8_t buf[4 * SPDR_COUNTER_RECORD];
	bool seen_blank = false, bad_behind_first = false, first_bad = false;
	unsigned n = 0;

	c->copy[i].clean = true;
	c->copy[i].has = false;
	c->copy[i].top = 0;
	c->copy[i].used = 0;
	for (uint32_t off = 0; off < SPDR_COUNTER_UNIT; off += sizeof(buf)) {
		if (!c->flash->read(c->addr[i] + off, buf, sizeof(buf)))
			return false;
		for (unsigned k = 0; k < sizeof(buf); k += SPDR_COUNTER_RECORD, n++) {
			uint32_t v = 0;
			int kind = record_kind(&buf[k], &v);

			if (kind == R_BLANK) {
				seen_blank = true;
				continue;
			}
			if (kind == R_BAD || seen_blank) {	// a record behind an erased place is not one of ours in order
				c->copy[i].clean = false;
				first_bad = first_bad || n == 0;
				bad_behind_first = bad_behind_first || n != 0;
			}
			if (kind == R_GOOD) {
				if (!c->copy[i].has || v > c->copy[i].top)
					c->copy[i].top = v;
				c->copy[i].has = true;
				c->copy[i].used = (uint16_t)(n + 1u);
			}
		}
	}
	*blank = c->copy[i].clean && !c->copy[i].has;
	*first_torn = first_bad && !bad_behind_first && !c->copy[i].has;
	return true;
}

bool spdr_counter_load(spdr_counter_t *c, const hal_flash_t *flash, const uint32_t addr[2])
{
	bool blank[2], torn[2];

	memset(c, 0, sizeof(*c));
	c->flash = flash;
	if (flash == NULL || flash->erase_size != SPDR_COUNTER_UNIT || addr[0] == 0 || addr[1] == 0 || addr[0] == addr[1])
		return false;
	c->addr[0] = addr[0];
	c->addr[1] = addr[1];
	if (!scan(c, 0, &blank[0], &torn[0]) || !scan(c, 1, &blank[1], &torn[1]))
		return false;
	if (c->copy[0].has || c->copy[1].has) {
		uint32_t top = c->copy[0].has ? c->copy[0].top : 0;

		if (c->copy[1].has && c->copy[1].top > top)
			top = c->copy[1].top;
		// Both copies whole and in use: the highest is the last one saved. Else the other copy may have held the
		// next one: one block is skipped
		if (!(c->copy[0].has && c->copy[0].clean && c->copy[1].has && c->copy[1].clean) && top < SPDR_COUNTER_MAX)
			top++;
		c->value = top;
	} else if ((blank[0] || torn[0]) && (blank[1] || torn[1])) {
		c->value = torn[0] || torn[1] ? 1u : 0u;	// a new radio
	} else {
		return false;	// something was here and is gone: never from 0 again
	}
	c->ok = true;
	return true;
}

static bool is_blank(const spdr_counter_t *c, int i)
{
	uint8_t buf[64];

	for (uint32_t off = 0; off < SPDR_COUNTER_UNIT; off += sizeof(buf)) {
		if (!c->flash->read(c->addr[i] + off, buf, sizeof(buf)))
			return false;
		for (unsigned k = 0; k < sizeof(buf); k++)
			if (buf[k] != 0xFF)
				return false;
	}
	return true;
}

// One record into the copy that does not hold the highest value, read back
static bool put(spdr_counter_t *c, uint32_t value)
{
	uint8_t r[SPDR_COUNTER_RECORD], back[SPDR_COUNTER_RECORD];
	int t;

	for (int i = 0; i < 2; i++)
		if (c->copy[i].has && value <= c->copy[i].top)
			return false;
	// With no record yet, an erased copy before a torn one
	if (c->copy[0].has || c->copy[1].has)
		t = c->copy[0].has && (!c->copy[1].has || c->copy[0].top > c->copy[1].top) ? 1 : 0;
	else
		t = c->copy[0].clean ? 0 : 1;
	if (!c->copy[t].clean || c->copy[t].used >= SPDR_COUNTER_RECORDS) {
		c->copy[t].clean = false;	// until the erase is seen done
		c->copy[t].has = false;
		c->copy[t].top = 0;
		if (!c->flash->erase(c->addr[t]) || !is_blank(c, t))
			return false;
		c->copy[t].clean = true;
		c->copy[t].used = 0;
	}
	uint32_t at = c->addr[t] + (uint32_t)c->copy[t].used * SPDR_COUNTER_RECORD;

	record(value, r);
	c->copy[t].clean = false;	// until the record is seen whole: a failed write is erased before the next one
	if (!c->flash->write(at, r, sizeof(r)) || !c->flash->read(at, back, sizeof(back)) || memcmp(r, back, sizeof(r)) != 0)
		return false;
	c->copy[t].clean = true;
	c->copy[t].has = true;
	c->copy[t].top = value;
	c->copy[t].used++;
	return true;
}

bool spdr_counter_save(spdr_counter_t *c, uint32_t value)
{
	if (!c->ok || value > SPDR_COUNTER_MAX || value <= c->value)
		return false;	// never down, never the same again
	if (c->copy[0].has || c->copy[1].has) {
		uint32_t top = c->copy[0].has ? c->copy[0].top : 0;

		if (c->copy[1].has && c->copy[1].top > top)
			top = c->copy[1].top;
		// The two copies must end one apart, or the loss of the newer one could not be made good by skipping one
		// block. After a skipped block the value before this one goes in first
		if (value > top + 1u && !put(c, value - 1u))
			return false;
	}
	if (!put(c, value))
		return false;
	c->value = value;
	return true;
}
