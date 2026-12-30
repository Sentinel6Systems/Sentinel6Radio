// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the home screens in the app (ui_s6.h)
#include "config.h"
#if CONFIG_S6_HOME && CONFIG_S6_KEYS
#if !CONFIG_S6_CODEPLUG || !CONFIG_S6_TONES
#error "The S6 home screens need CONFIG_S6_CODEPLUG and CONFIG_S6_TONES"
#endif
#include <string.h>
#include "board.h"
#include "ui/s6_menu.h"
#include "codeplug/codeplug.h"
#include "input/input.h"
#include "input/s6_keys.h"
#include "position/s6_geo.h"
#include "radio/beep.h"
#include "radio/radio_squelch.h"
#include "radio/s6_sound.h"
#include "spdr/spdr_core.h"
#include "storage/storage.h"
#include "ui/fmt.h"
#include "ui/gfx.h"
#include "ui/s6_home.h"
#include "ui/s6_settings.h"
#include "codeplug/s6_keystore.h"
#include "ui/ui_nav.h"
#include "ui/ui_s6.h"
#include "ui/ui_screens.h"
#include "ui/ui_svc.h"

#define NOTE_MS		2000u	// "Not saved", the lock screen after a key
#define BOOT_BRAND_MS	3000u	// the brand screen
#define BOOT_TONE_MS	500u	// the power-on tone starts this long after it
#define BOOT_WELCOME_MS	1500u	// the Welcome Text
#define POWER_DOWN_MS	500u	// "Powering Down"
#define VOLUME_MS	1000u	// the volume indicator after the knob's last move

static uint8_t table[S6_KEYS_TABLE_LEN];
static uint32_t table_serial;
static bool table_read;
static uint16_t number;			// a channel number being typed, 0 none
static bool monitor;			// the side button holds the monitor
// The TX Power and Squelch steps on a channel. They are written with the values wanted here, not with the radio's: the
// write of an earlier step has the radio read its channel again, and it forgets a step made meanwhile
static struct {
	uint16_t ch;			// the channel, 0: none. Kept until the radio shows the values, for the next step
	uint8_t power, squelch;
	uint16_t has;			// RADIO_TEMP_POWER, RADIO_TEMP_SQUELCH, UI_STEP_TALK_*: which values there are
	bool open, due;			// still to be saved, at the button's release; let go, it waits for the storage job
} stepped;
static s6_unlock_t unlock;
static uint32_t now, note_until, lock_until;
static bool about;			// About is up: the brand screen
static const radio_view_t *seen;	// the view of the last pass, for the menu's keys
static const char *note;
static const char unlocked_note[] = "Unlocked";	// a full screen, the other notes are a box
// "No Repeater" is up: as long as its tone, after a tap as while PTT is held (refusal_stays)
static bool no_rpt, no_rpt_read;	// no_rpt_read: no_rpt_seen is the radio's count
static uint8_t no_rpt_seen;
static uint32_t no_rpt_until;
static bool note_deny;			// it is a refused PTT's text, which stays after PTT is let go
static uint8_t deny_seen;		// the refusal of the last pass (tx_deny_t)
static bool card_held;			// the CALL card is up after its call
static uint32_t card_at;			// when the call on the DMR CALL card was last heard

static s6_noise_t noise;
static int16_t noise_dbm = -125, noise_drawn;

// The CALL card's two location lines, and what they were made from: the maths runs only when one of these changes
static char loc_line[2][S6_GEO_LINE_SIZE];
static struct {
	bool made, own;
	int32_t lat, lon, own_lat, own_lon;
	uint8_t coord, bearing;
	bool metric;
} loc;
static uint8_t loc_coord, loc_bearing;	// the codeplug's Coordinate Format and Bearing bytes
static bool loc_metric, loc_read;	// Units
static uint32_t loc_serial;

// _END: its time is over, the tune still plays
// _PIN: the "Pin Code" box, before the brand screen (UV390 uiSplashScreen.c:189-208)
enum { BOOT_NONE, BOOT_PIN, BOOT_NEW, BOOT_BRAND, BOOT_BRAND_END, BOOT_WELCOME, BOOT_WELCOME_END };
#define PIN_MAX		6u
#define PIN_TONE_MS	500u	// the tone this long after the box came up
#define PIN_BLINK_MS	500u	// the cursor
static uint8_t boot;
static uint32_t boot_at;
static bool boot_tone;			// the power-on tone is still to play
static bool tune_silent;		// the codeplug's boot tune has no length: no tone
static uint32_t tune_ms, tune_at;	// how long the tone or the tune plays, and when it started
static bool tune_on;			// it plays (by the clock: the UI does not see the tone generator)
static uint8_t boot_raw[CODEPLUG_S6_PICTURE_BAND];	// the tune, or a band of the Welcome Picture; only while it is read
_Static_assert(sizeof(boot_raw) >= S6_TUNE_BYTES, "the tune fits");
static char boot_line[2][S6_LINE_MAX + 1], welcome[2][CODEPLUG_NAME_LEN + 1];
// The PIN at power-on. The codeplug's PIN is read when a whole entry is checked, and not kept
static uint8_t pin_len, pin_typed;	// the PIN's length; places filled
static char pin_places[PIN_MAX + 1];	// the digits typed, '-' for the rest
static uint32_t pin_at;
static bool pin_new, pin_tone, pin_blink;
static bool pin_wait;			// the PIN is still to be entered: no PTT (ui_s6_init does not end this)
// A CPS session is open: the radio is out of service, no key does anything (UV390 uiCPS.c). The screen under it stays
// until the CPS shows its own (C 3)
static bool cps_up;
static uint8_t cps_shown, cps_count;	// the "show" that is drawn, and its lines
static s6_cps_line_t cps_lines[4];
// The private call box (UV390 uiPrivateCall.c, applicationMain.c:1033-1055): a private call to this radio from a
// caller who is not the talk target asks whether the answer goes to the caller. The call plays behind it
// _ASK: the box is up. _IN_CALL: accepted, the caller is the talk target; no box until that target is left.
// _DECLINED: no box for the rest of this call
enum { PC_NONE, PC_ASK, PC_IN_CALL, PC_DECLINED };
#define PC_MIN_ID	1000000u	// only for a caller's ID from here on
static uint8_t pc_state;
static bool pc_target;			// accepted, and the talk target was seen to be the caller
static uint32_t pc_id, pc_last, pc_at;	// the caller asked about; the caller accepted, and when
static uint8_t pc_ts;			// the slot the call asked about came on, 0: not known (no repeater)
static char pc_name[CODEPLUG_NAME_LEN + 1];
static volatile bool off_shown;		// "Powering Down" is up: set by the housekeeping task, read by the UI task
static volatile bool flat_shown;	// "LOW BATTERY" is up, to the end: set by the housekeeping task
static uint32_t off_at;
static bool off_drawn, flat_drawn;
static volatile uint16_t battery_mv;	// the radio core's last reading (UI task), read by the housekeeping task
static int8_t vol = -1;			// the knob's level, -1 not read yet
static bool vol_shown, vol_drawn;	// the indicator is up; the home screen drew it
static bool bar_squelch;		// it shows the squelch, bar_level
static uint8_t bar_level;
static uint32_t vol_until;

static uint32_t apo_use;			// the last use that was not a key
static bool apo_note, apo_off;		// Auto Power Off: "Auto Power Off" is up; the time is over

static bool played;			// a tone since the last key
#if CONFIG_S6_SCAN
// The S6 zone scan on the screen and under the keys
static channel_t scan_ch;		// the channel shown while the receiver is elsewhere, as stored
static uint16_t scan_ch_n;		// ... its number, 0 none read
static uint32_t scan_ch_serial;
static uint8_t scan_tog;		// the radio core's count of Scan on / off changes that is stored
static bool scan_tog_read;		// ... taken from the radio core once (it starts at 0 with the radio)
static bool scan_busy;			// the radio core was told a menu or a screen is open
static bool scan_dot;			// the P1 dot as drawn
static int16_t scan_rssi = S6_NO_RSSI, scan_noise = S6_NO_RSSI;	// the signal line as last drawn on the receiver's channel
static bool scan_pending;		// a key waits for the scan to give the receiver back
static s6_cmd_t scan_pend;
static uint32_t scan_pend_at;
#define SCAN_PEND_MS	500u
#define SCAN_DOT_MS	500u

// The channel the screen shows while the scan has the receiver on another one; NULL: the receiver's own channel
static const channel_t *scan_shown(const radio_view_t *v)
{
	uint16_t n = v->s6scan.show_number;

	if (!v->s6scan.run || v->vfo || n == 0 || n == v->channel_number)
		return NULL;
	if (scan_ch_n != n || scan_ch_serial != codeplug_serial()) {
		scan_ch_n = 0;
		if (!codeplug_channel(n, &scan_ch))
			return NULL;
		scan_ch_n = n;
		scan_ch_serial = codeplug_serial();
	}
	return &scan_ch;
}
#endif

static void saved(void);
// The VFO's own scan (the UV390's uiVFOMode.c). vscan: the card is the scan's: from the start until Scan is
// turned off or the VFO is left, also while it stands stopped; twelve digits typed then are its limits
static bool vscan;
static uint8_t vscan_vfo;		// ... of this VFO
static char lim[12];
static uint8_t lim_n;
static bool sent;			// the last pass saw the radio send
static bool side2_down, burst;		// Side Button 2 is down; the 1750 Hz tone is asked for (burst_tick)
static bool toned;			// this key event has had its tone (ui_s6_tone)
static bool silent_up;			// the key held gives no more tones, not at its release either
static uint16_t key_screen;		// screen_id() when its long press began

void ui_s6_tone(uint8_t b)
{
	toned = true;
	radio_req_beep(b);
}

static void beep(uint8_t b)
{
	played = true;
	ui_s6_tone(b);
}

void ui_s6_key_tone(uint8_t b)
{
	toned = true;			// asked for: with Key Beep Off nothing else sounds in its place
	if (s6_sound.key_beep)
		beep(b);
}

void ui_s6_list_tone(bool first)
{
	ui_s6_key_tone(first ? BEEP_TOGGLE_ON : BEEP_KEY);	// the UV390's first-line tone is its "on" tone
}

void ui_s6_dead_key(const input_event_t *ev)
{
	bool side = ev->action == ACT_S6_SIDE_1 || ev->action == ACT_S6_SIDE_2;

	if (ev->action == ACT_PTT || ev->action == ACT_MONITOR || ev->action == ACT_TONE_BURST)
		return;
	toned = true;
	if (side) {
		// Held, it may be half of a combination: a long press has its tone when it is let go, if it was pressed alone
		if (ev->gesture == GESTURE_PRESS || (ev->gesture == GESTURE_UP && ev->value == 1))
			ui_s6_tone(BEEP_ERROR);
	} else if (ev->gesture == GESTURE_PRESS || ev->gesture == GESTURE_LONG || (ev->action == ACT_ENC_STEP && ev->gesture == GESTURE_DOWN)) {
		silent_up = ev->gesture == GESTURE_LONG;
		ui_s6_key_tone(BEEP_ERROR);
	} else if (!silent_up) {
		toned = false;		// a repeat or the release of a key that did something
	}
}

static void buttons(void)
{
	uint8_t raw[S6_KEYS_TABLE_LEN];

	if (table_read && table_serial == codeplug_serial())
		return;
	table_read = true;
	table_serial = codeplug_serial();
	if (!codeplug_s6_buttons(raw))
		memset(raw, 0xFF, sizeof(raw));		// the defaults
	s6_keys_table(raw, table);
}

void ui_s6_location_settings(bool *metric, uint8_t *bearing, uint8_t *coord)
{
	uint32_t serial = codeplug_serial() + codeplug_s6_settings_serial();	// both only go up: moves when either does

	if (!loc_read || loc_serial != serial) {
		loc_read = true;
		loc_serial = serial;
		codeplug_s6_location(&loc_metric, &loc_bearing, &loc_coord);	// no record: the UV390's defaults
	}
	*metric = loc_metric;
	*bearing = loc_bearing;
	*coord = loc_coord;
}

