/*
 * Sentinel6 1.5.1: which battery readings count.
 *
 * The voltage sags while transmitting and needs a while after it: a reading counts from S6_BAT_REST_MS after a
 * transmission. So that the percent and the low battery warning follow the battery of someone who sends often too:
 * once no reading has counted for S6_BAT_STALE_MS, a reading counts from
 * S6_BAT_QUICK_MS after a transmission (it is about 0.1 V low: the warning comes a little early, never late), until the
 * radio has rested again.
 * Pure logic, host-tested.
 */
#ifndef S6_BAT_REST_H
#define S6_BAT_REST_H

#include <stdint.h>
#include <stdbool.h>

#define S6_BAT_REST_MS   30000U
#define S6_BAT_STALE_MS  120000U
#define S6_BAT_QUICK_MS  5000U

typedef struct
{
	bool     started;
	bool     txSeen;
	uint32_t txEndAt;  // the last time a transmission was seen
	uint32_t restedAt; // the last time the radio had rested
} s6BatRest_t;

static inline bool s6BatRested(s6BatRest_t *r, uint32_t now, bool transmitting)
{
	if (r->started == false)
	{
		r->started = true;
		r->restedAt = now;
	}
	if (transmitting)
	{
		r->txSeen = true;
		r->txEndAt = now;
		return false;
	}
	if ((r->txSeen == false) || ((uint32_t)(now - r->txEndAt) >= S6_BAT_REST_MS))
	{
		r->txSeen = false;
		r->restedAt = now;
		return true;
	}
#if defined(S6_BAT_NEG_NO_QUICK)
	return false; // host-test negative control: no quick reading
#else
	return (((uint32_t)(now - r->restedAt) >= S6_BAT_STALE_MS) && ((uint32_t)(now - r->txEndAt) >= S6_BAT_QUICK_MS));
#endif
}

#if defined(S6_BAT_NEG_NO_QUICK) && defined(__arm__)
#error "S6_BAT_NEG_* are host-test negative controls only"
#endif

#endif
