/*
 * Sentinel6: the magnetic model check and the declination. See include/functions/s6_wmm.h.
 * The field: the spherical-harmonic sum of the World Magnetic Model technical report (NOAA / BGS), Schmidt
 * semi-normalised associated Legendre functions by recursion, the WGS 84 geodetic to geocentric step, and the
 * rotation of the north component back to the ellipsoid.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "functions/s6_wmm.h"

#if (defined(S6_WMM_NEG_NO_TEST) || defined(S6_WMM_NEG_NO_ROTATION) || defined(S6_WMM_NEG_NO_SV)) && defined(__arm__)
#error the S6_WMM_NEG_ negative controls are for the host test only
#endif

#define S6_PI        3.14159265358979323846
#define DEG2RAD(d)   ((d) * (S6_PI / 180.0))
#define RAD2DEG(r)   ((r) * (180.0 / S6_PI))
#define WMM_A_KM     6371.2
#define WGS84_A_KM   6378.137
#define WGS84_F      (1.0 / 298.257223563)

uint32_t s6WmmCrc32(const uint8_t *p, uint32_t n)
{
	uint32_t c = 0xFFFFFFFFU;
	while (n--)
	{
		c ^= *p++;
		for (int k = 0; k < 8; k++)
		{
			c = (c >> 1) ^ (0xEDB88320U & (0U - (c & 1U)));
		}
	}
	return ~c;
}

static uint32_t rd32(const uint8_t *p)
{
	return ((uint32_t)p[0]) | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float rdf(const uint8_t *p)
{
	uint32_t u = rd32(p);
	float f;
	memcpy(&f, &u, sizeof(f));
	return f;
}

static int rowIndex(int n, int m)
{
	return ((n * (n + 1)) / 2) - 1 + m; // n = 1..12, m = 0..n: 0..89
}

bool s6WmmField(const s6WmmModel_t *mo, double t, double latDeg, double lonDeg, double hKm,
		double *declDeg, double *horiz, double *north, double *east)
{
	if ((mo == NULL) || (mo->valid == false) || !(t >= (double)mo->epoch) || !(t < (double)mo->validUntil) ||
			!(latDeg >= -90.0) || !(latDeg <= 90.0))
	{
		return false;
	}
	double dt = t - (double)mo->epoch;
#if defined(S6_WMM_NEG_NO_SV)
	dt = 0.0;
#endif
	// Geodetic to geocentric (spherical)
	const double e2 = WGS84_F * (2.0 - WGS84_F);
	double phi = DEG2RAD(latDeg), lam = DEG2RAD(lonDeg);
	double sp = sin(phi), cp = cos(phi);
	double rc = WGS84_A_KM / sqrt(1.0 - e2 * sp * sp);
	double xp = (rc + hKm) * cp, zp = (rc * (1.0 - e2) + hKm) * sp;
	double r = sqrt(xp * xp + zp * zp);
	double phic = asin(zp / r);
	// Colatitude theta: x = cos(theta) = sin(phic), z = sin(theta) = cos(phic)
	double x = sin(phic), z = cos(phic);
	if (z < 1e-10)
	{
		z = 1e-10; // at a geographic pole the east component is not defined; the bearing is refused there anyway
	}

	// Legendre functions row by row (rows n-2, n-1 and n kept: about 0.6 KB of stack)
	double P2[S6_WMM_DEGREE + 1], P1[S6_WMM_DEGREE + 1], Pn[S6_WMM_DEGREE + 1];
	double dP2[S6_WMM_DEGREE + 1], dP1[S6_WMM_DEGREE + 1], dPn[S6_WMM_DEGREE + 1];
	memset(P2, 0, sizeof(P2));
	memset(dP2, 0, sizeof(dP2));
	memset(P1, 0, sizeof(P1));
	memset(dP1, 0, sizeof(dP1));
	P2[0] = 1.0;            // n = 0
	P1[0] = x;  dP1[0] = -z; // n = 1
	P1[1] = z;  dP1[1] = x;

	double X = 0.0, Y = 0.0, Z = 0.0, ar = WMM_A_KM / r, arn = ar * ar; // (a/r)^(n+2) starts at n = 1: ar^3
	for (int n = 1; n <= S6_WMM_DEGREE; n++)
	{
		if (n >= 2)
		{
			memset(Pn, 0, sizeof(Pn));
			memset(dPn, 0, sizeof(dPn));
			double k = sqrt((2.0 * n - 1.0) / (2.0 * n));
			Pn[n] = k * z * P1[n - 1];
			dPn[n] = k * (x * P1[n - 1] + z * dP1[n - 1]);
			for (int m = 0; m < n; m++)
			{
				double a = sqrt((double)(n * n - m * m));
				double b = ((n - 1) > m) ? sqrt((double)((n - 1) * (n - 1) - m * m)) : 0.0;
				double p2 = ((n - 2) >= m) ? P2[m] : 0.0;
				double dp2 = ((n - 2) >= m) ? dP2[m] : 0.0;
				Pn[m] = ((2.0 * n - 1.0) * x * P1[m] - b * p2) / a;
				dPn[m] = ((2.0 * n - 1.0) * (x * dP1[m] - z * P1[m]) - b * dp2) / a;
			}
			memcpy(P2, P1, sizeof(P2));
			memcpy(dP2, dP1, sizeof(dP2));
			memcpy(P1, Pn, sizeof(P1));
			memcpy(dP1, dPn, sizeof(dP1));
		}
		arn *= ar;
		for (int m = 0; m <= n; m++)
		{
			int i = rowIndex(n, m);
			double g = (double)mo->g[i] + dt * (double)mo->gd[i];
			double h = (double)mo->h[i] + dt * (double)mo->hd[i];
			double cm = cos(m * lam), sm = sin(m * lam);
			double gh = g * cm + h * sm;
			X += arn * gh * dP1[m];
			Y += arn * m * (g * sm - h * cm) * P1[m] / z;
			Z -= arn * (n + 1) * gh * P1[m];
		}
	}
	// The north component back to the ellipsoid
	double psi = phic - phi;
#if defined(S6_WMM_NEG_NO_ROTATION)
	psi = 0.0;
#endif
	double Xe = X * cos(psi) - Z * sin(psi);
	if (north) { *north = Xe; }
	if (east) { *east = Y; }
	if (horiz) { *horiz = sqrt(Xe * Xe + Y * Y); }
	if (declDeg) { *declDeg = RAD2DEG(atan2(Y, Xe)); }
	return true;
}

s6WmmCheck_t s6WmmSectorCheck(const uint8_t s[S6_WMM_SECTOR_BYTES], s6WmmModel_t *m)
{
	memset(m, 0, sizeof(*m));
	bool erased = true;
	for (uint32_t i = 0; i < S6_WMM_USED_BYTES; i++)
	{
		if (s[i] != 0xFFU)
		{
			erased = false;
			break;
		}
	}
	if (erased)
	{
		return S6_WMM_EMPTY;
	}
	if ((memcmp(s, "S6WM", 4) != 0) || (s[4] != 1U) || (s[5] != S6_WMM_DEGREE) || ((s[6] | (s[7] << 8)) != S6_WMM_ROWS) ||
			(s[12 + 15] != 0U))
	{
		return S6_WMM_BAD_HEADER;
	}
	if (s6WmmCrc32(s, S6_WMM_USED_BYTES - 4U) != rd32(&s[S6_WMM_USED_BYTES - 4U]))
	{
		return S6_WMM_BAD_CRC;
	}
	float epoch = rdf(&s[28]), until = rdf(&s[32]);
	if (!(epoch >= 2000.0f) || !(epoch <= 2100.0f) || !(until > epoch) || !(until <= (epoch + 6.0f)))
	{
		return S6_WMM_BAD_DATES;
	}
	for (int i = 0; i < S6_WMM_ROWS; i++)
	{
		const uint8_t *r = &s[64 + (16 * i)];
		float v[4] = { rdf(r), rdf(r + 4), rdf(r + 8), rdf(r + 12) };
		for (int k = 0; k < 4; k++)
		{
			if (!(fabsf(v[k]) <= 100000.0f)) // not finite, or beyond any real coefficient
			{
				return S6_WMM_BAD_VALUES;
			}
		}
		m->g[i] = v[0]; m->h[i] = v[1]; m->gd[i] = v[2]; m->hd[i] = v[3];
	}
	m->sequence = rd32(&s[8]);
	memcpy(m->name, &s[12], sizeof(m->name));
	m->epoch = epoch;
	m->validUntil = until;
	m->valid = true;
#if !defined(S6_WMM_NEG_NO_TEST)
	for (int k = 0; k < S6_WMM_TEST_POINTS; k++)
	{
		const uint8_t *p = &s[1504 + (20 * k)];
		double t = rdf(p), lat = rdf(p + 4), lon = rdf(p + 8), hk = rdf(p + 12), d;
		int32_t want = (int32_t)rd32(p + 16);
		if (!s6WmmField(m, t, lat, lon, hk, &d, NULL, NULL, NULL) || (fabs(d * 100.0 - (double)want) > S6_WMM_TEST_TOL_CDEG))
		{
			memset(m, 0, sizeof(*m));
			return S6_WMM_BAD_TEST;
		}
	}
#endif
	return S6_WMM_OK;
}

const s6WmmModel_t *s6WmmPick(const s6WmmModel_t *a, const s6WmmModel_t *b)
{
	bool va = ((a != NULL) && a->valid), vb = ((b != NULL) && b->valid);
	if (va && vb)
	{
		return (((int32_t)(b->sequence - a->sequence) > 0) ? b : a);
	}
	return (va ? a : (vb ? b : NULL));
}

bool s6WmmMagneticBearing(const s6WmmModel_t *m, double t, double lat, double lon, int trueBearing, int *magnetic)
{
	double d, hz;
	if ((s6WmmField(m, t, lat, lon, 0.0, &d, &hz, NULL, NULL) == false) || (hz < S6_WMM_BLACKOUT_NT) ||
			(fabs(lat) > 89.0))
	{
		return false;
	}
	int b = (int)floor((double)trueBearing - d + 0.5);
	b %= 360;
	*magnetic = ((b < 0) ? (b + 360) : b);
	return true;
}

void s6WmmLineValue(const s6WmmModel_t *m, char *out, unsigned outSize)
{
	const char *text = "None";
	unsigned n = 0;

	if (outSize == 0)
	{
		return;
	}
	if ((m != NULL) && m->valid)
	{
		while ((n < S6_WMM_LINE_NAME) && (n < sizeof(m->name)) && (n < (outSize - 1)) &&
				(m->name[n] >= 0x20) && (m->name[n] <= 0x7E))
		{
			out[n] = m->name[n];
			n++;
		}
		out[n] = 0;
		if (n > 0)
		{
			return;
		}
		text = "Unknown"; // "Unknown" (was "?" in 1.3.62)
	}
	snprintf(out, outSize, "%s", text);
}
