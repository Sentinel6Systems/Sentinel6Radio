/*
 * S6 1.3.60 / 1.3.61: the history Course and Speed on Location Info page 2 (1.3.61: the window grows with the
 * time travelled).
 *
 * - A position is kept every 30 s while there is a fix (S6_LOC_TRACK_STEP_MS), 61 of them: 30 minutes. Times are the
 *   radio's uptime tick (ticksGetMillis), never the RTC; uint32_t differences survive the wrap.
 * - The window: "---" for the first 5 minutes of history; then 5, 10, 15, 20, 25 and 30 minutes, moving up at each full
 *   5 minutes of history; at 30 it stays at 30 and rolls on. The screen labels it "Last 5 min" ... "Last 30 min".
 *   History here is the age of the oldest position kept within 30 minutes and one step (S6_LOC_TRACK_SLACK_MS); a
 *   longer gap (GPS off 40 min) starts the window over.
 * - Course: the bearing from the oldest position in the window to the current position (true north; the screen adds
 *   the T / M / G letter). Speed: the straight-line distance between the two divided by the time between them: the
 *   pace over the interval, stops included. A window of W minutes takes positions up to W minutes and one step old,
 *   so its reference is always at least W minutes back (the positions are 30-31 s apart).
 * - Under 50 m apart (S6_LOC_TRACK_MIN_DIST_M): Course "---", Speed still shown. A reference under 5 minutes old
 *   (only after a lost fix inside the window) shows "---".
 * - A lost fix stores nothing (gps.c feeds only with a fix). GPS Off / On keeps the history. Power off starts it over
 *   (it lives in CCM RAM, zeroed by gpsInit at start-up).
 * - For the Location Info screen only: nothing that goes over the air or to another feature reads it (check_160).
 *
 * Positions in whole 1/10,000,000 degrees (about 1 cm). Header only (static inline), so the host test runs the code the
 * radio runs. Negative controls for the host test: S6_LOC_TRACK_NEG_NO_MIN_SPAN, S6_LOC_TRACK_NEG_NO_MIN_DIST,
 * S6_LOC_TRACK_NEG_NEWEST_REF, S6_LOC_TRACK_NEG_REVERSED, S6_LOC_TRACK_NEG_FIXED_WINDOW (always 30 min, as 1.3.60),
 * S6_LOC_TRACK_NEG_NO_SLACK (the window cut at W minutes exactly).
 */
#ifndef _S6_LOC_TRACK_H_
#define _S6_LOC_TRACK_H_

#include <stdbool.h>
#include <stdint.h>
#include <math.h>

#if defined(__arm__) && (defined(S6_LOC_TRACK_NEG_NO_MIN_SPAN) || defined(S6_LOC_TRACK_NEG_NO_MIN_DIST) || \
		defined(S6_LOC_TRACK_NEG_NEWEST_REF) || defined(S6_LOC_TRACK_NEG_REVERSED) || \
		defined(S6_LOC_TRACK_NEG_FIXED_WINDOW) || defined(S6_LOC_TRACK_NEG_NO_SLACK))
#error "S6_LOC_TRACK_NEG_* are host test negative controls only"
#endif

#define S6_LOC_TRACK_N            61U        // 30 minutes of one every 30 s, plus the newest
#define S6_LOC_TRACK_STEP_MS      30000U
#define S6_LOC_TRACK_SPAN_MS      1800000U   // 30 minutes: the longest window
#define S6_LOC_TRACK_MIN_SPAN_MS  300000U    // 5 minutes: "---" before; also the window's step
#if defined(S6_LOC_TRACK_NEG_NO_SLACK)
#define S6_LOC_TRACK_SLACK_MS     0U         // negative control: the window cut at W minutes exactly
#else
#define S6_LOC_TRACK_SLACK_MS     35000U     // one step (30 s) and 5 s: positions up to W min 35 s old are in the window
#endif
#define S6_LOC_TRACK_MIN_DIST_M   50.0
#define S6_LOC_TRACK_E7           10000000.0
#define S6_LOC_EARTH_M            6371008.8  // mean Earth radius

