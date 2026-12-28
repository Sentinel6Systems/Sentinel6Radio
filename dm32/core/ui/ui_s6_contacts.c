// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: "Contact Setup" in the menu: the programmed contacts, to look at only. Nothing in it can be chosen to call: a
 * programmed channel calls the group the CPS gave it. Contacts are edited with the CPS.
 * One list of all of them, in the CPS's order, with one figure for a Private Call contact and two for a Group Call or All
 * Call one. It stops at its ends; no contacts: "List empty". Back goes back to the
 * menu.
 */
#include "config.h"
#if CONFIG_S6_HOME && CONFIG_S6_KEYS
#include "codeplug/codeplug.h"
#include "radio/beep.h"
#include "ui/fmt.h"
#include "ui/s6_home.h"
#include "ui/s6_menu.h"
#include "ui/ui_nav.h"
#include "ui/ui_s6.h"

#define ROWS	S6_MENU_ROWS

static bool is_open;
static bool quick;			// the VFO's quick list: the contacts of one call type, one of them to be chosen
static uint8_t type;			// ... contact_type_t: Group Call, Private Call, All Call, # goes on to the next
static uint16_t focus, count;
static uint16_t kept;			// the line the list was left on: it opens there next time (UV390 lastItemIndex)
static uint32_t serial;			// the codeplug they were counted in

// The rows on the screen: contacts first .. first + ROWS - 1
static uint16_t first;
static char name[ROWS][S6_MENU_ROW + 1];
static bool one[ROWS];			// a Private Call contact
static uint16_t number[ROWS];		// its number in the codeplug, from 1
static bool filled;

static bool take(uint16_t index, const contact_t *c, void *ctx)
{
	uint16_t *n = ctx;

	if (c == NULL || (quick && c->type != type))
		return true;		// an empty place
	if (*n >= first && *n < first + ROWS) {
		str_copy(name[*n - first], sizeof(name[0]), c->name);
		one[*n - first] = c->type == CONTACT_PRIVATE;
		number[*n - first] = index;
	}
	(*n)++;
	return true;
}

// Reads the contacts once: how many there are, and the rows from "from" on
static void read_rows(uint16_t from)
{
	first = from;
	count = 0;
	(void)codeplug_contacts_each(take, &count);
	serial = codeplug_serial();
	filled = true;
}

// Row i, read if it is not one of those held
static uint8_t row_at(uint16_t i)
{
	if (!filled || i < first || i >= first + ROWS)
		read_rows(i < first || !filled ? i : (uint16_t)(i - ROWS + 1u));
	return (uint8_t)(i - first);
}

// The mark stays on the same line if the list has it, else it goes to the first
static void reload(void)
{
	read_rows(focus < ROWS ? 0 : (uint16_t)(focus - ROWS + 1u));
	if (focus >= count) {
		focus = 0;
		if (first != 0)
			read_rows(0);
	}
}

void ui_s6_contacts_open(void)
{
	is_open = true;
	quick = false;
	filled = false;
	focus = kept;
	reload();
	ui_dirty();
}

void ui_s6_contacts_quick(void)
{
	is_open = quick = true;
	type = CONTACT_GROUP;
	focus = 0;
	reload();
	ui_dirty();
}

void ui_s6_contacts_init(void)
{
	ui_s6_contacts_close();
	kept = 0;
}

bool ui_s6_contacts_on_first(void)
{
	return focus == 0;
}

bool ui_s6_contacts_is_open(void)
{
	return is_open;
}

void ui_s6_contacts_close(void)
{
	if (is_open) {
		ui_dirty();
		if (!quick)
			kept = focus;
	}
	is_open = false;
	filled = false;
}

bool ui_s6_contacts_key(const radio_view_t *v, const input_event_t *ev)
{
	uint8_t a = ev->action, g = ev->gesture;
	bool press = g == GESTURE_PRESS, step = press || g == GESTURE_REPEAT;
	bool on_first = false;

	if (!is_open)
		return false;
	if (a == ACT_PTT || a == ACT_MONITOR || a == ACT_TONE_BURST)
		return false;			// the radio's; the list is there again after the over
	if (serial != codeplug_serial())	// the CPS wrote the codeplug meanwhile
		reload();
	ui_dirty();
	if (a == ACT_BACK && g == GESTURE_LONG) {	// Back held: the home screen from anywhere, with the key tone
		ui_s6_list_tone(false);
		ui_s6_contacts_close();
		ui_s6_menu_leave(v);
		return true;
	}
	if (quick && ev->with == INPUT_WITH_SIDE_2 && a >= ACT_DIGIT_0 && a <= ACT_DIGIT_9 && count != 0) {	// on a Quick Key
		if (!ui_s6_quick_key(ev, 0, number[row_at(focus)]))
			(void)ui_s6_quick_held(ev);
		return true;
	}
	if (quick && press && ev->with == 0 && a == ACT_CONTEXT) {
		type = type == CONTACT_GROUP ? CONTACT_PRIVATE : type == CONTACT_PRIVATE ? CONTACT_ALL_CALL : CONTACT_GROUP;
		focus = 0;
		reload();
		ui_s6_list_tone(true);
		return true;
	}
	if (quick && (press || g == GESTURE_LONG) && ev->with == 0 && a == ACT_SELECT && count != 0 && v->ch.mode == RADIO_MODE_DMR) {
		radio_req_dmr_contact(number[row_at(focus)]);	// for now: gone with the VFO or a switch-off
		ui_s6_list_tone(false);
		ui_s6_contacts_close();
		return true;
	}
	if (step && count != 0 && (a == ACT_NAV_DOWN || a == ACT_NAV_UP)) {
		if (a == ACT_NAV_DOWN ? focus + 1u < count : focus > 0)
			focus = (uint16_t)(focus + (a == ACT_NAV_DOWN ? 1 : -1));
		on_first = focus == 0;
	} else if (a == ACT_BACK && press) {
		ui_s6_contacts_close();		// the menu it was opened from, or the home screen
		on_first = ui_s6_menu_on_first();
	} else {
		if (count == 0 || (a != ACT_NAV_DOWN && a != ACT_NAV_UP))	// (held, these two have their tones, and step on)
			ui_s6_dead_key(ev);	// the knob, Menu, #, a digit: a list to look at only
		return true;
	}
	ui_s6_list_tone(on_first);
	return true;
}

static void contact_row(uint16_t i, s6_menu_row_t *row)
{
	uint8_t at = row_at(i);

	row->text = name[at];
	row->figures = one[at] ? 1 : 2;
}

bool ui_s6_contacts_draw(void)
{
	static const char *const types[] = { "Group Call", "Private Call", "All Call" };	// by contact_type_t
	const char *title = quick ? types[type <= CONTACT_ALL_CALL ? type : 0] : "Contacts";
	bool night = ui_theme_get() == UI_THEME_NIGHT;

	if (!is_open)
		return false;
	if (serial != codeplug_serial())
		reload();
	if (count == 0)
		s6_menu_empty_draw(night, title, "List empty");
	else
		s6_menu_draw(night, title, count, focus, contact_row);
	return true;
}
#endif
