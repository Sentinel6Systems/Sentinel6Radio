// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: positions as text, distance and bearing, as the UV390 1.5.0 does them (its functions/s6_geo.c and
 * s6_location.c). Pure C: no radio parts, no printf. The host test compares every text with
 * the answers of the UV390's own functions.
 *
 * Coordinate Format (settings byte 83): 0 Decimal Degrees, 1 MGRS, 2 UTM, 3 DMS; any other value is Decimal Degrees.
 * A position is two parts (latitude / longitude, or zone and easting / northing):
 *   DD    "43.65432" / "-79.38321"            5 decimals, signed
 *   DMS   "43°39'15.6\"N" / "79°22'59.6\"W"   seconds to 0.1
 *   UTM   "17T 630519E" / "4834312N"          zone, latitude band, meters rounded; WGS 84
 *   MGRS  "17T PJ" / "30519 34312"            1 m, truncated; WGS 84
 * UTM and MGRS are not defined north of 84° N or south of 80° S: there the position is shown as Decimal Degrees.
 *
 * Distance: great circle on the mean earth radius. Bearing: from the first point to the second, whole degrees 0-359.
 * Bearing (settings byte 82): 0 T true north, 1 G grid north, 2 M magnetic north; any other value is T. Every bearing
 * shown carries its letter. G falls back to T outside the UTM area. M needs the magnetic model the CPS writes
 * (position/s6_wmm.h) and the date: else it falls back to T too.
 */
#ifndef S6_GEO_H
#define S6_GEO_H

#include <stdbool.h>
#include <stdint.h>
#include "position/s6_wmm.h"

#define S6_GEO_DEG		"\xB0"	// the degree sign (Latin-1 176); the S6 screens draw it (ui/s6_home.c)
#define S6_GEO_PART_SIZE	16	// one part, with its end
#define S6_GEO_LINE_SIZE	32	// both parts and a space, with its end (at most 26 characters)
#define S6_GEO_STRIP_SIZE	32	// the distance and bearing line, with its end (at most 20 characters)
#define S6_LOC_TEXT_SIZE	24

typedef enum { S6_COORD_DD = 0, S6_COORD_MGRS = 1, S6_COORD_UTM = 2, S6_COORD_DMS = 3 } s6_coord_t;
typedef enum { S6_BEARING_TRUE = 0, S6_BEARING_GRID = 1, S6_BEARING_MAGNETIC = 2 } s6_bearing_ref_t;

s6_coord_t s6_coord_from_byte(uint8_t b);
s6_bearing_ref_t s6_bearing_ref_from_byte(uint8_t b);

typedef struct {
	int zone;		// 1-60
	char band;		// C-X (no I, O)
	double easting;		// meters
	double northing;	// meters, with 10,000,000 in the south
} s6_utm_t;

// False outside 80° S - 84° N or for a bad latitude or longitude
bool s6_geo_utm(double lat, double lon, s6_utm_t *u);
// The position in the given format, as two parts. Returns the format used (DD where UTM / MGRS are not defined)
s6_coord_t s6_geo_format(s6_coord_t fmt, double lat, double lon, char p1[S6_GEO_PART_SIZE], char p2[S6_GEO_PART_SIZE]);
// The same, joined with one space (the Last Heard card)
s6_coord_t s6_geo_format_line(s6_coord_t fmt, double lat, double lon, char line[S6_GEO_LINE_SIZE]);
// The position on one line of the CALL card:
//   DD    "47.6205 -122.3493"         4 decimals, rounded
//   MGRS  "10T ET 4889 7432"          4 + 4 digits, truncated
//   UTM   "10T 548893E 5274328N"      1 m
//   DMS   "47°37'14\"N 122°20'58\"W"  whole seconds
s6_coord_t s6_geo_card_line(s6_coord_t fmt, double lat, double lon, char line[S6_GEO_LINE_SIZE]);

// The Maidenhead locator, six characters ("FN42LI")
void s6_geo_maidenhead(int32_t lat_e7, int32_t lon_e7, char out[7]);

double s6_geo_distance_m(double lat1, double lon1, double lat2, double lon2);
int s6_geo_bearing_true(double lat1, double lon1, double lat2, double lon2);	// 0-359
double s6_geo_grid_convergence(double lat, double lon);	// degrees, + where grid north is east of true north
bool s6_geo_grid_bearing(double lat, double lon, int true_bearing, int *grid);	// false where the grid is not defined
const char *s6_geo_compass8(int bearing);	// "N", "NE", ... "NW"

// The bearing to show for a true bearing at a place, and its letter: 'T', 'G' or 'M'. model: NULL without one; year: the
// date as a decimal year, 0 when it is not known
char s6_bearing_shown(s6_bearing_ref_t ref, const s6_wmm_t *model, s6_wmm_work_t *work, double year, double lat, double lon,
		      int true_bearing, int *shown);

// "12.4 km  47°T NE": km when metric, else miles; one decimal under 100, whole from 100. ref: the letter
void s6_geo_strip(double dist_m, bool metric, int bearing, char ref, char out[S6_GEO_STRIP_SIZE]);

// --- The Location Info texts (the UV390's s6_location.c) ---
// "047°T NE"
void s6_loc_course_text(int bearing, char letter, char out[S6_LOC_TEXT_SIZE]);
// "3D Fix" / "2D Fix" / "No Fix"
const char *s6_loc_fix_text(bool fix, bool is3d);
// "12 km/h" or "7 mph", from hundredths of a knot
void s6_loc_speed_text(uint16_t hundredth_kn, bool metric, char out[S6_LOC_TEXT_SIZE]);
// "45 m" or "148 ft"
void s6_loc_altitude_text(int16_t meters, bool metric, char out[S6_LOC_TEXT_SIZE]);
// "+/-3 m" / "+/-10 ft"; under 1 m: "+/-<1 m" / "+/-<3 ft"; at most 99
void s6_loc_accuracy_text(uint16_t cm, bool metric, char out[S6_LOC_TEXT_SIZE]);
// "9 sats" ("1 sat"); in_view: "12 sats in view"
void s6_loc_sats_text(uint16_t n, bool in_view, char out[S6_LOC_TEXT_SIZE]);

#endif
