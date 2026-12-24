/*
 * Sentinel6 1.3.56: Location Info texts and the bearing reference. See include/functions/s6_location.h.
 */
#include <math.h>
#include <stdio.h>
#include "functions/s6_location.h"
#include "functions/s6_geo.h"

#if (defined(S6_LOC_NEG_NO_FALLBACK) || defined(S6_LOC_NEG_GRID_SIGN)) && defined(__arm__)
#error the S6_LOC_NEG_ negative controls are for the host test only
#endif

s6BearingRef_t s6BearingRefFromByte(uint8_t b)
{
	return ((b <= (uint8_t)S6_BEARING_MAGNETIC) ? (s6BearingRef_t)b : S6_BEARING_TRUE);
}

static bool leap(int y)
{
	return (((y % 4) == 0) && ((y % 100) != 0)) || ((y % 400) == 0);
}

double s6DecimalYear(uint32_t t)
{
	int y = 1970;
	uint32_t days = t / 86400U;
	for (;;)
	{
		uint32_t n = (leap(y) ? 366U : 365U);
		if (days < n)
		{
			return (double)y + (((double)days + ((double)(t % 86400U) / 86400.0)) / (double)n);
		}
		days -= n;
		y++;
	}
}

char s6BearingShown(s6BearingRef_t ref, const s6WmmModel_t *model, bool haveTime, uint32_t t,
		double lat, double lon, int trueBearing, int *shown)
{
	int b = trueBearing % 360;
	b = ((b < 0) ? (b + 360) : b);
	*shown = b;
	if (ref == S6_BEARING_GRID)
	{
		int g;
#if defined(S6_LOC_NEG_GRID_SIGN)
		if (s6GeoGridBearing(lat, lon, b, &g)) { g = (2 * b - g + 720) % 360; *shown = g; return 'G'; }
#else
		if (s6GeoGridBearing(lat, lon, b, &g))
		{
			*shown = g;
			return 'G';
		}
#endif
	}
	else if (ref == S6_BEARING_MAGNETIC)
	{
		int m;
#if defined(S6_LOC_NEG_NO_FALLBACK)
		haveTime = true;
		if (model == NULL) { *shown = b; return 'M'; }
#endif
		if (haveTime && s6WmmMagneticBearing(model, s6DecimalYear(t), lat, lon, b, &m))
		{
			*shown = m;
			return 'M';
		}
	}
	return 'T';
}

void s6LocCourseText(int bearing, char letter, char out[S6_LOC_TEXT_SIZE])
{
	int b = bearing % 360;
	b = ((b < 0) ? (b + 360) : b);
	snprintf(out, S6_LOC_TEXT_SIZE, "%03d" S6_GEO_DEG "%c %s", b, letter, s6GeoCompass8(b));
}

const char *s6LocFixText(bool fix, bool is3d)
{
	return (fix ? (is3d ? "3D Fix" : "2D Fix") : "No Fix");
}

void s6LocSpeedText(uint16_t hkn, bool metric, char out[S6_LOC_TEXT_SIZE])
{
	// km/h = kn x 1.852; mph = kn x 1.150779; rounded
	uint32_t v = (metric ? (((uint32_t)hkn * 1852U) + 50000U) / 100000U : (((uint32_t)hkn * 1150779U) + 50000000U) / 100000000U);
	snprintf(out, S6_LOC_TEXT_SIZE, "%u %s", (unsigned)v, (metric ? "km/h" : "mph"));
}

void s6LocAltitudeText(int16_t m, bool metric, char out[S6_LOC_TEXT_SIZE])
{
	long v = (metric ? (long)m : (long)floor(((double)m * 3.28084) + 0.5));
	snprintf(out, S6_LOC_TEXT_SIZE, "%ld %s", v, (metric ? "m" : "ft"));
}

void s6LocAccuracyText(uint16_t cm, bool metric, char out[S6_LOC_TEXT_SIZE])
{
	if (cm < 100U)
	{
		snprintf(out, S6_LOC_TEXT_SIZE, "%s", (metric ? "+/-<1 m" : "+/-<3 ft"));
		return;
	}
	uint32_t v = (metric ? (cm / 100U) : (((uint32_t)cm * 328U) / 10000U));
	snprintf(out, S6_LOC_TEXT_SIZE, "+/-%u %s", (unsigned)((v > 99U) ? 99U : v), (metric ? "m" : "ft"));
}

void s6LocSatsText(uint16_t n, bool inView, char out[S6_LOC_TEXT_SIZE])
{
	snprintf(out, S6_LOC_TEXT_SIZE, "%u sat%s%s", (unsigned)n, ((n == 1U) ? "" : "s"), (inView ? " in view" : ""));
}
