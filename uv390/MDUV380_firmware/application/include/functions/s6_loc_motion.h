/*
 * S6 1.3.61: the "Now" Course and Speed on Location Info page 2.
 * Replaces 1.3.59's 5 s averages and 60 s grey hold.
 *
 * - "Now" is the latest receiver reading (one RMC sentence a second): no averaging.
 * - Moving and stopped have two thresholds so the screen does not flicker, on the latest reading: moving above
 *   2 km/h, stopped below 1 km/h; in between the state stays as it was. A new state (no reading yet) is stopped.
 * - Moving: the latest Speed and Course (Course "---" when the reading has none). Stopped: Speed 0, Course "---".
 *   Nothing is held and nothing is grey.
 * - All times are the radio's uptime tick (ticksGetMillis), never the RTC; uint32_t differences survive the wrap.
 *   No reading for S6_LOC_GAP_MS (GPS off, a stalled receiver) shows "---" and starts again, stopped; a lost fix
 *   (s6LocMotionReset) too.
 * - For the Location Info screen only: nothing that goes over the air or to another feature reads this (check_159).
 *
 * Header only (static inline), so the host test runs the code the radio runs. Negative controls for the host test:
 * S6_LOC_NEG_NO_HYSTERESIS (one threshold), S6_LOC_NEG_STOPPED_RAW (stopped shows the raw speed and course),
 * S6_LOC_NEG_AVERAGED (a 5 s mean of the speed instead of the latest reading).
 */
#ifndef _S6_LOC_MOTION_H_
#define _S6_LOC_MOTION_H_

#include <stdbool.h>
#include <stdint.h>

#if defined(__arm__) && (defined(S6_LOC_NEG_NO_HYSTERESIS) || defined(S6_LOC_NEG_STOPPED_RAW) || \
		defined(S6_LOC_NEG_AVERAGED))
#error "S6_LOC_NEG_* are host test negative controls only"
#endif

#define S6_LOC_GAP_MS       5000U  // no reading for this long: "---"
// km/h = hundredths of a knot x 1852 / 100000
#define S6_LOC_MOVING_HKN_X1852  200000U // above 2 km/h: moving
#if defined(S6_LOC_NEG_NO_HYSTERESIS)
#define S6_LOC_STOPPED_HKN_X1852 200000U // negative control: one threshold, the screen flickers
#else
#define S6_LOC_STOPPED_HKN_X1852 100000U // below 1 km/h: stopped
#endif

typedef enum
{
	S6_LOC_SHOW_NONE = 0, // "---" for both
	S6_LOC_SHOW_LIVE,     // moving: the latest Speed and Course
	S6_LOC_SHOW_STOPPED   // stopped: Speed 0, Course "---"
} s6LocShow_t;

typedef struct
{
	bool     any;
	bool     moving;
	bool     hasCourse;
	uint16_t hkn;      // the latest speed, hundredths of a knot (0 when the reading has none)
	uint16_t cdeg;     // the latest course, hundredths of a degree
	uint32_t lastFeed;
#if defined(S6_LOC_NEG_AVERAGED)
	uint32_t t[8];
	uint16_t h[8];
	uint8_t  head;
#endif
} s6LocMotion_t;

static inline void s6LocMotionReset(s6LocMotion_t *st)
{
	uint8_t *p = (uint8_t *)st;
	for (unsigned i = 0; i < sizeof(*st); i++)
	{
		p[i] = 0;
	}
}

// One receiver reading (one RMC sentence with a fix). now = ticksGetMillis().
static inline void s6LocMotionFeed(s6LocMotion_t *st, uint32_t now, bool hasSpeed, uint16_t hkn, bool hasCourse, uint16_t cdeg)
{
	if (st->any && ((uint32_t)(now - st->lastFeed) > S6_LOC_GAP_MS))
	{
		s6LocMotionReset(st); // a stalled receiver or GPS off: start again, stopped
	}
	st->any = true;
	st->lastFeed = now;
	st->hkn = (hasSpeed ? hkn : 0U);
	st->hasCourse = (hasSpeed && hasCourse);
	st->cdeg = ((cdeg >= 36000U) ? (uint16_t)(cdeg % 36000U) : cdeg);
#if defined(S6_LOC_NEG_AVERAGED)
	st->t[st->head] = now | 1U;
	st->h[st->head] = st->hkn;
	st->head = (uint8_t)((st->head + 1U) % 8U);
	uint32_t sum = 0U, n = 0U;
	for (unsigned i = 0; i < 8U; i++)
	{
		if ((st->t[i] != 0U) && ((uint32_t)(now - st->t[i]) < 5000U))
		{
			sum += st->h[i];
			n++;
		}
	}
	st->hkn = (uint16_t)((n > 0U) ? (sum / n) : 0U);
#endif
	uint32_t x = (uint32_t)st->hkn * 1852U;
	if ((st->moving == false) && (x > S6_LOC_MOVING_HKN_X1852))
	{
		st->moving = true;
	}
	else if (st->moving && (x < S6_LOC_STOPPED_HKN_X1852))
	{
		st->moving = false;
	}
}

// What the screen shows now. hkn / cdeg / hasCourse are filled for LIVE and STOPPED (STOPPED: 0 and no course).
static inline s6LocShow_t s6LocMotionShown(const s6LocMotion_t *st, uint32_t now, uint16_t *hkn, uint16_t *cdeg, bool *hasCourse)
{
	if ((st->any == false) || ((uint32_t)(now - st->lastFeed) > S6_LOC_GAP_MS))
	{
		return S6_LOC_SHOW_NONE;
	}
#if !defined(S6_LOC_NEG_STOPPED_RAW)
	if (st->moving == false)
	{
		*hkn = 0U;
		*cdeg = 0U;
		*hasCourse = false;
		return S6_LOC_SHOW_STOPPED;
	}
#endif
	*hkn = st->hkn;
	*cdeg = st->cdeg;
	*hasCourse = st->hasCourse;
	return (st->moving ? S6_LOC_SHOW_LIVE : S6_LOC_SHOW_STOPPED);
}

// The radio's one state (gps.c): fed and reset there, read by the Location Info screen (menuGPS.c) only
extern s6LocMotion_t s6LocMotion;

#endif
