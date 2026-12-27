// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: Last Heard, the pure part (s6_lastheard.h). The rules and the saved form are the UV390 1.5.0's
// (functions/s6_lastheard.c)
#include "config.h"
#if CONFIG_S6_HOME
#include <string.h>
#include "app/s6_lastheard.h"

static void copy(char *dst, const char *src, int len)
{
	int i = 0;

	if (src != NULL)
		for (; i < len && src[i] != 0; i++)
			dst[i] = src[i];
	for (; i <= len; i++)
		dst[i] = 0;
}

void s6_lh_init(s6_lh_t *lh)
{
	memset(lh, 0, sizeof(*lh));
	lh->slot = -1;
}

void s6_lh_clear(s6_lh_t *lh)
{
	bool clock_true = lh->clock_true;
	uint32_t seq = lh->seq;

	s6_lh_init(lh);
	lh->clock_true = clock_true;
	lh->seq = seq;
}

// Moves entry i to the top. One entry at a time through a static: the callers' stacks are small
static void to_top(s6_lh_t *lh, int i)
{
	static s6_lh_entry_t t;

	t = lh->e[i];
	memmove(&lh->e[1], &lh->e[0], (size_t)i * sizeof(s6_lh_entry_t));
	lh->e[0] = t;
}

void s6_lh_heard(s6_lh_t *lh, uint32_t now, uint32_t rtc_now, uint32_t id, s6_lh_kind_t kind, bool private_call,
		 const char *name, const char *chan)
{
	int i = -1;
	bool same_call = false;

	id &= 0xFFFFFFu;
	for (int k = 0; k < lh->count; k++)
		if (lh->e[k].id == id) {
			i = k;
			break;
		}
	if (i < 0) {
		if (lh->count < S6_LH_MAX)
			lh->count++;
		i = lh->count - 1;	// a new caller takes the last row (the oldest goes when the list is full)
		memset(&lh->e[i], 0, sizeof(s6_lh_entry_t));
	} else {
		same_call = i == 0 && (lh->e[0].flags & S6_LH_F_SESSION) && (uint32_t)(now - lh->e[0].heard_tick) <= S6_LH_SAME_CALL_MS;
	}
	to_top(lh, i);

	s6_lh_entry_t *e = &lh->e[0];
	uint8_t keep = (uint8_t)(same_call ? (e->flags & S6_LH_F_POS) : 0u);

	e->id = id;
	e->heard_tick = now;
	e->heard_rtc = rtc_now;
	e->flags = (uint8_t)(((uint8_t)kind & S6_LH_F_KIND) | keep | S6_LH_F_SESSION | (private_call ? S6_LH_F_PRIVATE : 0u) |
			     (lh->clock_true ? S6_LH_F_TIMETRUE : 0u));
	copy(e->name, name, S6_LH_NAME_LEN);
	copy(e->chan, chan, S6_LH_CHAN_LEN);
	lh->dirty = true;
}

// The call going on now: id on top, of this session, heard within 5 s
static bool current(const s6_lh_t *lh, uint32_t now, uint32_t id)
{
	return lh->count != 0 && lh->e[0].id == (id & 0xFFFFFFu) && (lh->e[0].flags & S6_LH_F_SESSION) != 0 &&
	       (uint32_t)(now - lh->e[0].heard_tick) <= S6_LH_SAME_CALL_MS;
}

void s6_lh_position(s6_lh_t *lh, uint32_t now, uint32_t id, int32_t lat_e7, int32_t lon_e7)
{
	if (!current(lh, now, id))
		return;		// only for the call going on now
	if (lat_e7 < -900000000 || lat_e7 > 900000000 || lon_e7 < -1800000000 || lon_e7 > 1800000000)
		return;		// out of range: no position
	lh->e[0].lat = lat_e7;
	lh->e[0].lon = lon_e7;
	lh->e[0].flags |= S6_LH_F_POS;
	lh->dirty = true;
}

