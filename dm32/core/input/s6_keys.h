// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: what a key does. Pure logic: one key event in, one command out; the screens carry it out.
 *
 * A board maps its keys to roles in its key map. The roles are actions of hal_input.h:
 *   ACT_SELECT Green, ACT_BACK Red, ACT_NAV_UP / DOWN, ACT_QUICK *, ACT_CONTEXT #, ACT_DIGIT_0..9, ACT_ENC_STEP the knob,
 *   ACT_S6_SIDE_1 / 2 the side buttons, ACT_VOLUME on a radio with a key for it, ACT_PTT.
 * With CONFIG_S6_KEYS the key engine (input_engine.c) adds to an event the side buttons that were held when its key went
 * down (input_event_t.with), and reports a side button by itself like this:
 *   DOWN; LONG at the long press time; on release PRESS (a short press), then UP, value 1 after a long press.
 *   LONG, PRESS and value 1 only if nothing else was pressed or turned with it.
 * Every other key also gives UP after a long press: what a hold changed is saved then.
 *
 * With a digit and with * only Side Button 2 has a function, with Back both have.
 */
#ifndef S6_KEYS_H
#define S6_KEYS_H

#include <stdbool.h>
#include <stdint.h>
#include "hal_input.h"

// The button table, codeplug 0x7560
#define S6_KEYS_TABLE_LEN	10
enum { S6_SLOT_SIDE1_SHORT, S6_SLOT_SIDE1_LONG, S6_SLOT_SIDE2_SHORT, S6_SLOT_SIDE2_LONG, S6_SLOT_SIDE1_KNOB, S6_SLOT_SIDE2_KNOB,
       S6_SLOT_STAR_LONG, S6_SLOT_HASH_LONG, S6_SLOT_UPDOWN_SHORT, S6_SLOT_UPDOWN_LONG };
enum { S6_FN_NONE, S6_FN_MONITOR, S6_FN_SCAN, S6_FN_TALKAROUND, S6_FN_LOCK, S6_FN_DISPLAY, S6_FN_VOX, S6_FN_GPS, S6_FN_VFO,
       S6_FN_BACKLIGHT, S6_FN_COUNT };
enum { S6_KNOB_CHANNEL, S6_KNOB_ZONE, S6_KNOB_POWER, S6_KNOB_TALKGROUP /* as Unassigned */, S6_KNOB_COUNT };

// The lock key of this radio: held, it locks; held for 4 s, it unlocks. No button and no other key does either.
// A radio with the lock printed on its # key: ACT_CONTEXT here, nothing else changes
#define S6_LOCK_KEY	ACT_QUICK
#define S6_LOCK_SLOT	(S6_LOCK_KEY == ACT_QUICK ? S6_SLOT_STAR_LONG : S6_SLOT_HASH_LONG)
#define S6_LOCK_SIGN	(S6_LOCK_KEY == ACT_QUICK ? '*' : '#')	// as the lock screen names it

typedef enum {
	S6_CMD_NONE,
	S6_CMD_ERROR,		// nothing there: the error beep
	S6_CMD_CLICK,		// nothing, but the key clicks (Up / Down held while a frequency is typed)
	S6_CMD_DIGIT,		// arg: the digit
	S6_CMD_GREEN,
	S6_CMD_RED,
	S6_CMD_STAR,		// * short: scan skip taken back, time slot, bandwidth
	S6_CMD_CHANNEL,		// arg: steps, as for all that step
	S6_CMD_FREQUENCY,
	S6_CMD_ZONE,
	S6_CMD_POWER,
	S6_CMD_SQUELCH,
	S6_CMD_TG_BACK,		// back to the talkgroup used before a private call
	S6_CMD_QUICK,		// arg: the Quick Key
	S6_CMD_QUICK_CLEAR,
	S6_CMD_DAY_NIGHT,
	S6_CMD_DAY,		// the choice of Day or Night taken back: Day
	S6_CMD_MONITOR,		// until the side button's UP
	S6_CMD_SCAN,
	S6_CMD_TALKAROUND,
	S6_CMD_LOCK,
	S6_CMD_DISPLAY,
	S6_CMD_GPS,
	S6_CMD_BACKLIGHT,	// the display's light on or off
	S6_CMD_VFO,		// between channel and VFO
	S6_CMD_VFO_MODE,	// Analog / Digital
	S6_CMD_CONTACTS,	// the contact quick list, in the VFO
	S6_CMD_VOLUME,
} s6_cmd_id_t;

typedef struct {
	uint8_t id;		// s6_cmd_id_t
	int8_t arg;
} s6_cmd_t;

// The table in use from the codeplug's bytes: a byte that is not valid in its slot is that slot's default. The lock key's
// slot is always Keypad Lock, and Keypad Lock in any other slot is Unassigned
void s6_keys_table(const uint8_t raw[S6_KEYS_TABLE_LEN], uint8_t table[S6_KEYS_TABLE_LEN]);
// What a side button does by itself: the same everywhere
s6_cmd_t s6_keys_side(const uint8_t table[S6_KEYS_TABLE_LEN], const input_event_t *ev);
// What an event does on the channel screen (vfo false) or the VFO screen, keypad not locked
s6_cmd_t s6_keys_home(const uint8_t table[S6_KEYS_TABLE_LEN], bool vfo, const input_event_t *ev);

// The locked keypad. PTT is not asked here
#define S6_UNLOCK_MS	4000u
typedef struct {
	bool held;
	uint32_t since;
} s6_unlock_t;
typedef enum {
	S6_LOCKED_NONE,
	S6_LOCKED_SHOW,		// show the lock screen
	S6_LOCKED_CHANNEL,	// the knob is left free (Channel Knob When Locked): it changes the channel
} s6_locked_t;
s6_locked_t s6_keys_locked(s6_unlock_t *u, bool knob_free, const input_event_t *ev, uint16_t long_ms, uint32_t now);
// How long the lock key has been held, 0 = it isn't: the bar on the lock screen. From S6_UNLOCK_MS on: unlock
uint32_t s6_keys_unlock_held(const s6_unlock_t *u, uint32_t now);

#endif
