// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: positions as text, distance and bearing (s6_geo.h). The maths and every text are the UV390 1.5.0's
// (functions/s6_geo.c, s6_location.c): transverse Mercator by the series of Snyder, "Map Projections - A Working
// Manual" (USGS PP 1395), eq. 8-9 to 8-11, WGS 84. The texts are built by hand: printf needs more stack than the
// UI task has
#include "config.h"
#if CONFIG_S6_HOME
#include <math.h>
#include <stddef.h>
#include "position/s6_geo.h"

#define WGS84_A		6378137.0
#define WGS84_F		(1.0 / 298.257223563)
#define UTM_K0		0.9996
#define EARTH_R_MEAN	6371008.8
#define S6_PI		3.14159265358979323846
#define DEG2RAD(d)	((d) * (S6_PI / 180.0))
#define RAD2DEG(r)	((r) * (180.0 / S6_PI))

static const char BANDS[] = "CDEFGHJKLMNPQRSTUVWX";	// 8° from 80° S; X is 72°-84° N
static const char ROWS[] = "ABCDEFGHJKLMNPQRSTUV";	// 20 row letters
static const char *const COLS[3] = { "ABCDEFGH", "JKLMNPQR", "STUVWXYZ" };

// --- Text, without printf ---
typedef struct {
	char *p, *end;	// end: the place of the last 0
} out_t;

static void o_init(out_t *o, char *buf, size_t size)
{
	o->p = buf;
	o->end = buf + size - 1;
	buf[0] = 0;
}

static void o_chr(out_t *o, char c)
{
	if (o->p < o->end) {
		*o->p++ = c;
		*o->p = 0;
	}
}

static void o_str(out_t *o, const char *s)
{
	while (*s)
		o_chr(o, *s++);
}

// Decimal, at least min digits (zeros in front)
static void o_u(out_t *o, uint32_t v, int min)
{
	char d[10];
	int n = 0;

	do {
		d[n++] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v != 0);
	for (int i = n; i < min; i++)
		o_chr(o, '0');
	while (n > 0)
		o_chr(o, d[--n]);
}

// floor() for the values met here (all inside 64 bits)
static int64_t ifloor(double x)
{
	int64_t i = (int64_t)x;

	return (double)i > x ? i - 1 : i;
}

static double dabs(double x) { return x < 0.0 ? -x : x; }

s6_coord_t s6_coord_from_byte(uint8_t b)
{
	return b <= 3u ? (s6_coord_t)b : S6_COORD_DD;
}

s6_bearing_ref_t s6_bearing_ref_from_byte(uint8_t b)
{
	return b <= (uint8_t)S6_BEARING_MAGNETIC ? (s6_bearing_ref_t)b : S6_BEARING_TRUE;
}

static int utm_zone(double lat, double lon)
{
	int z = (int)ifloor((lon + 180.0) / 6.0) + 1;

	if (z > 60)
		z = 60;		// 180° E
	if (lat >= 56.0 && lat < 64.0 && lon >= 3.0 && lon < 12.0)
		return 32;	// Norway
	if (lat >= 72.0) {	// Svalbard
		if (lon >= 0.0 && lon < 9.0)
			return 31;
		if (lon >= 9.0 && lon < 21.0)
			return 33;
		if (lon >= 21.0 && lon < 33.0)
			return 35;
		if (lon >= 33.0 && lon < 42.0)
			return 37;
	}
	return z;
}

static double central_meridian(int zone)
{
	return (double)((zone - 1) * 6 - 180 + 3);
}

static bool lat_lon_ok(double lat, double lon)
{
	return lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0;
}

static bool utm_ok(double lat, double lon)
{
	return lat_lon_ok(lat, lon) && lat >= -80.0 && lat <= 84.0;
}

