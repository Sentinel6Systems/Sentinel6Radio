// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the magnetic model's check and the declination (s6_wmm.h), the UV390's functions/s6_wmm.c. The sum is the World
// Magnetic Model's technical report (NOAA / BGS): Schmidt semi-normalised Legendre functions by recursion, from the WGS
// 84 place to the earth's center and back.
#include "config.h"
#if CONFIG_S6_HOME || CONFIG_S6_CODEPLUG
#include <math.h>
#include <string.h>
#include "position/s6_wmm.h"

#define PI		3.14159265358979323846
#define DEG2RAD(d)	((d) * (PI / 180.0))
#define RAD2DEG(r)	((r) * (180.0 / PI))
#define WMM_A_KM	6371.2
#define WGS84_A_KM	6378.137
#define WGS84_F		(1.0 / 298.257223563)
#define TEST_POINTS	3

static double absd(double x) { return x < 0.0 ? -x : x; }

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
	uint32_t c = 0xFFFFFFFFu;

	while (n--) {
		c ^= *p++;
		for (int k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
	}
	return ~c;
}

static uint32_t rd32(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static float rdf(const uint8_t *p)
{
	uint32_t u = rd32(p);
	float f;

	memcpy(&f, &u, sizeof(f));
	return f;
}

bool s6_wmm_field(const s6_wmm_t *mo, s6_wmm_work_t *w, double year, double lat, double lon, double height_km,
		  double *decl, double *horizontal)
{
	if (mo == NULL || !mo->valid || !(year >= (double)mo->epoch) || !(year < (double)mo->until) || !(lat >= -90.0) || !(lat <= 90.0))
		return false;
	double dt = year - (double)mo->epoch;
	// From the ellipsoid to the earth's center
	const double e2 = WGS84_F * (2.0 - WGS84_F);
	double phi = DEG2RAD(lat), lam = DEG2RAD(lon);
	double sp = sin(phi), cp = cos(phi);
	double rc = WGS84_A_KM / sqrt(1.0 - e2 * sp * sp);
	double xp = (rc + height_km) * cp, zp = (rc * (1.0 - e2) + height_km) * sp;
	double r = sqrt(xp * xp + zp * zp);
	double phic = asin(zp / r);
	double x = sin(phic), z = cos(phic);	// cosine and sine of the angle from the pole

	if (z < 1e-10)
		z = 1e-10;	// at a pole there is no east; the bearing is refused there
	double *p2 = w->p[0], *p1 = w->p[1], *pn = w->p[2], *d2 = w->d[0], *d1 = w->d[1], *dn = w->d[2];
	memset(w->p, 0, sizeof(w->p));
	memset(w->d, 0, sizeof(w->d));
	for (int m = 0; m <= S6_WMM_DEGREE; m++) {
		w->c[m] = cos(m * lam);
		w->s[m] = sin(m * lam);
	}
	p2[0] = 1.0;
	p1[0] = x;
	d1[0] = -z;
	p1[1] = z;
	d1[1] = x;

	double north = 0.0, east = 0.0, down = 0.0, ar = WMM_A_KM / r, arn = ar * ar;
	int i = 0;
	for (int n = 1; n <= S6_WMM_DEGREE; n++) {
		if (n >= 2) {
			double k = sqrt((2.0 * n - 1.0) / (2.0 * n)), *t;

			pn[n] = k * z * p1[n - 1];
			dn[n] = k * (x * p1[n - 1] + z * d1[n - 1]);
			for (int m = 0; m < n; m++) {
				double a = sqrt((double)(n * n - m * m));
				double b = n - 1 > m ? sqrt((double)((n - 1) * (n - 1) - m * m)) : 0.0;

				pn[m] = ((2.0 * n - 1.0) * x * p1[m] - b * p2[m]) / a;
				dn[m] = ((2.0 * n - 1.0) * (x * d1[m] - z * p1[m]) - b * d2[m]) / a;
			}
			t = p2, p2 = p1, p1 = pn, pn = t;
			t = d2, d2 = d1, d1 = dn, dn = t;
		}
		arn *= ar;
		for (int m = 0; m <= n; m++, i++) {
			double g = (double)mo->g[i] + dt * (double)mo->gd[i];
			double h = (double)mo->h[i] + dt * (double)mo->hd[i];
			double gh = g * w->c[m] + h * w->s[m];

			north += arn * gh * d1[m];
			east += arn * m * (g * w->s[m] - h * w->c[m]) * p1[m] / z;
			down -= arn * (n + 1) * gh * p1[m];
		}
	}
	double psi = phic - phi;	// north back to the ellipsoid
	double ne = north * cos(psi) - down * sin(psi);

	*horizontal = sqrt(ne * ne + east * east);
	*decl = RAD2DEG(atan2(east, ne));
	return true;
}

s6_wmm_check_t s6_wmm_check(const uint8_t *s, s6_wmm_t *m, s6_wmm_work_t *w)
{
	uint32_t n = 0;

	memset(m, 0, sizeof(*m));
	while (n < S6_WMM_USED && s[n] == 0xFFu)
		n++;
	if (n == S6_WMM_USED)
		return S6_WMM_EMPTY;
	if (memcmp(s, "S6WM", 4) != 0 || s[4] != 1u || s[5] != S6_WMM_DEGREE || (s[6] | s[7] << 8) != S6_WMM_ROWS || s[27] != 0)
		return S6_WMM_BAD_HEADER;
	if (crc32(s, S6_WMM_USED - 4u) != rd32(&s[S6_WMM_USED - 4u]))
		return S6_WMM_BAD_CRC;
	float epoch = rdf(&s[28]), until = rdf(&s[32]);
	if (!(epoch >= 2000.0f) || !(epoch <= 2100.0f) || !(until > epoch) || !(until <= epoch + 6.0f))
		return S6_WMM_BAD_DATES;
	for (int i = 0; i < S6_WMM_ROWS; i++) {
		float v[4];

		for (int k = 0; k < 4; k++) {
			v[k] = rdf(&s[64 + 16 * i + 4 * k]);
			if (!(v[k] <= 100000.0f) || !(v[k] >= -100000.0f))
				return S6_WMM_BAD_VALUES;
		}
		m->g[i] = v[0];
		m->h[i] = v[1];
		m->gd[i] = v[2];
		m->hd[i] = v[3];
	}
	m->sequence = rd32(&s[8]);
	memcpy(m->name, &s[12], sizeof(m->name));
	m->epoch = epoch;
	m->until = until;
	m->valid = true;
	for (int k = 0; k < TEST_POINTS; k++) {
		const uint8_t *p = &s[1504 + 20 * k];
		double d, hz;
		bool ok = s6_wmm_field(m, w, (double)rdf(p), (double)rdf(p + 4), (double)rdf(p + 8), (double)rdf(p + 12), &d, &hz);

		if (!ok || !(absd(d * 100.0 - (double)(int32_t)rd32(p + 16)) <= S6_WMM_TEST_TOL)) {
			m->valid = false;
			return S6_WMM_BAD_TEST;
		}
	}
	return S6_WMM_OK;
}

bool s6_wmm_bearing(const s6_wmm_t *m, s6_wmm_work_t *w, double year, double lat, double lon, int true_bearing, int *magnetic)
{
	double d, hz;

	if (!s6_wmm_field(m, w, year, lat, lon, 0.0, &d, &hz) || hz < S6_WMM_BLACKOUT_NT || absd(lat) > 89.0)
		return false;
	double b = (double)true_bearing - d + 720.5;	// above 0, so the cut below rounds down
	*magnetic = (int)b % 360;
	return true;
}

double s6_wmm_year(uint32_t date, uint32_t hms)
{
	static const uint16_t before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
	uint32_t d = date / 10000u, mo = date / 100u % 100u, y = 2000u + date % 100u;
	uint32_t h = hms / 10000u, mi = hms / 100u % 100u, s = hms % 100u;
	bool leap = y % 4u == 0;	// 2000 is one, 2100 is out of reach

	if (d < 1 || d > 31 || mo < 1 || mo > 12 || h > 23 || mi > 59 || s > 60)
		return 0.0;
	uint32_t day = before[mo - 1u] + d - 1u + (leap && mo > 2u ? 1u : 0u);
	return (double)y + ((double)day + (double)(h * 3600u + mi * 60u + s) / 86400.0) / (leap ? 366.0 : 365.0);
}

void s6_wmm_line(const s6_wmm_t *m, char out[S6_WMM_NAME_SIZE])
{
	unsigned n = 0;

	if (m == NULL || !m->valid) {
		memcpy(out, "None", 5);
		return;
	}
	while (n < S6_WMM_NAME_SIZE - 1u && m->name[n] >= 0x20 && m->name[n] <= 0x7E) {
		out[n] = m->name[n];
		n++;
	}
	out[n] = 0;
	if (n == 0)
		memcpy(out, "Unknown", 8);
}
#endif
