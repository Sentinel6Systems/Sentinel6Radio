// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: Last Heard on the radio (s6_lastheard_radio.h)
#include "config.h"
#if CONFIG_S6_HOME && CONFIG_S6_CODEPLUG
#include <string.h>
#include "board.h"
#include "hal_time.h"
#include "app/s6_lastheard_radio.h"
#include "storage/storage.h"
#if CONFIG_GPS
#include "position/position.h"
#endif

static s6_lh_t lh;
static uint8_t snap[S6_LH_SNAP_SIZE];	// the housekeeping task's (init, a save)
static bool ready;
static volatile bool clear_wanted;	// the ring is to be erased (the housekeeping task does it)
static uint32_t expire_at, gps_at;
static bool clock_set;
static uint32_t clock_epoch, clock_ms;	// UTC seconds at running time clock_ms
static volatile bool cps_wanted;	// the CPS wrote the time: taken at the next tick
static uint32_t cps_epoch, cps_ms;

static uint32_t ring_addr(void)
{
	const hal_flash_map_t *m = storage_map();

	return m != NULL && board.flash != NULL && m->s6_heard_size >= 2u * STORAGE_SECTOR && board.flash->erase_size == STORAGE_SECTOR ?
	       m->s6_heard_addr : 0;
}

static int ring_slots(void)
{
	uint32_t n = ring_addr() != 0 ? storage_map()->s6_heard_size / S6_LH_SLOT_SIZE : 0;

	return (int)(n > S6_LH_SLOTS_MAX ? S6_LH_SLOTS_MAX : n);
}

static bool read_slot(int slot, uint8_t *buf, void *ctx)
{
	(void)ctx;
	return board.flash->read(ring_addr() + (uint32_t)slot * S6_LH_SLOT_SIZE, buf, S6_LH_SNAP_SIZE);
}

uint32_t s6_lh_radio_rtc(uint32_t now_ms)
{
	return clock_set ? clock_epoch + (uint32_t)(now_ms - clock_ms) / 1000u : now_ms / 1000u;
}

void s6_lh_radio_init(void)
{
	storage_quick_lock();
	s6_lh_init(&lh);
	storage_quick_unlock();
	clock_set = false;
	clear_wanted = false;
	expire_at = gps_at = 0;
	if (ring_slots() != 0) {
		// Only our own saved lists; anything else in the ring: an empty list. Before the tasks run: no one else has
		// the list yet
		storage_lock();
		(void)s6_lh_ring_load(&lh, ring_slots(), read_slot, NULL, snap);
		storage_unlock();
		memset(snap, 0, sizeof(snap));
	}
	ready = true;
}

// The whole ring erased (the housekeeping task)
static void erase_ring(void)
{
	uint32_t a = ring_addr();

	if (a == 0)
		return;
	storage_lock();
	for (uint32_t off = 0; off < storage_map()->s6_heard_size; off += STORAGE_SECTOR)
		board.flash->erase(a + off);
	storage_unlock();
}

// The list into the next slot (the housekeeping task). The list is copied under the short lock, the flash is written
// outside it
static void save(uint32_t now_ms)
{
	int slots = ring_slots(), slot, before;
	uint32_t addr;
	bool ok;

	if (slots == 0)
		return;
	storage_quick_lock();
	before = lh.slot;
	slot = lh.slot < 0 ? 0 : (lh.slot + 1) % slots;
	s6_lh_snap_make(&lh, now_ms, s6_lh_radio_rtc(now_ms), lh.seq + 1u, snap);
	lh.slot = (int8_t)slot;
	lh.dirty = false;
	lh.saved = true;
	lh.last_save = now_ms;
	storage_quick_unlock();
	addr = ring_addr() + (uint32_t)slot * S6_LH_SLOT_SIZE;
	storage_lock();
	// A sector holds this slot and the next one, both older than the newest
	ok = (addr % STORAGE_SECTOR != 0 || board.flash->erase(addr)) && board.flash->write(addr, snap, S6_LH_SNAP_SIZE);
	storage_unlock();
	memset(snap, 0, sizeof(snap));
	if (!ok) {
		storage_quick_lock();
		lh.dirty = true;	// tried again at the next save
		// A slot at a sector's start is erased before it is written, so the next try takes it again; one behind
		// it may hold part of this write, so the next try goes on to the next sector
		if (addr % STORAGE_SECTOR == 0)
			lh.slot = (int8_t)before;
		storage_quick_unlock();
	}
}

static void job(void *ctx)
{
	(void)ctx;
	if (clear_wanted) {
		erase_ring();
		clear_wanted = false;
		return;
	}
	if (ready && lh.dirty)
		save(hal_millis());
}

void s6_lh_radio_power_off(void)
{
	if (!ready)
		return;
	if (clear_wanted) {
		erase_ring();
		clear_wanted = false;
	}
	if (lh.dirty)
		save(hal_millis());
}

void s6_lh_radio_clear(void)
{
	storage_quick_lock();
	s6_lh_clear(&lh);
	lh.slot = -1;
	lh.dirty = false;
	storage_quick_unlock();
	clear_wanted = true;
	(void)storage_job_post(job, NULL);	// busy: the next tick posts it
}