void s6_lh_drop_call(s6_lh_t *lh, uint32_t now, uint32_t id)
{
	if (!current(lh, now, id))
		return;
	memmove(&lh->e[0], &lh->e[1], (size_t)(lh->count - 1) * sizeof(s6_lh_entry_t));
	lh->count--;
	memset(&lh->e[lh->count], 0, sizeof(s6_lh_entry_t));
	lh->dirty = true;
}

void s6_lh_clock_true(s6_lh_t *lh, uint32_t now, uint32_t rtc_now)
{
	for (int i = 0; i < lh->count; i++) {
		s6_lh_entry_t *e = &lh->e[i];

		if (e->flags & S6_LH_F_SESSION) {
			e->heard_rtc = rtc_now - (uint32_t)(now - e->heard_tick) / 1000u;
			e->flags |= S6_LH_F_TIMETRUE;
		}
	}
	if (!lh->clock_true)
		lh->dirty = lh->dirty || lh->count > 0;
	lh->clock_true = true;
}

bool s6_lh_age(const s6_lh_t *lh, int i, uint32_t now, uint32_t rtc_now, uint32_t *secs)
{
	if (i < 0 || i >= lh->count)
		return false;
	const s6_lh_entry_t *e = &lh->e[i];

	if (e->flags & S6_LH_F_SESSION) {
		*secs = (uint32_t)(now - e->heard_tick) / 1000u;
		return true;
	}
	if ((e->flags & S6_LH_F_TIMETRUE) && lh->clock_true && rtc_now >= e->heard_rtc) {
		*secs = rtc_now - e->heard_rtc;
		return true;
	}
	return false;
}

bool s6_lh_expire(s6_lh_t *lh, uint32_t now, uint32_t rtc_now)
{
	bool any = false;
	int j = 0;

	for (int i = 0; i < lh->count; i++) {
		uint32_t a;

		if (s6_lh_age(lh, i, now, rtc_now, &a) && a > S6_LH_DROP_SECS) {
			any = true;
			continue;
		}
		if (j != i)
			lh->e[j] = lh->e[i];
		j++;
	}
	lh->count = (uint8_t)j;
	lh->dirty = lh->dirty || any;
	return any;
}

void s6_lh_age_text(uint32_t secs, char *out, int out_size)
{
	const char *unit;
	uint32_t v;
	char d[10];
	int n = 0, k = 0;

	if (secs < 60u) {
		v = secs;
		unit = " s";
	} else if (secs < 3600u) {
		v = secs / 60u;
		unit = " min";
	} else if (secs < 86400u) {
		v = secs / 3600u;
		unit = " h";
	} else {
		v = secs / 86400u;
		v = v > 30u ? 30u : v;
		unit = " d";
	}
	do {
		d[n++] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v != 0);
	while (n > 0 && k < out_size - 1)
		out[k++] = d[--n];
	while (*unit && k < out_size - 1)
		out[k++] = *unit++;
	if (out_size > 0)
		out[k] = 0;
}

static uint32_t crc_run(uint32_t c, const uint8_t *p, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		c ^= p[i];
		for (int k = 0; k < 8; k++)
			c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
	}
	return c;
}

uint32_t s6_lh_crc32(const uint8_t *p, uint32_t n)
{
	return ~crc_run(0xFFFFFFFFu, p, n);
}

