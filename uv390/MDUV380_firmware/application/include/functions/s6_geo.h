/*
 * Sentinel6 1.3.56: positions as text, distance and bearing. The Coordinate Format is set in the CPS only (default
 * Decimal Degrees, settings byte 83); every bearing carries a reference letter (True / Magnetic / Grid, settings
 * byte 82).
 *
 * Pure C (no radio parts): host-tested against reference points made with PROJ.
 *
 * Coordinate formats (settings byte 83): 0 Decimal Degrees, 1 MGRS, 2 UTM, 3 DMS; any other value is Decimal Degrees.
 * Each position is two parts (latitude / longitude, or zone and easting / northing), so the medium font (20 across)
 * shows it on two lines; joined with one space it is one line of at most 26 characters (the small font):
 *   DD    "43.65432" / "-79.38321"            5 decimals (about 1 m), signed
 *   DMS   "43°39'15.6\"N" / "79°22'59.6\"W"   seconds to 0.1
 *   UTM   "17T 630519E" / "4834312N"           zone, latitude band, metres rounded; WGS 84
 *   MGRS  "17T PJ" / "30519 34312"             1 m, truncated (as MGRS is read); WGS 84, AA letters
 * UTM and MGRS are not defined north of 84° N or south of 80° S: there the position is shown as Decimal Degrees.
 * The UTM zones include the Norway (32V) and Svalbard (31X-37X) exceptions.
 *
 * Distance: great circle on the mean earth radius. Bearing: from the first point to the second, whole degrees
 * 0-359, true north; s6GeoGridBearing() turns it to grid north (UTM grid convergence at the first point).
 * The strip line: "12.4 km  47°T NE" (km or mi; one decimal under 100, whole from 100).
 */
#ifndef _S6_GEO_H_
#define _S6_GEO_H_

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define S6_GEO_DEG             "\xB0"   // the degree sign of both fonts (character 176)
#define S6_GEO_PART_SIZE       16       // one part, with its end
#define S6_GEO_LINE_SIZE       32       // both parts and a space, with its end (the text is at most 26 characters)
#define S6_GEO_STRIP_SIZE      32       // the strip line, with its end (the text is at most 20 characters)

typedef enum { S6_COORD_DD = 0, S6_COORD_MGRS = 1, S6_COORD_UTM = 2, S6_COORD_DMS = 3 } s6CoordFormat_t;

// Settings byte 83: any value other than 1-3 reads as Decimal Degrees.
static inline s6CoordFormat_t s6CoordFormatFromByte(uint8_t b)
{
	return ((b <= 3U) ? (s6CoordFormat_t)b : S6_COORD_DD);
}

typedef struct
{
	int zone;          // 1-60
	char band;         // C-X (no I, O)
	double easting;    // metres
	double northing;   // metres, with 10,000,000 in the south
} s6Utm_t;

// False outside 80° S - 84° N (UTM not defined) or for a bad latitude or longitude.
bool s6GeoToUtm(double latDeg, double lonDeg, s6Utm_t *u);

// The position in the given format, as two parts. Returns the format actually used (DD where UTM / MGRS are not
// defined). The parts are always ended, at most S6_GEO_PART_SIZE - 1 characters each.
s6CoordFormat_t s6GeoFormat(s6CoordFormat_t fmt, double latDeg, double lonDeg, char p1[S6_GEO_PART_SIZE], char p2[S6_GEO_PART_SIZE]);
// The same, joined with one space.
s6CoordFormat_t s6GeoFormatLine(s6CoordFormat_t fmt, double latDeg, double lonDeg, char line[S6_GEO_LINE_SIZE]);

// S6 1.3.66: the position on one line of the CALL card (one line, about 10 m is enough).
//   DD    "47.6205 -122.3493"         4 decimals (11 m), rounded
//   MGRS  "10T ET 4889 7432"          4 + 4 digits (10 m), truncated as MGRS is read
//   UTM   "10T 548893E 5274328N"      1 m (it fits as it is)
//   DMS   "47°37'14\"N 122°20'58\"W"  whole seconds (31 m)
// 1.3.67: every one fits the CALL card in the small font (23 across). Returns the format used (DD where UTM / MGRS are not
// defined).
s6CoordFormat_t s6GeoCardLine(s6CoordFormat_t fmt, double latDeg, double lonDeg, char line[S6_GEO_LINE_SIZE]);
double s6GeoDistanceM(double lat1, double lon1, double lat2, double lon2);
int s6GeoBearingTrue(double lat1, double lon1, double lat2, double lon2);   // 0-359
double s6GeoGridConvergence(double latDeg, double lonDeg);                  // degrees, + where grid north is east of true north
bool s6GeoGridBearing(double latDeg, double lonDeg, int trueBearing, int *grid); // false where the grid is not defined
const char *s6GeoCompass8(int bearing);                                     // "N", "NE", ... "NW"

// The strip line under the CALL card: "12.4 km  47°T NE". metric: km, else miles. ref: 'T', 'G' or 'M'.
void s6GeoStrip(double distM, bool metric, int bearing, char ref, char out[S6_GEO_STRIP_SIZE]);

#endif
