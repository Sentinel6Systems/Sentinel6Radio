/*
 * Sentinel6 1.3.57: the VFO's RX / TX pair. Retuning on the VFO screen keeps the RX-TX gap (equal stays
 * equal).
 *
 * When the VFO screen moves RX (the knob, the arrows, a typed frequency, the band change at a band's end, the sweep),
 * TX moves by the same amount, so a split stays the same split and simplex stays simplex. A TX the radio cannot tune
 * becomes RX (simplex): the caller gives the error beep. VFO Setup sets RX and TX each on its own (that is where a
 * split is made) and does not use this. Pure: host-tested.
 */
#ifndef S6_VFO_PAIR_H_
#define S6_VFO_PAIR_H_

#include <stdbool.h>
#include <stdint.h>

#if defined(S6_VFO_NEG_DROP_GAP) && defined(__arm__)
#error "S6_VFO_NEG_DROP_GAP is a host-test negative control only"
#endif

// The TX for a new RX: the old gap (TX - RX) kept when the radio can tune the result, else the new RX. Returns true
// when the gap was kept.
static inline bool s6VfoPairTx(uint32_t oldRx, uint32_t oldTx, uint32_t newRx, bool (*canTune)(uint32_t), uint32_t *newTx)
{
#if defined(S6_VFO_NEG_DROP_GAP)
	(void)oldRx;
	(void)oldTx;
	(void)canTune;
	*newTx = newRx;
	return true;
#else
	int64_t tx = ((int64_t)newRx + ((int64_t)oldTx - (int64_t)oldRx));

	if ((tx > 0) && (tx <= (int64_t)UINT32_MAX) && canTune((uint32_t)tx))
	{
		*newTx = (uint32_t)tx;
		return true;
	}

	*newTx = newRx;
	return (oldTx == oldRx);
#endif
}

#endif