bool s6_geo_utm(double lat, double lon, s6_utm_t *u)
{
	if (!utm_ok(lat, lon))
		return false;
	const double e2 = WGS84_F * (2.0 - WGS84_F);
	const double e4 = e2 * e2, e6 = e4 * e2;
	const double ep2 = e2 / (1.0 - e2);
	int zone = utm_zone(lat, lon);
	double phi = DEG2RAD(lat);
	double dl = DEG2RAD(lon - central_meridian(zone));
	double s = sin(phi), c = cos(phi), t = tan(phi);
	double n = WGS84_A / sqrt(1.0 - e2 * s * s);
	double tt = t * t, cc = ep2 * c * c, a = c * dl;
	double m = WGS84_A * ((1.0 - e2 / 4.0 - 3.0 * e4 / 64.0 - 5.0 * e6 / 256.0) * phi
			- (3.0 * e2 / 8.0 + 3.0 * e4 / 32.0 + 45.0 * e6 / 1024.0) * sin(2.0 * phi)
			+ (15.0 * e4 / 256.0 + 45.0 * e6 / 1024.0) * sin(4.0 * phi)
			- (35.0 * e6 / 3072.0) * sin(6.0 * phi));
	double a2 = a * a, a3 = a2 * a, a4 = a3 * a, a5 = a4 * a, a6 = a5 * a;
	int b = (int)ifloor((lat + 80.0) / 8.0);

	u->zone = zone;
	u->band = BANDS[b < 0 ? 0 : b > 19 ? 19 : b];
	u->easting = 500000.0 + UTM_K0 * n * (a + (1.0 - tt + cc) * a3 / 6.0
			+ (5.0 - 18.0 * tt + tt * tt + 72.0 * cc - 58.0 * ep2) * a5 / 120.0);
	u->northing = UTM_K0 * (m + n * t * (a2 / 2.0 + (5.0 - tt + 9.0 * cc + 4.0 * cc * cc) * a4 / 24.0
			+ (61.0 - 58.0 * tt + tt * tt + 600.0 * cc - 330.0 * ep2) * a6 / 720.0));
	if (lat < 0.0)
		u->northing += 10000000.0;
	return true;
}

// Decimal degrees with this many decimals, rounded, signed
static void o_dd(out_t *o, double v, uint32_t scale, int decimals)
{
	int64_t e = ifloor(dabs(v) * (double)scale + 0.5);

	if (v < 0.0 && e != 0)
		o_chr(o, '-');
	o_u(o, (uint32_t)(e / scale), 1);
	o_chr(o, '.');
	o_u(o, (uint32_t)(e % scale), decimals);
}

// Degrees, minutes and seconds with a hemisphere letter; tenths: seconds to 0.1, else whole seconds
static void o_dms(out_t *o, double v, bool lat, bool tenths)
{
	uint32_t unit = tenths ? 36000u : 3600u;
	int64_t t = ifloor(dabs(v) * (double)unit + 0.5);
	char h = lat ? (v < 0.0 ? 'S' : 'N') : (v < 0.0 ? 'W' : 'E');

	if (t == 0)
		h = lat ? 'N' : 'E';
	o_u(o, (uint32_t)(t / unit), 1);
	o_str(o, S6_GEO_DEG);
	o_u(o, (uint32_t)(t % unit) / (unit / 60u), 2);
	o_chr(o, '\'');
	if (tenths) {
		o_u(o, (uint32_t)(t % 600) / 10u, 2);
		o_chr(o, '.');
		o_u(o, (uint32_t)(t % 10), 1);
	} else {
		o_u(o, (uint32_t)(t % 60), 2);
	}
	o_chr(o, '"');
	o_chr(o, h);
}

s6_coord_t s6_geo_format(s6_coord_t fmt, double lat, double lon, char p1[S6_GEO_PART_SIZE], char p2[S6_GEO_PART_SIZE])
{
	s6_utm_t u;
	out_t a, b;

	o_init(&a, p1, S6_GEO_PART_SIZE);
	o_init(&b, p2, S6_GEO_PART_SIZE);
	if (!lat_lon_ok(lat, lon))
		return S6_COORD_DD;
	if ((fmt == S6_COORD_UTM || fmt == S6_COORD_MGRS) && s6_geo_utm(lat, lon, &u)) {
		o_u(&a, (uint32_t)u.zone, 1);
		o_chr(&a, u.band);
		o_chr(&a, ' ');
		if (fmt == S6_COORD_UTM) {
			int64_t e = ifloor(u.easting + 0.5), n = ifloor(u.northing + 0.5);

			if (lat < 0.0 && n > 9999999)
				n = 9999999;	// within half a meter south of the equator: still the southern northing
			o_u(&a, (uint32_t)e, 6);
			o_chr(&a, 'E');
			o_u(&b, (uint32_t)n, 7);
			o_chr(&b, 'N');
			return S6_COORD_UTM;
		}
		int64_t e = ifloor(u.easting), n = ifloor(u.northing);	// MGRS truncates
		int col = (int)(e / 100000) - 1;
		int row = (int)((n / 100000) % 20);

		if (u.zone % 2 == 0)
			row = (row + 5) % 20;
		col = col < 0 ? 0 : col > 7 ? 7 : col;
		o_chr(&a, COLS[(u.zone - 1) % 3][col]);
		o_chr(&a, ROWS[row]);
		o_u(&b, (uint32_t)(e % 100000), 5);
		o_chr(&b, ' ');
		o_u(&b, (uint32_t)(n % 100000), 5);
		return S6_COORD_MGRS;
	}
	if (fmt == S6_COORD_DMS) {
		o_dms(&a, lat, true, true);
		o_dms(&b, lon, false, true);
		return S6_COORD_DMS;
	}
	o_dd(&a, lat, 100000u, 5);
	o_dd(&b, lon, 100000u, 5);
	return S6_COORD_DD;
}

