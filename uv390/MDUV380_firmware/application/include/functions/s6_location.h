/*
 * Sentinel6 1.3.56: Location Info texts and the bearing reference (True, Grid or Magnetic). Pure C (no radio
 * parts),
 * host-tested.
 *
 * Bearing (settings byte 82, CPS only): 0 T true (default), 1 G grid, 2 M magnetic; any
 * other value = T. Every bearing or heading the radio shows carries its letter ("047°T NE"). G needs a position inside
 * the UTM area (84° N to 80° S); M needs a checked magnetic model (s6_wmm.h) still in its life, a GPS date, and a
 * place outside the blackout zone. Otherwise the true bearing is shown, with T (the rule: fall back to T
 * and show T).
 */
#ifndef _S6_LOCATION_H_
#define _S6_LOCATION_H_

#include <stdbool.h>
#include <stdint.h>
#include "functions/s6_wmm.h"

#define S6_LOC_TEXT_SIZE 24

typedef enum
{
	S6_BEARING_TRUE = 0,
	S6_BEARING_GRID = 1,
	S6_BEARING_MAGNETIC = 2
} s6BearingRef_t;

s6BearingRef_t s6BearingRefFromByte(uint8_t b);

// Decimal year (e.g. 2026.97) of a time in Unix seconds (UTC).
double s6DecimalYear(uint32_t unixSeconds);

// The bearing to show for a true bearing (0-359) and the letter ('T', 'G' or 'M'). haveTime: unixSeconds is a GPS time.
char s6BearingShown(s6BearingRef_t ref, const s6WmmModel_t *model, bool haveTime, uint32_t unixSeconds,
		double lat, double lon, int trueBearing, int *shown);

// "047°T NE": three digits, the degree sign, the letter, a space, the 8-point compass.
void s6LocCourseText(int bearing, char letter, char out[S6_LOC_TEXT_SIZE]);

// "3D Fix" / "2D Fix" / "No Fix"
const char *s6LocFixText(bool fix, bool is3d);

// "12 km/h" or "7 mph" (whole numbers, from hundredths of a knot)
void s6LocSpeedText(uint16_t hundredthKn, bool metric, char out[S6_LOC_TEXT_SIZE]);

// "45 m" or "148 ft"
void s6LocAltitudeText(int16_t metres, bool metric, char out[S6_LOC_TEXT_SIZE]);

// "+/-3 m" / "+/-10 ft"; under 1 m: "+/-<1 m" / "+/-<3 ft"; at most 99
void s6LocAccuracyText(uint16_t cm, bool metric, char out[S6_LOC_TEXT_SIZE]);

// "9 sats" ("1 sat"); inView: "12 sats in view" ("1 sat in view")
void s6LocSatsText(uint16_t n, bool inView, char out[S6_LOC_TEXT_SIZE]);

#endif
