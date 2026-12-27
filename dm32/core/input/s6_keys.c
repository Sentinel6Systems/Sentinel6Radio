// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: what a key does (s6_keys.h)
#include "config.h"
#if CONFIG_S6_KEYS
#include "input/s6_keys.h"

static const uint8_t defaults[S6_KEYS_TABLE_LEN] = { S6_FN_SCAN, S6_FN_NONE, S6_FN_NONE, S6_FN_MONITOR, S6_KNOB_POWER, S6_KNOB_CHANNEL,
						     S6_FN_LOCK, S6_FN_NONE, 1, 1 };

void s6_keys_table(const uint8_t raw[S6_KEYS_TABLE_LEN], uint8_t table[S6_KEYS_TABLE_LEN])
{
	for (uint8_t i = 0; i < S6_KEYS_TABLE_LEN; i++) {
		bool ok;

		if (i == S6_SLOT_SIDE1_KNOB || i == S6_SLOT_SIDE2_KNOB)
			ok = raw[i] < S6_KNOB_COUNT;
		else if (i == S6_SLOT_UPDOWN_SHORT)
			ok = raw[i] <= 2;
		else if (i == S6_SLOT_UPDOWN_LONG)
			ok = raw[i] <= 1;
		else
			ok = raw[i] < S6_FN_COUNT;
		table[i] = ok ? raw[i] : defaults[i];
		// No button changes the talkgroup: Talkgroup is as Unassigned
		if ((i == S6_SLOT_SIDE1_KNOB || i == S6_SLOT_SIDE2_KNOB) && table[i] == S6_KNOB_TALKGROUP)
			table[i] = S6_KNOB_CHANNEL;
		// ... and Up / Down's old Talkgroup / Squelch is Zone Up/Down, as the CPS reads it (held, they are the squelch)
		if (i == S6_SLOT_UPDOWN_SHORT && table[i] == 2)
			table[i] = 1;
		if ((i == S6_SLOT_SIDE1_SHORT || i == S6_SLOT_SIDE2_SHORT || i == S6_SLOT_STAR_LONG || i == S6_SLOT_HASH_LONG) &&
		    raw[i] == S6_FN_MONITOR)
			table[i] = S6_FN_NONE;	// Monitor needs a side button that is held: Unassigned, as on the UV390
	}
}

static s6_cmd_t cmd(uint8_t id, int arg)
{
	return (s6_cmd_t){ id, (int8_t)arg };
}

static s6_cmd_t function(uint8_t fn)
{
	static const uint8_t id[S6_FN_COUNT] = {
		[S6_FN_NONE] = S6_CMD_ERROR, [S6_FN_MONITOR] = S6_CMD_MONITOR, [S6_FN_SCAN] = S6_CMD_SCAN,
		[S6_FN_TALKAROUND] = S6_CMD_TALKAROUND, [S6_FN_LOCK] = S6_CMD_LOCK, [S6_FN_DISPLAY] = S6_CMD_DISPLAY,
		[S6_FN_VOX] = S6_CMD_NONE, [S6_FN_GPS] = S6_CMD_GPS, [S6_FN_VFO] = S6_CMD_VFO,
		[S6_FN_BACKLIGHT] = S6_CMD_BACKLIGHT,
	};

	return cmd(id[fn < S6_FN_COUNT ? fn : S6_FN_NONE], 0);
}

// A side button by itself
static s6_cmd_t side(const uint8_t *table, const input_event_t *ev)
{
	bool two = ev->action == ACT_S6_SIDE_2;
	uint8_t hold = table[two ? S6_SLOT_SIDE2_LONG : S6_SLOT_SIDE1_LONG];
	// With a knob function the long press waits for the release: the knob may still turn. Monitor can't wait
	bool waits = table[two ? S6_SLOT_SIDE2_KNOB : S6_SLOT_SIDE1_KNOB] != S6_KNOB_CHANNEL && hold != S6_FN_MONITOR;

	if (ev->gesture == GESTURE_PRESS)
		return function(table[two ? S6_SLOT_SIDE2_SHORT : S6_SLOT_SIDE1_SHORT]);
	if (waits ? ev->gesture == GESTURE_UP && ev->value == 1 : ev->gesture == GESTURE_LONG)
		return function(hold);
	return cmd(S6_CMD_NONE, 0);
}

