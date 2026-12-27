// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: what the CALL card shows for an SPDR caller: who, and which of the position states. Pure logic, as the UV390
 * 1.5.0 has it (its include/functions/s6_spdr_callcard.h).
 *
 * An SPDR over sends its position packet twice, before the PI header and after the terminator, so a packet may come
 * before its call plays, while it plays or after it ended. A packet belongs to a call when both carry the same V0
 * (the call's public start value, in the PI header and in the packet).
 *
 *   the call plays, no packet of it yet      PENDING   "Location Pending"
 *   a packet of it with a fix                FIX       coordinates / distance and bearing
 *   a packet of it with "no fix"             NO_FIX    "Caller: No Fix"
 *   the over ended and no packet of it came  NONE      "No Location"
 * After the over the card stays SPDR_CARD_SHOW_MS. A packet that comes before its call waits for it, not shown; when no
 * call came within SPDR_CARD_WAIT_MS its caller is shown for the same time. A packet that is not shown at all (another
 * caller, another channel or a transmission came first) goes to Last Heard (lone). RAM only.
 */
#ifndef S6_SPDR_CARD_H
#define S6_SPDR_CARD_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define SPDR_CARD_SHOW_MS	10000u
#define SPDR_CARD_WAIT_MS	3000u	// longer than a late entry takes, with one burst lost too

typedef enum { SPDR_CARD_POS_PENDING = 0, SPDR_CARD_POS_FIX, SPDR_CARD_POS_NO_FIX, SPDR_CARD_POS_NONE } spdr_card_pos_t;

// A packet that is not shown any more, for Last Heard. n counts them (0: none yet)
typedef struct {
	uint8_t n;
	uint8_t pos;		// SPDR_CARD_POS_FIX or SPDR_CARD_POS_NO_FIX
	uint32_t src;
	int32_t lat_e7, lon_e7;
} spdr_card_lone_t;

typedef struct {
	bool live;		// the call plays now
	bool after;		// the over ended (or only a packet came): shown until end_ms + SPDR_CARD_SHOW_MS
	bool private_call;
	uint8_t pos;		// 0: no packet of this call, else SPDR_CARD_POS_FIX or SPDR_CARD_POS_NO_FIX
	uint64_t v0;
	uint32_t src;
	int32_t lat_e7, lon_e7;
	uint32_t end_ms;
	uint32_t seq;		// counts every change of what is shown
	uint32_t calls;		// counts the calls shown (a packet without its call too)
	struct {
		bool have;
		uint8_t pos;
		uint64_t v0;
		uint32_t src;
		int32_t lat_e7, lon_e7;
		uint32_t ms;
	} wait;			// a packet whose call has not played yet; not shown
	spdr_card_lone_t lone;
} spdr_card_t;

// What is shown; shown false: no card
typedef struct {
	bool shown;
	bool live;
	bool private_call;
	uint8_t pos;		// spdr_card_pos_t
	uint32_t src;
	int32_t lat_e7, lon_e7;
	uint32_t seq;
} spdr_card_view_t;

static inline bool spdr_card_same(const spdr_card_t *c, uint64_t v0)
{
	return (c->live || c->after) && c->v0 == v0;
}

// Nothing of the shown call is kept; the waiting packet stays
static inline void spdr_card_clear_shown(spdr_card_t *c)
{
	c->live = c->after = c->private_call = false;
	c->pos = 0;
	c->v0 = 0;
	c->src = 0;
	c->lat_e7 = c->lon_e7 = 0;
	c->end_ms = 0;
}

static inline void spdr_card_wait_drop(spdr_card_t *c)
{
	c->wait.have = false;
	c->wait.pos = 0;
	c->wait.v0 = 0;
	c->wait.src = 0;
	c->wait.lat_e7 = c->wait.lon_e7 = 0;
	c->wait.ms = 0;
}

// The waiting packet becomes the shown call's position
static inline void spdr_card_wait_take(spdr_card_t *c)
{
	c->pos = c->wait.pos;
	c->lat_e7 = c->wait.lat_e7;
	c->lon_e7 = c->wait.lon_e7;
	spdr_card_wait_drop(c);
}

// The waiting packet will not be shown: its caller goes to Last Heard
static inline void spdr_card_wait_release(spdr_card_t *c)
{
	if (!c->wait.have)
		return;
	c->lone.n = (uint8_t)(c->lone.n % 255u + 1u);
	c->lone.pos = c->wait.pos;
	c->lone.src = c->wait.src;
	c->lone.lat_e7 = c->wait.lat_e7;
	c->lone.lon_e7 = c->wait.lon_e7;
	spdr_card_wait_drop(c);
}

// The channel changed: nothing heard on the last one is shown on this one
static inline void spdr_card_forget(spdr_card_t *c)
{
	bool shown = c->live || c->after;

	spdr_card_clear_shown(c);
	spdr_card_wait_release(c);
	if (shown)
		c->seq++;
}

// Does the card go? After the scan's short looks at the priority channel (sampled) the receiver is back (the card stays,
// unless it is a caller of that look) or stayed there for a call (the card is that call's when something new came)
static inline bool spdr_card_must_go(bool other_channel, bool sampled, bool new_card)
{
	return sampled && new_card ? !other_channel : other_channel;
}

// Each pass while a call plays: its caller and V0
static inline void spdr_card_playing(spdr_card_t *c, uint32_t src, bool private_call, uint64_t v0)
{
	if (!spdr_card_same(c, v0)) {
		spdr_card_clear_shown(c);	// another call: nothing of the one before is kept
		c->calls++;
		c->v0 = v0;
		if (c->wait.have && c->wait.v0 == v0)
			spdr_card_wait_take(c);
		spdr_card_wait_release(c);	// another caller's: that call was not heard
	} else if (c->live && c->src == src && c->private_call == private_call) {
		return;
	}
	c->live = true;
	c->after = false;
	c->src = src;
	c->private_call = private_call;
	c->seq++;
}

// Each pass while no call plays
static inline void spdr_card_not_playing(spdr_card_t *c, uint32_t now)
{
	if (c->live) {
		c->live = false;
		c->after = true;
		c->end_ms = now;
		c->seq++;
	} else if (c->after && (uint32_t)(now - c->end_ms) > SPDR_CARD_SHOW_MS) {
		spdr_card_clear_shown(c);	// its time is up
		c->seq++;
	}
	if (c->wait.have && (uint32_t)(now - c->wait.ms) >= SPDR_CARD_WAIT_MS) {
		spdr_card_clear_shown(c);	// the packet's call was not heard: its caller is shown from now
		c->v0 = c->wait.v0;
		c->src = c->wait.src;
		c->after = true;
		c->end_ms = now;
		spdr_card_wait_take(c);
		c->seq++;
		c->calls++;
	}
}

// A position packet that passed every check (CRC-32, MAC, form, destination). fix false: "no fix" inside
static inline void spdr_card_packet(spdr_card_t *c, uint32_t now, uint64_t v0, uint32_t src, bool fix, int32_t lat_e7,
				    int32_t lon_e7)
{
	uint8_t pos = (uint8_t)(fix ? SPDR_CARD_POS_FIX : SPDR_CARD_POS_NO_FIX);

	if (!spdr_card_same(c, v0)) {
		if (c->live)
			return;		// a packet of another call while one plays: not shown
		if (!c->wait.have || c->wait.v0 != v0) {
			spdr_card_wait_release(c);	// another caller's
			c->wait.ms = now;	// the resend after the terminator does not start the time again
		}
		c->wait.have = true;	// its call has not played (yet)
		c->wait.v0 = v0;
		c->wait.src = src;
		c->wait.pos = pos;
		c->wait.lat_e7 = fix ? lat_e7 : 0;
		c->wait.lon_e7 = fix ? lon_e7 : 0;
		return;
	}
	if (c->pos == pos && c->lat_e7 == (fix ? lat_e7 : 0) && c->lon_e7 == (fix ? lon_e7 : 0))
		return;		// the resend after the terminator: the same content
	c->pos = pos;
	c->lat_e7 = fix ? lat_e7 : 0;
	c->lon_e7 = fix ? lon_e7 : 0;
	c->seq++;
}

static inline bool spdr_card_get(const spdr_card_t *c, uint32_t now, spdr_card_view_t *out)
{
	memset(out, 0, sizeof(*out));
	if (!c->live && (!c->after || (uint32_t)(now - c->end_ms) > SPDR_CARD_SHOW_MS))
		return false;
	out->shown = true;
	out->live = c->live;
	out->private_call = c->private_call;
	out->src = c->src;
	out->pos = (uint8_t)(c->pos != 0 ? c->pos : c->live ? SPDR_CARD_POS_PENDING : SPDR_CARD_POS_NONE);
	out->lat_e7 = c->lat_e7;
	out->lon_e7 = c->lon_e7;
	out->seq = c->seq;
	return true;
}

// The card's first line when it is not coordinates (three texts)
static inline const char *spdr_card_pos_text(uint8_t pos)
{
	switch (pos) {
	case SPDR_CARD_POS_PENDING: return "Location Pending";
	case SPDR_CARD_POS_NO_FIX: return "Caller: No Fix";
	case SPDR_CARD_POS_NONE: return "No Location";
	default: return NULL;	// a fix: the coordinates
	}
}

#endif