bool ui_s6_distance_line(int32_t lat_e7, int32_t lon_e7, char out[S6_GEO_STRIP_SIZE])
{
	ui_position_t own;
	bool metric;
	uint8_t bearing, coord;

	if (ui_svc_gps_power() == UI_GPS_POWER_NONE || !ui_svc_position(&own) || !own.fix) {
		str_copy(out, S6_GEO_STRIP_SIZE, S6_NO_DISTANCE);
		return false;
	}
	ui_s6_location_settings(&metric, &bearing, &coord);
	double la = (double)own.lat_e7 / 1e7, lo = (double)own.lon_e7 / 1e7, cla = (double)lat_e7 / 1e7, clo = (double)lon_e7 / 1e7;
	int shown, true_bearing = s6_geo_bearing_true(la, lo, cla, clo);
	char letter = ui_s6_bearing(bearing, la, lo, true_bearing, &shown);

	s6_geo_strip(s6_geo_distance_m(la, lo, cla, clo), metric, shown, letter, out);
	return true;
}

// The CALL card's two lines for a caller at this place, as on the UV390: the coordinates in the Coordinate Format on
// one line, then the distance and bearing from this radio, or "---  ---". Own position: a live GPS fix only
static void location_lines(int32_t lat_e7, int32_t lon_e7, s6_home_view_t *h)
{
	ui_position_t own;
	bool have = ui_svc_position(&own) && own.fix, metric;
	uint8_t bearing, coord;

	ui_s6_location_settings(&metric, &bearing, &coord);
	if (!have)
		own.lat_e7 = own.lon_e7 = 0;
	if (ui_svc_gps_power() == UI_GPS_POWER_NONE)
		loc.made = false;	// the search can end while a card shows
	if (!loc.made || loc.lat != lat_e7 || loc.lon != lon_e7 || loc.own != have || loc.own_lat != own.lat_e7 ||
	    loc.own_lon != own.lon_e7 || loc.coord != coord || loc.bearing != bearing || loc.metric != metric) {
		loc.made = true;
		loc.lat = lat_e7;
		loc.lon = lon_e7;
		loc.own = have;
		loc.own_lat = own.lat_e7;
		loc.own_lon = own.lon_e7;
		loc.coord = coord;
		loc.bearing = bearing;
		loc.metric = metric;
		s6_geo_card_line(s6_coord_from_byte(coord), (double)lat_e7 / 1e7, (double)lon_e7 / 1e7, loc_line[0]);
		ui_s6_distance_line(lat_e7, lon_e7, loc_line[1]);
	}
	h->call_line1 = loc_line[0];
	h->call_line2 = loc_line[1];
}

// --- What is seen ---

// Why nothing goes out, in the words of the UV390; NULL for a refusal it has no text for: the tone tells
static const char *refusal(const channel_t *c, uint8_t why)
{
	switch (why) {
	case TXDENY_RX_ONLY:
		return "RX Only";
	case TXDENY_BUSY:
		return "Channel Busy";
	case TXDENY_INHIBIT:
		return "TX Inhibit";
	case TXDENY_TIMEOUT:
		return "Timeout";
	case TXDENY_AES_KEY:
	case TXDENY_AES_WAIT:	// the key can't be used yet: no start number is ready
		return "No Key";
	case TXDENY_SPDR:
		return "SPDR Error";
	case TXDENY_NO_CODEC:	// the UV390 has no text for it
		return "No Codec";
	case TXDENY_MODE:	// a type byte this firmware doesn't know, or SPDR in a build without its voice
		return c->s6_type == S6_TYPE_OTHER ? "No Key" : c->s6_type == S6_TYPE_SPDR ? "SPDR Error" : NULL;
	default:
		return NULL;
	}
}

// A transmission on this channel is refused with "No Key": the key it names is not loaded, an SPDR channel names none, or
// the record is damaged
static bool no_key(const channel_t *c)
{
	if (c->mode != RADIO_MODE_DMR && c->s6_type == S6_TYPE_PLAIN && c->s6_key == 0)
		return false;		// FM
	if (c->s6_type == S6_TYPE_OTHER || (c->s6_type == S6_TYPE_SPDR && c->s6_key == 0))
		return true;
	if (c->s6_key == 0)
		return false;
	return c->s6_key > S6_KEYSTORE_KEYS || (s6_keystore_present() >> (c->s6_key - 1u) & 1u) == 0;
}

static uint8_t mode_of(const channel_t *c)
{
	// A type byte this firmware doesn't know is a digital one on the UV390 too (every type but 0): never "FM"
	return c->s6_type == S6_TYPE_SPDR ? S6_MODE_SPDR :
		c->mode == RADIO_MODE_DMR || c->s6_type == S6_TYPE_OTHER ? S6_MODE_DMR : S6_MODE_FM;
}

// The badge of the channel in use: its own mode, also while Monitor listens in the other one
static uint8_t own_mode(const radio_view_t *v)
{
	return !v->monitor_other || v->ch.s6_type != S6_TYPE_PLAIN ? mode_of(&v->ch) : v->own_fm ? S6_MODE_FM : S6_MODE_DMR;
}

// Confirmed only, never taken from the channel's setting. Sending: the key once the over
// goes out through the channel's key. Receiving: the key while a call plays that was decrypted with the channel's key.
// Anything else on the air, FM, clear DMR or a call no key fits: the crossed-out key
// The mic bar, 0 to 100. The level is 100 at full scale and one step is 0.72 dB. This radio's microphone comes in low: the
// loud parts of an over were 27 dB on the voice meter, peaks near level 30 to 35, the
// quiet parts near 5. So the bar is empty up to 4 and full at 48, and a normal voice fills about two thirds, as on the
// UV390 (uiUtilityDrawFMMicLevelBarGraph, uiUtilityDrawDMRMicLevelBarGraph). The same in FM, DMR and SPDR
#define MIC_EMPTY	4u
#define MIC_FULL	48u
static uint8_t mic_bar(void)
{
	uint8_t level = board.power != NULL && board.power->mic_level != NULL ? board.power->mic_level() : 0;

	return level <= MIC_EMPTY ? 0 : level >= MIC_FULL ? 100 : (uint8_t)((level - MIC_EMPTY) * 100u / (MIC_FULL - MIC_EMPTY));
}

static uint8_t key_icon(const radio_view_t *v, bool rx)
{
	bool dmr = v->ch.mode == RADIO_MODE_DMR;

	if (v->state == RS_TX)
		return dmr && (v->dmr.state == RDMR_TX || v->dmr.state == RDMR_TX_ENDING) && v->dmr.call.crypt_ok ?
			S6_KEY_ICON_KEY : S6_KEY_ICON_CROSSED;
	if (!rx)
		return S6_KEY_ICON_NONE;
	return dmr && v->dmr.state == RDMR_RX && v->dmr.call.crypt_ok ? S6_KEY_ICON_KEY : S6_KEY_ICON_CROSSED;
}

// The talkgroup pill, as the UV390 has it (uiUtilityBuildTgOrPCDisplayName): the contact's name, else the number, and
// no more than 8 characters
#define PILL_CHARS	8u
#define ALL_CALL_ID	0xFFFFFFu
#define VFO_WHO_CHARS	10u
static void target_text(char *out, const char *name, bool private, uint32_t id, uint8_t chars)
{
	char t[16];
	sbuf_t b;

	sb_init(&b, t, sizeof(t));
	if (name[0] != 0) {
		sb_cut_text(&b, name, chars);
	} else if (!private && id == ALL_CALL_ID) {
		sb_str(&b, "All Call");
	} else {
		sb_str(&b, private ? "ID:" : "TG ");
		sb_u32(&b, id, 1);
	}
	str_copy(out, chars + 1u, t);
}

static void pill_text(char *out, const char *name, bool private, uint32_t id)
{
	target_text(out, name, private, id, PILL_CHARS);
}

// A DMR call that ended without its end mark: its card stays until 2.4 s after the last voice. The end is
// seen 390 ms after that voice (DMR_CALL_FADE_MS)
#define CARD_STAYS_MS	(2400u - 390u)
static bool card_stays(const radio_view_t *v)
{
	return v->dmr.state == RDMR_IDLE && v->dmr.faded && now - card_at < CARD_STAYS_MS;
}

