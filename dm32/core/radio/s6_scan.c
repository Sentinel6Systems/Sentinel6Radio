// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the zone scan with a priority channel (s6_scan.h): the UV390 1.5.0's functions/s6_scan.c, rule for rule,
// but for the scan times (p1_every_ms, digital)
#include <stddef.h>
#include "radio/s6_scan.h"

static bool time_reached(uint32_t now, uint32_t deadline)
{
	return (int32_t)(now - deadline) >= 0;
}

void s6_scan_entry_cfg(const uint8_t *e, s6_scan_zone_cfg_t *cfg)
{
	cfg->p1 = S6_SCAN_PRI_SELECTED;
	cfg->sample_ms = S6_SCAN_SAMPLE_DEFAULT_MS;
	if (e == NULL)
		return;

	uint8_t units = e[4];

	cfg->p1 = (uint16_t)(e[0] | (e[1] << 8));	// e + 2: not read (the CPS writes 0xFFFF)
	if (units != 0 && units != 0xFF) {
		uint32_t ms = (uint32_t)units * S6_SCAN_SAMPLE_UNIT_MS;

		cfg->sample_ms = (uint16_t)(ms < S6_SCAN_SAMPLE_MIN_MS ? S6_SCAN_SAMPLE_MIN_MS : ms);
	}
}

void s6_scan_zone_cfg(const uint8_t *blk, int len, int zone, s6_scan_zone_cfg_t *cfg)
{
	int entry = zone < 0 ? S6_SCAN_BLOCK_ALL_CHANNELS : zone;

	if (blk == NULL || len != S6_SCAN_BLOCK_LEN || blk[0] != S6_SCAN_BLOCK_VERSION || entry >= S6_SCAN_BLOCK_ENTRIES ||
	    entry >= blk[1])
		blk = NULL;
	s6_scan_entry_cfg(blk != NULL ? blk + 2 + entry * S6_SCAN_BLOCK_ENTRY_SIZE : NULL, cfg);
}

static void resolve_priorities(s6_scan_t *s)
{
	uint16_t raw = s->config.p1;
	int16_t was = s->p1;

	if (raw == S6_SCAN_PRI_SELECTED)
		s->p1 = s->selected;
	else if (raw == S6_SCAN_PRI_NONE || raw > S6_SCAN_CHANNEL_MAX)
		s->p1 = 0;
	else
		s->p1 = (int16_t)raw;
	// Skip wins. A skipped channel is not watched as P1, also when P1 is "Selected"
	if (s->p1 > 0 && s->is_skipped != NULL && s->is_skipped(s->ctx, s->p1))
		s->p1 = 0;
	if (s->p1 != was)
		s->p1_busy = false;
}

static bool is_p1(const s6_scan_t *s, int16_t ch)
{
	return ch != 0 && ch == s->p1;
}

static bool is_nuisance(const s6_scan_t *s, int16_t ch)
{
	for (int i = 0; i < s->nuisance_count; i++)
		if (s->nuisance[i] == ch)
			return true;
	return false;
}

// The next member to look at, from member_pos on (round), or 0 if none is left
static int16_t next_member(s6_scan_t *s)
{
	for (int n = 0; n < s->member_count; n++) {
		int16_t ch = s->member_at(s->ctx, s->member_pos);

		s->member_pos = (int16_t)((s->member_pos + 1) % s->member_count);
		if (ch > 0 && ch != s->p1 && !is_nuisance(s, ch))
			return ch;
	}
	return 0;
}

static void set_output(const s6_scan_t *s, s6_scan_out_t *out, int16_t tune)
{
	out->tune = tune;
	out->tone = false;
	switch (s->state) {
	case S6_SCAN_OFF:
		out->show = s->selected;
		out->icon = S6_SCAN_ICON_NONE;
		return;
	case S6_SCAN_LOOK:
	case S6_SCAN_CONFIRM:
	case S6_SCAN_TX:
		out->show = s->selected;
		break;
	default:	// stopped on 'home'; a sample does not change the screen
		out->show = s->home;
		break;
	}
	out->icon = s->state == S6_SCAN_CALL && is_p1(s, s->home) ? S6_SCAN_ICON_P1 : S6_SCAN_ICON_SCAN;
}

