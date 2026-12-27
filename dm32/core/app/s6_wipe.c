// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: Wipe Radio (s6_wipe.h). The flash only: the screens, the cable and the restart are the callers'
#include "config.h"
#if CONFIG_S6_CODEPLUG
#include <string.h>
#include "board.h"
#include "app/s6_wipe.h"
#include "codeplug/s6_keystore.h"
#include "storage/storage.h"

#define UNIT		STORAGE_SECTOR
#define SET		0x5Au
#define O_RUN		4u
#define O_LOCKED	5u
#define O_FILLED	6u
#define O_CLEANING	7u
#define O_CARRY		8u			// 4 bytes, low byte first
#define O_BITMAP	16u
#define SLOTS		7u
#define SLOT		(S6_WIPE_UNITS / 8u)	// 32 bytes
#define MARK_LEN	(O_BITMAP + SLOTS * SLOT)	// 240 bytes

static bool locked;
static uint8_t written[SLOT];		// units the CPS wrote since power-on

static const hal_flash_map_t *map(void)
{
	const hal_flash_map_t *m = storage_map();

	return m != NULL && board.flash != NULL && m->s6_wipe_addr != 0 && board.flash->erase_size == UNIT ? m : NULL;
}

// Unit n is wiped: inside the 1 MB and not the calibration copy
static bool in_area(uint32_t n)
{
	return n < S6_WIPE_UNITS && n != S6_WIPE_KEEP_UNIT;
}

// Unit n is the radio's own (settings, journal): filled with noise and erased again by the wipe, then left to the
// storage layer
static bool own(uint32_t n)
{
	return n >= S6_WIPE_KEEP_UNIT && n < S6_WIPE_OWN_END;
}

static bool bit(const uint8_t *bits, uint32_t n)
{
	return (bits[n >> 3] & (1u << (n & 7u))) != 0;
}

// --- The mark ---

static bool mark_read(const hal_flash_map_t *m, uint8_t *mark)
{
	return board.flash->read(m->s6_wipe_addr, mark, MARK_LEN);
}

static bool mark_valid(const uint8_t *mark)
{
	return memcmp(mark, "S6WP", 4) == 0 && mark[O_RUN] == SET;
}

// One more byte of the mark: only 1 to 0 changes are made
static void mark_set(const hal_flash_map_t *m, uint32_t offset)
{
	static const uint8_t b = SET;

	(void)board.flash->write(m->s6_wipe_addr + offset, &b, 1);
}

bool s6_wipe_request(uint32_t carry)
{
	// The carried number goes in first, the bytes that make the mark valid last
	uint8_t start[O_CARRY + 4] = { 'S', '6', 'W', 'P', SET, 0xFF, 0xFF, 0xFF,
				       (uint8_t)carry, (uint8_t)(carry >> 8), (uint8_t)(carry >> 16), (uint8_t)(carry >> 24) };
	const hal_flash_map_t *m = map();
	uint8_t back[sizeof(start)];

	if (m == NULL)
		return false;
	return board.flash->erase(m->s6_wipe_addr) && board.flash->write(m->s6_wipe_addr + O_CARRY, &start[O_CARRY], 4) &&
	       board.flash->write(m->s6_wipe_addr, start, O_RUN + 1u) &&
	       board.flash->read(m->s6_wipe_addr, back, sizeof(back)) && memcmp(back, start, sizeof(start)) == 0;
}

uint32_t s6_wipe_carried(void)
{
	const hal_flash_map_t *m = map();
	uint8_t head[O_CARRY + 4];

	if (m == NULL || !board.flash->read(m->s6_wipe_addr, head, sizeof(head)) || !mark_valid(head))
		return 0;
	return (uint32_t)head[O_CARRY] | (uint32_t)head[O_CARRY + 1] << 8 | (uint32_t)head[O_CARRY + 2] << 16 | (uint32_t)head[O_CARRY + 3] << 24;
}

// The bitmap places of the mark: the last one that is not blank (-1: none) and the first blank one behind it (-1: none)
static void slots(const uint8_t *mark, int *last_used, int *first_blank)
{
	*last_used = *first_blank = -1;
	for (int s = 0; s < (int)SLOTS; s++) {
		bool blank = true;

		for (unsigned i = 0; i < SLOT; i++)
			blank = blank && mark[O_BITMAP + (unsigned)s * SLOT + i] == 0xFF;
		if (!blank)
			*last_used = s;
	}
	if (*last_used + 1 < (int)SLOTS)
		*first_blank = *last_used + 1;
}