typedef struct
{
	int32_t  lat[S6_LOC_TRACK_N]; // 1e-7 degree
	int32_t  lon[S6_LOC_TRACK_N];
	uint32_t t[S6_LOC_TRACK_N];   // ticksGetMillis()
	uint8_t  head;                // the next slot to write
	uint8_t  count;
	uint32_t lastStored;
} s6LocTrack_t;

typedef enum
{
	S6_LOC_TRACK_NONE = 0, // "---" for both
	S6_LOC_TRACK_SPEED,    // Speed only (under 50 m apart)
	S6_LOC_TRACK_BOTH      // Course and Speed
} s6LocTrackShow_t;

static inline void s6LocTrackReset(s6LocTrack_t *st)
{
	uint8_t *p = (uint8_t *)st;
	for (unsigned i = 0; i < sizeof(*st); i++)
	{
		p[i] = 0;
	}
}

static inline int32_t s6LocTrackE7(double deg)
{
	double v = deg * S6_LOC_TRACK_E7;
	return (int32_t)((v < 0.0) ? (v - 0.5) : (v + 0.5));
}

// One position with a fix (gps.c, each RMC). Kept when it is the first or 30 s after the last one kept.
static inline void s6LocTrackFeed(s6LocTrack_t *st, uint32_t now, double latDeg, double lonDeg)
{
	if ((st->count > 0U) && ((uint32_t)(now - st->lastStored) < S6_LOC_TRACK_STEP_MS))
	{
		return;
	}
	st->lat[st->head] = s6LocTrackE7(latDeg);
	st->lon[st->head] = s6LocTrackE7(lonDeg);
	st->t[st->head] = now;
	st->head = (uint8_t)((st->head + 1U) % S6_LOC_TRACK_N);
	if (st->count < S6_LOC_TRACK_N)
	{
		st->count++;
	}
	st->lastStored = now;
}

// Distance (m) and initial true bearing (hundredths of a degree) from a to b, in whole 1e-7 degrees. Stable for short
// distances: the latitude and longitude differences are taken in whole numbers.
static inline double s6LocTrackDistBearing(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2, uint16_t *cdeg)
{
	const double k = 3.14159265358979323846 / (180.0 * S6_LOC_TRACK_E7);
	int64_t dLonE7 = (int64_t)lon2 - (int64_t)lon1; // 64 bits: across 180 degrees it is near +-360, which the sines
	                                                 // below take as near 0 (tested: east / west across 180 degrees)
	double p1 = (double)lat1 * k, p2 = (double)lat2 * k;
	double dp = (double)((int64_t)lat2 - (int64_t)lat1) * k;
	double dl = (double)dLonE7 * k;
	double sdp = sin(dp / 2.0), sdl = sin(dl / 2.0);
	double a = (sdp * sdp) + (cos(p1) * cos(p2) * sdl * sdl);
	a = ((a > 1.0) ? 1.0 : a);
	double d = 2.0 * S6_LOC_EARTH_M * asin(sqrt(a));
	// cos p1 sin p2 - sin p1 cos p2 cos dl, written without the cancellation of the two near-equal terms
	double y = sin(dl) * cos(p2);
	double x = sin(dp) + (2.0 * sin(p1) * cos(p2) * sdl * sdl);
	double b = atan2(y, x) * (18000.0 / 3.14159265358979323846);
	b = ((b < 0.0) ? (b + 36000.0) : b);
	uint32_t r = (uint32_t)(b + 0.5);
	*cdeg = (uint16_t)((r >= 36000U) ? (r - 36000U) : r);
	return d;
}

// The oldest position kept within maxAge (ms) of now, or -1
static inline int s6LocTrackOldest(const s6LocTrack_t *st, uint32_t now, uint32_t maxAge)
{
	int ref = -1;
	for (unsigned i = 0; i < st->count; i++)
	{
		// newest first; the last one within maxAge is the oldest
		unsigned k = (st->head + S6_LOC_TRACK_N - 1U - i) % S6_LOC_TRACK_N;
		if ((uint32_t)(now - st->t[k]) > maxAge)
		{
			break;
		}
		ref = (int)k;
#if defined(S6_LOC_TRACK_NEG_NEWEST_REF)
		break;
#endif
	}
	return ref;
}