void ui_s6_draw(const radio_view_t *v, const ui_state_t *s)
{
	static const char *const power[] = { "V-LO", "LO", "MED", "HI", "V-HI" };
	static char place[18], typed[16], caller[S6_NAME_MAX + 1], pill[PILL_CHARS + 1u], detail[24];
	// The card, the badge and the top bar are the DISPLAYED channel's. While the scan has the receiver on another
	// channel that is ch below, as stored, and nothing of the receiver is shown: no reception, no signal, no call
	const channel_t *ch = &v->ch;
	// "CH n/m" stays the selected channel's, also while the scan is stopped on another one
	uint16_t pos = v->s6scan.run ? v->s6scan.sel_pos : v->zone_pos;
	uint8_t level = v->power, split = v->split;
	bool away = false;
#if CONFIG_S6_SCAN
	const channel_t *elsewhere = scan_shown(v);

	// away: also a pass that looks at the shown channel itself, so the marks do not come and go with the retunes
	away = elsewhere != NULL || (v->s6scan.away && !v->vfo);
	if (elsewhere != NULL) {
		ch = elsewhere;
		level = v->s6scan.show_power;
	}
#endif
	bool dmr = !away && v->ch.mode == RADIO_MODE_DMR;
	uint8_t st = v->dmr.state;
	bool rx = away ? false : dmr ? st == RDMR_RX || st == RDMR_RX_OTHER : v->state == RS_RX;
	static char limit_text[2][8];
	char letters[5];
	sbuf_t b;
	uint8_t n = 0;
	s6_home_view_t h = {
		.night = ui_theme_get() == UI_THEME_NIGHT,
		.mode = ch == &v->ch ? own_mode(v) : mode_of(ch), .tx = v->state == RS_TX, .rx = rx, .duplex = ch->rx_hz != ch->tx_hz,
		.scan = v->scan == 1 || v->scan == 2, .monitor = v->monitor || (dmr && v->dmr.hear_all), .locked = s->locked,
		.gps = s->gps == UI_GPS_FIX ? S6_GPS_FIX : s->gps == UI_GPS_SEARCH ? S6_GPS_SEARCH : S6_GPS_NONE,
		.battery_pct = s->battery_pct, .no_battery = s->no_battery,
		.vfo = v->vfo, .name = ch->name, .hz = v->state == RS_TX ? ch->tx_hz : ch->rx_hz,
		.skip = ch->scan_skip, .key = away ? S6_KEY_ICON_NONE : key_icon(v, rx),
		.label = lim_n != 0 ? S6_LABEL_LIMITS : v->vfo && (v->scan == 2 || vscan) ? S6_LABEL_SCAN : S6_LABEL_VFO,
		.offset_hz = (int32_t)(ch->tx_hz - ch->rx_hz), .fine = ch->rx_hz % 100u != 0,
		.zone = v->vfo ? "VFO" : v->zone_name, .noise_dbm = away ? S6_NO_RSSI : noise_dbm,
		.mic = v->state == RS_TX && !v->tone_burst ? mic_bar() : 0,
		.tx_ms = v->tx_elapsed_ms, .tot_s = v->tot_s, .unlock_key = S6_LOCK_SIGN, .ptt_locked = !s->ptt_locked,
	};
#if CONFIG_SPDR
	// The badge says SPDR+ for 3200: the channel's rate, or during a call that the user hears the call's
	h.both_slots = (dmr && st == RDMR_RX && v->dmr.call.voice_rate != 0 ? v->dmr.call.voice_rate : ch->s6_rate) == SPDR_RATE_3200;
#endif

#if CONFIG_S6_SCAN
	// The scan's own marks: the icon while Scan is on (also while it waits), the dot of a P1 call, SKIP for a
	// channel left out with *, the cooldown bar at every stop
	h.scan = h.scan || v->s6scan.on;
	scan_dot = v->s6scan.dot && (now / SCAN_DOT_MS & 1u) == 0;
	h.scan_dot = scan_dot;
	h.skip = h.skip || v->s6scan.skip;
	h.scan_hold = v->s6scan.cool == 0xFF ? 0 : (uint16_t)(v->s6scan.cool * 20u);
	// Away: the shown channel's own changes for now, as the radio core keeps them
	if (away) {
		split = v->s6scan.show_split;
		h.monitor = h.monitor || v->s6scan.show_hear_all;
	}
#endif
	// The highest name that gives this level: two names may give the same one
	for (uint8_t i = 0; i < 5; i++)
		if ((board.s6_power != NULL ? board.s6_power[i] : 0) <= level)
			h.power = power[i];
	if (split == RADIO_SPLIT_TALKAROUND || (away && ch->talkaround && ch->rx_hz != ch->tx_hz))
		letters[n++] = 'T';
	if (h.monitor)
		letters[n++] = 'M';
	letters[n] = 0;
	h.letters = letters;
	if (dmr && v->dmr.target_manual) {
		pill_text(pill, v->dmr.target_name, v->dmr.target_private, v->dmr.target_id);
		h.tg_override = pill;
	}
	h.rssi_dbm = away ? S6_NO_RSSI : dmr && rx && v->dmr.rssi_dbm != 0 ? v->dmr.rssi_dbm : v->rssi_dbm;
#if CONFIG_S6_SCAN
	if (away && v->s6scan.show_tg) {
		pill_text(pill, v->s6scan.show_tg_name, v->s6scan.show_tg_private, v->s6scan.show_tg_id);
		h.tg_override = pill;
	}
	// A sample from the channel the scan is stopped on: the signal line keeps what it showed
	if (!away) {
		scan_rssi = h.rssi_dbm;
		scan_noise = h.noise_dbm;
	} else if (v->s6scan.sample) {
		h.rssi_dbm = scan_rssi;
		h.noise_dbm = scan_noise;
	}
#endif
	if (v->vfo) {
		uint32_t step = v->vfo_step_hz;

		sb_init(&b, place, sizeof(place));
		sb_str(&b, "STEP ");
		sb_u32(&b, step / 1000u, 1);
		if (step % 1000u != 0) {
			sb_chr(&b, '.');
			sb_u32(&b, step % 1000u / (step % 100u ? 10u : 100u), step % 100u ? 2 : 1);
		}
		sb_chr(&b, 'k');
		sb_init(&b, detail, sizeof(detail));
		// The UV390's uiUtilityHomeScreenDrawVFO: "CC1 TS1 <who is called>", "CTCSS 100.0  25k"
		if (dmr) {
			char who[VFO_WHO_CHARS + 1u];

			sb_str(&b, "CC");
			sb_u32(&b, v->ch.color_code, 1);
			sb_str(&b, " TS");
			sb_u32(&b, v->dmr.ts ? v->dmr.ts : v->ch.timeslot, 1);	// the slot in force
			sb_chr(&b, ' ');
			target_text(who, v->dmr.target_name, v->dmr.target_private, v->dmr.target_id, VFO_WHO_CHARS);
			sb_str(&b, who);
		} else {
			char tone[S6_MENU_TEXT];
			uint8_t type = v->ch.rx_tone.type;

			s6_menu_tone_text(tone, &v->ch.rx_tone);
			if (type == TONE_CTCSS) {
				tone[strlen(tone) - 2u] = 0;	// without "Hz"
				sb_str(&b, "CTCSS ");
				sb_str(&b, tone);
			} else if (type == TONE_DCS || type == TONE_DCS_INV) {
				sb_str(&b, "DCS ");
				sb_str(&b, tone);
			} else {
				sb_str(&b, "No tone");
			}
			sb_str(&b, v->ch.bw == RADIO_BW_25K ? "  25k" : "  12.5k");
		}
		h.detail = detail;
		if (h.label == S6_LABEL_LIMITS) {
			for (uint8_t i = 0; i < 2; i++) {
				char *t = limit_text[i];

				for (uint8_t d = 0; d < 6; d++)
					t[d + (d > 2)] = i * 6 + d < lim_n ? lim[i * 6 + d] : '-';
				t[3] = '.';
				t[7] = 0;
				h.limit[i] = t;
			}
			h.limit_at = lim_n;
		} else if (h.label == S6_LABEL_SCAN) {	// the limits, the arrow between them is the direction
			uint32_t end[2];

			ui_s6_settings_vfo_limits(v->vfo_index, &end[0], &end[1]);
			sb_init(&b, detail, sizeof(detail));
			for (uint8_t i = 0; i < 2; i++) {
				if (i != 0)
					sb_str(&b, v->scan_down ? " < " : " > ");
				sb_u32(&b, end[i] / 1000000u, 1);
				sb_chr(&b, '.');
				sb_u32(&b, end[i] % 1000000u / 1000u, 3);
			}
			h.corner = v->scan_down ? "DOWN" : "UP";
		}
		if (s->entry) {
			sb_init(&b, typed, sizeof(typed));
			for (uint8_t i = 0; i < s->entry_len; i++) {
				sb_chr(&b, s->entry_digits[i]);
				if (i + 1 == UI_ENTRY_MHZ)
					sb_chr(&b, '.');
			}
			h.entry = typed;
		}
	} else {
		sb_init(&b, place, sizeof(place));
		sb_str(&b, "CH ");
		if (number != 0) {	// being typed: "Goto" for the zone, the card stays (the UV390's uiHomeScreen.c)
			h.zone = "Goto";
			sb_u32(&b, number, 1);
		} else {
			sb_u32(&b, pos + 1u, 1);
			sb_chr(&b, '/');
			sb_u32(&b, v->zone_size, 1);
		}
	}
	h.place = place;
	h.no_key = no_key(ch);
	h.zone_empty = !v->vfo && v->zone_size == 0;
	bool spdr = false;
#if CONFIG_SPDR
	// An SPDR caller's card, as on the UV390: while the call plays and 10 s after every over, with the position state
	// of the call. The name from the radio's contacts only
	spdr = h.mode == S6_MODE_SPDR;
	if (spdr && dmr && v->state != RS_TX && v->dmr.card.shown && v->dmr.card.src != 0) {
		const spdr_card_view_t *cd = &v->dmr.card;
		const char *fixed = spdr_card_pos_text(cd->pos);

		h.call = true;
		h.call_private = cd->private_call;
		h.caller_id = cd->src;
		if (ui_s6_caller(cd->src, "", caller))	// as a DMR caller's (SPDR has no alias)
			h.caller = caller;
		if (fixed != NULL) {
			h.call_line1 = fixed;
			h.call_line2 = S6_NO_DISTANCE;
		} else {
			location_lines(cd->lat_e7, cd->lon_e7, &h);
		}
	}
#endif
	card_held = false;
	if (!spdr && dmr && v->state != RS_TX && v->dmr.call.src != 0 && (rx || card_stays(v))) {
		card_held = !rx;
		h.call = true;
		h.call_private = !v->dmr.call.group;
		h.caller_id = v->dmr.call.src;
		if (ui_s6_caller(v->dmr.call.src, v->dmr.alias, caller))
			h.caller = caller;
		// A DMR call that brought a position has the same two lines; one that brought none has them empty. Only a
		// call Last Heard takes (ui_s6_heard_feed): one for us, and not an encrypted one no key fits. The UV390
		// takes the card's position from its Last Heard entry of the call, so such a call has no lines there either
		if (v->dmr.call.gps_valid && st != RDMR_RX_OTHER && !(v->dmr.call.encrypted && !v->dmr.call.crypt_ok))
			location_lines(v->dmr.call.gps_lat, v->dmr.call.gps_lon, &h);
	}
	uint32_t held = s6_keys_unlock_held(&unlock, now);
	h.lock_card = s->locked && (held != 0 || lock_until != 0);
	h.unlock = (uint16_t)(held >= S6_UNLOCK_MS ? 1000u : held * 1000u / S6_UNLOCK_MS);
	h.refusal = no_rpt ? "No Repeater" : v->state == RS_TX_DENIED ? refusal(&v->ch, v->tx_deny) : NULL;
	h.refusal_timeout = no_rpt || v->tx_deny == TXDENY_TIMEOUT;
	h.message = note;
	h.unlocked = note == unlocked_note;
	h.volume_shown = vol_drawn = vol_shown;
	h.volume_mono = ui_s6_settings()->volume_mono;
	h.volume = bar_squelch ? bar_level : (uint8_t)(vol < 0 ? 0 : vol);
	h.volume_name = bar_squelch ? "Squelch" : "Volume";
	noise_drawn = noise_dbm;
	ui_strip_draws++;
	s6_home_draw(&h);
}

// --- Power-on, Power Down, the volume indicator ---

static void firmware_line(char *s, size_t len)
{
	sbuf_t b;

	// The type is the radio's highest power, as on the UV390 ("5W", "10W")
	sb_init(&b, s, len);
	sb_str(&b, "Firmware " S6_FIRMWARE_VERSION);
	if (board.power_names != NULL && board.power_count != 0) {
		sb_chr(&b, ' ');
		sb_str(&b, board.power_names[board.power_count - 1]);
	}
}

void ui_s6_init(void)
{
	boot = BOOT_NONE;
	about = false;
	pc_state = PC_NONE;
	pc_last = 0;
	seen = NULL;
	side2_down = burst = false;
	monitor = vscan = false;
	lim_n = 0;
	memset(&stepped, 0, sizeof(stepped));
	ui_s6_heard_close();
	ui_s6_location_close();
	ui_s6_location_page(0);
	ui_s6_contacts_init();
	ui_s6_menu_close();
	ui_s6_quick_init();
	ui_s6_display_init();
	apo_note = apo_off = false;
	note = NULL;
	note_deny = no_rpt = no_rpt_read = false;
	apo_use = 0;
	off_shown = off_drawn = false;
	flat_shown = flat_drawn = false;
	battery_mv = 0;
	vol = -1;
	vol_shown = vol_drawn = false;
#if CONFIG_S6_SCAN
	scan_ch_n = 0;
	scan_pending = scan_tog_read = false;
#endif
	loc_read = false;
	loc.made = false;
	tune_on = false;
	ui_s6_settings_init();
}

// The power-on tone: the codeplug's boot tune when it has one (a tune of no length is silence), else the standard
// tone (the UV390's tytBootTonePlay)
static void tune_read(void)
{
	const beep_seg_t *std;
	int n = codeplug_s6_boot_tune(boot_raw, S6_TUNE_BYTES);
	uint8_t notes = 0;

	beep_tune_set(0);
	if (n >= 0) {
		notes = s6_sound_tune(boot_raw, (uint16_t)n, beep_tune());
		tune_ms = s6_sound_tune_ms(beep_tune(), notes);
	} else {
		notes = beep_pattern(BEEP_POWER_ON, &std);
		tune_ms = s6_sound_tune_ms(std, notes);
		notes = 0;
	}
	tune_silent = n >= 0 && notes == 0;
	beep_tune_set(notes);
}

// The tone or the tune still plays: the power-on screens stay until it has ended (UV390 uiSplashScreen.c:350)
static bool tune_plays(void)
{
	if (tune_on && now - tune_at >= tune_ms)
		tune_on = false;
	return tune_on;
}

// The two lines above the firmware line, from the codeplug
static void boot_lines(void)
{
	uint8_t block[S6_INFO_LEN];
	char name[CODEPLUG_NAME_LEN + 1];

	ui_svc_name_get(UI_NAME_RADIO, name);
	s6_id_line(name, codeplug_dmr_id(), boot_line[0]);
	s6_info_line(block, codeplug_s6_info(block), boot_line[1]);
}

