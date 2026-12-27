// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the battery rules (s6_battery.h)
#include <string.h>
#include "config.h"
#include "radio/s6_battery.h"

#if CONFIG_S6_TONES

// The UV390's discharge table (its s6_battery.c, S6_BAT_TABLE): millivolts against percent
static const struct { uint16_t mv; uint8_t pct; } curve[] = {
	{ 8250, 100 }, { 8200, 96 }, { 8100, 90 }, { 8000, 84 }, { 7900, 78 }, { 7800, 72 }, { 7700, 67 }, { 7600, 61 },
	{ 7500, 56 }, { 7400, 49 }, { 7300, 36 }, { 7200, 22 }, { 7100, 12 }, { 7000, 6 }, { 6900, 0 },
};

uint16_t s6_batt_exact_c(uint16_t mv)
{
	if (mv >= curve[0].mv)
		return 10000;
	for (unsigned i = 1; i < sizeof(curve) / sizeof(curve[0]); i++) {
		if (mv >= curve[i].mv)
			return (uint16_t)(curve[i].pct * 100u + (uint32_t)(mv - curve[i].mv) * (curve[i - 1].pct - curve[i].pct) * 100u /
									(uint32_t)(curve[i - 1].mv - curve[i].mv));
	}
	return 0;
}

bool s6_batt_rested(s6_batt_rest_t *r, uint32_t now, bool transmitting)
{
	if (!r->started) {
		r->started = true;
		r->rested_ms = now;
	}
	if (transmitting) {
		r->tx_seen = true;
		r->tx_end_ms = now;
		return false;
	}
	if (!r->tx_seen || now - r->tx_end_ms >= S6_BATT_TX_SETTLE_MS) {
		r->tx_seen = false;
		r->rested_ms = now;
		return true;
	}
	return now - r->rested_ms >= S6_BATT_STALE_MS && now - r->tx_end_ms >= S6_BATT_QUICK_MS;
}

uint8_t s6_batt_shown_tick(s6_batt_shown_t *s, uint32_t now_ms, uint16_t exact_c, bool transmitting)
{
	uint8_t rounded = (uint8_t)((exact_c + 50u) / 100u > 100u ? 100u : (exact_c + 50u) / 100u);

	if (!s->ready) {
		s->shown = rounded;
		s->ready = true;
	}
	if (!s6_batt_rested(&s->rest, now_ms, transmitting))
		return s->shown;
	int32_t d = (int32_t)exact_c - (int32_t)s->shown * 100;

	if (d >= (int32_t)S6_BATT_HOLD_C || d <= -(int32_t)S6_BATT_HOLD_C)
		s->shown = rounded;
	return s->shown;
}

// 0 % is a real level: the percent stays at 0 below the empty voltage, so it is reached and held until the switch-off
static const uint8_t lines[S6_LOWBAT_LEVELS + 1] = { 0, 10, 2, 0 };
static const uint32_t intervals[S6_LOWBAT_LEVELS + 1] = { 0, 10u * 60u * 1000u, 5u * 60u * 1000u, 30000u };

static bool reached(uint32_t now, uint32_t at)
{
	return (int32_t)(now - at) >= 0;
}

void s6_lowbat_init(s6_lowbat_t *s)
{
	memset(s, 0, sizeof(*s));
}

uint8_t s6_lowbat_line(uint8_t level)
{
	return level <= S6_LOWBAT_LEVELS ? lines[level] : 0;
}

uint32_t s6_lowbat_interval_ms(uint8_t level)
{
	return level <= S6_LOWBAT_LEVELS ? intervals[level] : 0;
}

// The deepest level whose line the percent is at or below (0: none)
static uint8_t level_for(int percent)
{
	uint8_t level = 0;

	for (uint8_t i = 1; i <= S6_LOWBAT_LEVELS; i++)
		if (percent <= (int)lines[i])
			level = i;
	return level;
}

bool s6_lowbat_tick(s6_lowbat_t *s, uint32_t now, int percent, bool transmitting)
{
	bool rested = s6_batt_rested(&s->rest, now, transmitting);
	uint32_t passed = now - s->last_ms;

	s->last_ms = now;
	if (!rested) {			// no reading counts now: the counts stand still
		for (uint8_t i = 1; i <= S6_LOWBAT_LEVELS; i++)
			s->below_ms[i] += passed;
		s->above_ms += passed;
	}
	if (transmitting) {
		s->in_tx = true;
		if (s->level > 0 && reached(now, s->next_ms))
			s->due = true;
		return s->due;
	}
	if (s->in_tx) {
		s->in_tx = false;
		s->tx_seen = true;
		s->tx_end_ms = now;
	}
	if (rested) {
		uint8_t held = 0;

		for (uint8_t i = 1; i <= S6_LOWBAT_LEVELS; i++) {
			if (percent <= (int)lines[i]) {
				if (!s->below[i]) {
					s->below[i] = true;
					s->below_ms[i] = now;
				}
				if (reached(now, s->below_ms[i] + S6_LOWBAT_HOLD_MS))
					held = i;
			} else {
				s->below[i] = false;
			}
		}
		if (held > s->level) {
			// A deeper level: one beep-beep now, then its interval
			s->level = held;
			s->above = false;
			s->due = true;
			s->next_ms = now + intervals[held];
		} else if (s->level > 0) {
			if (percent >= (int)lines[s->level] + S6_LOWBAT_RECOVER_POINTS) {
				if (!s->above) {
					s->above = true;
					s->above_ms = now;
				} else if (reached(now, s->above_ms + S6_LOWBAT_RECOVER_MS)) {
					// Recovered (a charger, or rest): the level that fits the percent, no beep now
					uint8_t fits = level_for(percent);

					s->above = false;
					if (fits < s->level) {
						s->level = fits;
						s->due = false;
						s->next_ms = now + intervals[fits];
					}
				}
			} else {
				s->above = false;
			}
		}
	}
	if (s->level > 0 && !s->due && reached(now, s->next_ms))
		s->due = true;
	if (s->level == 0)
		s->due = false;
	// Not in the first second after a transmission: its own tone sounds then
	if (s->due && s->tx_seen && !reached(now, s->tx_end_ms + S6_LOWBAT_AFTER_TX_MS))
		return false;
	return s->due;
}

void s6_lowbat_played(s6_lowbat_t *s, uint32_t now)
{
	s->due = false;
	if (s->level > 0)
		s->next_ms = now + intervals[s->level];
}

bool s6_cutoff_step(s6_cutoff_t *c, uint32_t now_ms, uint16_t mv, uint16_t limit_mv)
{
	if (mv == 0 || limit_mv == 0)
		return false;
	uint32_t dt = c->started ? now_ms - c->last_ms : 0;

	c->started = true;
	c->last_ms = now_ms;
	if (mv < limit_mv)
		c->below_ms += dt;
	else
		c->below_ms = c->below_ms > dt ? c->below_ms - dt : 0;
	return c->below_ms > S6_CUTOFF_TOTAL_MS;
}

uint16_t s6_cutoff_limit(s6_cutoff_t *c, uint32_t now_ms, bool transmitting, uint16_t idle_mv, uint16_t tx_mv)
{
	if (transmitting) {
		c->tx = true;
		c->tx_end_ms = now_ms;
	} else if (c->tx && now_ms - c->tx_end_ms >= S6_CUTOFF_TX_TAIL_MS) {
		c->tx = false;
	}
	return c->tx ? tx_mv : idle_mv;
}

#endif
