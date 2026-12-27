/*
 * Sentinel6 1.3.66: what the CALL card shows for an SPDR caller: who, and which of the five position states.
 * Pure logic, host-tested.
 *
 * An SPDR over sends its position packet twice, before the PI header and after the terminator, so a packet may come
 * before its call plays, while it plays or after it ended. A packet belongs to a call when both carry the same V0
 * (the call's public start value, in the PI header and in the packet).
 *
 *   the call plays, no packet of it yet      PENDING   "Location Pending"
 *   a packet of it with a fix                FIX       coordinates / distance and bearing
 *   a packet of it with "no fix"             NO_FIX    "Caller: No Fix"
 *   the over ended and no packet of it came  NONE      "No Location"
 * After the over the card stays S6_CC_SHOW_MS. A packet whose call was not heard shows its caller for the same time.
 *
 * S6 1.5.1 (the SPDR protocol, section 9.3): the packet carries no rate, so one that comes before its
 * call waits. The call plays: the packet is its position. The call is refused for its rate: the packet is dropped, nothing
 * is shown. Neither within S6_CC_WAIT_MS (the call was not heard): the packet's caller is shown from then on.
 * When something else comes in that time (another caller, another channel, a transmission) the packet goes to Last Heard
 * only (s6CcLone). A channel change drops what is shown (s6CcForget).
 * RAM only here; Last Heard records the caller and the position (functions/s6_lastheard_radio.c).
 */
#ifndef S6_SPDR_CALLCARD_H
#define S6_SPDR_CALLCARD_H

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define S6_CC_SHOW_MS  10000U
#define S6_CC_WAIT_MS  3000U    // longer than a late entry takes, with one burst lost too (2.2 s after the packet)

typedef enum { S6_CC_POS_PENDING = 0, S6_CC_POS_FIX, S6_CC_POS_NO_FIX, S6_CC_POS_NONE } s6CcPos_t;

typedef struct
{
	bool     live;        // the call plays now
	bool     after;       // the over ended (or only a packet came): shown until endMs + S6_CC_SHOW_MS
	bool     privateCall;
	uint8_t  pos;         // 0: no packet of this call, else S6_CC_POS_FIX or S6_CC_POS_NO_FIX
	uint8_t  v0[8];
	uint32_t src;
	int32_t  latE7, lonE7;
	uint32_t endMs;
	uint32_t seq;         // counts every change of what is shown
	uint32_t calls;       // 1.5.1: counts the calls shown (a packet without its call too)
	struct
	{
		bool     have;
		uint8_t  pos;
		uint8_t  v0[8];
		uint32_t src;
		int32_t  latE7, lonE7;
		uint32_t ms;
	} wait;               // 1.5.1: a packet whose call has not played yet; not shown
	struct
	{
		bool     have;
		uint8_t  pos;
		uint32_t src;
		int32_t  latE7, lonE7;
	} lone;               // 1.5.1: a packet that is not shown any more, for Last Heard (s6CcLoneTake)
} s6Cc_t;

typedef struct
{
	bool      live;
	bool      privateCall;
	uint32_t  src;
	s6CcPos_t pos;
	int32_t   latE7, lonE7;
} s6CcView_t;

static inline bool s6CcSameV0(const s6Cc_t *c, const uint8_t v0[8])
{
#if defined(S6_CC_NEG_ANY_CALL)
#if defined(__arm__)
#error S6_CC_NEG_ANY_CALL is for the host test only
#endif
	(void)v0;
	return (c->live || c->after); // negative control: a packet is taken for whatever call is shown
#else
	return ((c->live || c->after) && (memcmp(c->v0, v0, 8) == 0));
#endif
}

// Nothing of the shown call is kept; the waiting packet stays
static inline void s6CcClearShown(s6Cc_t *c)
{
	c->live = false;
	c->after = false;
	c->privateCall = false;
	c->pos = 0;
	memset(c->v0, 0, sizeof(c->v0));
	c->src = 0;
	c->latE7 = 0;
	c->lonE7 = 0;
	c->endMs = 0;
}

static inline void s6CcWaitDrop(s6Cc_t *c)
{
	memset(&c->wait, 0, sizeof(c->wait));
}

// The waiting packet becomes the shown call's position
static inline void s6CcWaitTake(s6Cc_t *c)
{
	c->pos = c->wait.pos;
	c->latE7 = c->wait.latE7;
	c->lonE7 = c->wait.lonE7;
	s6CcWaitDrop(c);
}

// The waiting packet will not be shown: its caller goes to Last Heard
static inline void s6CcWaitRelease(s6Cc_t *c)
{
	if (c->wait.have)
	{
		c->lone.have = true;
		c->lone.pos = c->wait.pos;
		c->lone.src = c->wait.src;
		c->lone.latE7 = c->wait.latE7;
		c->lone.lonE7 = c->wait.lonE7;
	}
	s6CcWaitDrop(c);
}

