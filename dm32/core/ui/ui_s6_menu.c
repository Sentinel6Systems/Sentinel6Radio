// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: the radio's one menu in the app (s6_menu.h has the pages and the rules; the UV390's menuMain.c). This file
 * fills the values from the radio, carries out what a key asks for and keeps what was changed:
 *   - Radio, Display and Location Setup: in the S6 settings record of the codeplug (0x604B), where the UV390 keeps
 *     them and the CPS reads them, and in the radio's own settings, which put them in force;
 *   - Channel Setup: the channel on the card, written when the page is left (a storage job);
 *   - Zone Setup: the zone names; Menu selects one and goes to the home screen;
 *   - Wipe Radio: the screen that asks (the UV390's menuAESKeys.c). Green held 5 s writes the Wipe mark and restarts
 *     the radio (app/s6_wipe.h); letting go starts again from 5, Back leaves.
 * The screen lies over everything else while open, as Last Heard does.
 */
#include "config.h"
#if CONFIG_S6_HOME && CONFIG_S6_KEYS
#include <string.h>
#include "board.h"
#include "app/s6_wipe.h"
#include "codeplug/codeplug.h"
#include "input/input.h"
#include "radio/beep.h"
#include "radio/mic_gain.h"
#include "radio/radio_bands.h"
#include "radio/tones.h"
#include "storage/storage.h"
#include "ui/fmt.h"
#include "ui/s6_home.h"
#include "ui/s6_menu.h"
#include "ui/s6_settings.h"
#include "ui/ui_nav.h"
#include "ui/ui_s6.h"
#include "position/s6_wmm.h"
#include "ui/ui_svc.h"

// The S6 settings record's bytes and bits: ui/s6_settings.h (the UV390's settings)
enum { MENU_NONE, MENU_PAGES, MENU_ZONES, MENU_WIPE };
static uint8_t mode, last_top, zone_focus;
static s6_menu_t menu;
static s6_menu_vals_t vals;
static bool scan_was;			// the Scan line when the menu was opened
static uint8_t rec[CODEPLUG_S6_SETTINGS_LEN];
static bool rec_dirty, rec_failed;
// The save: one job slot serves the whole radio (storage.c), so it may have to wait. Until it is written rec holds what
// counts, not the flash. The job writes a copy: another key may change rec meanwhile, and that is saved after it
static uint8_t rec_out[CODEPLUG_S6_SETTINGS_LEN];
static bool save_due;			// rec is to be written, as soon as the slot is free
static volatile bool rec_sending, write_failed;	// the job is out; the last one did not reach the flash
static channel_t ch_out;		// a channel to be written, the same way
static uint16_t ch_out_n;		// its number, 0: none waits
static uint16_t ch_sent_n;		// ch_out is this channel's record and may not be in the flash yet, 0: none
static uint16_t skip_n;			// this channel's Zone Skip is to be cleared, after what waits in ch_out; 0: none
static s6_settings_t cur;		// the record's values in force
static uint32_t cur_serial;		// the codeplug they were read from
static bool cur_read;
static channel_t ch_edit;		// the channel Channel Setup works on, as stored
static s6_menu_ch_t ch_before;
static uint16_t ch_number;
static uint8_t ch_level;	// the power level the radio has, or was asked for, for that channel
static char row_text[S6_MENU_ROW + S6_MENU_TEXT + 2];
// Wipe Radio
#define WIPE_HOLD_MS	5000u
static uint32_t wipe_now, wipe_start;
static bool wipe_holding;		// Green is down, alone
static bool wipe_going;			// held to the end: "Wiping", the mark is being written
static bool wipe_lost;			// "Wipe Failed" is up, until Menu or Back
static volatile bool wipe_post, wipe_failed;
static uint8_t wipe_shown;		// the countdown on the screen (0: "Hold Menu")

// --- The settings: read, put in force, kept ---

// The record as the codeplug has it; without one the UV390's defaults (its settings.c). They are written with the
// first change the menu saves, as the UV390 makes its record when it finds none
static void settings_read(void)
{
	if (save_due || rec_sending)
		return;			// the flash is behind
	rec_dirty = false;
	if (!codeplug_s6_settings(rec))
		s6_settings_default_rec(rec);
}

static void settings_job(void *ctx)
{
	(void)ctx;
	write_failed = !codeplug_s6_settings_write(rec_out);
	rec_sending = false;
}

// What waits for the storage job, posted when the slot is free: from the save itself and from every pass
static void saves_post(void)
{
	if (!storage_job_busy()) {
		ch_sent_n = 0;
		if (ch_out_n == 0 && skip_n != 0) {
			if (codeplug_channel(skip_n, &ch_out))
				ch_out_n = skip_n;
			else
				rec_failed = true;
			ch_out.scan_skip = false;
			skip_n = 0;
		}
		if (ch_out_n != 0) {
			if (ui_svc_write_channel(ch_out_n, &ch_out, ch_out_n))
				ch_sent_n = ch_out_n;
			else
				rec_failed = true;
			ch_out_n = 0;
		}
	}
	if (save_due && !rec_sending && !storage_job_busy()) {
		memcpy(rec_out, rec, sizeof(rec_out));
		rec_sending = true;
		save_due = !storage_job_post(settings_job, NULL);
		if (save_due)
			rec_sending = false;
	}
}

bool ui_s6_channel_write(uint16_t number, const channel_t *c)
{
	if (ch_out_n != 0 && ch_out_n != number)
		return false;
	ch_out = *c;
	ch_out_n = number;
	ch_sent_n = 0;
	saves_post();
	return true;
}

bool ui_s6_channel_unskip(uint16_t number)
{
	if (ch_out_n == number) {
		ch_out.scan_skip = false;
		return true;
	}
	if (skip_n != 0 && skip_n != number)
		return false;
	skip_n = number;
	saves_post();
	return true;
}

static void settings_save(void)
{
	if (!rec_dirty)
		return;
	rec_dirty = false;
	save_due = true;
	saves_post();
}

void ui_s6_menu_save(void)
{
	settings_save();
}

bool ui_s6_menu_unsaved(void)
{
	return rec_dirty || save_due || rec_sending || ch_out_n != 0 || skip_n != 0;
}

bool ui_s6_channel_waits(void)
{
	saves_post();
	return ch_out_n != 0 || skip_n != 0;
}

// What the record holds, in force. The display's levels and the Light Time are read from cur by the UI task itself
// (ui_s6_brightness, ui_s6_light), the tones' settings by the radio core (s6_sound), the LEDs' by it too. The
// radio's own settings store is used only where the radio core reads from it (the receiver's saving, the GPS), and
// only when the value differs: no flash write at a power-on that changes nothing
static void settings_force(void)
{
	bool gps;

	s6_settings_decode(rec, &cur);
	gps = cur.gps != 1;	// Off only when the record says Off: a receiver that is there is left on (UV390 gps.c)
	s6_sound = cur.sound;
	s6_leds_off = cur.leds_off;
	if ((ui_theme_get() == UI_THEME_NIGHT) != cur.night)
		ui_apply_setting(UI_SET_THEME, cur.night ? UI_THEME_NIGHT : UI_THEME_DARK);
	if (board.display->set_inverted != NULL)
		board.display->set_inverted(cur.inverted);
	ui_apply_setting(UI_SET_AUTO_LOCK_S, cur.auto_lock * 30);
	ui_svc_s6_saver(cur.eco != 0);
	radio_set_mic_gain_s6(cur.mic_dmr_db);
	// Key Long Press Time and Key Repeat Time, 0.1 s a step (UV390 keyboard.c:467); the input layer keeps them inside
	// 0.2 to 3 s and 0.04 to 1 s
	ui_svc_apply(UI_SET_LONG_PRESS_MS, cur.key_long * 100);
	ui_svc_apply(UI_SET_REPEAT_MS, cur.key_repeat * 100);
	if ((ui_svc_setting_get(UI_SET_GPS) != 0) != gps && !ui_svc_setting_set(UI_SET_GPS, gps))
		rec_failed = true;
	ui_dirty();
}

void ui_s6_settings_init(void)
{
	cur_read = false;
	rec_dirty = rec_failed = save_due = rec_sending = write_failed = false;
	ch_out_n = ch_sent_n = skip_n = 0;
	s6_settings_default_rec(rec);
	s6_settings_decode(rec, &cur);
}

// Before the first screen: the colors as the record has them (the UV390 reads its settings before its display)
void ui_s6_settings_colors(void)
{
	if (board.display->set_inverted == NULL)
		return;
	settings_read();
	board.display->set_inverted(s6_settings_bit(rec, S6_BIT_INVERTED));
}

bool ui_s6_settings_load(void)
{
	if (mode != MENU_NONE || save_due || rec_sending || (cur_read && cur_serial == codeplug_serial()))
		return false;		// the menu works on the record, or it is not written yet: read again after that
	cur_read = true;
	cur_serial = codeplug_serial();
	settings_read();
	settings_force();
	return true;
}

// The CPS wrote the codeplug: what was open or still waited to be saved is of the old one
void ui_s6_settings_drop(void)
{
	mode = MENU_NONE;
	save_due = rec_dirty = false;
	ch_out_n = ch_sent_n = skip_n = 0;
	cur_read = false;
}

const s6_settings_t *ui_s6_settings(void)
{
	return &cur;
}

uint8_t ui_s6_brightness(void)
{
	return cur.bright[cur.night ? 1 : 0];
}

// Day / Night from the side button with Back (the UV390's uiChannelModeOrVFOModeThemeDaytimeChange)
void ui_s6_settings_night(bool night)
{
	if (mode != MENU_NONE)
		return;
	settings_read();
	s6_settings_set_bit(rec, S6_BIT_NIGHT_SET, true);
	s6_settings_set_bit(rec, S6_BIT_NIGHT, night);
	rec_dirty = true;
	settings_force();
	settings_save();
}

void ui_s6_settings_day(void)
{
	if (mode != MENU_NONE)
		return;
	settings_read();
	if (s6_settings_bit(rec, S6_BIT_NIGHT_SET)) {
		s6_settings_set_bit(rec, S6_BIT_NIGHT_SET, false);
		rec_dirty = true;
	}
	settings_force();
	settings_save();
}

void ui_s6_settings_mode(void)
{
	ui_s6_settings_night(!cur.night);
}

bool ui_s6_settings_scan(bool on)
{
	if (mode != MENU_NONE)
		return false;		// the record is in use: asked again
	settings_read();
	if (s6_settings_bit(rec, S6_BIT_SCAN_ON) != on) {
		s6_settings_set_bit(rec, S6_BIT_SCAN_ON, on);
		rec_dirty = true;
		settings_save();
	}
	return true;
}

void ui_s6_settings_gps(bool on)
{
	if (mode == MENU_NONE)
		settings_read();	// else the menu has the record open
	rec[S6_REC_GPS] = (uint8_t)((rec[S6_REC_GPS] & 0xF0u) | (on ? S6_GPS_MODE_ON : S6_GPS_MODE_OFF));
	vals.gps = on ? S6_GPS_MODE_ON : S6_GPS_MODE_OFF;
	rec_dirty = true;
	settings_force();
	settings_save();
}

static uint32_t limit_get(uint8_t at)
{
	const uint8_t *b = &rec[at];

	return ((uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24) * 10u;
}

void ui_s6_settings_vfo_limits(uint8_t vfo, uint32_t *lo, uint32_t *hi)
{
	if (mode == MENU_NONE)
		settings_read();
	*lo = limit_get((uint8_t)(S6_REC_VFO_LOW + 4u * (vfo & 1u)));
	*hi = limit_get((uint8_t)(S6_REC_VFO_HIGH + 4u * (vfo & 1u)));
}

void ui_s6_settings_vfo_limits_set(uint8_t vfo, uint32_t lo, uint32_t hi)
{
	if (mode == MENU_NONE)
		settings_read();
	for (uint8_t i = 0; i < 4; i++) {
		rec[S6_REC_VFO_LOW + 4u * (vfo & 1u) + i] = (uint8_t)(lo / 10u >> 8u * i);
		rec[S6_REC_VFO_HIGH + 4u * (vfo & 1u) + i] = (uint8_t)(hi / 10u >> 8u * i);
	}
	rec_dirty = true;
	settings_save();
}

// One line's value into the record and in force
static void settings_apply(int8_t line, uint8_t page)
{
	if (page == S6_PAGE_DISPLAY) {
		if (line == S6_DISPLAY_MODE) {
			s6_settings_set_bit(rec, S6_BIT_NIGHT_SET, true);
			s6_settings_set_bit(rec, S6_BIT_NIGHT, vals.night);
		}
		rec[S6_REC_DAY] = vals.bright[0];
		rec[S6_REC_NIGHT] = vals.bright[1];
		rec[S6_REC_OFF] = vals.bright_off;
		rec[S6_REC_LIGHT] = vals.light_s;
		s6_settings_set_bit(rec, S6_BIT_METRIC, vals.metric);
	} else if (page == S6_PAGE_RADIO) {
		rec[S6_REC_LOCK] = vals.auto_lock;
		s6_settings_set_bit(rec, S6_BIT_LEDS_OFF, vals.leds_off);
		rec[S6_REC_ECO] = vals.eco;
	} else {
		rec[S6_REC_GPS] = (uint8_t)((rec[S6_REC_GPS] & 0xF0u) | vals.gps);
	}
	settings_force();
	rec_dirty = true;
}

static void settings_fill(const radio_view_t *v)
{
	settings_read();
	settings_force();
	vals.vfo = v->vfo;
	vals.night = cur.night;
	vals.bright[0] = cur.bright[0];
	vals.bright[1] = cur.bright[1];
	vals.bright_off = cur.bright_off;
	vals.light_s = cur.light_s;
	vals.metric = s6_settings_bit(rec, S6_BIT_METRIC);
	vals.scan = scan_was = ui_st.scanning;
	vals.auto_lock = cur.auto_lock;
	vals.leds_off = cur.leds_off;
	vals.eco = cur.eco;
	// The DM-32 always has its receiver: never "None"
	vals.gps = cur.gps == 1 ? S6_GPS_MODE_OFF : S6_GPS_MODE_ON;
	s6_wmm_line(s6_wmm_model(), vals.mag);
	vals.no_gps = ui_svc_gps_power() == UI_GPS_POWER_NONE;
	vals.power_count = 5;
}

// --- The channel ---

static contact_t one_contact;
#if CONFIG_DMR
static listen_list_t one_list;
#endif

static void names(s6_menu_ch_t *c)
{
	c->contact_name[0] = c->group_name[0] = 0;
#if CONFIG_DMR
	if (c->contact != 0 && codeplug_contact(c->contact, &one_contact))
		str_copy(c->contact_name, sizeof(c->contact_name), one_contact.name);
	if (c->group != 0 && codeplug_listen_list(c->group, &one_list))
		str_copy(c->group_name, sizeof(c->group_name), one_list.name);
#endif
}

static void record_from(const channel_t *ch, s6_menu_ch_t *c)
{
	memset(c, 0, sizeof(*c));
	str_copy(c->name, sizeof(c->name), ch->name);
	c->rx = ch->rx_hz / 10u;
	c->tx = ch->tx_hz / 10u;
	c->digital = ch->mode == RADIO_MODE_DMR;
	c->spdr = ch->s6_type == S6_TYPE_SPDR;
	c->bw25 = ch->bw == RADIO_BW_25K;
	c->rx_tone = ch->rx_tone;
	c->tx_tone = ch->tx_tone;
	c->cc = ch->color_code;
	c->ts = ch->timeslot;
	c->contact = ch->contact;
	c->group = ch->listen_list;
	for (uint8_t i = 0; i < 5; i++)		// the highest name that gives this level
		if ((board.s6_power != NULL ? board.s6_power[i] : 0) <= ch->power)
			c->power = i;
	c->talkaround = ch->talkaround;
	c->rx_only = ch->rx_only;
	c->zone_skip = ch->scan_skip;
	c->step = 4;	// 12.5 kHz
	names(c);
}

static void record_to(const s6_menu_ch_t *c, channel_t *ch)
{
	ch->rx_hz = c->rx * 10u;
	ch->tx_hz = c->tx * 10u;
	ch->bw = c->bw25 ? RADIO_BW_25K : RADIO_BW_12K5;
	ch->rx_tone = c->rx_tone;
	ch->tx_tone = c->tx_tone;
	ch->color_code = c->cc;
	ch->timeslot = c->ts == 2 ? 2 : 1;
	ch->contact = c->contact;
	ch->listen_list = c->group;
	if (c->power != ch_before.power && board.s6_power != NULL)	// a name that gives the stored level already stays
		ch->power = board.s6_power[c->power < 5 ? c->power : 4];
	ch->talkaround = c->talkaround && c->tx != c->rx;	// means nothing with TX equal to RX: cleared
	ch->rx_only = c->rx_only;
	ch->scan_skip = c->zone_skip;
}

static bool can_tune(uint32_t f10)
{
	return f10 <= UINT32_MAX / 10u && (board_band_count() == 0 || board_in_band(f10 * 10u, false));
}

// The tones as the UV390 steps through them (its uiUtilities.c cssIncrement, cssDecrement): None, the CTCSS tones, its 83
// DCS codes as N, the same as I. It stops at both ends: under None is nothing, not a DCS code that would shut the receiver
static const uint16_t dcs_codes[83] = {
	0023, 0025, 0026, 0031, 0032, 0043, 0047, 0051, 0054, 0065, 0071, 0072, 0073, 0074,
	0114, 0115, 0116, 0125, 0131, 0132, 0134, 0143, 0152, 0155, 0156, 0162, 0165, 0172,
	0174, 0205, 0223, 0226, 0243, 0244, 0245, 0251, 0261, 0263, 0265, 0271, 0306, 0311,
	0315, 0331, 0343, 0345, 0351, 0364, 0365, 0371, 0411, 0412, 0413, 0423, 0431, 0432,
	0445, 0464, 0465, 0466, 0503, 0506, 0516, 0532, 0546, 0565, 0606, 0612, 0624, 0627,
	0631, 0632, 0654, 0662, 0664, 0703, 0712, 0723, 0731, 0732, 0734, 0743, 0754,
};

static void tone_step(subtone_t *t, bool up)
{
	bool dcs = t->type == TONE_DCS || t->type == TONE_DCS_INV;
	const uint16_t *list = dcs ? dcs_codes : tones_ctcss;
	int n = dcs ? 83 : TONES_CTCSS_COUNT, i = 0;

	if (t->type == TONE_NONE) {
		if (up)
			*t = (subtone_t){ TONE_CTCSS, tones_ctcss[0] };
		return;
	}
	while (i < n && list[i] < t->value)
		i++;
	if (i == n)
		i = 0;			// a value over the list's last: as the UV390 takes it
	i += up ? 1 : -1;
	if (i >= 0 && i < n) {
		t->value = list[i];
	} else if (t->type == TONE_CTCSS) {
		*t = up ? (subtone_t){ TONE_DCS, dcs_codes[0] } : (subtone_t){ TONE_NONE, 0 };
	} else if (t->type == TONE_DCS) {
		*t = up ? (subtone_t){ TONE_DCS_INV, dcs_codes[0] } : (subtone_t){ TONE_CTCSS, tones_ctcss[TONES_CTCSS_COUNT - 1] };
	} else {
		*t = up ? (subtone_t){ TONE_DCS_INV, dcs_codes[82] } : (subtone_t){ TONE_DCS, dcs_codes[82] };
	}
}

// The next or previous contact or RX group list the codeplug holds; under the first is None, past the last nothing moves
static void list_step(s6_menu_ch_t *c, bool contact, bool up)
{
#if CONFIG_DMR
	int max = contact ? CODEPLUG_CONTACTS_MAX : CODEPLUG_LISTS_MAX, value = contact ? c->contact : c->group;

	for (value += up ? 1 : -1; value > 0 && value <= max; value += up ? 1 : -1)
		if (contact ? codeplug_contact((uint16_t)value, &one_contact) : codeplug_listen_list((uint16_t)value, &one_list))
			break;
	if (value > max)
		return;
	if (value < 0)
		value = 0;
	*(contact ? &c->contact : &c->group) = (uint16_t)value;
	names(c);
#else
	(void)c; (void)contact; (void)up;
#endif
}

static const s6_menu_ops_t ops = { can_tune, tone_step, list_step };

static bool channel_open(const radio_view_t *v)
{
	ch_number = v->vfo ? 0 : v->channel_number;
	if (ch_number != 0 && (ch_number == ch_out_n || (ch_number == ch_sent_n && storage_job_busy())))
		ch_edit = ch_out;	// not written yet
	else if (ch_number == 0 || !codeplug_channel(ch_number, &ch_edit))
		return false;		// an empty zone
	ui_s6_steps_into(ch_number, &ch_edit);
	if (ch_number == skip_n)
		ch_edit.scan_skip = false;
	record_from(&ch_edit, &vals.ch);
	ch_before = vals.ch;
	ch_level = v->power;
	return true;
}

static void channel_save(const radio_view_t *v)
{
	if (ch_number == 0)
		return;
	if (vals.ch.tx == vals.ch.rx)
		vals.ch.talkaround = false;
	if (memcmp(&vals.ch, &ch_before, sizeof(ch_before)) != 0) {
		record_to(&vals.ch, &ch_edit);
		if (!ui_s6_channel_write(ch_number, &ch_edit))
			rec_failed = true;
		else if (vals.ch.talkaround != ch_before.talkaround && v->channel_number == ch_number)
			radio_req_split(vals.ch.talkaround ? RADIO_SPLIT_TALKAROUND : RADIO_SPLIT_OFF);	// in force now
	}
	ch_number = 0;
}

// The VFO's steps, in 10 Hz (the UV390's Step line)
static const uint16_t vfo_steps[8] = { 250, 500, 625, 1000, 1250, 2500, 3000, 5000 };

static uint8_t level_of(uint8_t name)
{
	return board.s6_power != NULL && name < 5 ? board.s6_power[name] : 0;
}

// VFO Setup: every line goes to the radio as it changes. False: refused, the value stays (DMR where the radio only listens)
static bool vfo_apply(const s6_menu_ch_t *was, int8_t line)
{
	s6_menu_ch_t *c = &vals.ch;

	if (c->digital != was->digital) {
		if (c->digital && radio_listen_band(c->rx * 10u)) {
			c->digital = false;
			return false;
		}
		radio_req_mode(c->digital ? RADIO_MODE_DMR : RADIO_MODE_FM);
	}
	if (c->rx != was->rx) {
		radio_req_vfo_set(c->rx * 10u);
		if (radio_listen_band(c->rx * 10u))
			c->digital = false;	// the radio core goes to Analog there
	}
	if (c->tx != was->tx || c->rx != was->rx)
		radio_req_vfo_tx(c->tx == c->rx ? 0 : c->tx * 10u);
	if (c->step != was->step)
		radio_req_vfo_step_size(vfo_steps[c->step & 7u] * 10u);
	if (c->bw25 != was->bw25)
		radio_req_bandwidth(c->bw25 ? RADIO_BW_25K : RADIO_BW_12K5);
	if (memcmp(&c->rx_tone, &was->rx_tone, sizeof(c->rx_tone)) != 0)
		radio_req_tone(RADIO_TONE_RX, c->rx_tone);
	if (memcmp(&c->tx_tone, &was->tx_tone, sizeof(c->tx_tone)) != 0)
		radio_req_tone(RADIO_TONE_TX, c->tx_tone);
	if (c->cc != was->cc)
		radio_req_dmr_color_code(c->cc);
	// Any key on the Time Slot line, also toward the slot it shows: a slot chosen for now ends (UV390 vfoChangeValue)
	if (c->contact != was->contact || c->group != was->group || line == S6_VFO_TIME_SLOT)
		radio_req_s6_vfo_dmr(c->contact, c->group, line != S6_VFO_TIME_SLOT ? 0 : c->ts == 2 ? 2 : 1);
	if (c->power != was->power)
		radio_req_power((int8_t)(level_of(c->power) - level_of(was->power)));
	return true;
}

// --- The screen ---

// VFO Setup's values as the radio has them
static void vfo_fill(const radio_view_t *v)
{
	record_from(&v->ch, &vals.ch);
	vals.ch.tx = v->vfo_tx_hz / 10u;	// its own, not Talkaround's
	vals.ch.tx_tone = v->vfo_tx_tone;
	str_copy(vals.ch.name, sizeof(vals.ch.name), "");
	vals.ch.power = 0;
	for (uint8_t i = 0; i < 5; i++)
		if (level_of(i) <= v->power)
			vals.ch.power = i;
	for (uint8_t i = 0; i < 8; i++)
		if (vfo_steps[i] * 10u == v->vfo_step_hz)
			vals.ch.step = i;
}

void ui_s6_menu_after_tx(const radio_view_t *v)
{
	if (mode != MENU_NONE && vals.vfo && v->vfo)
		vfo_fill(v);
}

void ui_s6_menu_open(const radio_view_t *v)
{
	settings_fill(v);
	if (v->vfo)
		vfo_fill(v);
	s6_menu_open(&menu, &vals, last_top);
	mode = MENU_PAGES;
	ch_number = 0;
	ui_dirty();
}

bool ui_s6_menu_is_open(void)
{
	return mode != MENU_NONE;
}

void ui_s6_menu_close(void)
{
	if (mode != MENU_NONE)
		ui_dirty();
	mode = MENU_NONE;
}

static void leave(const radio_view_t *v)
{
	if (menu.page == S6_PAGE_TOP)
		last_top = menu.index;		// the menu opens there next time
	else
		last_top = menu.top_index;
	// (not a line left as it was: an accepted private call may have turned the scan off meanwhile)
	if (vals.scan != scan_was && vals.scan != ui_st.scanning && ui_s6_scan_set(v, vals.scan))
		ui_st.scanning = vals.scan;	// the Scan line acts whichever key leaves the menu
	ui_s6_menu_close();
}

static bool zones_only;		// opened by a Quick Key, no menu under it

static void zones_open(const radio_view_t *v)
{
	mode = MENU_ZONES;
	zone_focus = v->zone_index < codeplug_zone_count() ? (uint8_t)v->zone_index : 0;
	ui_dirty();
}

void ui_s6_menu_zones(const radio_view_t *v)
{
	zones_only = true;
	zones_open(v);
}

static bool key_refused;	// this key gave the error tone: no tone of its own
static bool key_dead;		// this key did nothing
static bool key_first;		// this key opened a list on its first line

static void zones_key(const radio_view_t *v, s6_mkey_t key)
{
	uint16_t n = codeplug_zone_count();

	if (key == S6_MK_DOWN && zone_focus + 1u < n) {
		zone_focus++;
	} else if (key == S6_MK_UP && zone_focus > 0) {
		zone_focus--;
	} else if (key == S6_MK_MENU && n != 0) {
		radio_req_zone(zone_focus);	// selects it and goes to the channel screen
		if (v->vfo)
			ui_s6_vfo_key();
		ui_s6_menu_close();
	} else if (key == S6_MK_BACK && !zones_only) {
		mode = MENU_PAGES;
	} else if (key == S6_MK_BACK || key == S6_MK_BACK_LONG) {
		ui_s6_menu_close();
	} else if ((key != S6_MK_UP && key != S6_MK_DOWN) || n == 0) {
		key_dead = true;
	}
}

bool ui_s6_menu_on_first(void)
{
	return mode == MENU_PAGES && menu.index == 0;
}

static void pages_key(const radio_view_t *v, s6_mkey_t key)
{
	s6_menu_ch_t was = vals.ch;
	uint8_t page = menu.page;
	s6_menu_res_t r = s6_menu_key(&menu, &vals, &ops, key);

	if (r.ch_changed && page == S6_PAGE_VFO && !vfo_apply(&was, r.line))
		r.error = true;
	if (page == S6_PAGE_CHANNEL && ch_number != 0 && vals.ch.power != was.power && v->channel_number == ch_number) {
		// TX Power: in force at each step, as on the UV390; saved with the rest on leaving
		radio_req_power((int8_t)(level_of(vals.ch.power) - ch_level));
		ch_level = level_of(vals.ch.power);
	}
	if (r.changed)
		settings_apply(r.line, page);
	if (r.ch_save)
		channel_save(v);
	if (r.save)
		settings_save();
	key_dead = r.dead;
	if (r.error) {
		ui_s6_tone(BEEP_ERROR);
		key_refused = true;
	}
	switch (r.act) {
	case S6_MA_HOME:
		leave(v);
		break;
	case S6_MA_CLOSE:
		leave(v);
		break;
	case S6_MA_OPEN_CHANNEL: {
		bool ok = channel_open(v);

		s6_menu_channel_opened(&menu, ok);
		if (!ok) {
			ui_s6_tone(BEEP_ERROR);
			key_refused = true;
		}
		break;
	}
	case S6_MA_LAST_HEARD:
		ui_s6_heard_open();	// over the menu: Back there comes back here
		key_first = true;	// its mark is on the first line
		break;
	case S6_MA_ZONES:
		zones_only = false;
		zones_open(v);
		key_first = zone_focus == 0;
		break;
	case S6_MA_ABOUT:
		ui_s6_about_open();	// the brand screen until Menu or Back
		break;
	case S6_MA_SWITCH_VFO:
		last_top = (uint8_t)(v->vfo ? S6_TOP_RADIO : S6_TOP_RADIO - 1);	// on "Radio Setup" next time, on the other screen
		ui_s6_menu_close();
		ui_s6_vfo_key();
		break;
	case S6_MA_CONTACTS:
		ui_s6_contacts_open();	// over the menu: Back there comes back here
		key_first = ui_s6_contacts_on_first();
		break;
	case S6_MA_LOCATION_INFO:
		ui_s6_location_open();
		break;
	case S6_MA_WIPE:
		mode = MENU_WIPE;	// opened on Green's release: the hold starts with the next press
		wipe_holding = wipe_going = wipe_post = wipe_failed = wipe_lost = false;
		break;
	default:
		break;
	}
}

// The menu is left from the contact list (Back held there): everything is kept and saved first, as Back held here does
void ui_s6_menu_leave(const radio_view_t *v)
{
	if (mode == MENU_PAGES)
		pages_key(v, S6_MK_BACK_LONG);
	ui_s6_menu_close();
}

void ui_s6_menu_let_go(void)
{
	wipe_holding = false;
}

bool ui_s6_menu_key(const radio_view_t *v, const input_event_t *ev)
{
	uint8_t a = ev->action, g = ev->gesture;
	bool press = g == GESTURE_PRESS, step = press || g == GESTURE_REPEAT;
	int turns = 1, key = -1;

	if (mode == MENU_NONE)
		return false;
	if (a == ACT_PTT || a == ACT_MONITOR || a == ACT_TONE_BURST)
		return false;		// the radio's; the menu is there again after the over
	if (mode == MENU_WIPE) {
		if (wipe_going)
			return true;		// "Wiping": no key does anything now
		if (wipe_lost) {
			if (press && (a == ACT_BACK || a == ACT_SELECT)) {
				wipe_lost = false;
				mode = MENU_PAGES;
				ui_dirty();
			} else {
				ui_s6_dead_key(ev);
			}
			return true;
		}
		if (a == ACT_BACK && press) {
			wipe_holding = false;	// cancelled: back to the menu it was opened from
			mode = MENU_PAGES;
			ui_s6_tone(BEEP_KEY);
		} else if (a == ACT_BACK && g == GESTURE_LONG) {
			wipe_holding = false;	// Back held: the home screen, as from every page
			mode = MENU_PAGES;
			ui_s6_menu_leave(v);
			ui_s6_list_tone(false);
		} else if (a == ACT_SELECT && g == GESTURE_LONG && ev->with == 0) {
			wipe_holding = true;	// Green alone, held since the long press time ago
			wipe_start = wipe_now - input_long_ms();
		} else if (a == ACT_SELECT && g == GESTURE_UP) {
			wipe_holding = false;	// let go before the end: nothing is wiped, the countdown starts again from 5
		} else if (a != ACT_SELECT) {
			ui_s6_dead_key(ev);
		}
		ui_dirty();
		return true;
	}
	if (mode == MENU_ZONES && codeplug_zone_count() != 0 && ui_s6_quick_key(ev, S6_QK_ZONE, (uint16_t)(zone_focus + 1u)))
		return true;
	if (a == ACT_NAV_UP && step) {
		key = S6_MK_UP;
	} else if (a == ACT_NAV_DOWN && step) {
		key = S6_MK_DOWN;
	} else if (a == ACT_NAV_LEFT && step) {
		key = S6_MK_LEFT;
	} else if (a == ACT_NAV_RIGHT && step) {
		key = S6_MK_RIGHT;
	} else if (a == ACT_ENC_STEP && g == GESTURE_DOWN && ev->value != 0) {
		key = ev->value > 0 ? S6_MK_RIGHT : S6_MK_LEFT;	// the knob changes a value
		turns = ev->value > 0 ? ev->value : -ev->value;
	} else if (a == ACT_SELECT && (press || g == GESTURE_LONG)) {	// held, a key without a long function acts as pressed
		key = S6_MK_MENU;
	} else if (a == ACT_BACK && press) {
		key = S6_MK_BACK;
	} else if (a == ACT_BACK && g == GESTURE_LONG) {
		key = S6_MK_BACK_LONG;
	} else if (a >= ACT_DIGIT_0 && a <= ACT_DIGIT_9 && ev->with == 0 && (press || g == GESTURE_LONG)) {
		key = S6_MK_DIGIT_0 + (a - ACT_DIGIT_0);
	}
	if (key < 0) {			// no other key does anything in the menu
		if (a != ACT_NAV_UP && a != ACT_NAV_DOWN)	// (held, these two have their tones, and step on)
			ui_s6_dead_key(ev);
		return true;
	}
	uint8_t page = menu.page, was = mode;
	bool list = key == S6_MK_UP || key == S6_MK_DOWN;

	key_refused = key_first = key_dead = false;
	ui_dirty();
	for (; turns > 0 && mode != MENU_NONE; turns--) {
		if (mode == MENU_ZONES)
			zones_key(v, (s6_mkey_t)key);
		else
			pages_key(v, (s6_mkey_t)key);
	}
	// The key's tone, as the UV390 gives it (menuSystem.c, menuSystemCheckForFirstEntryAudible): a refused key has the
	// error tone and no other; a page that opens, and Up or Down that leave the mark on a list's first line, have the
	// first line's tone. The knob is a key like the others
	if (key_dead)
		ui_s6_dead_key(ev);
	if (key_refused || key_dead)
		return true;
	if (mode == MENU_PAGES && was == MENU_PAGES)
		key_first = key_first || menu.page != page || (list && menu.index == 0);
	else if (mode == MENU_ZONES && was == MENU_ZONES)
		key_first = list && zone_focus == 0;
	ui_s6_list_tone(key_first);
	return true;
}

// The housekeeping task: the Wipe mark and the restart. Back here only when the mark could not be written
static void wipe_job(void *ctx)
{
	(void)ctx;
	if (!s6_wipe_start())
		wipe_failed = true;
}

// The countdown of "Wipe Radio?" runs without a key. True: draw
bool ui_s6_menu_tick(uint32_t now_ms)
{
	uint32_t held = now_ms - wipe_start;

	wipe_now = now_ms;
	saves_post();
	if (mode != MENU_WIPE)
		return false;
	if (wipe_failed) {		// nothing was wiped: "Wipe Failed" with the error tone (UV390 menuAESKeys.c)
		wipe_failed = wipe_going = false;
		wipe_lost = true;
		radio_req_beep(BEEP_WIPE_FAILED);
		return true;
	}
	if (wipe_post && storage_job_post(wipe_job, NULL))
		wipe_post = false;
	if (wipe_going)
		return false;
	if (!wipe_holding)
		return wipe_shown != 0;
	if (held >= WIPE_HOLD_MS) {
		wipe_holding = false;
		wipe_going = wipe_post = true;	// the next pass posts it, once "Wiping" is on the screen
		return true;
	}
	return wipe_shown != (uint8_t)((WIPE_HOLD_MS - held + 999u) / 1000u);
}

// True: a save did not reach the flash, "Not saved" is due
bool ui_s6_menu_failed(void)
{
	bool f = rec_failed;

	if (write_failed && !save_due && !rec_sending) {	// else a newer save, with everything in it, is still to come
		write_failed = false;
		f = true;
	}
	rec_failed = false;
	return f;
}

static void page_row(uint16_t i, s6_menu_row_t *row)
{
	uint8_t ids[S6_MENU_LINES_MAX];
	char value[S6_MENU_TEXT];
	const char *name;
	sbuf_t b;

	(void)s6_menu_lines(menu.page, &vals, ids);
	name = s6_menu_line(&menu, &vals, ids[i], value, &row->read_only);
	sb_init(&b, row_text, sizeof(row_text));
	row->wipe = menu.page == S6_PAGE_RADIO && ids[i] == S6_RADIO_WIPE;
	if (value[0] == 0) {
		sb_str(&b, name);
	} else if (name[0] == 0) {	// a name line: one space in, the whole name in the value's color
		sb_chr(&b, ' ');
		sb_str(&b, value);
		row->value_at = 1;
	} else {
		sb_str(&b, name);
		sb_chr(&b, ':');
		row->value_at = (uint8_t)(strlen(name) + 1u);
		sb_str(&b, value);
	}
	row->text = row_text;
}

static void zone_row(uint16_t i, s6_menu_row_t *row)
{
	row_text[0] = 0;
	(void)codeplug_zone_name(i, row_text);
	row->text = row_text;
}

bool ui_s6_menu_draw(void)
{
	bool night = ui_theme_get() == UI_THEME_NIGHT;
	uint8_t ids[S6_MENU_LINES_MAX];

	if (mode == MENU_NONE)
		return false;
	if (mode == MENU_WIPE) {
		if (wipe_going || wipe_lost) {
			s6_wipe_draw(wipe_lost ? "Wipe Failed" : "Wiping", NULL);
			return true;
		}
		wipe_shown = wipe_holding && wipe_now - wipe_start < WIPE_HOLD_MS ?
			     (uint8_t)((WIPE_HOLD_MS - (wipe_now - wipe_start) + 999u) / 1000u) : 0;
		s6_wipe_ask_draw(night, wipe_shown);
		return true;
	}
	if (mode == MENU_ZONES) {
		uint16_t n = codeplug_zone_count();

		s6_menu_draw(night, "Zone Setup", (uint8_t)(n > 255 ? 255 : n), zone_focus, zone_row);
	} else {
		s6_menu_draw(night, s6_menu_title(&menu, &vals), s6_menu_lines(menu.page, &vals, ids), menu.index, page_row);
	}
	return true;
}
#endif