// The saved list's CRC-32: the header's first 12 bytes, then the records (bytes 12-15 hold the CRC)
static uint32_t snap_crc(const uint8_t *buf, uint8_t count)
{
	uint32_t c = crc_run(0xFFFFFFFFu, buf, 12u);

	return ~crc_run(c, &buf[S6_LH_HDR_SIZE], (uint32_t)count * S6_LH_REC_SIZE);
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// Header: "S6LH", version 1, count, 0, 0, seq (4), CRC-32 (4) of the header's first 12 bytes and then the records.
// Record (48): id 3, flags 1, heard_rtc 4, lat 4, lon 4, name 16, chan 16
void s6_lh_snap_make(s6_lh_t *lh, uint32_t now, uint32_t rtc_now, uint32_t seq, uint8_t *buf)
{
	memset(buf, 0xFF, S6_LH_SNAP_SIZE);
	memcpy(buf, "S6LH", 4);
	buf[4] = 1u;
	buf[5] = lh->count;
	buf[6] = 0u;
	buf[7] = 0u;
	put32(&buf[8], seq);
	for (int i = 0; i < lh->count; i++) {
		const s6_lh_entry_t *e = &lh->e[i];
		uint8_t *r = &buf[S6_LH_HDR_SIZE + (uint32_t)i * S6_LH_REC_SIZE];
		uint32_t heard = e->heard_rtc;

		if (e->flags & S6_LH_F_SESSION)
			heard = rtc_now - (uint32_t)(now - e->heard_tick) / 1000u;
		r[0] = (uint8_t)e->id;
		r[1] = (uint8_t)(e->id >> 8);
		r[2] = (uint8_t)(e->id >> 16);
		r[3] = (uint8_t)(e->flags & (uint8_t)~S6_LH_F_SESSION);
		put32(&r[4], heard);
		put32(&r[8], (uint32_t)e->lat);
		put32(&r[12], (uint32_t)e->lon);
		memcpy(&r[16], e->name, S6_LH_NAME_LEN);
		memcpy(&r[32], e->chan, S6_LH_CHAN_LEN);
	}
	put32(&buf[12], snap_crc(buf, lh->count));
	lh->seq = seq;
}

bool s6_lh_snap_check(const uint8_t *buf, uint32_t *seq)
{
	if (memcmp(buf, "S6LH", 4) != 0 || buf[4] != 1u || buf[5] > S6_LH_MAX)
		return false;
	if (snap_crc(buf, buf[5]) != get32(&buf[12]))
		return false;
	*seq = get32(&buf[8]);
	return true;
}

void s6_lh_snap_load(s6_lh_t *lh, const uint8_t *buf)
{
	bool clock_true = lh->clock_true;

	s6_lh_init(lh);
	lh->clock_true = clock_true;
	lh->count = buf[5];
	lh->seq = get32(&buf[8]);
	for (int i = 0; i < lh->count; i++) {
		s6_lh_entry_t *e = &lh->e[i];
		const uint8_t *r = &buf[S6_LH_HDR_SIZE + (uint32_t)i * S6_LH_REC_SIZE];

		e->id = (uint32_t)r[0] | (uint32_t)r[1] << 8 | (uint32_t)r[2] << 16;
		e->flags = (uint8_t)(r[3] & (uint8_t)~S6_LH_F_SESSION);
		e->heard_rtc = get32(&r[4]);
		e->lat = (int32_t)get32(&r[8]);
		e->lon = (int32_t)get32(&r[12]);
		memcpy(e->name, &r[16], S6_LH_NAME_LEN);
		e->name[S6_LH_NAME_LEN] = 0;
		memcpy(e->chan, &r[32], S6_LH_CHAN_LEN);
		e->chan[S6_LH_CHAN_LEN] = 0;
	}
}

int s6_lh_newest_slot(const uint32_t *seqs, const bool *valid, int n)
{
	int best = -1;

	for (int i = 0; i < n; i++)
		if (valid[i] && (best < 0 || (int32_t)(seqs[i] - seqs[best]) > 0))
			best = i;
	return best;
}

int s6_lh_ring_load(s6_lh_t *lh, int slots, bool (*read)(int slot, uint8_t *buf, void *ctx), void *ctx, uint8_t *buf)
{
	uint32_t best_seq = 0, seq = 0;
	int best = -1;

	if (slots > S6_LH_SLOTS_MAX)
		slots = S6_LH_SLOTS_MAX;
	// The newest as the slots are read: the same choice as s6_lh_newest_slot makes over all of them
	for (int slot = 0; slot < slots; slot++) {
		seq = 0;
		if (read(slot, buf, ctx) && s6_lh_snap_check(buf, &seq) && (best < 0 || (int32_t)(seq - best_seq) > 0)) {
			best = slot;
			best_seq = seq;
		}
	}
	if (best >= 0 && read(best, buf, ctx) && s6_lh_snap_check(buf, &seq) && seq == best_seq) {
		s6_lh_snap_load(lh, buf);
		lh->slot = (int8_t)best;
		return best;
	}
	return -1;
}
#endif
