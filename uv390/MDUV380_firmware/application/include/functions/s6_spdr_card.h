/*
 * Sentinel6 1.3.40 (M18): when the main screen is drawn again for an SPDR call (the CALL card with its caller).
 * Pure logic, host-tested.
 *
 * The screen follows the receiver: drawn again when a call starts to play, ends, or another call follows. While a
 * notification covers the screen the change waits and the screen is drawn when it closes, so the card never
 * outlives the call. Only the receiver's call count is kept, never the caller's ID.
 */
#ifndef S6_SPDR_CARD_H
#define S6_SPDR_CARD_H

#include <stdint.h>
#include <stdbool.h>

#if defined(S6_SPDR_CARD_NEG)
#if defined(__arm__)
#error S6_SPDR_CARD_NEG is for the host test only
#endif
#define S6_SPDR_CARD_NEG_ON 1  // 1.3.39's rule: the change is taken as shown even when it could not be drawn
#else
#define S6_SPDR_CARD_NEG_ON 0
#endif

typedef struct
{
	bool     shown;  // the screen was last drawn with an SPDR call playing
	uint32_t call;   // and this call count (s6SpdrRxCallNumber(): 0 while none plays)
} s6SpdrCardState_t;

// true: draw the main screen again now. playing, callNumber: the receiver now; covered: a notification is over the
// screen (it cannot be drawn now)
static inline bool s6SpdrCardRedraw(s6SpdrCardState_t *st, bool playing, uint32_t callNumber, bool covered)
{
	if ((playing == st->shown) && (callNumber == st->call))
	{
		return false;
	}
	if (covered)
	{
		if (S6_SPDR_CARD_NEG_ON)
		{
			st->shown = playing;
			st->call = callNumber;
		}
		return false; // drawn when the notification closes
	}
	st->shown = playing;
	st->call = callNumber;
	return true;
}

// S6 1.5.2: the light, once at the start of every SPDR call that plays (not for its position, its end or the card after it)
typedef struct
{
	bool     live;
	uint32_t calls;
} s6SpdrLightState_t;

static inline bool s6SpdrLightNow(s6SpdrLightState_t *st, bool live, uint32_t calls)
{
	bool now = (live && ((st->live == false) || (st->calls != calls)));

	st->live = live;
	st->calls = calls;
	return now;
}

#endif