static inline bool s6CcLoneTake(s6Cc_t *c, s6CcView_t *out)
{
	bool have = c->lone.have;

	if (have)
	{
		out->live = false;
		out->privateCall = false;
		out->src = c->lone.src;
		out->pos = (s6CcPos_t)c->lone.pos;
		out->latE7 = c->lone.latE7;
		out->lonE7 = c->lone.lonE7;
	}
	memset(&c->lone, 0, sizeof(c->lone));
	return have;
}

// Does the card go? After the scan's short looks at the priority channel ("sampled") the receiver is back (the card
// stays, unless it is a caller of that look) or stayed there for a call (the card is that call's when something new came)
static inline bool s6SpdrCardMustGo(bool otherChannel, bool sampled, bool newCard)
{
	return ((sampled && newCard) ? (otherChannel == false) : otherChannel);
}

// The channel changed: nothing heard on the last one is shown on this one
static inline void s6CcForget(s6Cc_t *c)
{
	bool shown = (c->live || c->after);

	s6CcClearShown(c);
	s6CcWaitRelease(c);
	if (shown)
	{
		c->seq++;
	}
}

// Each pass of the receiver's task while a call plays: its caller and V0
static inline void s6CcPlaying(s6Cc_t *c, uint32_t src, bool privateCall, const uint8_t v0[8])
{
	if (s6CcSameV0(c, v0) == false)
	{
		s6CcClearShown(c); // another call: nothing of the one before is kept
		c->calls++;
		memcpy(c->v0, v0, 8);
		if (c->wait.have && (memcmp(c->wait.v0, v0, 8) == 0))
		{
			s6CcWaitTake(c);
		}
		s6CcWaitRelease(c); // another caller's: that call was not heard
	}
	else if (c->live && (c->src == src) && (c->privateCall == privateCall))
	{
		return;
	}
	c->live = true;
	c->after = false;
	c->src = src;
	c->privateCall = privateCall;
	c->seq++;
}

// Each pass while no call plays
static inline void s6CcNotPlaying(s6Cc_t *c, uint32_t now)
{
	if (c->live)
	{
		c->live = false;
		c->after = true;
		c->endMs = now;
		c->seq++;
	}
	else if (c->after && ((uint32_t)(now - c->endMs) > S6_CC_SHOW_MS))
	{
		s6CcClearShown(c); // its time is up
		c->seq++;
	}
	if (c->wait.have && ((uint32_t)(now - c->wait.ms) >= S6_CC_WAIT_MS))
	{
		s6CcClearShown(c); // the packet's call was not heard: its caller is shown from now
		memcpy(c->v0, c->wait.v0, 8);
		c->src = c->wait.src;
		c->after = true;
		c->endMs = now;
		s6CcWaitTake(c);
		c->seq++;
		c->calls++;
	}
}

// A position packet that passed every check (CRC-32, MAC, form, destination). fix false: "no fix" inside.
static inline void s6CcPacket(s6Cc_t *c, uint32_t now, const uint8_t v0[8], uint32_t src, bool fix, int32_t latE7, int32_t lonE7)
{
	uint8_t pos = (uint8_t)(fix ? S6_CC_POS_FIX : S6_CC_POS_NO_FIX);

	if (s6CcSameV0(c, v0) == false)
	{
		if (c->live)
		{
			return; // a packet of another call while one plays: not shown
		}
		if ((c->wait.have == false) || (memcmp(c->wait.v0, v0, 8) != 0))
		{
			s6CcWaitRelease(c); // another caller's
			c->wait.ms = now; // the resend after the terminator does not start the time again
		}
		c->wait.have = true; // its call has not played (yet)
		memcpy(c->wait.v0, v0, 8);
		c->wait.src = src;
		c->wait.pos = pos;
		c->wait.latE7 = (fix ? latE7 : 0);
		c->wait.lonE7 = (fix ? lonE7 : 0);
		return;
	}
	else if ((c->pos == pos) && (c->latE7 == (fix ? latE7 : 0)) && (c->lonE7 == (fix ? lonE7 : 0)))
	{
		return; // the resend after the terminator: the same content
	}
	c->pos = pos;
	c->latE7 = (fix ? latE7 : 0);
	c->lonE7 = (fix ? lonE7 : 0);
	c->seq++;
}

static inline bool s6CcGet(const s6Cc_t *c, uint32_t now, s6CcView_t *out)
{
	if ((c->live == false) && ((c->after == false) || ((uint32_t)(now - c->endMs) > S6_CC_SHOW_MS)))
	{
		return false;
	}
	out->live = c->live;
	out->privateCall = c->privateCall;
	out->src = c->src;
	out->pos = ((c->pos != 0U) ? (s6CcPos_t)c->pos : (c->live ? S6_CC_POS_PENDING : S6_CC_POS_NONE));
	out->latE7 = c->latE7;
	out->lonE7 = c->lonE7;
	return true;
}

// The card's first line when it is not coordinates (three texts)
static inline const char *s6CcPosText(s6CcPos_t pos)
{
	switch (pos)
	{
		case S6_CC_POS_PENDING: return "Location Pending";
		case S6_CC_POS_NO_FIX:  return "Caller: No Fix";
		case S6_CC_POS_NONE:    return "No Location";
		default:                return NULL; // FIX: the coordinates
	}
}

#endif