static void boot_draw(void)
{
	char fw[S6_LINE_MAX + 1];

	firmware_line(fw, sizeof(fw));
	s6_boot_draw(boot_line[0], boot_line[1], fw);
}

// S6: a Wipe Radio screen from the start-up task, while no UI task runs (app/s6_wipe_boot.c)
void ui_s6_wipe_screen(const char *line1, const char *line2)
{
	static bool up;

	if (!up) {
		if (!gfx_init(board.display))
			return;
		ui_layout_init();
		up = true;
	}
	gfx_frame_begin();
	s6_wipe_draw(line1, line2);
	gfx_flush();
}

static void pin_reset(void)
{
	pin_typed = 0;
	memset(pin_places, 0, sizeof(pin_places));
	memset(pin_places, '-', pin_len);
}

// The codeplug has a PIN: the box, and no PTT until the PIN is entered
static bool pin_start(void)
{
	uint32_t pin;

	pin_len = codeplug_s6_pin(&pin);
	pin_wait = pin_len != 0;
	if (pin_len == 0)
		return false;
	if (pin_len > PIN_MAX)
		pin_len = PIN_MAX;
	pin_reset();
	boot = BOOT_PIN;
	pin_new = pin_tone = true;
	pin_blink = false;
	ui_svc_ptt_block(true);
	return true;
}

// Green with every place filled: the entry against the codeplug's PIN
static bool pin_right(void)
{
	uint32_t pin, typed = 0;
	uint8_t n = codeplug_s6_pin(&pin);

	if (pin == CODEPLUG_S6_PIN_UNREAD && codeplug_s6_pin_off())
		return true;		// it could not be read at power-on; now it can, and there is none
	for (uint8_t i = 0; i < pin_typed; i++)
		typed = typed * 10u + (uint32_t)(pin_places[i] - '0');
	if (n != 0 && n != pin_len) {	// it could not be read at power-on, and now it can: the box gets its length
		pin_len = n > PIN_MAX ? PIN_MAX : n;
		return false;
	}
	return n != 0 && pin_typed == pin_len && typed == pin;
}

static void pin_key(const input_event_t *ev)
{
	bool press = ev->gesture == GESTURE_PRESS;

	if (!press) {
		ui_s6_dead_key(ev);
		return;
	}
	if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9) {
		if (pin_typed < pin_len) {
			pin_places[pin_typed++] = (char)('0' + (ev->action - ACT_DIGIT_0));
			ui_s6_tone(BEEP_KEY);
		} else {
			ui_s6_dead_key(ev);
		}
	} else if (ev->action == ACT_NAV_LEFT) {	// the last digit away
		if (pin_typed > 0) {
			pin_places[--pin_typed] = '-';
			ui_s6_tone(BEEP_KEY);
		}
	} else if (ev->action == ACT_BACK) {		// Back: the entry from the start
		pin_reset();
		ui_s6_tone(BEEP_KEY);
	} else if (ev->action == ACT_SELECT && pin_typed == pin_len) {
		if (pin_right()) {
			pin_reset();
			boot = BOOT_NEW;	// the brand screen, its tone and the Welcome Text, as with no PIN
			pin_wait = false;
			radio_req_s6_unlock();	// the radio core takes its channel only now: nothing was received behind the box
			ui_s6_ptt_sync();
		} else {
			pin_reset();
			ui_s6_key_tone(BEEP_ERROR);
		}
	} else {
		ui_s6_dead_key(ev);
	}
	ui_dirty();
}

void ui_s6_boot_early(void)
{
	ui_s6_settings_colors();
	if (pin_start()) {	// the box first: the brand screen comes after the PIN
		s6_pin_draw(ui_theme_get() == UI_THEME_NIGHT, pin_places, 0, false);
		return;
	}
	boot_lines();
	boot_draw();
}

void ui_s6_boot_start(void)
{
	tune_read();
	boot_lines();
	boot = BOOT_NEW;	// its time runs from the next pass
	boot_tone = true;
	pin_start();		// with a PIN: the box until it is entered
	ui_dirty();
}

static bool boot_tick(void)
{
	uint32_t t = now - boot_at;

	switch (boot) {
	case BOOT_PIN:
		if (pin_new) {
			pin_new = false;
			pin_at = now;
		}
		if (pin_tone && now - pin_at >= PIN_TONE_MS) {	// late, so that it is heard (UV390 uiSplashScreen.c:206)
			pin_tone = false;
			if (!off_shown && !flat_shown)
				radio_req_beep(BEEP_ACCEPT);
		}
		if (((now - pin_at) / PIN_BLINK_MS & 1u) != (pin_blink ? 1u : 0u)) {
			pin_blink = !pin_blink;
			return true;
		}
		return false;
	case BOOT_NEW:
		boot = BOOT_BRAND;
		boot_at = now;
		return true;
	case BOOT_BRAND:
		if (boot_tone && t >= BOOT_TONE_MS) {
			boot_tone = false;
			if (!off_shown && !flat_shown && !tune_silent) {	// silent once the radio is switching off
				radio_req_beep(BEEP_POWER_ON);
				tune_on = true;
				tune_at = now;
			}
		}
		if (t < BOOT_BRAND_MS)
			return false;
		ui_svc_boot_text(welcome[0], welcome[1]);
		if (welcome[0][strspn(welcome[0], " ")] != 0 || welcome[1][strspn(welcome[1], " ")] != 0 ||
		    codeplug_s6_picture(0, boot_raw)) {
			boot = BOOT_WELCOME;
			boot_at = now;
			return true;
		}
		boot = BOOT_BRAND_END;
		break;
	case BOOT_WELCOME:
		if (t < BOOT_WELCOME_MS)
			return false;
		boot = BOOT_WELCOME_END;
		break;
	case BOOT_BRAND_END:
	case BOOT_WELCOME_END:
		break;
	default:
		return false;
	}
	if (tune_plays())
		return false;		// the screen stays until the tune has ended
	boot = BOOT_NONE;
	return true;
}

// The UV390's menuPrivateCallClear
static void pc_clear(void)
{
	pc_state = PC_NONE;
	pc_last = 0;
	pc_target = false;
}

// The box goes, with the answer in pc_state already
static void pc_close(void)
{
	radio_req_s6_pc_alarm(false);
	ui_s6_ptt_sync();
	ui_dirty();
}

static void pc_accept(void)
{
	pc_state = PC_IN_CALL;
	vscan = false;			// a VFO scan ends on the caller's frequency
	pc_last = pc_id;
	pc_target = false;
	pc_at = now;
	radio_req_s6_answer(pc_id, pc_ts);	// for now: the channel's Contact is back with the next channel
	pc_close();
}

// Once a pass. True: the box came up. Not for a call its key mutes; one whose key is known a moment later opens it then
static bool pc_tick(const radio_view_t *v)
{
	const radio_dmr_call_t *c = &v->dmr.call;
	bool dmr = v->ch.mode == RADIO_MODE_DMR && mode_of(&v->ch) != S6_MODE_SPDR;
	uint8_t st = dmr ? v->dmr.state : RDMR_IDLE;

	if (pc_state == PC_ASK && !dmr) {	// the channel is another one (the knob with the keys locked, the CPS)
		pc_clear();
		pc_close();
	}
	if (pc_state == PC_DECLINED && st != RDMR_RX && st != RDMR_RX_OTHER)
		pc_clear();		// asked again at the caller's next call
	if (pc_state == PC_IN_CALL) {
		if (dmr && v->dmr.target_manual && v->dmr.target_private && v->dmr.target_id == pc_last)
			pc_target = true;
		else if (pc_target || now - pc_at > 1000u)
			pc_clear();	// another channel or another talk target (or the radio core did not take ours)
	}
	if (pc_state == PC_ASK && pc_ts == 0 && st == RDMR_RX && c->src == pc_id && v->dmr.rmo)
		pc_ts = v->dmr.rx_ts;	// the call's first bursts may not tell it
	if (pc_state != PC_NONE || ui_s6_settings()->private_calls == 0 || boot != BOOT_NONE || v->state == RS_TX ||
	    !dmr || !radio_dmr_heard(&v->dmr) || !c->to_us || c->src < PC_MIN_ID || c->src == pc_last ||
	    (v->dmr.target_private && v->dmr.target_id == c->src))
		return false;
	pc_state = PC_ASK;
	pc_id = c->src;
	pc_ts = v->dmr.rmo ? v->dmr.rx_ts : 0;
	if (!ui_s6_caller(pc_id, v->dmr.alias, pc_name)) {
		sbuf_t b;

		sb_init(&b, pc_name, sizeof(pc_name));
		sb_str(&b, "ID:");
		sb_u32(&b, pc_id, 1);
	}
	about = false;
	vol_shown = false;
	radio_req_s6_pc_alarm(true);
	ui_s6_ptt_sync();	// PTT is the box's while it is up
	ui_s6_light_for_call(v);
	return true;
}

// A scan runs: no key's tone
static bool scans(const radio_view_t *v)
{
	return v->s6scan.run || (v->scan != 0 && v->scan != 3);	// 3: dual watch
}

// The refused PTT's tone was asked for by the screens, and it goes on until the radio core gets PTT's release. PTT let go
// before the press came here: the core had that release before the tone, so it gets it again
static void deny_let_go(void)
{
	if (!input_down(ACT_PTT))
		radio_req_ptt(false);
}

// A key while the box is up. PTT: with Private Calls "PTT" it says Yes and the over goes to the caller; with "On"
// it is refused (UV390 applicationMain.c:1132-1141). The monitor button stays the radio's
static bool pc_key(const input_event_t *ev)
{
	if (ev->action == ACT_MONITOR || ev->action == ACT_TONE_BURST)
		return false;
	if (ev->action == ACT_PTT) {
		if (ev->gesture == GESTURE_DOWN && ui_s6_settings()->private_calls == 2u) {
			pc_accept();		// the talk target first, then the key-up
			radio_req_ptt(true);
			if (!input_down(ACT_PTT))	// let go before this ran: the radio core had that release already
				radio_req_ptt(false);
		} else if (ev->gesture == GESTURE_DOWN) {
			ui_s6_tone(BEEP_TX_DENY);	// refused, with the tone every refused PTT has
			deny_let_go();
		}
		return true;
	}
	if (ui_st.locked)
		return false;		// the keys are locked: the lock's own handling
	if (ev->gesture != GESTURE_PRESS || (ev->action != ACT_SELECT && ev->action != ACT_BACK)) {
		ui_s6_dead_key(ev);
		return true;
	}
	if (ev->action == ACT_SELECT) {
		pc_accept();
	} else {
		pc_state = PC_DECLINED;
		pc_last = 0;
		pc_close();
	}
	if (seen == NULL || !scans(seen))
		ui_s6_key_tone(BEEP_KEY);	// after the "PC" tone has ended (pc_close)
	return true;
}

// PTT is down and the radio sends or refuses to: the over's card is up and no key does anything
static bool sending(const radio_view_t *v)
{
	return v->state == RS_TX || v->state == RS_TX_DENIED;
}

// Which screen is up. A key held while it changes gives no more tones, not at its release either: the UV390 resets its
// keyboard with every screen (menuSystem.c)
static uint16_t screen_id(void)
{
	return (uint16_t)((boot != BOOT_NONE) | cps_up << 1 | (pc_state == PC_ASK) << 2 | ui_st.locked << 3 | about << 4 |
		ui_s6_menu_is_open() << 5 | ui_s6_contacts_is_open() << 6 | ui_s6_location_is_open() << 7 | ui_s6_heard_is_open() << 8 |
		(seen != NULL && seen->vfo) << 9);
}

