/*
 * Sentinel6: the magnetic model for the Magnetic bearing.
 * Pure C (no radio parts); host-tested against the
 * official WMM test values.
 *
 * The model is never built into the image: the CPS writes it into one of two 4 KB SPI flash sectors (0x803000,
 * 0x804000), kept by Wipe Radio. A sector is used only after s6WmmSectorCheck() passes, at start-up and when the CPS
 * writes it (a sector that fails is never written: s6_flash_map.h). Without a checked model, or outside its life, in
 * the blackout zone near the magnetic poles, or with no date, the radio shows the true bearing and the letter T.
 *
 * Sector layout (little end first; 1568 bytes used, the rest 0xFF):
 *    0  4   magic "S6WM"
 *    4  1   layout version (1)
 *    5  1   degree (12)
 *    6  2   row count (90)
 *    8  4   sequence number (the CPS writes the sector holding the lower one; the higher valid one is used)
 *   12 16   model name, e.g. "WMM2025" (ends with 0)
 *   28  4   epoch (float, decimal year, e.g. 2025.0)
 *   32  4   valid until (float, decimal year, e.g. 2030.0)
 *   36 28   source text for the CPS's own display (ends with 0); not read by the radio
 *   64 1440 90 rows, n = 1..12, m = 0..n in that order: g, h, g-dot, h-dot (float, nT and nT a year)
 * 1504 60   3 test points from the model's official test values: decimal year, latitude, longitude (float, degrees),
 *           height (float, km), declination (int32, hundredths of a degree)
 * 1564  4   CRC-32 (IEEE, as zlib) of bytes 0-1563
 */
#ifndef _S6_WMM_H_
#define _S6_WMM_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_WMM_SECTOR_BYTES   4096U
#define S6_WMM_USED_BYTES     1568U
#define S6_WMM_DEGREE         12
#define S6_WMM_ROWS           90
#define S6_WMM_TEST_POINTS    3
#define S6_WMM_TEST_TOL_CDEG  5        // a test point must agree within 0.05°
#define S6_WMM_BLACKOUT_NT    2000.0   // horizontal field under 2000 nT: no Magnetic bearing (NOAA's blackout zone)
#define S6_WMM_ADDR_A         0x803000U
#define S6_WMM_ADDR_B         0x804000U

typedef struct
{
	bool valid;
	uint32_t sequence;
	char name[16];
	float epoch;
	float validUntil;
	float g[S6_WMM_ROWS], h[S6_WMM_ROWS], gd[S6_WMM_ROWS], hd[S6_WMM_ROWS];
} s6WmmModel_t;

typedef enum
{
	S6_WMM_OK = 0,
	S6_WMM_EMPTY,       // erased (all 0xFF): no model in this sector
	S6_WMM_BAD_HEADER,  // magic, version, degree or row count
	S6_WMM_BAD_CRC,
	S6_WMM_BAD_DATES,   // epoch not 2000-2100, or valid-until not after it by at most 6 years
	S6_WMM_BAD_VALUES,  // a value not finite or out of range
	S6_WMM_BAD_TEST     // the radio's own computation of a test point does not agree
} s6WmmCheck_t;

uint32_t s6WmmCrc32(const uint8_t *p, uint32_t n);

// Checks a sector and, on S6_WMM_OK, fills *m. *m is left invalid otherwise.
s6WmmCheck_t s6WmmSectorCheck(const uint8_t sector[S6_WMM_SECTOR_BYTES], s6WmmModel_t *m);

// Of two checked sectors, the one to use (the higher sequence number among the valid ones), or NULL.
const s6WmmModel_t *s6WmmPick(const s6WmmModel_t *a, const s6WmmModel_t *b);

// The declination (degrees, east positive) and the horizontal field (nT) at a place and time, height in km above the
// ellipsoid. False when the model is not valid or the date is outside [epoch, validUntil).
bool s6WmmField(const s6WmmModel_t *m, double decYear, double latDeg, double lonDeg, double heightKm,
		double *declDeg, double *horizNt, double *northNt, double *eastNt);

// The Magnetic bearing: true when it may be shown (a valid model, the date in its life, outside the blackout zone);
// *magnetic = trueBearing - declination, whole degrees 0-359.
bool s6WmmMagneticBearing(const s6WmmModel_t *m, double decYear, double latDeg, double lonDeg, int trueBearing, int *magnetic);

// S6 1.3.62: the value of the Location Setup line "Mag: ...".
// A valid model: its name as the CPS wrote it, printable ASCII only, at most S6_WMM_LINE_NAME characters ("Unknown" if the
// name has none). No model, or one that failed its check (m NULL or not valid): "None". No date check (no "expired").
#define S6_WMM_LINE_NAME 11
void s6WmmLineValue(const s6WmmModel_t *m, char *out, unsigned outSize);

#endif
