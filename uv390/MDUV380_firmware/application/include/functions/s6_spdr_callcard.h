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
 * RAM only here; Last Heard records the caller and the position (functions/s6_lastheard_radio.c).
 */
#ifndef S6_SPDR_CALLCARD_H
#define S6_SPDR_CALLCARD_H

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define S6_CC_SHOW_MS  10000U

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

// Each pass of the receiver's task while a call plays: its caller and V0
static inline void s6CcPlaying(s6Cc_t *c, uint32_t src, bool privateCall, const uint8_t v0[8])
{
	if (s6CcSameV0(c, v0) == false)
	{
		uint32_t seq = c->seq;

		memset(c, 0, sizeof(*c)); // another call: nothing of the one before is kept
		c->seq = seq;
		memcpy(c->v0, v0, 8);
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
		uint32_t seq = c->seq;

		memset(c, 0, sizeof(*c)); // its time is up
		c->seq = seq + 1U;
	}
}

// A position packet that passed every check (CRC-32, MAC, form, destination). fix false: "no fix" inside.
static inline void s6CcPacket(s6Cc_t *c, uint32_t now, const uint8_t v0[8], uint32_t src, bool fix, int32_t latE7, int32_t lonE7)
{
	uint8_t pos = (uint8_t)(fix ? S6_CC_POS_FIX : S6_CC_POS_NO_FIX);

	if (s6CcSameV0(c, v0) == false)
	{
		uint32_t seq = c->seq;

		if (c->live)
		{
			return; // a packet of another call while one plays: not shown
		}
		memset(c, 0, sizeof(*c)); // a packet whose call is not (yet) heard: its caller is shown from now
		c->seq = seq;
		memcpy(c->v0, v0, 8);
		c->after = true;
		c->endMs = now;
		c->src = src;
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