s6_wipe_state_t s6_wipe_state(void)
{
	const hal_flash_map_t *m = map();
	uint8_t mark[MARK_LEN];
	int last_used, first_blank;

	if (m == NULL || !mark_read(m, mark) || !mark_valid(mark))
		return S6_WIPE_NONE;		// the normal case: no wipe was asked for
	slots(mark, &last_used, &first_blank);
	if (mark[O_CLEANING] == SET && last_used >= 0)
		return S6_WIPE_CLEANING;
	return mark[O_FILLED] == SET ? S6_WIPE_LOCKED : S6_WIPE_RUN;
}

// --- Noise: the UV390's generator for a chip whose hardware generator gives nothing (this chip has none). It only
// has to be other bytes than the old ones ---

static uint32_t noise_x;

static uint32_t noise(void)
{
	noise_x ^= noise_x << 13;
	noise_x ^= noise_x >> 17;
	noise_x ^= noise_x << 5;
	return noise_x;
}

static void fill(uint32_t addr)
{
	uint32_t page[64];

	for (uint32_t p = 0; p < UNIT; p += sizeof(page)) {
		for (unsigned i = 0; i < 64; i++)
			page[i] = noise();
		(void)board.flash->write(addr + p, page, sizeof(page));
	}
}

// Erase a unit and read it back; up to three times. True: it is blank (the chip can say "done" and leave bytes)
static bool wipe_unit(uint32_t addr)
{
	uint32_t page[64];

	for (int t = 0; t < 3; t++) {
		bool blank = board.flash->erase(addr);

		for (uint32_t p = 0; blank && p < UNIT; p += sizeof(page)) {
			blank = board.flash->read(addr + p, page, sizeof(page));
			for (unsigned i = 0; blank && i < 64; i++)
				blank = page[i] == 0xFFFFFFFFu;
		}
		if (blank)
			return true;
	}
	return false;
}

bool s6_wipe_run(void (*progress)(uint8_t percent), uint32_t seed)
{
	const hal_flash_map_t *m = map();
	uint8_t head[8], shown = 0xFF;
	bool erased_now = false;	// the area was erased in this run: the fill needs no second erase
	bool ok = true;			// every unit erased so far was read back blank. Else no mark: the caller runs it again

	if (m == NULL || !board.flash->read(m->s6_wipe_addr, head, sizeof(head)) || !mark_valid(head))
		return false;
	noise_x = (0x6D2B79F5u ^ seed) != 0 ? 0x6D2B79F5u ^ seed : 0x6D2B79F5u;
	if (head[O_LOCKED] != SET) {
		if (progress != NULL)
			progress(shown = 0);
		// Step 1: the keys, the unit behind them, and Last Heard (other people's IDs and positions). Nothing else
		// is erased while a key is left: a codeplug half gone beside keys that are still there must not be
		if (!s6_keystore_wipe() && !s6_keystore_wipe() && !s6_keystore_wipe())
			return false;
		// Both key units a second time, as the UV390 erases its key sectors twice (once as keys, once with the
		// megabyte they lie in; here they lie outside it)
		if (m->s6_keys_addr != 0) {
			ok = wipe_unit(m->s6_keys_addr + UNIT) && wipe_unit(m->s6_keys_addr) && wipe_unit(m->s6_keys_addr + UNIT);
			if (!ok)
				return false;
		}
		for (uint32_t a = 0; m->s6_heard_addr != 0 && a < m->s6_heard_size; a += UNIT)
			ok = wipe_unit(m->s6_heard_addr + a) && ok;
		// Step 2: settings, codeplug, named blocks, ID database
		for (uint32_t n = 0; n < S6_WIPE_UNITS; n++) {
			uint8_t percent = (uint8_t)(n * 50u / S6_WIPE_UNITS);

			if (in_area(n))
				ok = wipe_unit(m->openfw_eeprom + n * UNIT) && ok;
			if (percent != shown && progress != NULL)
				progress(shown = percent);
		}
		if (!ok)
			return false;
		// Step 3: locked from here on, also after a power cut
		mark_set(m, O_LOCKED);
		erased_now = true;
	}
	// Step 4: noise over the same area, and over the key units and the radio's own units too. After a power cut the
	// fill starts again, and each unit is then erased first (a page that already holds noise cannot take new noise)
	for (uint32_t a = 0; m->s6_keys_addr != 0 && a < 2u * UNIT; a += UNIT) {
		if (!erased_now)
			ok = wipe_unit(m->s6_keys_addr + a) && ok;
		fill(m->s6_keys_addr + a);
	}
	for (uint32_t n = 0; n < S6_WIPE_UNITS; n++) {
		uint8_t percent = (uint8_t)(50u + n * 50u / S6_WIPE_UNITS);

		if (in_area(n)) {
			if (!erased_now)
				ok = wipe_unit(m->openfw_eeprom + n * UNIT) && ok;
			fill(m->openfw_eeprom + n * UNIT);
		}
		if (percent != shown && progress != NULL)
			progress(shown = percent);
	}
	// The last erase, before the radio counts as wiped: the radio's own units (the storage layer does not work over
	// bytes that are not its own, and it writes the fresh settings while the radio is locked) and the key units (the
	// key table is read where it lies; noise there must never be taken for keys). The UV390 does this erase at the
	// unlock. A power cut before the mark below: step 4 again, from its start
	for (uint32_t n = S6_WIPE_KEEP_UNIT + 1u; n < S6_WIPE_OWN_END; n++)
		ok = wipe_unit(m->openfw_eeprom + n * UNIT) && ok;
	if (m->s6_keys_addr != 0)
		ok = wipe_unit(m->s6_keys_addr + UNIT) && ok;
	if (!s6_keystore_wipe() && !s6_keystore_wipe() && !s6_keystore_wipe())
		return false;
	if (!ok)
		return false;
	mark_set(m, O_FILLED);
	return true;
}

