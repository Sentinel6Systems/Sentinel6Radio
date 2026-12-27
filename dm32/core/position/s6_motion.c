// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: Course and Speed now and over the last minutes (s6_motion.h)
#include "config.h"
#if CONFIG_S6_CODEPLUG
#include <string.h>
#include <math.h>
#include "position/s6_motion.h"

#define GAP_MS		5000u
#define MOVING		200000u		// hundredths of a knot x 1852: above 2 km/h
#define STOPPED		100000u		// below 1 km/h
#define MIN_DIST_M	50.0
#define EARTH_M		6371008.8
#define PI		3.14159265358979323846

void s6_motion_reset(s6_motion_t *m)
{
	memset(m, 0, sizeof(*m));
}

void s6_motion_feed(s6_motion_t *m, uint32_t now, uint16_t kn100, uint16_t course100)
{
	if (m->any && now - m->at > GAP_MS)
		s6_motion_reset(m);
	m->any = true;
	m->at = now;
	m->kn100 = kn100 != S6_MOTION_NONE16 ? kn100 : 0;
	m->course100 = kn100 != S6_MOTION_NONE16 && course100 != S6_MOTION_NONE16 ? course100 % 36000u : S6_MOTION_NONE16;
	uint32_t x = m->kn100 * 1852u;

	if (x > MOVING)
		m->moving = true;
	else if (x < STOPPED)
		m->moving = false;
}

s6_motion_show_t s6_motion_shown(const s6_motion_t *m, uint32_t now, uint16_t *kn100, uint16_t *course100)
{
	*kn100 = 0;
	*course100 = S6_MOTION_NONE16;
	if (!m->any || now - m->at > GAP_MS)
		return S6_MOTION_NONE;
	if (!m->moving)
		return S6_MOTION_STOPPED;
	*kn100 = m->kn100;
	*course100 = m->course100;
	return S6_MOTION_LIVE;
}

void s6_track_feed(s6_track_t *k, uint32_t now, int32_t lat, int32_t lon)
{
	if (k->count > 0 && now - k->stored < S6_TRACK_STEP_MS)
		return;
	k->lat[k->head] = lat;
	k->lon[k->head] = lon;
	k->t[k->head] = k->stored = now;
	k->head = (uint8_t)((k->head + 1u) % S6_TRACK_N);
	if (k->count < S6_TRACK_N)
		k->count++;
}

// The oldest position not older than max_age, -1: none
static int oldest(const s6_track_t *k, uint32_t now, uint32_t max_age)
{
	int ref = -1;

	for (unsigned i = 0; i < k->count; i++) {
		unsigned at = (k->head + S6_TRACK_N - 1u - i) % S6_TRACK_N;

		if (now - k->t[at] > max_age)
			break;
		ref = (int)at;
	}
	return ref;
}

void s6_track_ref(const s6_track_t *k, uint32_t now, s6_track_ref_t *r)
{
	int i = oldest(k, now, S6_TRACK_WINDOWS * S6_TRACK_WINDOW_MS + S6_TRACK_SLACK_MS);
	uint32_t steps = i < 0 ? 0 : (now - k->t[i]) / S6_TRACK_WINDOW_MS;

	memset(r, 0, sizeof(*r));
	if (steps == 0)
		return;
	steps = steps > S6_TRACK_WINDOWS ? S6_TRACK_WINDOWS : steps;
	i = oldest(k, now, steps * S6_TRACK_WINDOW_MS + S6_TRACK_SLACK_MS);
	r->window_min = (uint8_t)(steps * (S6_TRACK_WINDOW_MS / 60000u));
	if (i < 0)
		return;		// no fix for minutes: even the newest is too old for the window; nothing to show (age 0)
	r->lat = k->lat[i];
	r->lon = k->lon[i];
	r->age_ms = now - k->t[i];
}

bool s6_track_shown(const s6_track_ref_t *r, int32_t lat, int32_t lon, uint16_t *kn100, uint16_t *course100)
{
	const double k = PI / (180.0 * 1e7);

	*kn100 = 0;
	*course100 = S6_MOTION_NONE16;
	if (r->window_min == 0 || r->age_ms < S6_TRACK_WINDOW_MS)
		return false;
	double p1 = r->lat * k, p2 = lat * k;
	double sdp = sin((double)((int64_t)lat - r->lat) * k / 2.0), dl = (double)((int64_t)lon - r->lon) * k, sdl = sin(dl / 2.0);
	double a = sdp * sdp + cos(p1) * cos(p2) * sdl * sdl;
	double d = 2.0 * EARTH_M * asin(sqrt(a > 1.0 ? 1.0 : a));
	double v = d * 1000.0 / (double)r->age_ms * (360000.0 / 1852.0);

	*kn100 = (uint16_t)(v > 65535.0 ? 65535.0 : v + 0.5);
	if (d < MIN_DIST_M)
		return true;
	// cos p1 sin p2 - sin p1 cos p2 cos dl, without the difference of two near-equal terms
	double y = sin(dl) * cos(p2), x = sin(p2 - p1) + 2.0 * sin(p1) * cos(p2) * sdl * sdl;
	double b = atan2(y, x) * (18000.0 / PI);
	uint32_t c = (uint32_t)((b < 0.0 ? b + 36000.0 : b) + 0.5);

	*course100 = (uint16_t)(c >= 36000u ? c - 36000u : c);
	return true;
}
#endif
