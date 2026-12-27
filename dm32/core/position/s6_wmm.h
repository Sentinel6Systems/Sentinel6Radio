// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: the magnetic model for the bearing M, as the UV390 has it (its functions/s6_wmm.c and s6_wmm_store.c): the same
 * 4 KB block, checks and sums. The model is never built in: the CPS writes it into one of two flash blocks
 * (hal_flash_map_t.s6_model_addr, DM-32: 0xF03000 and 0xF04000), and Wipe Radio keeps it. A block is used only after
 * s6_wmm_check: at start-up, and when the CPS writes it (a block that fails is never written). With no checked model,
 * outside its life, with no date, or near the magnetic poles, the radio shows the true bearing and the letter T.
 *
 * The block (little end first; 1568 bytes used, the rest 0xFF):
 *    0  4   "S6WM"            4  1  layout (1)     5  1  degree (12)     6  2  rows (90)
 *    8  4   sequence number: of two good blocks the radio uses the one with the higher number
 *   12 16   the name, "WMM2025" (ends with 0)
 *   28  4   epoch, 32 4 valid until (float, decimal years)
 *   36 28   source text for the CPS; not read here
 *   64 1440 90 rows, n = 1..12, m = 0..n: g, h and their change a year (float, nT)
 * 1504 60   3 test points: decimal year, latitude, longitude, height in km (float), declination (int32, 0.01 degree)
 * 1564  4   CRC-32 (as zlib) of bytes 0-1563
 */
#ifndef S6_WMM_H
#define S6_WMM_H

#include <stdbool.h>
#include <stdint.h>

#define S6_WMM_BLOCK		4096u
#define S6_WMM_USED		1568u
#define S6_WMM_DEGREE		12
#define S6_WMM_ROWS		90
#define S6_WMM_TEST_TOL		5		// a test point agrees within 0.05 degree
#define S6_WMM_BLACKOUT_NT	2000.0		// a horizontal field under this: no magnetic bearing (NOAA)
#define S6_WMM_NAME_SIZE	12		// the menu's Mag line, with its end

typedef struct {
	bool valid;
	uint32_t sequence;
	char name[16];
	float epoch, until;
	float g[S6_WMM_ROWS], h[S6_WMM_ROWS], gd[S6_WMM_ROWS], hd[S6_WMM_ROWS];
} s6_wmm_t;

// The sum's rows: too much for a task's stack here. Each caller's own: the UI and the cable's task can both be at work
typedef struct {
	double p[3][S6_WMM_DEGREE + 1], d[3][S6_WMM_DEGREE + 1];
	double c[S6_WMM_DEGREE + 1], s[S6_WMM_DEGREE + 1];
} s6_wmm_work_t;

typedef enum {
	S6_WMM_OK = 0,
	S6_WMM_EMPTY,		// all 0xFF: no model here
	S6_WMM_BAD_HEADER,
	S6_WMM_BAD_CRC,
	S6_WMM_BAD_DATES,	// the epoch not 2000-2100, or the end not after it by at most 6 years
	S6_WMM_BAD_VALUES,
	S6_WMM_BAD_TEST,	// this radio's own sum does not agree with a test point
} s6_wmm_check_t;

// Checks a block's first S6_WMM_USED bytes and fills *m; m->valid is false unless it returns S6_WMM_OK
s6_wmm_check_t s6_wmm_check(const uint8_t *block, s6_wmm_t *m, s6_wmm_work_t *w);

// The declination (degrees, east is +) and the horizontal field (nT); false without a model or outside its life
bool s6_wmm_field(const s6_wmm_t *m, s6_wmm_work_t *w, double year, double lat, double lon, double height_km,
		  double *decl, double *horizontal);

// The magnetic bearing, 0-359; false when it must not be shown
bool s6_wmm_bearing(const s6_wmm_t *m, s6_wmm_work_t *w, double year, double lat, double lon, int true_bearing, int *magnetic);

// ddmmyy and hhmmss of the GPS as a decimal year, 0 when they are no date
double s6_wmm_year(uint32_t date_ddmmyy, uint32_t utc_hms);

// The Mag line: the model's name, at most 11 characters, "Unknown" when it has none, "None" without a model
void s6_wmm_line(const s6_wmm_t *m, char out[S6_WMM_NAME_SIZE]);

// --- The radio's model (core/position/s6_wmm_store.c) ---
void s6_wmm_load(void);				// at start-up, and after a block was written
bool s6_wmm_may_write(const uint8_t *block);	// the CPS wants to write this block
bool s6_wmm_is_block(uint32_t addr);		// one of the two places
const s6_wmm_t *s6_wmm_model(void);		// the one in use, or NULL

#endif
