/*
 * Sentinel6 1.5.1: the talker beeps sound for a call that is heard. A call that is muted (it has no
 * key on a channel with one, or another key) gets neither. An encrypted call that is joined late is heard only after a
 * moment: its begin beep waits for that.
 * Pure logic, host-tested. The bits are uiGlobals.h's RX_BEEP_TALKER_*.
 */
#ifndef S6_TALKER_BEEP_H
#define S6_TALKER_BEEP_H

#include <stdint.h>
#include <stdbool.h>

typedef enum { S6_TALKER_NONE = 0, S6_TALKER_WAIT, S6_TALKER_BEGIN, S6_TALKER_END, S6_TALKER_DROP } s6TalkerBeep_t;

// began: the call's begin was taken as heard. startPending, endPending: a begin or an end not taken yet.
//   BEGIN  the begin beep now       WAIT  nothing yet, the begin stays pending
//   END    the end beep now         DROP  the call ended and was never heard: neither beep
static inline s6TalkerBeep_t s6TalkerBeepNow(bool *began, bool startPending, bool endPending, bool carrierEnded, bool heard)
{
	if (startPending)
	{
		if (heard)
		{
			*began = true;
			return S6_TALKER_BEGIN;
		}
		*began = false;
		return ((endPending || carrierEnded) ? S6_TALKER_DROP : S6_TALKER_WAIT);
	}
	if (endPending)
	{
		bool was = *began;

		*began = false;
		return (was ? S6_TALKER_END : S6_TALKER_DROP);
	}
	return S6_TALKER_NONE;
}

#endif