s6_coord_t s6_geo_format_line(s6_coord_t fmt, double lat, double lon, char line[S6_GEO_LINE_SIZE])
{
	static char p1[S6_GEO_PART_SIZE], p2[S6_GEO_PART_SIZE];	// static: the UI task's stack is small
	s6_coord_t used = s6_geo_format(fmt, lat, lon, p1, p2);
	out_t o;

	o_init(&o, line, S6_GEO_LINE_SIZE);
	o_str(&o, p1);
	o_chr(&o, ' ');
	o_str(&o, p2);
	return used;
}

s6_coord_t s6_geo_card_line(s6_coord_t fmt, double lat, double lon, char line[S6_GEO_LINE_SIZE])
{
	static char p1[S6_GEO_PART_SIZE], p2[S6_GEO_PART_SIZE];
	s6_coord_t used = s6_geo_format(fmt, lat, lon, p1, p2);
	out_t o;

	o_init(&o, line, S6_GEO_LINE_SIZE);
	if (p1[0] == 0 || p2[0] == 0)
		return used;	// a bad latitude or longitude: nothing
	switch (used) {
	case S6_COORD_UTM:
		o_str(&o, p1);
		o_chr(&o, ' ');
		o_str(&o, p2);
		break;
	case S6_COORD_MGRS:
		// p2 is "eeeee nnnnn": the first 4 digits of each (truncated, never rounded)
		o_str(&o, p1);
		o_chr(&o, ' ');
		for (int i = 0; i < 4; i++)
			o_chr(&o, p2[i]);
		o_chr(&o, ' ');
		for (int i = 6; i < 10; i++)
			o_chr(&o, p2[i]);
		break;
	case S6_COORD_DMS:
		o_dms(&o, lat, true, false);
		o_chr(&o, ' ');
		o_dms(&o, lon, false, false);
		break;
	default:
		o_dd(&o, lat, 10000u, 4);
		o_chr(&o, ' ');
		o_dd(&o, lon, 10000u, 4);
		break;
	}
	return used;
}

void s6_geo_maidenhead(int32_t lat_e7, int32_t lon_e7, char out[7])
{
	uint32_t v[2] = { (uint32_t)lon_e7 + 1800000000u, ((uint32_t)lat_e7 + 900000000u) * 2u };	// both 0 .. 360 degrees

	for (int i = 0; i < 2; i++) {
		uint32_t a = v[i] < 3600000000u ? v[i] : 3599999999u;

		out[i] = (char)('A' + a / 200000000u);
		a %= 200000000u;
		out[2 + i] = (char)('0' + a / 20000000u);
		out[4 + i] = (char)('A' + a % 20000000u * 24u / 20000000u);
	}
	out[6] = 0;
}

double s6_geo_distance_m(double lat1, double lon1, double lat2, double lon2)
{
	double p1 = DEG2RAD(lat1), p2 = DEG2RAD(lat2);
	double dp = p2 - p1, dl = DEG2RAD(lon2 - lon1);
	double h = sin(dp / 2.0) * sin(dp / 2.0) + cos(p1) * cos(p2) * sin(dl / 2.0) * sin(dl / 2.0);

	if (h > 1.0)
		h = 1.0;
	return 2.0 * EARTH_R_MEAN * atan2(sqrt(h), sqrt(1.0 - h));
}

static int whole_degrees(double d)
{
	int b = (int)ifloor(d + 0.5);

	b %= 360;
	return b < 0 ? b + 360 : b;
}

int s6_geo_bearing_true(double lat1, double lon1, double lat2, double lon2)
{
	double p1 = DEG2RAD(lat1), p2 = DEG2RAD(lat2), dl = DEG2RAD(lon2 - lon1);
	double y = sin(dl) * cos(p2);
	double x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);

	return whole_degrees(RAD2DEG(atan2(y, x)));
}

double s6_geo_grid_convergence(double lat, double lon)
{
	// Snyder 8-11 style series for the meridian convergence of the transverse Mercator, to the A^5 term
	const double e2 = WGS84_F * (2.0 - WGS84_F);
	const double ep2 = e2 / (1.0 - e2);
	int zone = utm_zone(lat, lon);
	double phi = DEG2RAD(lat);
	double dl = DEG2RAD(lon - central_meridian(zone));
	double s = sin(phi), c = cos(phi), t = tan(phi);
	double cc = ep2 * c * c, dl2c2 = dl * dl * c * c;
	double g = dl * s * (1.0 + dl2c2 * (1.0 + 3.0 * cc + 2.0 * cc * cc) / 3.0 + dl2c2 * dl2c2 * (2.0 - t * t) / 15.0);

	return RAD2DEG(g);
}

