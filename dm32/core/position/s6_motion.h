// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: Course and Speed for Location Info's second page, as the UV390 1.5.0 has them (functions/s6_loc_motion.h,
 * s6_loc_track.h). Pure C; position.c feeds both with every RMC sentence that has a fix.
 *
 * "Now" is the latest reading. Moving starts above 2 km/h and ends below 1 km/h, so a radio that stands still does not
 * flicker; stopped: Speed 0, no Course. No reading for 5 seconds: nothing is shown.
 *
 * "Last n min" is from the oldest position in the window to here. A position is kept every 30 seconds for 30 minutes;
 * the window is 5, 10 ... 30 minutes, as long as the positions reach back. Under 5 minutes: nothing. Under 50 m
 * apart: no Course.
 */
#ifndef S6_MOTION_H
#define S6_MOTION_H

#include <stdbool.h>
#include <stdint.h>

#define S6_MOTION_NONE16	0xFFFFu		// a reading without this value
#define S6_TRACK_N		61u		// 30 minutes of one every 30 s, and the newest
#define S6_TRACK_STEP_MS	30000u
#define S6_TRACK_WINDOW_MS	300000u		// the window's step, and the shortest one
#define S6_TRACK_WINDOWS	6u		// 30 minutes
#define S6_TRACK_SLACK_MS	35000u		// a window reaches one step and 5 s further back

typedef enum { S6_MOTION_NONE, S6_MOTION_LIVE, S6_MOTION_STOPPED } s6_motion_show_t;

typedef struct {
	bool any, moving;
	uint16_t kn100, course100;	// hundredths of a knot and of a degree; course S6_MOTION_NONE16: none
	uint32_t at;
} s6_motion_t;

void s6_motion_reset(s6_motion_t *m);
void s6_motion_feed(s6_motion_t *m, uint32_t now, uint16_t kn100, uint16_t course100);
// What to show now. kn100 0 and course100 S6_MOTION_NONE16 when stopped
s6_motion_show_t s6_motion_shown(const s6_motion_t *m, uint32_t now, uint16_t *kn100, uint16_t *course100);

typedef struct {
	int32_t lat[S6_TRACK_N], lon[S6_TRACK_N];	// 1e-7 degree
	uint32_t t[S6_TRACK_N];
	uint32_t stored;
	uint8_t head, count;
} s6_track_t;

typedef struct {
	uint8_t window_min;	// 0: under 5 minutes, and no position below
	int32_t lat, lon;	// the oldest position in the window
	uint32_t age_ms;
} s6_track_ref_t;

void s6_track_feed(s6_track_t *k, uint32_t now, int32_t lat, int32_t lon);
void s6_track_ref(const s6_track_t *k, uint32_t now, s6_track_ref_t *r);
// From there to here. False: no window yet. course100 S6_MOTION_NONE16: under 50 m
bool s6_track_shown(const s6_track_ref_t *r, int32_t lat, int32_t lon, uint16_t *kn100, uint16_t *course100);

#endif