// Before anything takes the key
static void key_note(const input_event_t *ev)
{
	if (ev->action == ACT_PTT || ev->action == ACT_S6_SIDE_1 || ev->action == ACT_S6_SIDE_2)
		return;
	if (ev->gesture == GESTURE_LONG) {	// a key that is no raw edge has no GESTURE_DOWN: its hold starts here
		key_screen = screen_id();
		silent_up = false;
	} else if ((ev->gesture == GESTURE_UP || ev->gesture == GESTURE_REPEAT) && screen_id() != key_screen) {
		silent_up = true;
	}
}

// The tone of a key the screen gave none of its own, as the UV390 gives it to every key on every screen (applicationMain.c
// keyBeepHandler): the long tone when a long press begins, then the key tone at each repeat and when it is let go; a
// short press has the key tone. The side buttons, PTT and the monitor button are no keys. None while a scan runs or the
// radio sends
static void plain_tone(const input_event_t *ev)
{
	if (ev->action == ACT_PTT || ev->action == ACT_MONITOR || ev->action == ACT_TONE_BURST || ev->action == ACT_S6_SIDE_1 ||
	    ev->action == ACT_S6_SIDE_2 || (seen != NULL && (scans(seen) || sending(seen))))
		return;
	if (silent_up && ev->action != ACT_ENC_STEP && ev->gesture != GESTURE_PRESS)
		return;
	if (ev->gesture == GESTURE_LONG)
		ui_s6_key_tone(BEEP_LONG);
	else if (ev->gesture == GESTURE_UP ? ev->value == 1 : ev->gesture != GESTURE_DOWN || ev->action == ACT_ENC_STEP)
		ui_s6_key_tone(BEEP_KEY);
}

// A menu, a list or a page over the home screen
static bool over_home(void)
{
	return about || ui_s6_menu_is_open() || ui_s6_contacts_is_open() || ui_s6_location_is_open() || ui_s6_heard_is_open();
}

// What is over the home screen is out of sight while the radio sends, and takes no key; the same page and line are back
// after the over (the UV390's TX screen lies over its menus). Nor does it take one on a locked radio
static bool aside(void)
{
	return ui_st.locked || (seen != NULL && sending(seen));
}

bool ui_s6_light_key(const input_event_t *ev)
{
	uint8_t press, hold;

	if (ev->action == ACT_ENC_STEP)
		return ui_s6_settings()->light_mode != 3u;	// Buttons: the keys, the side buttons and PTT, not the knob
	switch (ev->action) {
	case ACT_S6_SIDE_1:
		press = table[S6_SLOT_SIDE1_SHORT];
		hold = table[S6_SLOT_SIDE1_LONG];
		break;
	case ACT_S6_SIDE_2:
		press = table[S6_SLOT_SIDE2_SHORT];
		hold = table[S6_SLOT_SIDE2_LONG];
		break;
	case ACT_QUICK:
	case ACT_CONTEXT:
		press = S6_FN_NONE;
		hold = table[ev->action == ACT_QUICK ? S6_SLOT_STAR_LONG : S6_SLOT_HASH_LONG];
		break;
	default:
		return true;
	}
	if (press != S6_FN_BACKLIGHT && hold != S6_FN_BACKLIGHT)
		return true;
	// Only what the button does otherwise lights it: the press that switches the light does not
	return (ev->gesture == GESTURE_PRESS && press != S6_FN_BACKLIGHT) || (ev->gesture == GESTURE_LONG && hold != S6_FN_BACKLIGHT);
}

bool ui_s6_no_auto_lock(void)
{
	return boot != BOOT_NONE || pc_state == PC_ASK || over_home();
}

// A side button let go: Monitor ends, and what the button's knob changed is saved. Before any screen takes the key: a
// Quick Key opens a screen while the button is still down, and the squelch would stay open
static void side_released(void)
{
#if CONFIG_S6_SCAN
	if (scan_pending && scan_pend.id == S6_CMD_MONITOR)
		scan_pending = false;	// it still waits for the scan: it must not start after the release
#endif
	if (monitor) {
		monitor = false;
		radio_req_monitor_held_up();
	}
	if (cps_up)
		stepped.due = stepped.open;	// after the session, if the CPS wrote nothing
	else
		saved();
}

static bool quick_refused(const input_event_t *ev)
{
	if (!ui_s6_quick_held(ev))
		return false;
	silent_up = true;		// the refusal is its only tone
	return true;
}

// The press that runs Backlight: it works all the time, so also in the menus, with the keypad
// locked (no lock message), in a CPS session and while the radio sends (PTT Latch goes on). While FM goes out Side
// Button 2 is the 1750 Hz tone
static bool light_button(const input_event_t *ev)
{
	if (boot != BOOT_NONE && boot != BOOT_PIN)
		return false;		// the brand screen: any key skips it
	if (ev->action == ACT_S6_SIDE_2 && seen != NULL && seen->state == RS_TX && seen->ch.mode == RADIO_MODE_FM)
		return false;
	if (ev->action == ACT_S6_SIDE_1 || ev->action == ACT_S6_SIDE_2)
		return s6_keys_side(table, ev).id == S6_CMD_BACKLIGHT;
	return (ev->action == ACT_QUICK || ev->action == ACT_CONTEXT) && ev->gesture == GESTURE_LONG && ev->with == 0 &&
	       table[ev->action == ACT_QUICK ? S6_SLOT_STAR_LONG : S6_SLOT_HASH_LONG] == S6_FN_BACKLIGHT;
}

// The 1750 Hz tone: Side Button 2 held while FM goes out, also one that was down before PTT (UV390 uiTxScreen.c,
// handleEvent). The radio core turns the microphone off meanwhile, and never starts to send for it
static void burst_tick(const radio_view_t *v)
{
	bool on = side2_down && input_down(ACT_S6_SIDE_2) && v->state == RS_TX && v->ch.mode == RADIO_MODE_FM;

	if (on != burst) {
		burst = on;
		radio_req_tone_burst(on, 0);
	}
}

static bool screen_key(const input_event_t *ev)
{
	if (ev->action == ACT_S6_SIDE_2 && (ev->gesture == GESTURE_DOWN || ev->gesture == GESTURE_UP))
		side2_down = ev->gesture == GESTURE_DOWN;
	if ((ev->action == ACT_S6_SIDE_1 || ev->action == ACT_S6_SIDE_2) && ev->gesture == GESTURE_UP)
		side_released();
	if (off_shown || flat_shown)
		return true;		// no key does anything now
	if (light_button(ev)) {
		ui_s6_light_switch(now);
		if (ev->action == ACT_S6_SIDE_1 || ev->action == ACT_S6_SIDE_2)
			return true;	// no tone: a side button is no key
		plain_tone(ev);
		toned = true;
		return true;
	}
	if (cps_up)
		return true;
	if (pc_state == PC_ASK)
		return pc_key(ev);
	// Back held on About or in Last Heard: the home screen, with the key tone, as from every menu (UV390
	// applicationMain.c, "Long press RED")
	if (boot == BOOT_NONE && ev->action == ACT_BACK && ev->gesture == GESTURE_LONG && seen != NULL && !aside() &&
	    (about || ui_s6_heard_is_open())) {
		about = false;
		ui_s6_heard_close();
		ui_s6_menu_leave(seen);
		ui_s6_list_tone(false);
		ui_dirty();
		return true;
	}
	if (boot == BOOT_NONE && about && !aside()) {
		// About: the brand screen until Menu or Back; PTT is the radio's
		if (ev->action == ACT_PTT || ev->action == ACT_MONITOR || ev->action == ACT_TONE_BURST)
			return false;
		if ((ev->action == ACT_SELECT || ev->action == ACT_BACK) && ev->gesture == GESTURE_PRESS) {
			about = false;
			ui_dirty();
		} else {
			ui_s6_dead_key(ev);
		}
		return true;
	}
	if (boot == BOOT_NONE)
		return over_home() && !aside() && (quick_refused(ev) || ui_s6_heard_key(ev) ||
			(seen != NULL && (ui_s6_location_key(seen, ev) || ui_s6_contacts_key(seen, ev) || ui_s6_menu_key(seen, ev))));
	if (boot == BOOT_PIN) {
		pin_key(ev);
		return true;		// no key does anything else before the PIN
	}
	if (ev->gesture == GESTURE_UP)
		return true;		// of a key that was down before the screen
	boot = BOOT_NONE;		// any key or button: the tone does not start any more, and one that plays stops
	if (!boot_tone)
		radio_req_beep_stop();
	boot_tone = false;
	tune_on = false;
	// PTT and the monitor button are the radio's already (the input layer): the rest of the UI hears of them too
	return ev->action != ACT_PTT && ev->action != ACT_MONITOR && ev->action != ACT_TONE_BURST;
}

bool ui_s6_screen_key(const input_event_t *ev)
{
	bool screen = !off_shown && !flat_shown && (cps_up || (pc_state == PC_ASK && !ui_st.locked) || boot == BOOT_PIN ||
		(boot == BOOT_NONE && over_home() && !aside())), took;

	key_note(ev);
	toned = false;
	took = screen_key(ev);
	if (screen && took && !toned)
		plain_tone(ev);
	return took;
}

bool ui_s6_screen_draw(void)
{
	bool night = ui_theme_get() == UI_THEME_NIGHT;

	if (flat_shown) {
		s6_low_battery_draw(night);
	} else if (off_shown) {
		s6_power_down_draw(night);
	} else if (cps_up && cps_shown != 0) {
		s6_cps_draw(night, cps_lines, cps_count);
	} else if (pc_state == PC_ASK) {
		s6_private_draw(night, pc_name);
	} else if (boot == BOOT_PIN) {
		s6_pin_draw(night, pin_places, pin_typed < pin_len ? (int8_t)pin_typed : -1, pin_blink);
	} else if (boot == BOOT_WELCOME || boot == BOOT_WELCOME_END) {
		// The codeplug's Welcome Picture, if it has one, in the text's place
		if (!codeplug_s6_picture(0, boot_raw)) {
			s6_welcome_draw(night, welcome[0], welcome[1]);
		} else {
			s6_picture_draw(night, 0, boot_raw);
			for (uint8_t band = 1; band < 8 && codeplug_s6_picture(band, boot_raw); band++)
				s6_picture_draw(night, band, boot_raw);
		}
	} else if (boot != BOOT_NONE) {
		boot_draw();
	} else if (seen != NULL && (no_rpt || sending(seen))) {
		return false;		// the over's card, on the home screen
	} else if (about) {
		boot_draw();
	} else {
		if (!ui_s6_heard_draw() && !ui_s6_location_draw() && !ui_s6_contacts_draw() && !ui_s6_menu_draw())
			return false;
		ui_s6_volume_draw();	// the volume indicator over Last Heard and the menu too
	}
	return true;
}

void ui_s6_about_open(void)
{
	about = true;
	ui_dirty();
}

void ui_s6_volume(int8_t level)
{
	bool first = vol < 0;

	if (level < 0 || level == vol)
		return;
	vol = level > S6_VOLUME_MAX ? S6_VOLUME_MAX : level;
	// Not at power-on, not over "Powering Down", and never with the indicator hidden in the CPS (UV390
	// applicationMain.c:313-314)
	if (first || boot != BOOT_NONE || off_shown || flat_shown || ui_s6_settings()->volume_hidden)
		return;
	vol_shown = true;
	bar_squelch = false;
	vol_until = now + VOLUME_MS;
	ui_s6_wake();
	ui_dirty();
}

// The squelch after a step, on the same bar for the same second (UV390 uiNotification.c NOTIFICATION_TYPE_SQUELCH)
static void squelch_bar(int level)
{
	vol_shown = bar_squelch = true;
	bar_level = (uint8_t)((level - RADIO_SQUELCH_MIN) * S6_VOLUME_MAX / (RADIO_SQUELCH_MAX - RADIO_SQUELCH_MIN));
	vol_until = now + VOLUME_MS;
	ui_dirty();
}