bool s6_geo_grid_bearing(double lat, double lon, int true_bearing, int *grid)
{
	if (!utm_ok(lat, lon))
		return false;
	*grid = whole_degrees((double)true_bearing - s6_geo_grid_convergence(lat, lon));
	return true;
}

const char *s6_geo_compass8(int bearing)
{
	static const char *const P[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
	int b = ((bearing % 360) + 360) % 360;

	return P[((b * 2 + 45) / 90) % 8];
}

char s6_bearing_shown(s6_bearing_ref_t ref, const s6_wmm_t *model, s6_wmm_work_t *work, double year, double lat, double lon,
		      int true_bearing, int *shown)
{
	int b = true_bearing % 360, g;

	b = b < 0 ? b + 360 : b;
	*shown = b;
	if (ref == S6_BEARING_GRID && s6_geo_grid_bearing(lat, lon, b, &g)) {
		*shown = g;
		return 'G';
	}
	if (ref == S6_BEARING_MAGNETIC && s6_wmm_bearing(model, work, year, lat, lon, b, &g)) {
		*shown = g;
		return 'M';
	}
	return 'T';
}

void s6_geo_strip(double dist_m, bool metric, int bearing, char ref, char out[S6_GEO_STRIP_SIZE])
{
	double d = metric ? dist_m / 1000.0 : dist_m / 1609.344;
	uint32_t tenths = (uint32_t)ifloor(d * 10.0 + 0.5);
	int b = ((bearing % 360) + 360) % 360;
	out_t o;

	o_init(&o, out, S6_GEO_STRIP_SIZE);
	if (tenths < 1000u) {
		o_u(&o, tenths / 10u, 1);
		o_chr(&o, '.');
		o_u(&o, tenths % 10u, 1);
	} else {
		uint32_t whole = (uint32_t)ifloor(d + 0.5);

		o_u(&o, whole > 99999u ? 99999u : whole, 1);
	}
	o_str(&o, metric ? " km  " : " mi  ");
	o_u(&o, (uint32_t)b, 1);
	o_str(&o, S6_GEO_DEG);
	o_chr(&o, ref);
	o_chr(&o, ' ');
	o_str(&o, s6_geo_compass8(b));
}

void s6_loc_course_text(int bearing, char letter, char out[S6_LOC_TEXT_SIZE])
{
	int b = bearing % 360;
	out_t o;

	b = b < 0 ? b + 360 : b;
	o_init(&o, out, S6_LOC_TEXT_SIZE);
	o_u(&o, (uint32_t)b, 3);
	o_str(&o, S6_GEO_DEG);
	o_chr(&o, letter);
	o_chr(&o, ' ');
	o_str(&o, s6_geo_compass8(b));
}

const char *s6_loc_fix_text(bool fix, bool is3d)
{
	return fix ? (is3d ? "3D Fix" : "2D Fix") : "No Fix";
}

void s6_loc_speed_text(uint16_t hkn, bool metric, char out[S6_LOC_TEXT_SIZE])
{
	// km/h = kn x 1.852; mph = kn x 1.150779; rounded
	uint32_t v = metric ? ((uint32_t)hkn * 1852u + 50000u) / 100000u :
			      (uint32_t)(((uint64_t)hkn * 1150779u + 50000000u) / 100000000u);
	out_t o;

	o_init(&o, out, S6_LOC_TEXT_SIZE);
	o_u(&o, v, 1);
	o_str(&o, metric ? " km/h" : " mph");
}

void s6_loc_altitude_text(int16_t m, bool metric, char out[S6_LOC_TEXT_SIZE])
{
	int32_t v = metric ? (int32_t)m : (int32_t)ifloor((double)m * 3.28084 + 0.5);
	out_t o;

	o_init(&o, out, S6_LOC_TEXT_SIZE);
	if (v < 0)
		o_chr(&o, '-');
	o_u(&o, (uint32_t)(v < 0 ? -v : v), 1);
	o_str(&o, metric ? " m" : " ft");
}

void s6_loc_accuracy_text(uint16_t cm, bool metric, char out[S6_LOC_TEXT_SIZE])
{
	out_t o;

	o_init(&o, out, S6_LOC_TEXT_SIZE);
	if (cm < 100u) {
		o_str(&o, metric ? "+/-<1 m" : "+/-<3 ft");
		return;
	}
	uint32_t v = metric ? cm / 100u : (uint32_t)cm * 328u / 10000u;

	o_str(&o, "+/-");
	o_u(&o, v > 99u ? 99u : v, 1);
	o_str(&o, metric ? " m" : " ft");
}

void s6_loc_sats_text(uint16_t n, bool in_view, char out[S6_LOC_TEXT_SIZE])
{
	out_t o;

	o_init(&o, out, S6_LOC_TEXT_SIZE);
	o_u(&o, n, 1);
	o_str(&o, n == 1u ? " sat" : " sats");
	if (in_view)
		o_str(&o, " in view");
}
#endif
