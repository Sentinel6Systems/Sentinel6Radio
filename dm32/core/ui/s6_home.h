// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: the home screens, drawn. Three bands: status bar, card, bottom strip. One description of
 * what is to be seen in, pixels out: nothing here asks the radio, so the host tests draw every case.
 *
 * Two layouts: 160 x 128 with the UV390's positions, and tall ones (the DM-32's 220 x 310 usable pixels) with the same
 * bands, order, icons and font roles: the status bar and the shared icons at two pixels a unit, and a second row in the bar
 * for what has no room in the first, so nothing in it is ever left out.
 */
#ifndef S6_HOME_H
#define S6_HOME_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { S6_MODE_FM, S6_MODE_DMR, S6_MODE_SPDR } s6_mode_t;
typedef enum { S6_KEY_ICON_NONE, S6_KEY_ICON_KEY, S6_KEY_ICON_CROSSED } s6_key_icon_t;	// confirmed only
typedef enum { S6_GPS_NONE, S6_GPS_SEARCH, S6_GPS_FIX } s6_gps_t;
typedef enum { S6_LABEL_VFO, S6_LABEL_SCAN, S6_LABEL_LIMITS, S6_LABEL_TX } s6_vfo_label_t;

#define S6_NAME_MAX	16
#define S6_NO_RSSI	0	// nothing to show: the bar is empty

typedef struct {
	bool night;
	// Status bar
	uint8_t mode;			// s6_mode_t: the displayed channel's
	bool both_slots;		// SPDR at 3200: the channel's rate, or that of the call that is heard
	bool tx, rx;			// sending; receiving
	bool duplex;
	bool scan, scan_dot;		// a scan is on; the P1 call dot is lit now
	bool monitor, locked;
	uint8_t gps;			// s6_gps_t
	const char *tg_override;	// NULL: the channel's own
	const char *letters;		// T M U, "" for none
	uint8_t battery_pct;
	bool no_battery;
	// Card
	bool vfo;			// the VFO card, else the channel card
	const char *name;		// the channel's
	const char *entry;		// the VFO's digits being typed, as far as they go ("446.0")
	uint32_t hz;			// the receive frequency, while sending the transmit frequency
	const char *power;		// V-LO .. V-HI
	bool skip;
	bool no_key;			// the channel names a key that is not in the radio: "No Key" in the column
	bool zone_empty;		// no channel to show: "! Zone empty !"
	uint8_t key;			// s6_key_icon_t
	uint8_t label;			// s6_vfo_label_t
	int32_t offset_hz;		// VFO: TX - RX
	const char *detail;		// VFO: its detail line (its scan: the limits)
	const char *corner;		// VFO, S6_LABEL_SCAN: the direction, in place of DIRECT or DUPLEX
	const char *limit[2];		// VFO, S6_LABEL_LIMITS: the two frequencies as far as they are typed
	uint8_t limit_at;		// ... and the next digit, 0..11
	bool fine;			// VFO: a 6.25 kHz step, five decimals
	uint16_t scan_hold;		// the scan's cooldown bar, 0..1000, 0 none
	// A call heard, over either card
	bool call, call_private;
	const char *caller;		// NULL: not in the contacts, the number only
	uint32_t caller_id;
	const char *call_line1, *call_line2;	// the caller's position, and the distance and bearing; NULL none
	const char *message;		// a note over the screen's middle ("Auto Lock"), NULL none
	const char *refusal;		// a refused PTT, on the whole screen ("No Key"), NULL none
	bool refusal_timeout;		// ... "Timeout": in the warning color
	// Bottom strip
	const char *zone;
	const char *place;		// "CH 3/16", "CH 3" while it is typed ("Goto" for the zone), or the VFO's step
	int16_t rssi_dbm, noise_dbm;	// S6_NO_RSSI: none
	uint32_t tx_ms;			// time on the air
	uint16_t tot_s;			// 0: no time-out
	uint8_t mic;			// 0..100
	// The locked keypad, on the whole screen
	bool lock_card;
	bool unlocked;			// the keys are free again: a full screen for a second
	bool ptt_locked;		// Auto Lock: PTT too
	char unlock_key;		// '*' or '#'
	uint16_t unlock;		// how far the hold is, 0..1000
	// The volume indicator, over the middle of the card
	bool volume_shown;
	bool volume_mono;		// its bar in one color
	uint8_t volume;			// 0..S6_VOLUME_MAX
	const char *volume_name;	// NULL: "Volume"
} s6_home_view_t;

void s6_home_draw(const s6_home_view_t *v);

// The level of a channel with nothing on the air, measured while nothing is received, as on the UV390: down fast, up
// slowly, held while busy (receiving or sending). A new channel starts from what is heard on it; if a call is already
// there, from the floor of the channel before. Start from { 0 }
typedef struct {
	uint32_t hz, since, step;
	int32_t x16, before;		// 1/16 dB
	bool fresh;			// the channel was just chosen
} s6_noise_t;
int16_t s6_noise_floor(s6_noise_t *n, uint32_t hz, int16_t rssi_dbm, bool busy, uint32_t now_ms);

// How a name is set: never cut. chars: how many go on the first line, 0 = one line. Room in pixels, the
// widths of the fonts big, reduced and medium
typedef enum { S6_SIZE_BIG, S6_SIZE_REDUCED, S6_SIZE_MEDIUM, S6_SIZE_TWO_LINES } s6_size_t;
s6_size_t s6_name_size(const char *name, int room, const uint8_t w[3], uint8_t *chars);