void ui_s6_volume_draw(void)
{
	if (vol_shown && !vol_drawn)
		s6_volume_draw(ui_theme_get() == UI_THEME_NIGHT, ui_s6_settings()->volume_mono, bar_squelch ? "Squelch" : "Volume",
			bar_squelch ? bar_level : (uint8_t)vol);
	vol_drawn = false;
}

bool ui_s6_ptt_blocked(void)
{
	return off_shown || flat_shown || apo_off || pin_wait || cps_up || pc_state == PC_ASK;
}

bool ui_s6_apo(const radio_view_t *v, uint32_t now_ms, uint32_t last_key_ms)
{
	const s6_settings_t *s = ui_s6_settings();
	uint32_t limit = s->apo * 30u * 60000u, idle;
	bool heard = v->ch.mode == RADIO_MODE_DMR ? v->dmr.state == RDMR_RX : v->state == RS_RX, note_now;

	if (apo_off)
		return true;
	if (v->state == RS_TX || v->scan != 0 || v->s6scan.on || cps_up || (s->apo_rf && heard))
		apo_use = now_ms;
	idle = now_ms - last_key_ms < now_ms - apo_use ? now_ms - last_key_ms : now_ms - apo_use;
	note_now = limit != 0 && idle + 60000u >= limit;
	if (note_now != apo_note) {
		apo_note = note_now;
		if (note_now)
			radio_req_beep(BEEP_AUTO_OFF);
		ui_dirty();
	}
	if (limit != 0 && idle >= limit) {
		apo_off = true;
		ui_s6_ptt_sync();
	}
	return apo_off;
}

void ui_s6_apo_again(uint32_t now_ms)
{
	apo_off = apo_note = false;
	apo_use = now_ms;
	ui_s6_ptt_sync();
	ui_dirty();
}

void ui_s6_note_over(void)
{
	if (apo_note && !off_shown && !flat_shown)
		s6_note_draw(ui_theme_get() == UI_THEME_NIGHT, "Auto Power Off");
}

s6_off_t ui_s6_power_down(bool switch_on, uint32_t now_ms)
{
	if (!off_shown) {
		off_at = now_ms;
		off_shown = true;
		ui_svc_ptt_block(true);		// at once, not a UI pass later: no PTT press starts a transmission now
		radio_req_beep_stop();		// and silent: a tone that plays ends
		return S6_OFF_WAIT;
	}
	if (switch_on && battery_mv > S6_OFF_CANCEL_MV) {
		off_shown = false;	// turned back on in time: nothing happened (the UI task gives PTT back)
		return S6_OFF_CANCEL;
	}
	return now_ms - off_at > POWER_DOWN_MS ? S6_OFF_GO : S6_OFF_WAIT;
}

bool ui_s6_flat(void)
{
	return flat_shown;
}

void ui_s6_low_battery(void)
{
	if (flat_shown)
		return;
	flat_shown = true;
	ui_svc_ptt_block(true);
	radio_req_beep_stop();
}

// --- What the keys do ---

static void say(const char *s)
{
	note_deny = false;
	note = s;
	note_until = now + NOTE_MS;
	ui_dirty();
}

// The UV390's notes of a second: its side buttons, Auto Lock
static void say_short(const char *s)
{
	say(s);
	note_until = now + 1000;
}

// The text of a refused PTT goes with PTT, after a quick tap with its tone, which is 450 ms at least (the
// UV390's S6_PTT_DENY_MIN_MS). Gone when the radio sends. "No Repeater" is not PTT's: it comes when the last try to wake the
// repeater is over, and goes with its tone (8 x 60 ms), PTT held or not
static void refusal_stays(const radio_view_t *v)
{
	uint8_t why = v->state == RS_TX_DENIED ? v->tx_deny : (uint8_t)TXDENY_NONE;

	if (no_rpt_read && v->no_repeater != no_rpt_seen) {
		no_rpt = true;
		no_rpt_until = now + 500;
		note = NULL;
		ui_dirty();
	} else if (no_rpt && (v->state == RS_TX || (int32_t)(now - no_rpt_until) >= 0)) {
		no_rpt = false;
		ui_dirty();
	}
	no_rpt_read = true;
	no_rpt_seen = v->no_repeater;
	if (why != deny_seen && why != TXDENY_NONE && refusal(&v->ch, why) != NULL && refusal(&v->ch, why)[0] != 0) {
		say(refusal(&v->ch, why));
		note_until = now + (why == TXDENY_TIMEOUT ? 500 : 450);
		note_deny = true;
	} else if ((note_deny || note == unlocked_note) && v->state == RS_TX) {
		note = NULL;
	}
	deny_seen = why;
}

// The keys are free again: by the hold and by a side button, the UV390's word for a second and no tone (uiLockScreen.c)
static void unlocked(void)
{
	ui_s6_lock(false);
	say_short(unlocked_note);
}

void ui_s6_auto_locked(void)
{
	say_short("Auto Lock");
}

// The UV390's note when the look changed: one second, and the light on
static void say_night(void)
{
	say(ui_theme_get() == UI_THEME_NIGHT ? "Night theme" : "Day theme");
	note_until = now + 1000;
	ui_s6_wake();
}

static void not_saved(void)
{
	if (off_shown || flat_shown || apo_off)
		return;			// the switch-off is silent
	beep(BEEP_ERROR);
	say("Not saved");
}

static void saved(void)
{
	if (!stepped.open)
		return;
	stepped.due = ui_s6_channel_waits() || storage_job_busy();	// another save first: again from tick()
	if (stepped.due)
		return;
	if (!ui_svc_save_steps(stepped.ch, stepped.has, stepped.power, stepped.squelch))
		not_saved();
	stepped.open = false;
}

// The value the next step starts from
static uint8_t step_from(const radio_view_t *v, uint8_t which)
{
	bool power = which == RADIO_TEMP_POWER;

	if (!v->vfo && stepped.ch == v->channel_number && (stepped.has & which) != 0)
		return power ? stepped.power : stepped.squelch;
	return power ? v->power : v->squelch;
}

static void step_keep(const radio_view_t *v, uint16_t which, uint8_t value)
{
	if (v->vfo)
		return;			// the VFO keeps its own at once
	if (stepped.ch != v->channel_number) {
		saved();		// the channel before
		if (stepped.open)
			not_saved();
		memset(&stepped, 0, sizeof(stepped));
		stepped.ch = v->channel_number;
	}
	if (which == RADIO_TEMP_POWER)
		stepped.power = value;
	else if (which == RADIO_TEMP_SQUELCH)
		stepped.squelch = value;
	else
		stepped.has &= (uint16_t)~(UI_STEP_TALK_ON | UI_STEP_TALK_OFF);	// Talkaround: the later press counts
	stepped.has |= which;
	stepped.open = true;
}

// Once a pass
static void steps_tick(const radio_view_t *v)
{
	if (stepped.due)
		saved();
	if (stepped.ch != 0 && !stepped.open && !storage_job_busy() && (v->vfo || stepped.ch != v->channel_number ||
	    (step_from(v, RADIO_TEMP_POWER) == v->power && step_from(v, RADIO_TEMP_SQUELCH) == v->squelch)))
		stepped.ch = stepped.has = 0;	// the radio has read it
}

void ui_s6_steps_into(uint16_t n, channel_t *c)
{
	if (n == stepped.ch && (stepped.has & RADIO_TEMP_POWER) != 0)
		c->power = stepped.power;
	if (n == stepped.ch && (stepped.has & (UI_STEP_TALK_ON | UI_STEP_TALK_OFF)) != 0)
		c->talkaround = (stepped.has & UI_STEP_TALK_ON) != 0;
}

bool ui_s6_saves_wait(void)
{
	return !cps_up && (stepped.open || ui_s6_menu_unsaved() || ui_s6_quick_unsaved());
}

static void times(int8_t steps, void (*step)(int8_t))
{
	for (int i = steps < 0 ? -steps : steps; i > 0; i--)
		step(steps > 0 ? 1 : -1);
}

// The key's tone is the first line's: the first channel or zone, time slot 1, back from the VFO (the UV390's
// MENU_STATUS_FORCE_FIRST)
static bool key_first;

static void step_channel(const radio_view_t *v, int8_t steps)
{
	int n = v->zone_size;

	key_first = !v->vfo && n > 1 && ((v->zone_pos + steps) % n + n) % n == 0;
	times(steps, radio_req_channel_step);
}

static void step_zone(const radio_view_t *v, int dir)
{
	int n = codeplug_zone_count(), to = n < 2 ? 0 : ((v->zone_index + dir) % n + n) % n;

	key_first = to == 0;		// with one zone too: it stays there, as on the UV390
	if (n > 1)
		radio_req_zone((uint16_t)to);
}

// One S6 power name up or down, and no further than the ends
static void step_power(const radio_view_t *v, int dir)
{
	int from = step_from(v, RADIO_TEMP_POWER);
	bool down = dir < 0;

	for (; dir > 0 && from + dir >= board.power_count; dir--)
		;
	for (; dir < 0 && from + dir < 0; dir++)
		;
	for (int i = dir < 0 ? -dir : dir; i > 0; i--)
		radio_req_power(dir > 0 ? 1 : -1);
	if (dir != 0)
		step_keep(v, RADIO_TEMP_POWER, (uint8_t)(from + dir));
	key_first = down && from + dir == 0;	// down to the lowest, or at it already
}

static void squelch_by(const radio_view_t *v, int dir)
{
	int s = step_from(v, RADIO_TEMP_SQUELCH) + (dir > 0 ? 1 : -1);

	s = s < RADIO_SQUELCH_MIN ? RADIO_SQUELCH_MIN : s > RADIO_SQUELCH_MAX ? RADIO_SQUELCH_MAX : s;
	radio_req_squelch(dir > 0 ? 1 : -1);
	step_keep(v, RADIO_TEMP_SQUELCH, (uint8_t)s);
	squelch_bar(s);
}

static void step_squelch(const radio_view_t *v, int dir)
{
	if (v->ch.mode != RADIO_MODE_FM) {
		ui_s6_key_tone(BEEP_ERROR);
		return;
	}
	squelch_by(v, dir);
}

static uint32_t limit_hz(uint8_t from)
{
	uint32_t n = 0;

	for (uint8_t i = 0; i < 6; i++)
		n = n * 10u + (uint32_t)(lim[from + i] - '0');
	return n * 1000u;
}

bool ui_s6_scan_set(const radio_view_t *v, bool on)
{
	uint32_t lo, hi;

	if (!v->vfo)
		return ui_svc_scan(on);
	lim_n = 0;
	vscan = on;
	vscan_vfo = v->vfo_index;
	if (!on) {
		radio_req_scan(RSCAN_STOP);
		return true;
	}
	ui_s6_settings_vfo_limits(v->vfo_index, &lo, &hi);
	if (!board_in_band(lo, false) || !board_in_band(hi, false) || hi <= lo) {
		// None yet: the frequency shown and 1 MHz above it, inside its band
		lo = v->ch.rx_hz;
		hi = lo + 1000000u;
		if (!board_in_band(hi, false)) {
			for (hi = lo; board_in_band(hi + v->vfo_step_hz, false) && hi < lo + 1000000u;)
				hi += v->vfo_step_hz;
			if (hi == lo)
				lo -= 1000000u;		// at the band's end: the last 1 MHz of it
		}
		ui_s6_settings_vfo_limits_set(v->vfo_index, lo, hi);
	}
	radio_req_scan_vfo(lo, hi);
	return true;
}

