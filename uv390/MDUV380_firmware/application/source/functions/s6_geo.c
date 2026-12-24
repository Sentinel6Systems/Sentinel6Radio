/*
 * Sentinel6 1.3.56: positions as text, distance and bearing. See include/functions/s6_geo.h.
 * Transverse Mercator: the series of Snyder, "Map Projections - A Working Manual" (USGS PP 1395), eq. 8-9 to 8-11,
 * WGS 84; within a UTM zone it agrees with PROJ to well under 1 m (host test).
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "functions/s6_geo.h"

#if (defined(S6_GEO_NEG_ROWS) || defined(S6_GEO_NEG_NORWAY)) && defined(__arm__)
#error the S6_GEO_NEG_ negative controls are for the host test only
#endif

#define WGS84_A        6378137.0
#define WGS84_F        (1.0 / 298.257223563)
#define UTM_K0         0.9996
#define EARTH_R_MEAN   6371008.8
#define S6_PI          3.14159265358979323846
#define DEG2RAD(d)     ((d) * (S6_PI / 180.0))
#define RAD2DEG(r)     ((r) * (180.0 / S6_PI))

static const char BANDS[] = "CDEFGHJKLMNPQRSTUVWX";   // 8° from 80° S; X is 72°-84° N
static const char ROWS[] = "ABCDEFGHJKLMNPQRSTUV";    // 20 row letters
static const char *const COLS[3] = { "ABCDEFGH", "JKLMNPQR", "STUVWXYZ" };

static int utmZone(double lat, double lon)
{
	int z = (int)floor((lon + 180.0) / 6.0) + 1;
	if (z > 60)
	{
		z = 60; // 180° E
	}
#if !defined(S6_GEO_NEG_NORWAY)
	if ((lat >= 56.0) && (lat < 64.0) && (lon >= 3.0) && (lon < 12.0))
	{
		return 32; // Norway
	}
#endif
	if (lat >= 72.0)
	{
		if ((lon >= 0.0) && (lon < 9.0)) return 31; // Svalbard
		if ((lon >= 9.0) && (lon < 21.0)) return 33;
		if ((lon >= 21.0) && (lon < 33.0)) return 35;
		if ((lon >= 33.0) && (lon < 42.0)) return 37;
	}
	return z;
}

static double centralMeridian(int zone)
{
	return (double)((zone - 1) * 6 - 180 + 3);
}

static bool latLonOk(double lat, double lon)
{
	return ((lat >= -90.0) && (lat <= 90.0) && (lon >= -180.0) && (lon <= 180.0));
}

bool s6GeoToUtm(double lat, double lon, s6Utm_t *u)
{
	if ((latLonOk(lat, lon) == false) || (lat < -80.0) || (lat > 84.0))
	{
		return false;
	}
	const double e2 = WGS84_F * (2.0 - WGS84_F);
	const double e4 = e2 * e2, e6 = e4 * e2;
	const double ep2 = e2 / (1.0 - e2);
	int zone = utmZone(lat, lon);
	double phi = DEG2RAD(lat);
	double dl = DEG2RAD(lon - centralMeridian(zone));
	double s = sin(phi), c = cos(phi), t = tan(phi);
	double n = WGS84_A / sqrt(1.0 - e2 * s * s);
	double tt = t * t, cc = ep2 * c * c, a = c * dl;
	double m = WGS84_A * ((1.0 - e2 / 4.0 - 3.0 * e4 / 64.0 - 5.0 * e6 / 256.0) * phi
			- (3.0 * e2 / 8.0 + 3.0 * e4 / 32.0 + 45.0 * e6 / 1024.0) * sin(2.0 * phi)
			+ (15.0 * e4 / 256.0 + 45.0 * e6 / 1024.0) * sin(4.0 * phi)
			- (35.0 * e6 / 3072.0) * sin(6.0 * phi));
	double a2 = a * a, a3 = a2 * a, a4 = a3 * a, a5 = a4 * a, a6 = a5 * a;

	u->zone = zone;
	int b = (int)floor((lat + 80.0) / 8.0);
	u->band = BANDS[(b < 0) ? 0 : ((b > 19) ? 19 : b)];
	u->easting = 500000.0 + UTM_K0 * n * (a + (1.0 - tt + cc) * a3 / 6.0
			+ (5.0 - 18.0 * tt + tt * tt + 72.0 * cc - 58.0 * ep2) * a5 / 120.0);
	u->northing = UTM_K0 * (m + n * t * (a2 / 2.0 + (5.0 - tt + 9.0 * cc + 4.0 * cc * cc) * a4 / 24.0
			+ (61.0 - 58.0 * tt + tt * tt + 600.0 * cc - 330.0 * ep2) * a6 / 720.0));
	if (lat < 0.0)
	{
		u->northing += 10000000.0;
	}
	return true;
}

static void formatDd(double lat, double lon, char p1[S6_GEO_PART_SIZE], char p2[S6_GEO_PART_SIZE])
{
	double v[2] = { lat, lon };
	char *out[2] = { p1, p2 };
	for (int i = 0; i < 2; i++)
	{
		long long e5 = (long long)floor(fabs(v[i]) * 100000.0 + 0.5);
		bool neg = ((v[i] < 0.0) && (e5 != 0));
		snprintf(out[i], S6_GEO_PART_SIZE, "%s%u.%05u", (neg ? "-" : ""), (unsigned)(e5 / 100000), (unsigned)(e5 % 100000));
	}
}

static void formatDms(double lat, double lon, char p1[S6_GEO_PART_SIZE], char p2[S6_GEO_PART_SIZE])
{
	double v[2] = { lat, lon };
	char *out[2] = { p1, p2 };
	for (int i = 0; i < 2; i++)
	{
		long long t = (long long)floor(fabs(v[i]) * 36000.0 + 0.5); // tenths of a second of arc
		char h = ((i == 0) ? ((v[i] < 0.0) ? 'S' : 'N') : ((v[i] < 0.0) ? 'W' : 'E'));
		if (t == 0)
		{
			h = ((i == 0) ? 'N' : 'E');
		}
		snprintf(out[i], S6_GEO_PART_SIZE, "%u" S6_GEO_DEG "%02u'%02u.%u\"%c", (unsigned)(t / 36000), (unsigned)((t % 36000) / 600),
				(unsigned)((t % 600) / 10), (unsigned)(t % 10), h);
	}
}

s6CoordFormat_t s6GeoFormat(s6CoordFormat_t fmt, double lat, double lon, char p1[S6_GEO_PART_SIZE], char p2[S6_GEO_PART_SIZE])
{
	s6Utm_t u;

	p1[0] = p2[0] = 0;
	if (latLonOk(lat, lon) == false)
	{
		return S6_COORD_DD;
	}
	if (((fmt == S6_COORD_UTM) || (fmt == S6_COORD_MGRS)) && s6GeoToUtm(lat, lon, &u))
	{
		if (fmt == S6_COORD_UTM)
		{
			long long e = (long long)floor(u.easting + 0.5), n = (long long)floor(u.northing + 0.5);
			if ((lat < 0.0) && (n > 9999999LL))
			{
				n = 9999999LL; // within half a metre south of the equator: still the southern hemisphere's northing
			}
			snprintf(p1, S6_GEO_PART_SIZE, "%d%c %06uE", u.zone, u.band, (unsigned)e);
			snprintf(p2, S6_GEO_PART_SIZE, "%07uN", (unsigned)n);
			return S6_COORD_UTM;
		}
		long long e = (long long)floor(u.easting), n = (long long)floor(u.northing); // MGRS truncates
		int col = (int)(e / 100000) - 1;
		int row = (int)((n / 100000) % 20);
#if !defined(S6_GEO_NEG_ROWS)
		if ((u.zone % 2) == 0)
		{
			row = (row + 5) % 20;
		}
#endif
		col = ((col < 0) ? 0 : ((col > 7) ? 7 : col));
		snprintf(p1, S6_GEO_PART_SIZE, "%d%c %c%c", u.zone, u.band, COLS[(u.zone - 1) % 3][col], ROWS[row]);
		snprintf(p2, S6_GEO_PART_SIZE, "%05u %05u", (unsigned)(e % 100000), (unsigned)(n % 100000));
		return S6_COORD_MGRS;
	}
	if (fmt == S6_COORD_DMS)
	{
		formatDms(lat, lon, p1, p2);
		return S6_COORD_DMS;
	}
	formatDd(lat, lon, p1, p2);
	return S6_COORD_DD;
}

s6CoordFormat_t s6GeoFormatLine(s6CoordFormat_t fmt, double lat, double lon, char line[S6_GEO_LINE_SIZE])
{
	char p1[S6_GEO_PART_SIZE], p2[S6_GEO_PART_SIZE];
	s6CoordFormat_t used = s6GeoFormat(fmt, lat, lon, p1, p2);
	snprintf(line, S6_GEO_LINE_SIZE, "%s %s", p1, p2);
	return used;
}

s6CoordFormat_t s6GeoCardLine(s6CoordFormat_t fmt, double lat, double lon, char line[S6_GEO_LINE_SIZE])
{
	char p1[S6_GEO_PART_SIZE], p2[S6_GEO_PART_SIZE];
	s6CoordFormat_t used = s6GeoFormat(fmt, lat, lon, p1, p2);
	double v[2] = { lat, lon };

	line[0] = 0;
	if ((p1[0] == 0) || (p2[0] == 0))
	{
		return used; // a bad latitude or longitude: nothing
	}
	switch (used)
	{
		case S6_COORD_UTM:
			snprintf(line, S6_GEO_LINE_SIZE, "%s %s", p1, p2);
			break;
		case S6_COORD_MGRS:
			// p2 is "eeeee nnnnn": the first 4 digits of each (truncated, never rounded)
			snprintf(line, S6_GEO_LINE_SIZE, "%s %.4s %.4s", p1, &p2[0], &p2[6]);
			break;
		case S6_COORD_DMS:
		{
			int n = 0;
			for (int i = 0; i < 2; i++)
			{
				long long t = (long long)floor(fabs(v[i]) * 3600.0 + 0.5); // whole seconds of arc
				char h = ((i == 0) ? ((v[i] < 0.0) ? 'S' : 'N') : ((v[i] < 0.0) ? 'W' : 'E'));
				if (t == 0)
				{
					h = ((i == 0) ? 'N' : 'E');
				}
				n += snprintf(&line[n], (size_t)(S6_GEO_LINE_SIZE - n), "%s%u" S6_GEO_DEG "%02u'%02u\"%c", ((i == 0) ? "" : " "),
						(unsigned)(t / 3600), (unsigned)((t % 3600) / 60), (unsigned)(t % 60), h);
			}
			break;
		}
		default:
		{
			int n = 0;
			for (int i = 0; i < 2; i++)
			{
				long long e4 = (long long)floor(fabs(v[i]) * 10000.0 + 0.5);
				bool neg = ((v[i] < 0.0) && (e4 != 0));
				n += snprintf(&line[n], (size_t)(S6_GEO_LINE_SIZE - n), "%s%s%u.%04u", ((i == 0) ? "" : " "), (neg ? "-" : ""),
						(unsigned)(e4 / 10000), (unsigned)(e4 % 10000));
			}
			break;
		}
	}
	return used;
}

double s6GeoDistanceM(double lat1, double lon1, double lat2, double lon2)
{
	double p1 = DEG2RAD(lat1), p2 = DEG2RAD(lat2);
	double dp = p2 - p1, dl = DEG2RAD(lon2 - lon1);
	double h = sin(dp / 2.0) * sin(dp / 2.0) + cos(p1) * cos(p2) * sin(dl / 2.0) * sin(dl / 2.0);
	if (h > 1.0)
	{
		h = 1.0;
	}
	return 2.0 * EARTH_R_MEAN * atan2(sqrt(h), sqrt(1.0 - h));
}

static int wholeDegrees(double d)
{
	int b = (int)floor(d + 0.5);
	b %= 360;
	return ((b < 0) ? (b + 360) : b);
}

int s6GeoBearingTrue(double lat1, double lon1, double lat2, double lon2)
{
	double p1 = DEG2RAD(lat1), p2 = DEG2RAD(lat2), dl = DEG2RAD(lon2 - lon1);
	double y = sin(dl) * cos(p2);
	double x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
	return wholeDegrees(RAD2DEG(atan2(y, x)));
}

double s6GeoGridConvergence(double lat, double lon)
{
	// Snyder 8-11 style series for the meridian convergence of the transverse Mercator, to the A^5 term
	const double e2 = WGS84_F * (2.0 - WGS84_F);
	const double ep2 = e2 / (1.0 - e2);
	int zone = utmZone(lat, lon);
	double phi = DEG2RAD(lat);
	double dl = DEG2RAD(lon - centralMeridian(zone));
	double s = sin(phi), c = cos(phi), t = tan(phi);
	double cc = ep2 * c * c, dl2c2 = dl * dl * c * c;
	double g = dl * s * (1.0 + dl2c2 * (1.0 + 3.0 * cc + 2.0 * cc * cc) / 3.0 + dl2c2 * dl2c2 * (2.0 - t * t) / 15.0);
	return RAD2DEG(g);
}

bool s6GeoGridBearing(double lat, double lon, int trueBearing, int *grid)
{
	if ((latLonOk(lat, lon) == false) || (lat < -80.0) || (lat > 84.0))
	{
		return false;
	}
	*grid = wholeDegrees((double)trueBearing - s6GeoGridConvergence(lat, lon));
	return true;
}

const char *s6GeoCompass8(int bearing)
{
	static const char *const P[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
	int b = ((bearing % 360) + 360) % 360;
	return P[((b * 2 + 45) / 90) % 8];
}

void s6GeoStrip(double distM, bool metric, int bearing, char ref, char out[S6_GEO_STRIP_SIZE])
{
	double d = (metric ? (distM / 1000.0) : (distM / 1609.344));
	unsigned tenths = (unsigned)floor(d * 10.0 + 0.5);
	char dist[12];

	if (tenths < 1000U)
	{
		snprintf(dist, sizeof(dist), "%u.%u", tenths / 10U, tenths % 10U);
	}
	else
	{
		unsigned whole = (unsigned)floor(d + 0.5);
		snprintf(dist, sizeof(dist), "%u", (whole > 99999U) ? 99999U : whole);
	}
	int b = ((bearing % 360) + 360) % 360;
	snprintf(out, S6_GEO_STRIP_SIZE, "%s %s  %d" S6_GEO_DEG "%c %s", dist, (metric ? "km" : "mi"), b, ref, s6GeoCompass8(b));
}
