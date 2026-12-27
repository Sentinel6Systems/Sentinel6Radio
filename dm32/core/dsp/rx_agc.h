// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: DMR RX AGC (the settings record's byte 86: 0 off, 1..8), the level of a received digital call on the speaker, as
 * the UV390's soundRefillData has it (functions/sound.c). Every 10 ms of voice gives its peak; peaks over 200 go into an
 * average over 100 of them, which starts at 2000 for a caller not heard before and at the caller's own last average
 * otherwise. Every 160 ms the gain becomes 2000 / average, times 1, 2, 4 .. 128 for the setting 1 .. 8, at most 32.
 * The UV390 lets a peak over full scale wrap round; here the limiter of miclimit.h holds it.
 *
 * Header only: the audio callback runs it on its own block.
 */
#ifndef RX_AGC_H
#define RX_AGC_H

#include <stdbool.h>
#include <stdint.h>
#include "dsp/miclimit.h"

#define RX_AGC_MAX	8u
#define RX_AGC_PEAK	2000u		// DMR_RX_AGC_DEFAULT_PEAK_SAMPLES
#define RX_AGC_FLOOR	200u		// quieter than this says nothing about the caller
#define RX_AGC_KEEP	500u		// a peak from here on keeps the average for the caller
#define RX_AGC_WINDOW	100u
#define RX_AGC_PART	80u		// samples a peak is taken from: 10 ms
#define RX_AGC_EVERY	16u		// peaks between two gains
#define RX_AGC_CALLERS	16u

typedef struct {
	uint32_t avg_q8;		// the average peak, Q8
	uint32_t caller;
	uint16_t gain_q8;
	uint8_t parts;			// peaks since the last gain
	uint8_t at;			// the next place in the table
	bool on;			// a call is playing with it
	miclimit_t limit;
	struct {
		uint32_t id;		// 0: free
		uint16_t avg;
	} known[RX_AGC_CALLERS];
} rx_agc_t;

static inline uint16_t rx_agc_gain_q8(uint32_t avg_q8, uint8_t level)
{
	uint32_t g = avg_q8 == 0 ? 0xFFFFu : ((RX_AGC_PEAK * 256u) << (level - 1u)) / ((avg_q8 + 255u) / 256u);

	return (uint16_t)(g > 32u * 256u ? 32u * 256u : g);
}

static inline void rx_agc_caller(rx_agc_t *a, uint32_t caller)
{
	a->caller = caller;
	a->avg_q8 = RX_AGC_PEAK * 256u;
	for (uint8_t i = 0; caller != 0 && i < RX_AGC_CALLERS; i++) {
		if (a->known[i].id == caller) {
			a->avg_q8 = a->known[i].avg * 256u;
		}
	}
	a->parts = 0;			// a gain of its own at once
}

static inline void rx_agc_keep(rx_agc_t *a)
{
	uint8_t i = 0;

	if (a->caller == 0) {
		return;
	}
	while (i < RX_AGC_CALLERS && a->known[i].id != a->caller) {
		i++;
	}
	if (i == RX_AGC_CALLERS) {
		i = a->at;
		a->at = (uint8_t)((a->at + 1u) % RX_AGC_CALLERS);
		a->known[i].id = a->caller;
	}
	a->known[i].avg = (uint16_t)(a->avg_q8 / 256u);
}

// One block to the speaker. playing: it is a call's voice; caller: who speaks, 0 while that is not known
static inline void rx_agc_block(rx_agc_t *a, uint8_t level, bool playing, uint32_t caller, int16_t *buf, uint16_t n)
{
	if (level == 0 || !playing) {
		a->on = false;
		return;
	}
	level = level > RX_AGC_MAX ? RX_AGC_MAX : level;
	if (!a->on || (caller != 0 && caller != a->caller)) {
		rx_agc_caller(a, caller);
	}
	if (a->parts == 0) {
		a->gain_q8 = rx_agc_gain_q8(a->avg_q8, level);
	}
	if (!a->on) {
		a->on = true;
		miclimit_reset(&a->limit, a->gain_q8);
	}
	for (uint16_t from = 0; from < n; from = (uint16_t)(from + RX_AGC_PART)) {
		uint32_t peak = 0;

		for (uint16_t i = from; i < n && i < from + RX_AGC_PART; i++) {
			uint32_t v = (uint32_t)(buf[i] < 0 ? -(int32_t)buf[i] : buf[i]);

			peak = v > peak ? v : peak;
		}
		if (peak > RX_AGC_FLOOR) {
			a->avg_q8 = a->avg_q8 - a->avg_q8 / RX_AGC_WINDOW + peak * 256u / RX_AGC_WINDOW;
			if (peak > RX_AGC_KEEP) {
				rx_agc_keep(a);
			}
		}
		a->parts = (uint8_t)((a->parts + 1u) % RX_AGC_EVERY);
	}
	(void)miclimit_block(&a->limit, a->gain_q8, buf, buf, n);
}

#endif
