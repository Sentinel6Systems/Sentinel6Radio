// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: Location Info in the app, the UV390 1.5.0's two pages (its menuGPS.c, s6LocationDraw):
 *   1/2  the position in the codeplug's Coordinate Format, the locator, the accuracy, the 8 strongest satellites;
 *   2/2  Course and Speed now and over the last 5 to 30 minutes (position/s6_motion.h), Altitude, Accuracy.
 * Up / Left and Down / Right change the page, Back goes back to Location Setup. Side Button 2 with Menu switches the GPS
 * on, with Back off, as there. The screen is drawn again once a second. A tone tells a fix found or lost meanwhile.
 */
#include "config.h"
#if CONFIG_S6_HOME && CONFIG_S6_KEYS
#include <string.h>
#include "position/position.h"
#include "position/s6_geo.h"
#include "radio/beep.h"
#include "ui/fmt.h"
#include "ui/s6_home.h"
#include "ui/ui_nav.h"
#include "ui/ui_s6.h"
#include "ui/ui_svc.h"
#include "hal_time.h"

static bool open, had_fix;
static uint8_t page;
static uint32_t now, drawn_at;

// What is on the screen: kept here, not on the UI task's stack
static ui_position_t pos;
static position_s6_t moves;
static s6_location_view_t view;
static char part[2][S6_GEO_PART_SIZE], grid[7], sats[S6_LOC_TEXT_SIZE], value[S6_LOC_VALUES][S6_LOC_TEXT_SIZE], history[16];

static bool fix_now(void)
{
	return ui_svc_gps_power() == UI_GPS_POWER_ON && ui_svc_position(&pos) && pos.fix;
}

void ui_s6_location_open(void)
{
	open = true;			// on the page it was left on, as on the UV390
	had_fix = fix_now();
	drawn_at = now;
	ui_dirty();
}

void ui_s6_location_page(uint8_t n)
{
	page = n != 0;
}

bool ui_s6_location_is_open(void)
{
	return open;
}

void ui_s6_location_close(void)
{
	if (open)
		ui_dirty();
	open = false;
}

bool ui_s6_location_key(const radio_view_t *v, const input_event_t *ev)
{
	uint8_t a = ev->action, g = ev->gesture;
	bool nav = a == ACT_NAV_UP || a == ACT_NAV_DOWN || a == ACT_NAV_LEFT || a == ACT_NAV_RIGHT;
	bool press = g == GESTURE_PRESS || (nav && g == GESTURE_LONG), knob = a == ACT_ENC_STEP && g == GESTURE_DOWN;

	if (!open)
		return false;
	if (a == ACT_PTT || a == ACT_MONITOR || a == ACT_TONE_BURST)
		return false;			// the radio's; the page is there again after the over
	ui_dirty();
	if (ui_s6_quick_key(ev, S6_QK_LOCATION, page))
		return true;
	if (a == ACT_BACK && g == GESTURE_LONG) {	// Back held: the home screen from anywhere, with the key tone
		ui_s6_list_tone(false);
		ui_s6_location_close();
		ui_s6_menu_leave(v);
		return true;
	}
	if ((press && (a == ACT_NAV_DOWN || a == ACT_NAV_RIGHT)) || (knob && ev->value > 0))
		page = 1;
	else if ((press && (a == ACT_NAV_UP || a == ACT_NAV_LEFT)) || (knob && ev->value < 0))
		page = 0;
	else if (press && a == ACT_BACK)
		ui_s6_location_close();
	else {
		ui_s6_dead_key(ev);
		return true;
	}
	if (press || knob)
		ui_s6_list_tone(false);
	return true;
}

bool ui_s6_location_tick(uint32_t now_ms)
{
	bool fix;

	now = now_ms;
	if (!open || now - drawn_at < 1000u)
		return false;
	drawn_at = now;
	fix = fix_now();
	if (fix != had_fix && ui_svc_gps_power() == UI_GPS_POWER_ON)
		radio_req_beep(fix ? BEEP_ACCEPT : BEEP_REFUSED);	// no key's tone: Key Beep Off does not stop it
	had_fix = fix;
	return true;
}

// The eight strongest of GPS and BeiDou, the strongest first; returns how many are in view
static uint16_t satellites(void)
{
	ui_gps_sat_t s;
	uint16_t n = 0;

	memset(view.bar, 0, sizeof(view.bar));
	view.bars = 0;
	for (uint8_t i = 0; ui_svc_gps_sat(i, &s); i++) {
		uint8_t k = 0;

		if (s.sys != UI_GNSS_GPS && s.sys != UI_GNSS_BEIDOU)
			continue;
		n++;
		while (k < view.bars && s.snr <= view.bar[k].snr)
			k++;
		if (k >= S6_LOC_BARS)
			continue;
		if (view.bars < S6_LOC_BARS)
			view.bars++;
		for (uint8_t j = (uint8_t)(view.bars - 1u); j > k; j--)
			view.bar[j] = view.bar[j - 1];
		view.bar[k].num = s.num;
		view.bar[k].snr = s.snr;
	}
	return n;
}