static int16_t tune_to(s6_scan_t *s, int16_t ch)
{
	if (s->tuned == ch)
		return 0;
	s->tuned = ch;
	return ch;
}

// Starts the look at the next channel: P1 when it is due, else the next member. One is always looked at between two
// looks at P1, however long those take: its time runs from the end of the last one
static int16_t look_next(s6_scan_t *s, uint32_t now)
{
	if (is_p1(s, s->tuned)) {
		s->p1_ms = now;
		s->p1_looks = 0;
		// A busy P1 may hold each look for up to 1.9 s: only the time brings the next one, or it would take most of the scan
		s->p1_busy = s->signal && (s->state == S6_SCAN_LOOK || s->state == S6_SCAN_CONFIRM);
	}
	s->signal = false;
	if (s->p1_every_ms != 0 && s->slot != 0)
		s->slot = (!s->p1_busy && s->p1_looks >= S6_SCAN_P1_EVERY_CHANNELS) ||
			  (uint32_t)(now - s->p1_ms) >= s->p1_every_ms ? 0 : 1;
	for (int tries = 0; tries < 2; tries++) {
		int16_t ch = s->slot == 0 ? s->p1 : next_member(s);

		s->slot = (uint8_t)((s->slot + 1) % 2);
		if (ch > 0) {
			if (s->p1_every_ms != 0)
				s->slot = 1;
			if (ch != s->p1 && s->p1_looks < S6_SCAN_P1_EVERY_CHANNELS)
				s->p1_looks++;
			s->state = S6_SCAN_LOOK;
			s->home = 0;
			s->deadline = now + s->look_ms(s->ctx, ch);
			return tune_to(s, ch);
		}
	}
	// Nothing at all to look at (cannot happen after a successful start): stay on the selected channel
	s->state = S6_SCAN_LOOK;
	s->deadline = now + s->look_ms(s->ctx, s->selected);
	return tune_to(s, s->selected);
}

// P1, to watch or sample while stopped on another channel
static void build_sample_list(s6_scan_t *s)
{
	s->sample_ch = s->watch_ch = 0;
	if (s->p1 > 0 && s->p1 != s->home) {
		if (s->same_frequency != NULL && s->heard_on_frequency != NULL && s->same_frequency(s->ctx, s->home, s->p1))
			s->watch_ch = s->p1;	// seen without leaving 'home'
		else
			s->sample_ch = s->p1;	// needs a short retune
	}
}

static void stop_on(s6_scan_t *s, uint32_t now, int16_t ch, s6_scan_out_t *out, int16_t tune)
{
	bool same_place = s->home == ch && (s->state == S6_SCAN_HOLD || s->state == S6_SCAN_CALL);
	s->home = ch;
	s->state = S6_SCAN_CALL;
	build_sample_list(s);
	if (!same_place)
		s->sample_deadline = now + s->config.sample_ms;
	set_output(s, out, tune);
	// The priority tone: a call found on P1 by the scan (not one that goes on where the radio already was)
	out->tone = !same_place && is_p1(s, ch);
}

static uint32_t hold_time(const s6_scan_t *s, int16_t ch)
{
	return ch == s->selected || is_p1(s, ch) ? S6_SCAN_HOLD_PRIORITY_MS : S6_SCAN_HOLD_OTHER_MS;
}

bool s6_scan_start(s6_scan_t *s, uint32_t now_ms, int16_t selected, s6_scan_out_t *out)
{
	s->selected = selected;
	resolve_priorities(s);
	s->cooldown = false;
	s->nuisance_count = 0;
	s->nuisance_next = 0;
	s->slot = 0;
	s->member_pos = 0;
	s->home = 0;
	s->tuned = selected;	// the radio is on the selected channel when the scan starts
	s->sample_ch = s->watch_ch = 0;

	int16_t first = 0;

	for (int i = 0; i < s->member_count && first == 0; i++) {
		int16_t ch = s->member_at(s->ctx, i);

		if (ch > 0 && ch != s->p1)
			first = ch;
	}
	if (first == 0) {
		// Only P1 (or nothing): there is nothing to scan
		s->state = S6_SCAN_OFF;
		set_output(s, out, 0);
		return false;
	}
	set_output(s, out, look_next(s, now_ms));
	return true;
}