// The sixth digit of a limit: the frequency must be one the radio can tune, else the digit is not taken. With the twelfth
// both are kept, the lower one first and at least a step apart
static void limit_digit(const radio_view_t *v, int d)
{
	if (d == 0 && lim_n % 6u == 0) {	// a frequency begins with 1 to 9
		beep(BEEP_ERROR);
		return;
	}
	lim[lim_n++] = (char)('0' + d);
	if (lim_n % 6u != 0)
		return;
	uint32_t lo = limit_hz(0), hi = lim_n == 12 ? limit_hz(6) : lo;

	if (lo > hi) {
		uint32_t t = lo;

		lo = hi;
		hi = t;
	}
	if (lim_n == 12 && hi - lo < v->vfo_step_hz)
		hi = lo + v->vfo_step_hz;
	if (!board_in_band(lo, false) || !board_in_band(hi, false)) {
		lim_n--;
		beep(BEEP_ERROR);
	} else if (lim_n == 12) {
		lim_n = 0;
		ui_s6_settings_vfo_limits_set(v->vfo_index, lo, hi);
		beep(BEEP_ACCEPT);
	}
}

// Menu: the limit that is begun gets zeros at its end
static void limit_fill(const radio_view_t *v)
{
	if (lim_n % 6u == 0) {
		beep(BEEP_ERROR);
		return;
	}
	while (lim_n % 6u != 5u)
		lim[lim_n++] = '0';
	limit_digit(v, 0);
}

// A key while the VFO scan runs. Down turns the direction, Up and the knob go on, * leaves out the frequency it stopped
// on; any other key stops it and does nothing else. Back leaves the VFO as well
static void vscan_key(const input_event_t *ev)
{
	uint8_t a = ev->action, g = ev->gesture;
	bool stopped = seen->scan_phase == 2 || seen->scan_phase == 3;	// on a signal, or just after it (scan_phase_t)

	if (a == ACT_ENC_STEP ? ev->value == 0 : g != GESTURE_PRESS && g != GESTURE_LONG)
		return;
	silent_up = g == GESTURE_LONG;
	toned = true;			// no tone of a key while it goes on
	if (ev->with == 0 && a == ACT_NAV_DOWN) {
		radio_req_scan(RSCAN_S6_TURN);
	} else if (ev->with == 0 && (a == ACT_NAV_UP || a == ACT_ENC_STEP)) {
		radio_req_scan(RSCAN_S6_GO_ON);
	} else if (ev->with == 0 && a == ACT_QUICK && stopped) {
		radio_req_scan(RSCAN_NUISANCE);
	} else {
		radio_req_scan(RSCAN_STOP);
		ui_st.scanning = false;
		ui_s6_key_tone(BEEP_KEY);
		if (ev->with == 0 && a == ACT_BACK)
			ui_s6_vfo_key();
	}
}

static bool own_spdr(const radio_view_t *v)
{
	return own_mode(v) == S6_MODE_SPDR;
}

static void digit(const radio_view_t *v, int d)
{
	if (v->vfo && vscan) {
		limit_digit(v, d);
		return;
	}
	if (v->vfo && d == 0 && !ui_st.entry) {
		beep(BEEP_ERROR);	// the first digit is 1 to 9
		return;
	}
	if (v->vfo) {
		// All 8: at once. A digit no band can go on with is not taken
		if (!ui_s6_entry_digit((char)('0' + d)))
			beep(BEEP_ERROR);
		else if (ui_st.entry_len == UI_ENTRY_MAX)
			beep(ui_s6_entry_commit() ? BEEP_ACCEPT : BEEP_ERROR);
		return;
	}
	unsigned n = number * 10u + (unsigned)d;

	if (n > v->zone_size) {		// past the end of the zone: the number is typed anew
		n = 0;
		beep(BEEP_ERROR);
	}
	number = (uint16_t)n;
}

static void green(const radio_view_t *v)
{
	if (lim_n != 0) {
		limit_fill(v);
	} else if (ui_st.entry) {
		if (!ui_s6_entry_commit())
			beep(BEEP_ERROR);
	} else if (number != 0) {
		radio_req_zone_pos((uint16_t)(number - 1u));
		number = 0;			// the key's own tone, as on the UV390
	} else {
		ui_s6_menu_open(v);	// the radio's one menu (ui_s6_menu.c); RadioFoundry's is not entered in this build
		ui_s6_list_tone(ui_s6_menu_on_first());
	}
}

static void star(const radio_view_t *v)
{
#if CONFIG_S6_SCAN
	// On a channel that shows SKIP: back into the scan. Out of the list of channels left out, and its Zone Skip
	// cleared in its record (the UV390's s6TakeBackShownChannel)
	if (!v->vfo && (v->ch.scan_skip || v->s6scan.skip)) {
		radio_req_scan(RSCAN_S6_TAKE_BACK);
		if (v->ch.scan_skip && !ui_s6_channel_unskip(v->channel_number))
			not_saved();
		return;
	}
#endif
	if (v->ch.mode == RADIO_MODE_DMR) {
		uint8_t to = (v->dmr.ts ? v->dmr.ts : v->ch.timeslot) == 1 ? 2 : 1;

		key_first = ui_svc_dmr_timeslot(to) && to == 1;
	} else {
		bool wide = v->ch.bw != RADIO_BW_25K;

		radio_req_bandwidth(wide ? RADIO_BW_25K : RADIO_BW_12K5);
		if (wide)
			ui_s6_key_tone(BEEP_TOGGLE_ON);	// 25 kHz on; back to 12.5 kHz is the key's click
	}
}

#if CONFIG_S6_SCAN
// A key while Scan is on (the UV390's s6ScanKey). True: the scan used it, or it waits until the receiver is back on
// the selected channel (scan_tick runs it then)
static bool scan_key(const radio_view_t *v, s6_cmd_t c)
{
	if (!v->s6scan.on || v->vfo || c.id == S6_CMD_SCAN)
		return false;
	if (!v->s6scan.run) {
		radio_req_scan(RSCAN_S6_KEY);	// it waits: 2 s from the last key
		return false;
	}
	if (c.id == S6_CMD_CHANNEL) {
		played = true;			// no key's tone while the scan goes on
		return false;			// another selected channel (the radio core)
	}
	if (c.id == S6_CMD_MONITOR) {	// only while the scan is stopped, and on the channel it stopped on
		if (v->s6scan.call)
			return false;
		ui_s6_key_tone(BEEP_ERROR);
		return true;
	}
	if (c.id == S6_CMD_STAR && v->s6scan.call) {
		radio_req_scan(RSCAN_NUISANCE);	// leaves the channel out; refused with the tone on the selected or P1 one
		played = true;
		return true;
	}
	if (c.id == S6_CMD_SQUELCH) {
		// Long Press Up / Down as Squelch: the squelch of the channel shown, and the receiver stays there 2 s
		const channel_t *shown = scan_shown(v);

		if ((shown != NULL ? shown : &v->ch)->mode != RADIO_MODE_FM) {
			ui_s6_key_tone(BEEP_ERROR);
		} else {
			radio_req_scan(RSCAN_S6_STAY);
			squelch_by(v, c.arg);
			played = true;
		}
		return true;
	}
	radio_req_scan(RSCAN_S6_KEY);
	scan_pend = c;
	scan_pending = true;
	scan_pend_at = now;
	return true;
}
#endif

static void run(const radio_view_t *v, s6_cmd_t c, bool side)
{
	bool typing = number != 0 || ui_st.entry || lim_n != 0;

	if (c.id == S6_CMD_SQUELCH && v->vfo && (ui_st.entry || lim_n != 0) && c.arg < 0)
		c.id = S6_CMD_FREQUENCY;	// Down held while a frequency is typed: goes on deleting
#if CONFIG_S6_SCAN
	if (scan_key(v, c))
		return;
#endif

	if (note_deny)
		note = NULL;		// a refused PTT's text ends with the next key
	no_rpt = false;
	if (c.id != S6_CMD_DIGIT && c.id != S6_CMD_GREEN && c.id != S6_CMD_RED && c.id != S6_CMD_CLICK && c.id != S6_CMD_ERROR &&
	    !(c.id == S6_CMD_FREQUENCY && c.arg < 0)) {
		number = 0;		// any other key that does something drops what was being typed
		lim_n = 0;
		if (ui_st.entry)
			ui_s6_entry_cancel();
	}
	switch (c.id) {
	case S6_CMD_DIGIT:
		digit(v, c.arg);
		break;
	case S6_CMD_GREEN:
		green(v);
		break;
	case S6_CMD_RED:
		number = 0;
		lim_n = 0;
		if (ui_st.entry)
			ui_s6_entry_cancel();
		else if (v->vfo && !typing) {
			key_first = true;
			ui_s6_vfo_key();
		}
		break;
	case S6_CMD_STAR:
		star(v);
		break;
	case S6_CMD_CHANNEL:
		step_channel(v, c.arg);
		break;
	case S6_CMD_FREQUENCY:
		if (lim_n != 0 && c.arg < 0)
			lim_n--;
		else if (ui_st.entry)
			ui_s6_entry_back();	// Down deletes the last digit
		else
			times(c.arg, radio_req_vfo_step);
		break;
	case S6_CMD_ZONE:
		step_zone(v, c.arg);
		break;
	case S6_CMD_POWER:
		step_power(v, c.arg);
		break;
	case S6_CMD_SQUELCH:
		step_squelch(v, c.arg);
		break;
	case S6_CMD_TG_BACK:
		radio_req_reply_cancel();
		ui_svc_talk_to(0, false, UI_TALK_DEFAULT);
		break;
	case S6_CMD_DAY_NIGHT: {
		ui_s6_settings_night(ui_theme_get() != UI_THEME_NIGHT);	// kept in the settings record, with its brightness
		say_night();
		break;
	}
	case S6_CMD_DAY:
		ui_s6_settings_day();
		say_night();
		break;
	case S6_CMD_DISPLAY:
		ui_s6_settings_mode();
		break;
	case S6_CMD_MONITOR:
		monitor = true;
		radio_req_monitor(true);
		break;
	case S6_CMD_SCAN:
		if (ui_s6_scan_set(v, !ui_st.scanning)) {
			// No tone of its own, as on the UV390; no key clicks while it scans, the one that started it neither
			ui_st.scanning = !ui_st.scanning;
			played = ui_st.scanning;
		} else {
			beep(BEEP_ERROR);
		}
		break;
	case S6_CMD_TALKAROUND:
		if (v->split_ok) {
			bool on = v->split != RADIO_SPLIT_TALKAROUND;

			radio_req_split(on ? RADIO_SPLIT_TALKAROUND : RADIO_SPLIT_OFF);
			step_keep(v, on ? UI_STEP_TALK_ON : UI_STEP_TALK_OFF, 0);	// the channel keeps it (s6TalkaroundSave)
			saved();
			say_short(on ? "Talkaround: On" : "Talkaround: Off");
		} else {
			say_short("Talkaround: N/A");
			beep(BEEP_ERROR);
		}
		break;
	case S6_CMD_LOCK:
		ui_s6_lock(true);
		lock_until = now + NOTE_MS;
		break;
	case S6_CMD_GPS:
		if (ui_svc_gps_power() == UI_GPS_POWER_NONE)
			beep(BEEP_ERROR);	// no receiver
		else if (ui_svc_setting_get(UI_SET_GPS) == 0) {
			ui_s6_settings_gps(true);
			say_short("GPS: On");
		} else {
			ui_s6_settings_gps(false);
			say_short("GPS: Off");
		}
		break;
	case S6_CMD_BACKLIGHT:		// * or # held (a side button's: screen_key)
		ui_s6_light_switch(now);
		break;
	case S6_CMD_VFO:
		ui_s6_vfo_key();
		break;
	case S6_CMD_QUICK:
		if (!ui_s6_quick_use(v, (uint8_t)c.arg))
			beep(BEEP_ERROR);
		break;
	case S6_CMD_QUICK_CLEAR:
		beep(ui_s6_quick_clear((uint8_t)c.arg) ? BEEP_QK_CLEARED : BEEP_ERROR);
		break;
	case S6_CMD_VFO_MODE:
		if (own_spdr(v)) {
			ui_s6_key_tone(BEEP_ERROR);	// a VFO that holds SPDR stays SPDR
		} else {
			key_first = v->ch.mode != RADIO_MODE_DMR;	// Digital: the first-line tone, as on the UV390
			radio_req_mode(v->ch.mode == RADIO_MODE_DMR ? RADIO_MODE_FM : RADIO_MODE_DMR);
		}
		break;
	case S6_CMD_CONTACTS:
		ui_s6_contacts_quick();
		key_first = true;
		break;
	case S6_CMD_CLICK:
		break;
	default:
		// A key's error tone is its key tone, so Key Beep Off silences it; a side button's is not (UV390
		// tytButtonsPressDoesNothing)
		if (side)
			beep(BEEP_ERROR);
		else
			ui_s6_key_tone(BEEP_ERROR);
		break;
	}
}