s6_cmd_t s6_keys_side(const uint8_t table[S6_KEYS_TABLE_LEN], const input_event_t *ev)
{
	return side(table, ev);
}

static s6_cmd_t knob(uint8_t fn, bool vfo, int8_t steps)
{
	switch (fn) {
	case S6_KNOB_ZONE:
		return cmd(S6_CMD_ZONE, steps);
	case S6_KNOB_POWER:
		return cmd(S6_CMD_POWER, steps);
	default:
		return cmd(vfo ? S6_CMD_FREQUENCY : S6_CMD_CHANNEL, steps);
	}
}

// * or # held. VOX, which this radio has not got: the error beep, as on the UV390 (a side button with it stays silent)
static s6_cmd_t key_hold(uint8_t fn)
{
	return fn == S6_FN_VOX ? cmd(S6_CMD_ERROR, 0) : function(fn);
}

static s6_cmd_t up_down(const uint8_t *table, bool vfo, const input_event_t *ev)
{
	int step = ev->action == ACT_NAV_UP ? 1 : -1;

	if (ev->with == INPUT_WITH_SIDE_2)
		return cmd(ev->gesture == GESTURE_REPEAT ? S6_CMD_NONE : S6_CMD_POWER, step);	// one step a press, held or not
	if (ev->with != 0)
		return cmd(ev->gesture == GESTURE_REPEAT ? S6_CMD_NONE : S6_CMD_ERROR, 0);
	if (vfo && ev->gesture == GESTURE_PRESS)
		return cmd(S6_CMD_FREQUENCY, step);
	if (ev->gesture != GESTURE_PRESS)	// held: the same in the VFO (UV390 uiVFOMode.c vfoUpDownKeys)
		return table[S6_SLOT_UPDOWN_LONG] ? cmd(S6_CMD_SQUELCH, step) :
			cmd(ev->gesture == GESTURE_REPEAT ? S6_CMD_NONE : S6_CMD_ERROR, 0);
	switch (table[S6_SLOT_UPDOWN_SHORT]) {
	case 1:
		return cmd(S6_CMD_ZONE, step);
	default:
		return cmd(S6_CMD_ERROR, 0);
	}
}