void s6_scan_stop(s6_scan_t *s)
{
	s->state = S6_SCAN_OFF;
	s->nuisance_count = 0;
}

// The sample's channel, or back to 'home'
static void sample_start_or_return(s6_scan_t *s, uint32_t now, s6_scan_out_t *out)
{
	if (!s->sample_done && s->sample_ch != 0) {
		int16_t ch = s->sample_ch;

		s->sample_done = true;
		s->state = S6_SCAN_SAMPLE_LOOK;
		s->deadline = now + (s->sample_look_ms != NULL ? s->sample_look_ms(s->ctx, ch) : s->look_ms(s->ctx, ch));
		set_output(s, out, tune_to(s, ch));
		return;
	}
	s->state = s->sample_return;
	s->sample_deadline = now + s->config.sample_ms;
	set_output(s, out, tune_to(s, s->home));
}

static uint16_t digital_ms(const s6_scan_t *s)
{
	return s->digital != NULL ? s->digital(s->ctx, s->tuned) : 0;
}

static void confirm_begin(s6_scan_t *s, uint32_t now, uint8_t state)
{
	s->state = state;
	s->deadline = now + S6_SCAN_CONFIRM_MS;
	s->confirm_start = s->heard_ms = now;
	s->synced = s->sync;
}

// A signal on a DMR or SPDR channel: over when it is gone (not in a gap of direct mode), when the call is not for this
// radio, or when its time is up: 700 ms for bursts with the channel's color code, with them call_ms for the call
static bool digital_over(s6_scan_t *s, uint32_t now, bool carrier, uint16_t call_ms)
{
	if (carrier)
		s->heard_ms = now;
	s->synced = s->synced || s->sync;
	return s->refused || (uint32_t)(now - s->heard_ms) > S6_SCAN_DIGITAL_GAP_MS ||
	       (uint32_t)(now - s->confirm_start) >= (s->synced ? call_ms : S6_SCAN_DIGITAL_SIGNAL_MS);
}

// Elsewhere the confirm ends 500 ms after the carrier was heard if the carrier is gone; while it holds (DMR: the sync) it may
// go on to confirm_max_ms, the time a DMR late entry needs to open the audio
static bool confirm_over(s6_scan_t *s, uint32_t now, bool carrier)
{
	uint16_t call_ms = digital_ms(s);

	if (call_ms != 0)
		return digital_over(s, now, carrier, call_ms);

	uint32_t max_ms = s->confirm_max_ms != NULL ? s->confirm_max_ms(s->ctx, s->tuned) : S6_SCAN_CONFIRM_MS;

	if (!time_reached(now, s->deadline))
		return false;
	return !carrier || (uint32_t)(now - s->confirm_start) >= max_ms;
}