// The key's own click, unless what it did had a tone of its own. The channel knob is a key like the others, with a
// button held or not (the UV390's io/keyboard.c). The side buttons have none, as on the UV390, nor has the knob while
// a scan runs
static void click(const radio_view_t *v, const input_event_t *ev, s6_cmd_t c)
{
	bool knob = ev->action == ACT_ENC_STEP, repeat = ev->gesture == GESTURE_REPEAT;

	if (ev->gesture == GESTURE_LONG)
		silent_up = silent_up || c.id == S6_CMD_ERROR || c.id == S6_CMD_QUICK_CLEAR;
	if (played || (c.id == S6_CMD_NONE && !repeat) || ev->action == ACT_S6_SIDE_1 || ev->action == ACT_S6_SIDE_2 ||
	    ((knob || repeat) && scans(v)) || (repeat && silent_up))
		return;
	if (ev->gesture == GESTURE_LONG)
		ui_s6_key_tone(BEEP_LONG);
	else if (knob || repeat || ev->gesture == GESTURE_PRESS)
		ui_s6_list_tone(key_first && !(knob && c.id == S6_CMD_POWER));	// (the UV390's knob has no "lowest power" tone)
}

// The input layer kept a PTT press from the radio: the refused PTT's tone, for as long as PTT is held (its release
// always reaches the radio)
void ui_s6_ptt_locked(void)
{
	radio_req_beep(BEEP_TX_DENY);
	deny_let_go();
	lock_until = now + NOTE_MS;
	ui_dirty();
}

bool ui_s6_key(const radio_view_t *v, const input_event_t *ev, bool home)
{
	bool side = ev->action == ACT_S6_SIDE_1 || ev->action == ACT_S6_SIDE_2;

	buttons();
	// PTT Latch: any other key pressed while the latched over goes out ends it (UV390 applicationMain.c:938)
	if (v->state == RS_TX && ui_s6_settings()->ptt_latch && ev->gesture == GESTURE_PRESS && ev->action != ACT_PTT)
		radio_req_ptt_unlatch();
	if (ui_st.locked) {
		switch (s6_keys_locked(&unlock, ui_s6_settings()->knob_free, ev, input_long_ms(), now)) {
		case S6_LOCKED_SHOW:
			lock_until = now + NOTE_MS;
			break;
		case S6_LOCKED_CHANNEL:
			key_first = false;
			step_channel(v, ev->value);
			if (!scans(v))
				ui_s6_list_tone(key_first);
			break;
		default:
			break;
		}
		ui_dirty();
		return true;
	}
	// While it sends no key does anything, as on the UV390's TX screen; the key that ends a latched over does only that
	if (sending(v))
		return true;
	if (!home)
		return side;		// the side buttons have no function in the menus
	if (v->vfo && v->scan == 2 && !side) {
		vscan_key(ev);
		return true;
	}
	if (ev->gesture == GESTURE_UP) {
		s6_cmd_t c = s6_keys_home(table, v->vfo, ev);	// a long press that waited for the release

		if (c.id != S6_CMD_NONE)
			run(v, c, side);
		saved();
		plain_tone(ev);			// a long press has the key tone at its end
		return true;
	}
	s6_cmd_t c = s6_keys_home(table, v->vfo, ev);
	if (ui_st.entry && ev->gesture == GESTURE_LONG && (ev->action == ACT_NAV_UP || ev->action == ACT_NAV_DOWN) && c.id == S6_CMD_ERROR)
		c.id = S6_CMD_CLICK;	// while a frequency is typed: nothing, but no error
	if (ev->action == ACT_ENC_STEP) {	// only the Down key deletes a digit
		lim_n = 0;
		if (ui_st.entry)
			ui_s6_entry_cancel();
	}
	played = key_first = false;
	if (c.id != S6_CMD_NONE)
		run(v, c, side);
	click(v, ev, c);
	return true;
}

// The CPS session's state, once a pass. True: a session is open
static bool cps_new;
static bool cps_tick(void)
{
	bool open = ui_svc_cps_session();
	uint8_t n = open ? ui_svc_cps_screen(NULL, NULL) : 0;

	cps_new = false;
	if (open != cps_up) {
		static uint32_t before;

		cps_up = open;
		if (open) {
			before = codeplug_serial();
			// A key held to wipe the radio, to clear Last Heard or to unlock: its release is not seen in a
			// session, so the hold ends here. After the session the key counts from a new press
			ui_s6_menu_let_go();
			ui_s6_heard_let_go();
			unlock.held = false;
		} else if (before != codeplug_serial()) {	// the CPS wrote: nothing of the old codeplug is written over it
			ui_s6_heard_close();
			ui_s6_location_close();
			ui_s6_contacts_close();
			ui_s6_settings_drop();
			ui_s6_quick_drop();
			memset(&stepped, 0, sizeof(stepped));
		}
		if (pc_state == PC_ASK)
			radio_req_s6_pc_alarm(false);
		pc_clear();
		cps_shown = 0;
		vol_shown = false;
		note = NULL;
		ui_s6_ptt_sync();	// PTT presses are kept from the radio in a session, and given back after it
		cps_new = true;
	}
	if (open && n != cps_shown) {
		cps_shown = ui_svc_cps_screen(cps_lines, &cps_count);
		ui_s6_wake();		// the light on, as the UV390 does at every "show"
		cps_new = true;
	}
	return open;
}

// Kept out of ui_s6_tick's own frame: a waiting key's job runs from there (the UI task's stack is tight)
static __attribute__((noinline)) bool tick(const radio_view_t *v, uint32_t now_ms);

bool ui_s6_tick(const radio_view_t *v, uint32_t now_ms)
{
#if CONFIG_S6_SCAN
	// A key that waited for the scan to give the receiver back: its own job now, on the selected channel
	if (scan_pending && !v->s6scan.run && !ui_svc_cps_session()) {
		scan_pending = false;
		now = now_ms;
		run(v, scan_pend, false);
		ui_dirty();
	}
#endif
	return tick(v, now_ms);
}

static bool tick(const radio_view_t *v, uint32_t now_ms)
{
	bool draw = false;

	now = now_ms;
	seen = v;
	burst_tick(v);
	if (cps_tick()) {
		// Out of service: nothing of the codeplug is read, no menu time runs, nothing is saved; only the switch-off
		battery_mv = v->battery_mv;
		if (off_shown != off_drawn || flat_shown != flat_drawn) {
			off_drawn = off_shown;
			flat_drawn = flat_shown;
			draw = true;
		}
		return draw || cps_new;
	}
	draw = cps_new;
	buttons();
	if ((vscan || lim_n != 0) && (!v->vfo || v->vfo_index != vscan_vfo)) {
		vscan = false;
		lim_n = 0;
		draw = true;
	}
#if CONFIG_S6_SCAN
	// A menu or another screen up: the scan waits, as the UV390's does outside its channel screen
	bool up = ui_depth() != 0 || over_home();

	if (up != scan_busy && !v->s6_hold) {
		scan_busy = up;
		radio_req_scan(up ? RSCAN_S6_BUSY : RSCAN_S6_FREE);
	}
	// The user's Scan on / off into the settings record: Scan is as it was at the next power-on
	if (!scan_tog_read) {
		scan_tog_read = true;
		scan_tog = v->s6scan.toggles;
	}
	if (v->s6scan.toggles != scan_tog && !v->s6_hold && ui_s6_settings_scan(v->s6scan.on))
		scan_tog = v->s6scan.toggles;
	if (scan_pending && now - scan_pend_at >= SCAN_PEND_MS)
		scan_pending = false;	// the scan did not let go (an over): the key is dropped
	if (scan_dot != (v->s6scan.dot && (now / SCAN_DOT_MS & 1u) == 0))
		draw = true;		// the dot blinks
#endif
	if (ui_s6_settings_load())	// at power-on and after every codeplug write: the settings record in force
		draw = true;
	draw = boot_tick() || draw;
	if (off_shown || flat_shown || apo_off) {	// what is still to be saved, now: power_off() waits for it (app/s6_power.h)
		ui_s6_menu_save();
		saved();
	}
	if (sending(v)) {		// a key held to wipe the radio or to clear Last Heard counts no more
		ui_s6_menu_let_go();
		ui_s6_heard_let_go();
		if (!sent)
			ui_s6_menu_save();	// what an open menu changed is kept, as when an over still closed the menu
	} else if (sent) {
		ui_s6_menu_after_tx(v);
	}
	sent = sending(v);
	if (ui_st.locked && over_home()) {	// locked by something else than Auto Lock, which waits: what the menu changed is saved
		about = false;
		ui_s6_heard_close();
		ui_s6_location_close();
		ui_s6_contacts_close();
		ui_s6_menu_leave(v);
		draw = true;
	}
	if (ui_s6_menu_tick(now_ms))
		draw = true;
	ui_s6_quick_tick();
	steps_tick(v);
	if (ui_s6_menu_failed() || ui_s6_quick_failed())	// a menu value or the channel did not reach the flash
		not_saved();
	battery_mv = v->battery_mv;
	ui_s6_heard_feed(v, now_ms);
	if (ui_s6_location_tick(now_ms))
		draw = true;
	if (ui_s6_heard_tick(now_ms))
		draw = true;
	if (pc_tick(v))
		draw = true;
	if (off_shown != off_drawn || flat_shown != flat_drawn) {
		off_drawn = off_shown;
		flat_drawn = flat_shown;
		vol_shown = false;
		ui_s6_ptt_sync();	// PTT is the radio's again after a cancel
		draw = true;
	}
	// The knob as the radio core reads it, in percent, in the UV390's steps
	ui_s6_volume((int8_t)(v->volume_knob < 0 ? -1 : (v->volume_knob * S6_VOLUME_MAX + 50) / 100));
	if (vol_shown && (int32_t)(now - vol_until) >= 0) {
		vol_shown = false;
		draw = true;
	}
	if (v->ch.mode == RADIO_MODE_DMR && (v->dmr.state == RDMR_RX || v->dmr.state == RDMR_RX_OTHER))
		card_at = now;
	if (card_held && !card_stays(v))
		draw = true;		// 2.4 s after the last voice the CALL card goes
	refusal_stays(v);
	if (note != NULL && (int32_t)(now - note_until) >= 0) {
		note = NULL;
		draw = true;
	}
	if (lock_until != 0 && (int32_t)(now - lock_until) >= 0) {
		lock_until = 0;
		draw = true;
	}
	uint32_t held = s6_keys_unlock_held(&unlock, now);
	if (held != 0 && ui_st.locked) {
		draw = true;		// the bar fills
		if (held >= S6_UNLOCK_MS)
			unlocked();
	}
	if (!ui_st.locked)
		unlock.held = false;
	bool busy = v->state == RS_TX || v->state == RS_RX || (v->ch.mode == RADIO_MODE_DMR && v->dmr.state != RDMR_IDLE);
	noise_dbm = s6_noise_floor(&noise, v->ch.rx_hz, v->rssi_dbm, busy, now);
	int off = noise_dbm - noise_drawn;
	return draw || off >= 2 || off <= -2;
}
#endif