s6_cmd_t s6_keys_home(const uint8_t table[S6_KEYS_TABLE_LEN], bool vfo, const input_event_t *ev)
{
	bool hold = ev->gesture == GESTURE_LONG;

	if (ev->action == ACT_S6_SIDE_1 || ev->action == ACT_S6_SIDE_2)
		return side(table, ev);
	if (ev->action == ACT_ENC_STEP) {
		if (ev->with == 0)
			return knob(S6_KNOB_CHANNEL, vfo, ev->value);
		if (ev->with == (INPUT_WITH_SIDE_1 | INPUT_WITH_SIDE_2))
			return cmd(S6_CMD_NONE, 0);
		return knob(table[ev->with == INPUT_WITH_SIDE_2 ? S6_SLOT_SIDE2_KNOB : S6_SLOT_SIDE1_KNOB], vfo, ev->value);
	}
	if (ev->action == ACT_NAV_UP || ev->action == ACT_NAV_DOWN)
		return ev->gesture == GESTURE_PRESS || hold || ev->gesture == GESTURE_REPEAT ? up_down(table, vfo, ev) : cmd(S6_CMD_NONE, 0);
	// From here on a long press with no function of its own does what a short one does
	if (ev->gesture != GESTURE_PRESS && !hold)
		return cmd(S6_CMD_NONE, 0);
	if (ev->with == (INPUT_WITH_SIDE_1 | INPUT_WITH_SIDE_2))
		return cmd(S6_CMD_ERROR, 0);
	if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9) {
		int n = ev->action - ACT_DIGIT_0;

		if (ev->with != 0)
			return cmd(hold ? S6_CMD_QUICK_CLEAR : S6_CMD_QUICK, n);
		return vfo && hold && n == 0 ? cmd(S6_CMD_ERROR, 0) : cmd(S6_CMD_DIGIT, n);
	}
	switch (ev->action) {
	case ACT_SELECT:
		return cmd(ev->with == 0 ? S6_CMD_GREEN : S6_CMD_ERROR, 0);
	case ACT_BACK:
		if (ev->with == INPUT_WITH_SIDE_1)
			return cmd(hold ? S6_CMD_DAY : S6_CMD_DAY_NIGHT, 0);
		if (ev->with == INPUT_WITH_SIDE_2)
			return cmd(S6_CMD_TG_BACK, 0);
		return cmd(S6_CMD_RED, 0);	// held too: there is one VFO
	case ACT_QUICK:
		if (ev->with != 0)
			return cmd(vfo ? S6_CMD_VFO_MODE : S6_CMD_ERROR, 0);
		return hold ? key_hold(table[S6_SLOT_STAR_LONG]) : cmd(S6_CMD_STAR, 0);
	case ACT_CONTEXT:
		if (vfo && ev->with == INPUT_WITH_SIDE_2)	// the VFO only: a channel's Contact is the CPS's
			return cmd(S6_CMD_CONTACTS, 0);
		return ev->with != 0 || !hold ? cmd(S6_CMD_ERROR, 0) : key_hold(table[S6_SLOT_HASH_LONG]);
	case ACT_LOCK:
		return cmd(ev->with == 0 ? S6_CMD_LOCK : S6_CMD_ERROR, 0);
	case ACT_VOLUME:
		return cmd(ev->with == 0 ? S6_CMD_VOLUME : S6_CMD_ERROR, 0);
	case ACT_NAV_LEFT:	// P1 and P2 on the DM32: no function on the home screen
	case ACT_NAV_RIGHT:
		return cmd(S6_CMD_ERROR, 0);
	default:
		return cmd(S6_CMD_NONE, 0);
	}
}

char s6_keys_unlock_key(const uint8_t table[S6_KEYS_TABLE_LEN])
{
	return table[S6_SLOT_STAR_LONG] != S6_FN_LOCK && table[S6_SLOT_HASH_LONG] == S6_FN_LOCK ? '#' : '*';
}

static bool unlocks(const uint8_t *table, uint8_t action)
{
	switch (action) {
	case ACT_LOCK:
		return true;
	case ACT_QUICK:
		return s6_keys_unlock_key(table) == '*';
	case ACT_CONTEXT:
		return table[S6_SLOT_HASH_LONG] == S6_FN_LOCK;
	default:
		return false;
	}
}

s6_locked_t s6_keys_locked(s6_unlock_t *u, const uint8_t table[S6_KEYS_TABLE_LEN], bool knob_free, const input_event_t *ev,
			   uint16_t long_ms, uint32_t now)
{
	if (ev->action == ACT_ENC_STEP)
		return ev->with == 0 && knob_free ? S6_LOCKED_CHANNEL : S6_LOCKED_SHOW;
	if (ev->action == ACT_S6_SIDE_1 || ev->action == ACT_S6_SIDE_2) {
		if (side(table, ev).id == S6_CMD_LOCK) {
			u->held = false;
			return S6_LOCKED_OPEN;
		}
		return ev->gesture == GESTURE_PRESS || ev->gesture == GESTURE_LONG ? S6_LOCKED_SHOW : S6_LOCKED_NONE;
	}
	if (unlocks(table, ev->action) && ev->with == 0) {
		if (ev->gesture == GESTURE_UP)
			u->held = false;
		if (ev->gesture == GESTURE_LONG) {	// the hold began one long press ago
			u->held = true;
			u->since = now - long_ms;
		}
	}
	return ev->gesture == GESTURE_PRESS || ev->gesture == GESTURE_LONG ? S6_LOCKED_SHOW : S6_LOCKED_NONE;
}

uint32_t s6_keys_unlock_held(const s6_unlock_t *u, uint32_t now)
{
	return u->held ? now - u->since : 0;
}
#endif