void s6_lh_radio_heard(uint32_t now_ms, uint32_t id, s6_lh_kind_t kind, bool private_call, const char *name, const char *chan)
{
	if (!ready || (id & 0xFFFFFFu) == 0)
		return;
	storage_quick_lock();
	s6_lh_heard(&lh, now_ms, s6_lh_radio_rtc(now_ms), id, kind, private_call, name, chan);
	storage_quick_unlock();
}

void s6_lh_radio_position(uint32_t now_ms, uint32_t id, int32_t lat_e7, int32_t lon_e7)
{
	if (!ready)
		return;
	storage_quick_lock();
	s6_lh_position(&lh, now_ms, id, lat_e7, lon_e7);
	storage_quick_unlock();
}

void s6_lh_radio_drop(uint32_t now_ms, uint32_t id)
{
	if (!ready)
		return;
	storage_quick_lock();
	s6_lh_drop_call(&lh, now_ms, id);
	storage_quick_unlock();
}

// Days from 1970-01-01 to a date of this century
static void clock_true(uint32_t now_ms, uint32_t epoch, uint32_t at_ms);

static uint32_t days(uint32_t y, uint32_t m, uint32_t d)
{
	static const uint16_t before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
	uint32_t n = (y - 1970u) * 365u + (y - 1969u) / 4u + before[m - 1u] + d - 1u;	// 2000 is a leap year, 2100 is far

	return n + (m > 2u && y % 4u == 0 ? 1u : 0u);
}

void s6_lh_radio_gps_time(uint32_t now_ms, uint32_t date_ddmmyy, uint32_t utc_hms, uint32_t at_ms)
{
	uint32_t d = date_ddmmyy / 10000u, mo = date_ddmmyy / 100u % 100u, y = 2000u + date_ddmmyy % 100u;
	uint32_t h = utc_hms / 10000u, mi = utc_hms / 100u % 100u, s = utc_hms % 100u;

	// A receiver with no time yet gives a date long past
	if (!ready || d < 1 || d > 31 || mo < 1 || mo > 12 || y < 2025u || h > 23 || mi > 59 || s > 60)
		return;
	clock_true(now_ms, days(y, mo, d) * 86400u + h * 3600u + mi * 60u + s, at_ms);
}

static void clock_true(uint32_t now_ms, uint32_t epoch, uint32_t at_ms)
{
	bool first = !clock_set;

	clock_epoch = epoch;
	clock_ms = at_ms;
	clock_set = true;
	if (first) {
		storage_quick_lock();
		s6_lh_clock_true(&lh, now_ms, s6_lh_radio_rtc(now_ms));
		storage_quick_unlock();
	}
}

uint32_t s6_lh_radio_clock(uint32_t now_ms)
{
	return clock_set ? s6_lh_radio_rtc(now_ms) : 0;
}

void s6_lh_radio_clock_set(uint32_t now_ms, uint32_t utc)
{
	cps_wanted = false;
	cps_epoch = utc;
	cps_ms = now_ms;
	cps_wanted = true;
}

void s6_lh_radio_tick(uint32_t now_ms, bool idle)
{
	if (!ready)
		return;
	if (cps_wanted) {
		cps_wanted = false;
		clock_true(now_ms, cps_epoch, cps_ms);
	}
#if CONFIG_GPS
	// The clock from the board GPS, looked at once a second
	if ((uint32_t)(now_ms - gps_at) >= 1000u) {
		position_fix_t f;
		position_gps_t g;

		// Only from a 3D fix, as on the UV390 1.5.0 (its interfaces/gps.c): a fix with fewer satellites can carry a
		// time that is seconds off
		gps_at = now_ms;
		if (position_fix(&f, now_ms) == POSITION_SRC_GPS && f.date != 0 && f.utc_hms != 0xFFFFFFFFu &&
		    position_gps(&g, now_ms) && g.fix && g.mode == 3)
			s6_lh_radio_gps_time(now_ms, f.date, f.utc_hms, f.ms);
	}
#endif
	if ((uint32_t)(now_ms - expire_at) >= S6_LH_SAVE_MS) {
		expire_at = now_ms;
		storage_quick_lock();
		s6_lh_expire(&lh, now_ms, s6_lh_radio_rtc(now_ms));
		storage_quick_unlock();
	}
	if (clear_wanted) {
		(void)storage_job_post(job, NULL);
		return;
	}
	if (lh.dirty && (!lh.saved || (uint32_t)(now_ms - lh.last_save) >= S6_LH_SAVE_MS) && idle && ring_slots() != 0)
		(void)storage_job_post(job, NULL);
}

const s6_lh_t *s6_lh_radio_list(void)
{
	return &lh;
}

void s6_lh_radio_name(uint32_t id, const char *source, bool is_name, char out[S6_LH_NAME_LEN + 1])
{
	int n = 0;

	memset(out, 0, S6_LH_NAME_LEN + 1);
	if (source != NULL) {
		while (*source == ' ')
			source++;
		for (; n < S6_LH_NAME_LEN && source[n] != 0 && (is_name || source[n] != ' '); n++)
			out[n] = source[n];
		while (n > 0 && out[n - 1] == ' ')
			out[--n] = 0;
	}
	if (n == 0) {
		// The ID
		char d[9];
		uint32_t v = id & 0xFFFFFFu;

		do {
			d[n++] = (char)('0' + v % 10u);
			v /= 10u;
		} while (v != 0);
		for (int i = 0; i < n; i++)
			out[i] = d[n - 1 - i];
	}
}
#endif
