// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: the radio's one menu, as the UV390 1.5.0 has it (its menuMain.c and s6_menu_lines.h): the pages, their lines in
 * its order with its names, each line's value text, what Left / Right change and what Menu and Back do. Nothing here
 * asks the radio: the values are in s6_menu_vals_t, so the host test runs every page (s6MenuTest). ui_s6_menu.c fills
 * the values from the radio and carries out what a key asks for.
 *
 * Keys (the UV390's rules; Menu is its Green, Back its Red): Up / Down move and stop at the ends of a list, Left /
 * Right or the knob change a value, Menu opens a line (on a value it keeps it and goes to the home screen), Back
 * goes back one level. There is no cancel.
 */
#ifndef S6_MENU_H
#define S6_MENU_H

#include <stdbool.h>
#include <stdint.h>
#include "hal_radio.h"

typedef enum { S6_PAGE_TOP, S6_PAGE_DISPLAY, S6_PAGE_RADIO, S6_PAGE_LOCATION, S6_PAGE_VFO, S6_PAGE_CHANNEL, S6_PAGES } s6_page_t;

// The lines, numbered as the UV390's (MENU_LINE_* of its s6_menu_lines.h)
enum { S6_TOP_LAST_HEARD, S6_TOP_CHANNEL, S6_TOP_RADIO, S6_TOP_DISPLAY, S6_TOP_CONTACTS, S6_TOP_LOCATION, S6_TOP_ZONES,
       S6_TOP_ABOUT, S6_TOP_LINES };
enum { S6_DISPLAY_MODE, S6_DISPLAY_DAY_BRIGHT, S6_DISPLAY_NIGHT_BRIGHT, S6_DISPLAY_LIGHT_TIME, S6_DISPLAY_TIMEOUT_BRIGHT,
       S6_DISPLAY_UNITS, S6_DISPLAY_LINES };
enum { S6_RADIO_SCAN, S6_RADIO_AUTO_LOCK, S6_RADIO_LEDS, S6_RADIO_BATT_SAVER, S6_RADIO_VFO, S6_RADIO_VFO_SETUP,
       S6_RADIO_WIPE, S6_RADIO_LINES };
enum { S6_CH_TYPE, S6_CH_RX, S6_CH_TX, S6_CH_BANDWIDTH, S6_CH_RX_TONE, S6_CH_TX_TONE, S6_CH_COLOUR_CODE, S6_CH_TIME_SLOT,
       S6_CH_CONTACT, S6_CH_CONTACT_NAME, S6_CH_RX_GROUP, S6_CH_RX_GROUP_NAME, S6_CH_POWER, S6_CH_TALKAROUND,
       S6_CH_RX_ONLY, S6_CH_ZONE_SKIP, S6_CH_LINES };
enum { S6_VFO_TYPE, S6_VFO_RX, S6_VFO_TX, S6_VFO_STEP, S6_VFO_BANDWIDTH, S6_VFO_RX_TONE, S6_VFO_TX_TONE,
       S6_VFO_COLOUR_CODE, S6_VFO_TIME_SLOT, S6_VFO_CONTACT, S6_VFO_CONTACT_NAME, S6_VFO_RX_GROUP, S6_VFO_RX_GROUP_NAME,
       S6_VFO_POWER, S6_VFO_LINES };
enum { S6_LOCATION_GPS, S6_LOCATION_INFO, S6_LOCATION_MAG, S6_LOCATION_LINES };
#define S6_MENU_LINES_MAX	16	// the longest page (Channel Setup)

enum { S6_GPS_MODE_NONE, S6_GPS_MODE_OFF, S6_GPS_MODE_ON };

#define S6_MENU_NAME	16
#define S6_MENU_TEXT	20	// a value's text with its end
#define S6_MENU_ROW	16	// characters of a row, as on the UV390

// The record Channel Setup and VFO Setup work on
typedef struct {
	char name[S6_MENU_NAME + 1];
	uint32_t rx, tx;		// 10 Hz units, as the UV390 counts and shows them
	bool digital, spdr;
	bool bw25;
	subtone_t rx_tone, tx_tone;
	uint8_t cc, ts;
	uint16_t contact, group;	// 0 = None
	char contact_name[S6_MENU_NAME], group_name[S6_MENU_NAME];	// 15 characters, "" for None
	uint8_t power;			// 0 .. power_count - 1
	bool talkaround, rx_only, zone_skip;
	uint8_t step;			// the VFO's step, 0-7
} s6_menu_ch_t;

typedef struct {
	bool vfo;			// the menu was opened from the VFO screen
	// Display Setup
	bool night;
	uint8_t bright[2];		// Day, Night, percent
	uint8_t bright_off;		// Timeout Brt
	uint8_t light_s;		// Light Time, 0 = never
	bool metric;
	// Radio Setup
	bool scan;			// the Scan line: acts when the menu is left with Menu
	uint8_t auto_lock;		// steps of 30 s, 0 = Off, at most 30
	bool leds_off;
	uint8_t eco;			// Batt Saver: 0 Off, 1 On
	// Location Setup
	uint8_t gps;			// S6_GPS_MODE_*
	char mag[12];			// the model's name, "" = None
	uint8_t power_count;		// 4, or 5 with V-HI
	// Lines this radio does not carry out yet: not shown (the rule: what is not used is not shown). All false: the
	// UV390's whole menu
	bool no_gps;			// no GPS receiver: no Location Setup
	s6_menu_ch_t ch;
} s6_menu_vals_t;

// What only the radio knows. NULL in a test: every frequency tunes, tones and lists do not move
typedef struct {
	bool (*can_tune)(uint32_t f10);
	void (*tone_step)(subtone_t *t, bool up);
	// The next or previous contact (or RX group list) the codeplug holds into ch, with its name; 0 is None
	void (*list_step)(s6_menu_ch_t *ch, bool contact, bool up);
} s6_menu_ops_t;

typedef struct {
	uint8_t page, index, top_index;
	int8_t typing;			// the RX or TX line while a frequency is typed, -1 none
	uint8_t typed_n;
	char typed[8];
	bool ch_open;			// Channel Setup has a channel to save
} s6_menu_t;

typedef enum { S6_MK_UP, S6_MK_DOWN, S6_MK_LEFT, S6_MK_RIGHT, S6_MK_MENU, S6_MK_BACK, S6_MK_BACK_LONG,
	       S6_MK_DIGIT_0, S6_MK_DIGIT_9 = S6_MK_DIGIT_0 + 9 } s6_mkey_t;

// What the key asks the radio for
typedef enum {
	S6_MA_NONE,		// draw again, nothing else
	S6_MA_HOME,		// keep everything and go to the home screen (with the Scan line's state, if it was shown)
	S6_MA_CLOSE,		// Back on the top list
	S6_MA_LAST_HEARD, S6_MA_ZONES, S6_MA_CONTACTS, S6_MA_ABOUT, S6_MA_WIPE, S6_MA_LOCATION_INFO,
	S6_MA_SWITCH_VFO,	// "VFO" / "Channel"
	S6_MA_OPEN_CHANNEL,	// Channel Setup asked for: the radio fills vals.ch and calls s6_menu_channel_opened
} s6_menu_act_t;

typedef struct {
	uint8_t act;		// s6_menu_act_t
	bool error;		// the error tone in place of the key tone
	bool dead;		// the key does nothing on this line: the error tone, which Key Beep Off silences
	bool changed;		// a value of Radio, Display or Location Setup changed: apply it now
	int8_t line;		// which (its page's line number), -1 none
	bool ch_changed;	// a value of the channel or VFO record changed
	bool ch_save;		// Channel Setup was left: save the record if it changed
	bool save;		// Back or Menu: what the settings hold goes to the flash
} s6_menu_res_t;

// Open on the top list (the line used last), or from the VFO screen straight on VFO Setup
void s6_menu_open(s6_menu_t *m, const s6_menu_vals_t *v, uint8_t last_index);
// Channel Setup's record is there (ok) or the zone is empty (the error tone, the top list stays)
void s6_menu_channel_opened(s6_menu_t *m, bool ok);
s6_menu_res_t s6_menu_key(s6_menu_t *m, s6_menu_vals_t *v, const s6_menu_ops_t *ops, s6_mkey_t key);

// The lines the page shows now, in order. Returns how many
uint8_t s6_menu_lines(uint8_t page, const s6_menu_vals_t *v, uint8_t ids[S6_MENU_LINES_MAX]);
// A line's name ("" for a name line), and its value ("" for a line that opens something). read_only: drawn grey
const char *s6_menu_line(const s6_menu_t *m, const s6_menu_vals_t *v, uint8_t id, char value[S6_MENU_TEXT], bool *read_only);
// The page's title
const char *s6_menu_title(const s6_menu_t *m, const s6_menu_vals_t *v);
// The power level's name, "V-LO" .. "V-HI"
const char *s6_menu_power_name(uint8_t power);

// The brightness steps, as the UV390's s6BrightStep: 1 % below 10 %, then 10 %. low: 1 for Day and Night, 0 for Timeout
int s6_menu_bright_step(int value, bool up, int low);
// The highest Timeout brightness under a Day and a Night brightness
int s6_menu_bright_timeout_max(int day, int night);

// --- Drawn (s6_home.c) ---
typedef struct {
	const char *text;	// the whole row, "Name:value", or the name alone
	uint8_t value_at;	// where the value starts in it, 0 none
	bool read_only, wipe;
	uint8_t figures;	// an icon before the text: 1 a person, 2 a group; 0 none
} s6_menu_row_t;
typedef void (*s6_menu_row_fn)(uint16_t i, s6_menu_row_t *row);
#define S6_MENU_ROWS	7	// rows on the screen, as on the UV390
void s6_menu_tone_text(char value[S6_MENU_TEXT], const subtone_t *t);	// "88.5Hz", "D023N", "None"
void s6_menu_draw(bool night, const char *title, uint16_t count, uint16_t focus, s6_menu_row_fn row);
// A list with nothing in it: its title and one line in the warning color ("List empty")
void s6_menu_empty_draw(bool night, const char *title, const char *text);
// A box with centred lines (up to four; NULL ends them) in the page's frame: Wipe Radio's steps. warn: the last line in
// the warning color
void s6_menu_box_draw(bool night, const char *title, const char *const lines[4], bool warn);

#endif