// The window in whole minutes (5, 10, ... 30), or 0 while there are under 5 minutes of history
static inline uint8_t s6LocTrackWindowMin(const s6LocTrack_t *st, uint32_t now)
{
	int oldest = s6LocTrackOldest(st, now, S6_LOC_TRACK_SPAN_MS + S6_LOC_TRACK_SLACK_MS);
	if (oldest < 0)
	{
		return 0U;
	}
#if defined(S6_LOC_TRACK_NEG_FIXED_WINDOW)
	return 30U;
#else
	uint32_t steps = (uint32_t)(now - st->t[oldest]) / S6_LOC_TRACK_MIN_SPAN_MS;
	steps = ((steps > (S6_LOC_TRACK_SPAN_MS / S6_LOC_TRACK_MIN_SPAN_MS)) ? (S6_LOC_TRACK_SPAN_MS / S6_LOC_TRACK_MIN_SPAN_MS) : steps);
	return (uint8_t)(steps * (S6_LOC_TRACK_MIN_SPAN_MS / 60000U));
#endif
}

// What the history set shows now, from the current position (with a fix; the screen shows "---" without one).
// *windowMin: the window in minutes for the label (0: under 5 minutes of history, the label "Last 5 min").
static inline s6LocTrackShow_t s6LocTrackShown(const s6LocTrack_t *st, uint32_t now, double latDeg, double lonDeg,
		uint16_t *cdeg, uint16_t *hkn, uint8_t *windowMin)
{
	uint8_t w = s6LocTrackWindowMin(st, now);
	*windowMin = w;
#if defined(S6_LOC_TRACK_NEG_NO_MIN_SPAN)
	int ref = s6LocTrackOldest(st, now, ((w == 0U) ? S6_LOC_TRACK_SPAN_MS : ((uint32_t)w * 60000U)) + S6_LOC_TRACK_SLACK_MS);
#else
	if (w == 0U)
	{
		return S6_LOC_TRACK_NONE;
	}
	int ref = s6LocTrackOldest(st, now, ((uint32_t)w * 60000U) + S6_LOC_TRACK_SLACK_MS);
#endif
	if (ref < 0)
	{
		return S6_LOC_TRACK_NONE;
	}
	uint32_t dt = (uint32_t)(now - st->t[ref]);
#if !defined(S6_LOC_TRACK_NEG_NO_MIN_SPAN)
	if (dt < S6_LOC_TRACK_MIN_SPAN_MS)
	{
		return S6_LOC_TRACK_NONE;
	}
#endif
	if (dt == 0U)
	{
		return S6_LOC_TRACK_NONE;
	}
	int32_t la = s6LocTrackE7(latDeg), lo = s6LocTrackE7(lonDeg);
#if defined(S6_LOC_TRACK_NEG_REVERSED)
	double d = s6LocTrackDistBearing(la, lo, st->lat[ref], st->lon[ref], cdeg);
#else
	double d = s6LocTrackDistBearing(st->lat[ref], st->lon[ref], la, lo, cdeg);
#endif
	// m/s -> hundredths of a knot: x 3600 / 1852 x 100
	double v = (d * 1000.0 / (double)dt) * (360000.0 / 1852.0);
	*hkn = (uint16_t)((v > 65535.0) ? 65535.0 : (v + 0.5));
#if !defined(S6_LOC_TRACK_NEG_NO_MIN_DIST)
	if (d < S6_LOC_TRACK_MIN_DIST_M)
	{
		return S6_LOC_TRACK_SPEED;
	}
#endif
	return S6_LOC_TRACK_BOTH;
}

// The radio's one history (gps.c, in CCM RAM): fed there, zeroed by gpsInit, read by the Location Info screen only
extern s6LocTrack_t s6LocTrack;

#endif
