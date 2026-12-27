// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the battery rules, as the UV390 1.5.0 has them (its functions/s6_battery.c, s6_lowbat.c, s6_cutoff.h and
// batteryAndPowerManagement.c): the percent shown, the three low battery levels with their beep-beep, and the
// switch-off before the pack is run flat. No hardware here: the radio core feeds one reading a second and says when it
// transmits. The percent comes from the UV390's discharge table (its battery run 1, a 2200 mAh two-cell pack: 100 % at
// 8.25 V, 0 % at 6.9 V); the switch-off voltages are the board's (board_t.s6_batt_off_mv, s6_batt_off_tx_mv)
#ifndef S6_BATTERY_H
#define S6_BATTERY_H

#include <stdbool.h>
#include <stdint.h>

// --- The percent shown ---
#define S6_BATT_HOLD_C		75u	// it changes when the exact percent is 0.75 points or more away from it
#define S6_BATT_TX_SETTLE_MS	30000u	// frozen while transmitting and this long after (the voltage sags under the load)

// When a reading counts (the UV390's s6_bat_rest.h): 30 s after a transmission; when there was none for 2 minutes, 5 s
// after one is enough, so that many short overs do not keep a flat battery hidden
#define S6_BATT_STALE_MS	120000u
#define S6_BATT_QUICK_MS	5000u

typedef struct {
	bool started, tx_seen;
	uint32_t tx_end_ms;	// the last time a transmission was seen
	uint32_t rested_ms;	// the last time the radio had rested
} s6_batt_rest_t;

bool s6_batt_rested(s6_batt_rest_t *r, uint32_t now_ms, bool transmitting);

typedef struct {
	bool ready;		// shown is valid
	s6_batt_rest_t rest;
	uint8_t shown;		// 0..100
} s6_batt_shown_t;

// The exact percent in hundredths, 0..10000: the UV390's table, straight lines between its points
uint16_t s6_batt_exact_c(uint16_t mv);
// One step: returns the percent to show
uint8_t s6_batt_shown_tick(s6_batt_shown_t *s, uint32_t now_ms, uint16_t exact_c, bool transmitting);

// --- The low battery beep-beep: 10 % every 10 min, 2 % every 5 min, 0 % every 30 s ---
#define S6_LOWBAT_LEVELS	3
#define S6_LOWBAT_HOLD_MS	30000u	// the percent at or below a line this long enters the level
#define S6_LOWBAT_RECOVER_POINTS 3	// a level is left at its line + 3 points ...
#define S6_LOWBAT_RECOVER_MS	60000u	// ... held this long
#define S6_LOWBAT_AFTER_TX_MS	1000u	// a beep that fell due during a transmission: this long after it

typedef struct {
	uint8_t level;				// 0 none, 1 (10 %), 2 (2 %), 3 (0 %)
	bool below[S6_LOWBAT_LEVELS + 1];	// the percent at or below the level's line since below_ms (no break)
	uint32_t below_ms[S6_LOWBAT_LEVELS + 1];
	bool above;				// the percent at the level's line + 3 or more since above_ms
	uint32_t above_ms;
	bool due;				// a beep-beep is to play (s6_lowbat_played clears it)
	uint32_t next_ms;			// the level's next one
	bool tx_seen, in_tx;
	s6_batt_rest_t rest;
	uint32_t last_ms;			// the last reading: the counts stand still while no reading counts
	uint32_t tx_end_ms;
} s6_lowbat_t;

void s6_lowbat_init(s6_lowbat_t *s);
uint8_t s6_lowbat_line(uint8_t level);		// 10, 2, 0
uint32_t s6_lowbat_interval_ms(uint8_t level);	// 10 min, 5 min, 30 s
// Every reading: true when the beep-beep is to play now. The caller plays it when the speaker is free and then calls
// s6_lowbat_played; until then this keeps returning true.
// While transmitting too, so that it can be heard behind the voice, where the radio can do that
bool s6_lowbat_tick(s6_lowbat_t *s, uint32_t now_ms, int percent, bool transmitting);
void s6_lowbat_played(s6_lowbat_t *s, uint32_t now_ms);

// --- The switch-off for a flat battery: 30 s in total of readings below the limit in force. Two limits, as the
// UV390's s6_cutoff.h: a lower one while the radio sends and 3 s after (the load pulls the voltage down), so that it
// does not switch off too early in an over, and the idle one, so that the pack is not run flat ---
#define S6_CUTOFF_TOTAL_MS	30000u
#define S6_CUTOFF_TX_TAIL_MS	3000u

typedef struct {
	bool tx;		// sending, or in the 3 s after
	uint32_t tx_end_ms;	// the last step that was sending
	bool started;
	uint32_t last_ms;	// the reading before
	uint32_t below_ms;	// time below the limit, counted up below it and down above it
} s6_cutoff_t;

// One reading (mv 0: none, ignored). True: the battery is flat, switch off
bool s6_cutoff_step(s6_cutoff_t *c, uint32_t now_ms, uint16_t mv, uint16_t limit_mv);
// The limit in force now; once a step, before s6_cutoff_step
uint16_t s6_cutoff_limit(s6_cutoff_t *c, uint32_t now_ms, bool transmitting, uint16_t idle_mv, uint16_t tx_mv);

#endif
