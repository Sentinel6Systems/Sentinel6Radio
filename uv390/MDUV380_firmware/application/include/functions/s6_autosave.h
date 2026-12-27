/*
 * Sentinel6 1.5.1: a changed setting is saved soon after the change, and at switch-off.
 *
 * A sum over everything that is kept (settings, both VFOs, the last channel of each zone) is looked at once a second. When
 * it has changed and then stood still for S6_AUTOSAVE_QUIET_MS, and the radio is idle, it is saved: turning the knob
 * through twenty channels is one write. A write that failed is tried again after S6_AUTOSAVE_RETRY_MS.
 * Pure logic, host-tested.
 */
#ifndef S6_AUTOSAVE_H
#define S6_AUTOSAVE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define S6_AUTOSAVE_LOOK_MS   1000U
#define S6_AUTOSAVE_QUIET_MS  5000U
#define S6_AUTOSAVE_RETRY_MS  60000U

typedef struct
{
	bool     ready;
	bool     failed;
	uint32_t saved;    // the sum of what is in the flash
	uint32_t seen;     // the sum at the last look
	uint32_t seenAt;   // since when it is that
	uint32_t lookAt;
	uint32_t failedAt;
} s6AutoSave_t;

static inline uint32_t s6AutoSaveSum(uint32_t sum, const void *data, size_t len) // FNV-1a; start with 2166136261
{
	const uint8_t *p = (const uint8_t *)data;

	while (len-- > 0U)
	{
		sum = (sum ^ *p++) * 16777619U;
	}
	return sum;
}

static inline bool s6AutoSaveLookDue(const s6AutoSave_t *a, uint32_t now)
{
	return ((a->ready == false) || ((uint32_t)(now - a->lookAt) >= S6_AUTOSAVE_LOOK_MS));
}

// One look. True: save now, then tell s6AutoSaveDone().
static inline bool s6AutoSaveLook(s6AutoSave_t *a, uint32_t now, uint32_t sum, bool idle)
{
	a->lookAt = now;
	if (a->ready == false)
	{
		a->ready = true;
		a->failed = false;
		a->saved = a->seen = sum; // as loaded
		a->seenAt = now;
		return false;
	}
	if (sum != a->seen)
	{
		a->seen = sum;
		a->seenAt = now;
	}
	if ((sum == a->saved) || (idle == false) || ((uint32_t)(now - a->seenAt) < S6_AUTOSAVE_QUIET_MS))
	{
		return false;
	}
	return ((a->failed == false) || ((uint32_t)(now - a->failedAt) >= S6_AUTOSAVE_RETRY_MS));
}

static inline void s6AutoSaveDone(s6AutoSave_t *a, uint32_t now, bool ok)
{
	a->failed = (ok == false);
	a->failedAt = now;
	if (ok)
	{
		a->saved = a->seen;
	}
}

#endif