void s6_scan_tick(s6_scan_t *s, uint32_t now, bool carrier, bool open, s6_scan_out_t *out)
{
	switch (s->state) {
	case S6_SCAN_LOOK:
		s->signal = s->signal || carrier || s->refused;
		if (open) {
			stop_on(s, now, s->tuned, out, 0);
			return;
		}
		if (carrier) {
			confirm_begin(s, now, S6_SCAN_CONFIRM);
			set_output(s, out, 0);
			return;
		}
		set_output(s, out, time_reached(now, s->deadline) ? look_next(s, now) : 0);
		return;
	case S6_SCAN_CONFIRM:
		if (open) {
			stop_on(s, now, s->tuned, out, 0);
			return;
		}
		set_output(s, out, confirm_over(s, now, carrier) ? look_next(s, now) : 0);
		return;
	case S6_SCAN_CALL:
	case S6_SCAN_HOLD:
		// A watched P1 has a call: switch to it at once (no retune was needed to hear it)
		if (s->watch_ch != 0 && s->heard_on_frequency(s->ctx, s->watch_ch)) {
			s->tuned = s->watch_ch;
			stop_on(s, now, s->watch_ch, out, s->watch_ch);
			return;
		}
		if (s->sample_ch != 0 && time_reached(now, s->sample_deadline)) {
			s->sample_return = s->state;
			s->sample_done = false;
			sample_start_or_return(s, now, out);
			return;
		}
		if (s->state == S6_SCAN_CALL) {
			if (!open) {
				s->state = S6_SCAN_HOLD;
				s->hold_deadline = now + hold_time(s, s->home);
				s->cooldown = true;
				s->cooldown_ms = hold_time(s, s->home);
			}
			set_output(s, out, 0);
			return;
		}
		if (open) {
			stop_on(s, now, s->home, out, 0);	// the call goes on (or a reply): no tone, a new hold after it
			return;
		}
		// The hold is over: back to scanning, the screen shows the selected channel again
		set_output(s, out, time_reached(now, s->hold_deadline) ? look_next(s, now) : 0);
		return;
	case S6_SCAN_SAMPLE_LOOK:
		if (open) {
			stop_on(s, now, s->tuned, out, 0);
			return;
		}
		if (carrier) {
			confirm_begin(s, now, S6_SCAN_SAMPLE_CONFIRM);
			set_output(s, out, 0);
			return;
		}
		if (time_reached(now, s->deadline)) {
			sample_start_or_return(s, now, out);
			return;
		}
		set_output(s, out, 0);
		return;
	case S6_SCAN_SAMPLE_CONFIRM:
		if (open) {
			stop_on(s, now, s->tuned, out, 0);
			return;
		}
		if (confirm_over(s, now, carrier)) {
			sample_start_or_return(s, now, out);
			return;
		}
		set_output(s, out, 0);
		return;
	default:	// off, transmitting
		set_output(s, out, 0);
		return;
	}
}

void s6_scan_ptt(s6_scan_t *s, uint32_t now, bool down, s6_scan_out_t *out)
{
	if (s->state == S6_SCAN_OFF) {
		set_output(s, out, 0);
		return;
	}
	if (down) {
		s->state = S6_SCAN_TX;
		s->home = s->selected;
		set_output(s, out, tune_to(s, s->selected));
		return;
	}
	if (s->state == S6_SCAN_TX) {
		// After the transmission: 5 s on the selected channel (a reply opens a call there)
		s->home = s->selected;
		s->state = S6_SCAN_HOLD;
		s->cooldown = false;	// no cooldown bar after a transmission
		build_sample_list(s);
		s->sample_deadline = now + s->config.sample_ms;
		s->hold_deadline = now + S6_SCAN_HOLD_PRIORITY_MS;
	}
	set_output(s, out, 0);
}

void s6_scan_set_selected(s6_scan_t *s, uint32_t now, int16_t selected, s6_scan_out_t *out)
{
	(void)now;
	s->selected = selected;
	resolve_priorities(s);
	if (s->state == S6_SCAN_CALL || s->state == S6_SCAN_HOLD)
		build_sample_list(s);
	set_output(s, out, 0);
}

void s6_scan_skip_check(s6_scan_t *s, uint32_t now, s6_scan_out_t *out)
{
	int16_t p1_was = s->p1;
	bool stopped = s->state == S6_SCAN_CALL || s->state == S6_SCAN_HOLD;
	bool looking = s->state == S6_SCAN_LOOK || s->state == S6_SCAN_CONFIRM;

	if (s->state == S6_SCAN_OFF)
		return;
	resolve_priorities(s);
	if (s->is_skipped != NULL && ((stopped && s->home > 0 && s->is_skipped(s->ctx, s->home)) ||
				      (looking && s->tuned > 0 && s->is_skipped(s->ctx, s->tuned)))) {
		s->cooldown = false;
		set_output(s, out, look_next(s, now));	// as at the end of a hold: the screen shows the selected channel again
		return;
	}
	if (stopped && s->p1 != p1_was)
		build_sample_list(s);
	set_output(s, out, 0);
}

static bool sampling(const s6_scan_t *s)
{
	return s->state == S6_SCAN_SAMPLE_LOOK || s->state == S6_SCAN_SAMPLE_CONFIRM;
}

