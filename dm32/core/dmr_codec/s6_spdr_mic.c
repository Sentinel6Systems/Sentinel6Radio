// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// One file for every Sentinel6 radio, the same everywhere below this head. Change it on all radios
// together or not at all; tests/host/spdrMicTest.c holds the number every radio must give
#include "config.h"
#if CONFIG_SPDR && !defined(ENABLE_SPDR)
#define ENABLE_SPDR	// the name the UV390 has for it
#endif
/*
 * Sentinel6 SPDR: the microphone sound before Codec 2. See include/dmr_codec/s6_spdr_mic.h.
 */
#if defined(ENABLE_SPDR)

#include <string.h>
#include "dmr_codec/s6_spdr_mic.h"

void s6SpdrMicOpen(s6SpdrMic_t *m, uint16_t gain)
{
	memset(m, 0, sizeof(*m));
	m->gain = gain;
	m->now = gain;
	m->fresh = true;
}

static inline int32_t lowCut(int32_t y, int32_t x, int32_t x1)
{
	return ((x - x1) * 16) + y - ((y * S6_SPDR_MIC_CUT) / 1024);
}

void s6SpdrMicBlock(s6SpdrMic_t *m, int16_t *pcm, int n)
{
	int32_t y, x1, peak = 0;
	bool held = true;

	for (int i = 0; held && (i < n); i++)
	{
		held = (pcm[i] == 0);
	}
	if (held)
	{
		m->fresh = true;
		return;
	}
	if (m->fresh)
	{
		m->cutX = pcm[0];
		m->cutY = 0;
		m->fresh = false;
	}

	// The loudest sample after the low cut; then the same filter again, with the gain that keeps it under the ceiling
	y = m->cutY;
	x1 = m->cutX;
	for (int i = 0; i < n; i++)
	{
		y = lowCut(y, pcm[i], x1);
		x1 = pcm[i];
		int32_t a = ((y < 0) ? -y : y);
		peak = ((a > peak) ? a : peak);
	}

	int32_t want = m->gain, g = m->now;
	int32_t most = ((peak > 0) ? ((S6_SPDR_MIC_CEILING * 16384) / peak) : want);
	want = ((most < want) ? most : want);
	if (want < g)
	{
		g = want; // down at once
	}
	else if (want > (g + ((g * n) / 2560) + 1))
	{
		want = g + ((g * n) / 2560) + 1; // up slowly: about 0.5 dB in 20 ms
	}
	int32_t step = ((want - g) * 64) / n;

	g *= 64;
	y = m->cutY;
	x1 = m->cutX;
	for (int i = 0; i < n; i++)
	{
		y = lowCut(y, pcm[i], x1);
		x1 = pcm[i];
		g += step;
		pcm[i] = (int16_t)(((y * (g / 64)) + 8192) >> 14);
	}
	m->cutY = y;
	m->cutX = (int16_t)x1;
	m->now = (uint16_t)want;
}

#endif /* ENABLE_SPDR */