// --- Power-on, Power Down and the volume indicator (the UV390's uiSplashScreen.c, uiPowerOff.c and
// uiNotification.c). The UV390's small font (6 x 8) is the small font here, its middle font (8 x 16) the medium one ---

#define S6_LINE_MAX	26	// characters of a line under the brand picture, as on the UV390
#define S6_INFO_LEN	48	// the codeplug info block (named block type 12): bytes 0-39 the Codeplug Name, padded with
				// 0x00; 40-43 the revision, little-endian; 44-47 the save date, which the radio skips
#define S6_VOLUME_MAX	62	// the UV390's knob range: 0 is the lowest click

// "<Radio Name>  <Radio ID>": the name's first 8 characters without the spaces at its end; no name: the ID alone; an ID
// of 0 or over 16777215: the name alone. A character outside 0x20-0x7E shows as '?'
void s6_id_line(const char *radio_name, uint32_t radio_id, char line[S6_LINE_MAX + 1]);
// "<Codeplug Name>  R<rev>", the name cut so that R<rev> always shows; an empty name: "No codeplug name  R<rev>"; no
// block: "No codeplug name"
void s6_info_line(const uint8_t *block, bool present, char line[S6_LINE_MAX + 1]);
// The brand screen (also the UV390's About): the picture, then the two lines above and "Firmware <version> <type>". The
// same colors by day and by night
void s6_boot_draw(const char *id_line, const char *info_line, const char *firmware_line);
// The codeplug's Welcome Text, two lines
void s6_welcome_draw(bool night, const char *line1, const char *line2);
// The Welcome Picture in the Welcome Text's place, band 0 to 7 in turn (codeplug_s6_picture's bytes); band 0 clears the
// screen first. As on the UV390 it is four fifths of the width, and a bit that is 0 is a point of light
void s6_picture_draw(bool night, uint8_t band, const uint8_t cols[128]);
// The screen the CPS draws in a session (C 1, C 2, C 3): its lines on an empty screen
typedef struct {
	uint8_t x, y, align;	// x of 160, y of 64 rows; align 0 left, 1 centre, 2 right
	bool inverse;
	char text[17];
} s6_cps_line_t;
// The private call box (the UV390's uiPrivateCall.c): "Private Call", "Return call to" and the caller's name in the
// middle, "YES" over the Menu key and "NO" over the Back key
void s6_private_draw(bool night, const char *name);
void s6_cps_draw(bool night, const s6_cps_line_t *lines, uint8_t count);
// "Powering Down"
void s6_power_down_draw(bool night);
// "LOW BATTERY", alone on the screen, before the radio switches off for a flat battery (the UV390's
// showErrorMessage: its error color on the plain background, no box)
void s6_low_battery_draw(bool night);
// Wipe Radio at power-on and the locked radio ("Wiping" + "12%", "NO CODEPLUG", "Finishing Write" + "Please wait"):
// white on black, whatever the settings say. line2 NULL: one line in the middle
void s6_wipe_draw(const char *line1, const char *line2);
// "Wipe Radio?", the screen that asks: "Erases all data", "Use CPS to Reload", "Hold Menu" or "Hold Menu: 5"
// (secs 1-9; 0: not holding)
// The "Pin Code" box at power-on: places = the digits typed and '-' for the rest; cursor = the next place, -1 none
void s6_pin_draw(bool night, const char *places, int8_t cursor, bool cursor_on);
void s6_wipe_ask_draw(bool night, uint8_t secs);
// The volume indicator over a screen that is not the home screen (there s6_home_view_t carries it)
void s6_volume_draw(bool night, bool mono, const char *name, uint8_t level);
// A note in a box over any screen ("Auto Power Off"; the UV390's uiNotification.c)
void s6_note_draw(bool night, const char *text);

// --- Last Heard (the UV390's menuLastHeard.c): the list, a caller's card, Clear List ---

// The list under the title "Last Heard": count rows, the one at focus marked. row gives row i's text and, for a
// caller, the age for the right side ("" none). The rows around the focus that fit are drawn
typedef void (*s6_heard_row_fn)(uint8_t i, const char **text, const char **age);
void s6_heard_list_draw(bool night, uint8_t count, uint8_t focus, s6_heard_row_fn row);
// A caller's card under the title "LAST HEARD": the name, "ID n", the heard line, the channel line ("" none), the
// position, the distance and bearing ("---" what is not known)
void s6_heard_card_draw(bool night, const char *name, uint32_t id, const char *heard, const char *on, const char *position,
			const char *strip);
// --- Location Info (the UV390's menuGPS.c, s6LocationDraw), under its title with "1/2" or "2/2" ---
#define S6_LOC_BARS	8	// the strongest satellites
enum { S6_LOC_NOW_COURSE, S6_LOC_NOW_SPEED, S6_LOC_PAST_COURSE, S6_LOC_PAST_SPEED, S6_LOC_ALTITUDE, S6_LOC_ACCURACY, S6_LOC_VALUES };
typedef struct {
	bool night, fix;
	uint8_t page;			// 0, 1
	const char *off;		// "GPS Off", or none: "No GPS"; then nothing below is read
	bool none;
	// Page 1
	const char *format, *fix_text;
	const char *line[2], *grid;	// with a fix
	const char *note;		// the accuracy; without a fix the satellites in view
	uint8_t bars;
	struct { uint8_t num, snr; } bar[S6_LOC_BARS];
	// Page 2
	const char *history;		// "Last 5 min"
	const char *value[S6_LOC_VALUES];
} s6_location_view_t;
void s6_location_draw(const s6_location_view_t *v);
// "Clear List?" / "Hold Menu"
void s6_heard_clear_draw(bool night);

#endif