char ui_s6_bearing(uint8_t ref, double lat, double lon, int true_bearing, int *shown)
{
	static s6_wmm_work_t work;	// the UI task's own
	uint32_t date, hms;
	double year = ui_svc_utc(&date, &hms) ? s6_wmm_year(date, hms) : 0.0;

	return s6_bearing_shown(s6_bearing_ref_from_byte(ref), s6_wmm_model(), &work, year, lat, lon, true_bearing, shown);
}

static void course(uint16_t c100, uint8_t ref, char out[S6_LOC_TEXT_SIZE])
{
	int shown;
	char letter = ui_s6_bearing(ref, pos.lat_e7 / 1e7, pos.lon_e7 / 1e7, (c100 + 50) / 100, &shown);

	s6_loc_course_text(shown, letter, out);
}

static void second_page(bool metric, uint8_t bearing)
{
	uint16_t kn, c;
	sbuf_t b;

	position_s6(&moves, hal_millis());
	for (uint8_t i = 0; i < S6_LOC_VALUES; i++) {
		str_copy(value[i], sizeof(value[i]), "---");
		view.value[i] = value[i];
	}
	if (view.fix) {
		if (moves.show != S6_MOTION_NONE)
			s6_loc_speed_text(moves.kn100, metric, value[S6_LOC_NOW_SPEED]);
		if (moves.show == S6_MOTION_LIVE && moves.course100 != S6_MOTION_NONE16)
			course(moves.course100, bearing, value[S6_LOC_NOW_COURSE]);
		if (s6_track_shown(&moves.past, pos.lat_e7, pos.lon_e7, &kn, &c)) {
			s6_loc_speed_text(kn, metric, value[S6_LOC_PAST_SPEED]);
			if (c != S6_MOTION_NONE16)
				course(c, bearing, value[S6_LOC_PAST_COURSE]);
		}
		if (pos.alt_ok)
			s6_loc_altitude_text(pos.alt_m, metric, value[S6_LOC_ALTITUDE]);
		if (moves.hdop100 != 0xFFFFu)
			s6_loc_accuracy_text(moves.hdop100, metric, value[S6_LOC_ACCURACY]);
	}
	sb_init(&b, history, sizeof(history));
	sb_str(&b, "Last ");
	sb_u32(&b, moves.past.window_min == 0 ? 5 : moves.past.window_min, 1);
	sb_str(&b, " min");
	view.history = history;
}

bool ui_s6_location_draw(void)
{
	static const char *const names[] = { [S6_COORD_DD] = "Decimal Degrees", [S6_COORD_MGRS] = "MGRS", [S6_COORD_UTM] = "UTM", [S6_COORD_DMS] = "DMS" };
	uint8_t power = ui_svc_gps_power(), bearing, coord;
	bool metric;

	if (!open)
		return false;
	memset(&view, 0, sizeof(view));
	view.night = ui_theme_get() == UI_THEME_NIGHT;
	view.page = page;
	if (power != UI_GPS_POWER_ON) {
		view.off = power == UI_GPS_POWER_OFF ? "GPS Off" : "No GPS";
		view.none = power != UI_GPS_POWER_OFF;
		s6_location_draw(&view);
		return true;
	}
	memset(&pos, 0, sizeof(pos));
	view.fix = ui_svc_position(&pos) && pos.fix;
	ui_s6_location_settings(&metric, &bearing, &coord);
	if (page == 1) {
		second_page(metric, bearing);
	} else {
		s6_coord_t fmt = s6_coord_from_byte(coord);
		uint16_t n = satellites();

		if (view.fix) {
			fmt = s6_geo_format(fmt, pos.lat_e7 / 1e7, pos.lon_e7 / 1e7, part[0], part[1]);
			view.line[0] = part[0];
			view.line[1] = part[1];
			s6_geo_maidenhead(pos.lat_e7, pos.lon_e7, grid);
			view.grid = grid;
			position_s6(&moves, hal_millis());
			s6_loc_accuracy_text(moves.hdop100 != 0xFFFFu ? moves.hdop100 : 0, metric, sats);
		} else {
			s6_loc_sats_text(n, true, sats);
		}
		view.note = sats;
		view.format = names[fmt];
		view.fix_text = s6_loc_fix_text(view.fix, pos.mode == 3);
	}
	s6_location_draw(&view);
	return true;
}
#endif