// --- Locked ---

void s6_wipe_lock(void)
{
	memset(written, 0, sizeof(written));
	locked = true;
}

bool s6_wipe_locked(void)
{
	return locked;
}

void s6_wipe_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
	const hal_flash_map_t *m = map();

	if (!locked || m == NULL)
		return;
	for (uint32_t i = 0; i < len;) {
		uint32_t a = addr + i, n = UNIT - a % UNIT, unit = (a - m->openfw_eeprom) / UNIT;

		if (n > len - i)
			n = len - i;
		if (a >= m->openfw_eeprom && in_area(unit) && !bit(written, unit))
			memset(buf + i, 0xFF, n);
		i += n;
	}
}

void s6_wipe_wrote(uint32_t addr)
{
	const hal_flash_map_t *m = map();

	if (locked && m != NULL && addr >= m->openfw_eeprom && (addr - m->openfw_eeprom) / UNIT < S6_WIPE_UNITS)
		written[(addr - m->openfw_eeprom) / UNIT >> 3] |= (uint8_t)(1u << ((addr - m->openfw_eeprom) / UNIT & 7u));
}

s6_wipe_end_t s6_wipe_session_end(void)
{
	const hal_flash_map_t *m = map();
	uint8_t mark[MARK_LEN], header[16];
	bool any = false, blank = true;
	int last_used, first_blank;

	if (!locked || m == NULL)
		return S6_WIPE_END_STAY;
	// A codeplug was written when channels are in use, read through the "blank unless written" rule
	if (!board.flash->read(m->openfw_eeprom + S6_WIPE_HEADER, header, sizeof(header)))
		return S6_WIPE_END_STAY;
	s6_wipe_read(m->openfw_eeprom + S6_WIPE_HEADER, header, sizeof(header));
	for (unsigned i = 0; i < sizeof(header); i++) {
		any = any || header[i] != 0x00;
		blank = blank && header[i] == 0xFF;
	}
	if (!any || blank || !mark_read(m, mark))
		return S6_WIPE_END_STAY;
	slots(mark, &last_used, &first_blank);
	if (first_blank < 0) {
		// Seven unlocks in a row were cut short and no place is left: the whole wipe again (the radio comes back
		// locked and clean)
		(void)s6_wipe_request(s6_wipe_carried());
		return S6_WIPE_END_STAY;
	}
	// Saved first, so that a power cut during the clean-up continues it at power-on
	(void)board.flash->write(m->s6_wipe_addr + O_BITMAP + (uint32_t)first_blank * SLOT, written, SLOT);
	mark_set(m, O_CLEANING);
	locked = false;		// real reads from here on
	return S6_WIPE_END_CLEAN;
}

void s6_wipe_cleanup(void (*step)(void))
{
	static const uint8_t zeros[8] = { 0 };
	const hal_flash_map_t *m = map();
	uint8_t mark[MARK_LEN];
	int last_used, first_blank;

	if (m == NULL || !mark_read(m, mark) || !mark_valid(mark) || mark[O_CLEANING] != SET)
		return;
	slots(mark, &last_used, &first_blank);
	if (last_used < 0)
		return;
	for (uint32_t n = 0; n < S6_WIPE_UNITS; n++) {
		if (step != NULL)
			step();
		if (in_area(n) && !own(n) && !bit(&mark[O_BITMAP + (unsigned)last_used * SLOT], n))
			(void)wipe_unit(m->openfw_eeprom + n * UNIT);	// noise only: it goes on after three tries
	}
	// The mark is first overwritten with zeros, then erased: an erase cut short can then not leave something that
	// still reads as a mark
	(void)board.flash->write(m->s6_wipe_addr, zeros, sizeof(zeros));
	(void)board.flash->erase(m->s6_wipe_addr);
}
#endif