bool s6_scan_call_in_progress(const s6_scan_t *s)
{
	return s->state == S6_SCAN_CALL || (sampling(s) && s->sample_return == S6_SCAN_CALL);
}

void s6_scan_user_pause(s6_scan_t *s, uint32_t now, int16_t ch, uint32_t ms, s6_scan_out_t *out)
{
	if (s->state == S6_SCAN_OFF || s->state == S6_SCAN_TX || ch <= 0 || s6_scan_call_in_progress(s)) {
		set_output(s, out, 0);
		return;
	}
	if (s->home == ch && (s->state == S6_SCAN_HOLD || sampling(s))) {
		// Already held there: at least ms more (a sample under way goes back there); the knob or a key: no cooldown bar
		s->cooldown = false;
		if ((int32_t)(s->hold_deadline - (now + ms)) < 0)
			s->hold_deadline = now + ms;
		set_output(s, out, 0);
		return;
	}
	s->home = ch;
	s->state = S6_SCAN_HOLD;
	s->cooldown = false;
	build_sample_list(s);
	s->sample_deadline = now + s->config.sample_ms;
	s->hold_deadline = now + ms;
	set_output(s, out, tune_to(s, ch));
}

bool s6_scan_nuisance_delete(s6_scan_t *s, uint32_t now, s6_scan_out_t *out)
{
	int16_t ch = s->home;

	if ((s->state != S6_SCAN_CALL && s->state != S6_SCAN_HOLD) || ch == 0 || ch == s->selected || is_p1(s, ch)) {
		set_output(s, out, 0);
		return false;
	}
	if (!is_nuisance(s, ch)) {
		s->nuisance[s->nuisance_next] = ch;
		s->nuisance_next = (uint8_t)((s->nuisance_next + 1) % S6_SCAN_MAX_NUISANCE);
		if (s->nuisance_count < S6_SCAN_MAX_NUISANCE)
			s->nuisance_count++;
	}
	set_output(s, out, look_next(s, now));
	return true;
}

bool s6_scan_list_has(const int16_t *list, int count, int16_t ch)
{
	if (ch <= 0)
		return false;
	for (int i = 0; i < count && i < S6_SCAN_MAX_NUISANCE; i++)
		if (list[i] == ch)
			return true;
	return false;
}

int s6_scan_list_remove(int16_t *list, int count, uint8_t *next, int16_t ch)
{
	int16_t ordered[S6_SCAN_MAX_NUISANCE];
	int kept = 0;

	if (count > S6_SCAN_MAX_NUISANCE)
		count = S6_SCAN_MAX_NUISANCE;
	// Oldest first: a full ring starts at *next
	for (int i = 0; i < count; i++) {
		int16_t c = list[count < S6_SCAN_MAX_NUISANCE ? i : (*next + i) % S6_SCAN_MAX_NUISANCE];

		if (c != ch)
			ordered[kept++] = c;
	}
	for (int i = 0; i < S6_SCAN_MAX_NUISANCE; i++)
		list[i] = i < kept ? ordered[i] : 0;
	*next = (uint8_t)(kept % S6_SCAN_MAX_NUISANCE);
	return kept;
}

bool s6_scan_call_light_allowed(const s6_scan_t *s)
{
	return s->state == S6_SCAN_OFF || is_p1(s, s->tuned);
}

bool s6_scan_cooldown_p1(const s6_scan_t *s)
{
	return is_p1(s, s->home);
}

int16_t s6_scan_cooldown(const s6_scan_t *s, uint32_t now_ms)
{
	// Full during a call, also while a sample is taken from it
	if (s6_scan_call_in_progress(s))
		return 1000;
	if (!s->cooldown || s->cooldown_ms == 0 || (s->state != S6_SCAN_HOLD && (!sampling(s) || s->sample_return != S6_SCAN_HOLD)))
		return -1;

	int32_t left = (int32_t)(s->hold_deadline - now_ms);

	if (left <= 0)
		return 0;
	if ((uint32_t)left >= s->cooldown_ms)
		return 1000;
	return (int16_t)((uint32_t)left * 1000u / s->cooldown_ms);
}
