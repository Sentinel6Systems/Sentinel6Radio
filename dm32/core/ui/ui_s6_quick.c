// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: the Quick Keys, as the UV390 1.5.0 has them (its applicationMain.c, codeplug.c): Side Button 2 with a digit.
 *   - Home screen: does what the digit holds. A zone is selected, a Location Info page opens. Held: the digit is empty
 *     again, with a tone of its own.
 *   - Zone Setup and Location Info: puts the line with the mark, or the page, on the digit. Only an empty digit takes it: the accept tone, else the error tone. Held, and in any other menu: refused.
 * Ten numbers in the codeplug (0x7524, 16 bits, little endian): bit 15, the UV390's menu number in bits 14:10 and an
 * entry (a zone's number in bits 9:0, a page in bits 9:5). 0x8000: empty, and so is the contact quick list. A number
 * without bit 15 is a contact's (1..1024): it chooses who the digital VFO calls, and nothing on a programmed channel, which
 * calls the group the CPS gave it.
 */
#include "config.h"
#if CONFIG_S6_HOME && CONFIG_S6_KEYS
#include "codeplug/codeplug.h"
#include "radio/beep.h"
#include "storage/storage.h"
#include "ui/ui_nav.h"
#include "ui/ui_s6.h"

#define QK_MENU		0x8000u		// a menu; on its own: empty
#define QK_NEVER	0xFFFFu		// a flash nobody wrote: as empty

static uint16_t slots[CODEPLUG_QUICK_KEYS];
static uint32_t serial;
static bool loaded;
static uint8_t job_key;			// what the storage job writes: set only once the job before is done
static uint16_t job_value;
static bool due;			// ... it waits for the job slot (another save is in it)
static volatile bool sending;
static volatile bool failed;		// the write did not reach the flash (housekeeping task)

static uint16_t slot(uint8_t key)
{
	if (!loaded || serial != codeplug_serial()) {
		serial = codeplug_serial();
		loaded = true;
		(void)codeplug_quick_keys(slots);	// no codeplug: all 0, nothing on any digit
		if (due || sending)
			slots[job_key] = job_value;	// not written yet
	}
	return key < CODEPLUG_QUICK_KEYS ? slots[key] : 0;
}

static bool empty(uint16_t v)
{
	if ((v & QK_MENU) == 0)
		return v == 0 || v > CODEPLUG_CONTACTS_MAX;
	return v == QK_MENU || v == QK_NEVER || ((v >> 10) & 0x1Fu) == S6_QK_CONTACTS_QUICK;
}

static void write_job(void *ctx)
{
	(void)ctx;
	if (!codeplug_s6_quick_key_write(job_key, job_value))
		failed = true;
	sending = false;
}

void ui_s6_quick_tick(void)
{
	if (due && !storage_job_busy()) {
		sending = true;
		due = !storage_job_post(write_job, NULL);
		if (due)
			sending = false;
	}
}

void ui_s6_quick_drop(void)
{
	due = false;
	loaded = false;
}

bool ui_s6_quick_unsaved(void)
{
	return due || sending;
}

static bool put(uint8_t key, uint16_t v)
{
	(void)slot(key);
	if (key >= CODEPLUG_QUICK_KEYS || due || sending)
		return false;
	job_key = key;
	job_value = v;
	due = true;
	slots[key] = v;
	ui_s6_quick_tick();
	return true;
}

void ui_s6_quick_init(void)
{
	loaded = false;
	failed = due = sending = false;
}

bool ui_s6_quick_failed(void)
{
	bool f = failed;

	if (f)
		loaded = false;		// what the codeplug has counts
	failed = false;
	return f;
}

bool ui_s6_quick_clear(uint8_t key)
{
	return put(key, QK_MENU);
}

bool ui_s6_quick_use(const radio_view_t *v, uint8_t key)
{
	uint16_t q = slot(key), entry = q & 0x3FFu;

	if (empty(q))
		return true;		// nothing, with the key's own tone
	if ((q & QK_MENU) == 0) {
		contact_t c;

		if (!v->vfo || v->ch.mode != RADIO_MODE_DMR || !codeplug_contact(q, &c))
			return false;
		radio_req_dmr_contact(q);
		return true;
	}
	switch ((q >> 10) & 0x1Fu) {
	case S6_QK_ZONE:
		if (entry == 0 || entry > codeplug_zone_count()) {
			ui_s6_menu_zones(v);	// a zone that is gone: the list
		} else {
			radio_req_zone((uint16_t)(entry - 1u));
			if (v->vfo)
				ui_s6_vfo_key();
		}
		return true;
	case S6_QK_LOCATION:
		if (ui_svc_gps_power() == UI_GPS_POWER_NONE)
			return false;	// no receiver: the error tone
		ui_s6_location_open();
		ui_s6_location_page((uint8_t)(entry >> 5));
		return true;
	case S6_QK_CONTACTS:
		ui_s6_contacts_open();
		return true;
	case S6_QK_HEARD:
		ui_s6_heard_open();
		return true;
	case 5:		// a contact's page without its list, and the AES keys' screen: not on this radio
	case 6:
		return false;
	default:
		return true;	// a number the UV390 has no Quick Key menu for: nothing
	}
}

bool ui_s6_quick_key(const input_event_t *ev, uint8_t menu, uint16_t entry)
{
	uint16_t v = menu == 0 ? entry : (uint16_t)(QK_MENU | (unsigned)menu << 10 | (menu == S6_QK_LOCATION ? (unsigned)entry << 5 : entry));
	uint8_t key = (uint8_t)(ev->action - ACT_DIGIT_0);

	if (ev->with != INPUT_WITH_SIDE_2 || ev->action < ACT_DIGIT_0 || ev->action > ACT_DIGIT_9)
		return false;
	if (ev->gesture == GESTURE_PRESS)
		ui_s6_key_tone(empty(slot(key)) && put(key, v) ? BEEP_ACCEPT : BEEP_ERROR);
	return ev->gesture == GESTURE_PRESS;
}

bool ui_s6_quick_held(const input_event_t *ev)
{
	if (ev->with != INPUT_WITH_SIDE_2 || ev->action < ACT_DIGIT_0 || ev->action > ACT_DIGIT_9 || ev->gesture != GESTURE_LONG)
		return false;
	ui_s6_tone(BEEP_REFUSED);
	return true;
}
#endif
