// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: which call is played, by its destination: the UV390 1.5.0's rules, for DMR (its functions/s6_rxfilter.c,
// s6RxFilterAccept) and for SPDR (its crypto/spdr_rx.c, destinationOk). Kept apart from dmr_call.c so the PC test can
// hold both against the answers of the UV390's own source (tests/host/s6RxFilterTest.c, uv390gen/gen_rxfilter.c).
// The color code, the time slot, the key and the radio's own over are judged elsewhere.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define S6_RXF_ALL_CALL	0xFFFFFFu

typedef struct {
	bool private_call;	// the call heard: unit to unit
	uint32_t dst;		// its destination, 24 bits
	uint32_t own_id;	// this radio's ID
	uint32_t contact_id;	// the channel's Contact
	bool contact_private;	// ... is a private contact
	bool private_calls;	// the Private Calls setting (CPS): on
	bool monitor;		// Monitor is on
	const uint32_t *groups;	// the channel's RX Group List: every contact's number, private contacts too
	uint16_t group_count;
} s6_rxf_t;

// The settings record's two bytes as the UV390 reads them. Private Calls (byte 94: 0 Off, 1 On, 2 PTT): any value
// but 0 lets private calls in. CC / TS Filter (byte 92): bit 0 the color code filter, bit 1 the time slot filter
static inline bool s6_rxf_private_on(uint8_t byte) { return byte != 0; }
static inline bool s6_rxf_cc_on(uint8_t byte) { return (byte & 0x01u) != 0; }
static inline bool s6_rxf_ts_on(uint8_t byte) { return (byte & 0x02u) != 0; }

// The UV390's voice gate by the source ID, asked before the destination. count: burst A still to pass, 2 when a
// reception begins without the call's headers (a late entry), 0 with them, one less at each burst A. Until it is 0
// only a call from a known source that is not this radio plays
#define S6_RXF_SKIP_LATE	2u
#define S6_RXF_SKIP_HEADER	0u
static inline bool s6_rxf_src_plays(uint32_t src, uint32_t own_id, uint8_t count)
{
	return count == 0 || ((src & 0xFFFFFFu) != 0 && (src & 0xFFFFFFu) != (own_id & 0xFFFFFFu));
}

// A DMR call, clear or encrypted. Played:
//  - a group call to a number of the RX Group List or to the Contact's number (whatever the Contact's type);
//  - All Call (a group call to 16777215), always;
//  - a private call to this radio's ID, when Private Calls is on or the Contact is a private one;
//  - with Monitor on: every group call, and every private call under the same condition.
static inline bool s6_rxf_dmr(const s6_rxf_t *in)
{
	uint32_t dst = in->dst & 0xFFFFFFu;

	if (in->private_call) {
		if (!in->private_calls && !in->contact_private)
			return false;
		// To this radio; with Monitor, to anyone. Nothing else lets a private call in: the UV390 goes on to its
		// group checks with the call type in the number, which no list entry and no Contact has
		return in->monitor || dst == (in->own_id & 0xFFFFFFu);
	}
	if (dst == S6_RXF_ALL_CALL || in->monitor)
		return true;
	for (uint16_t i = 0; in->groups != NULL && i < in->group_count; i++)
		if ((in->groups[i] & 0xFFFFFFu) == dst)
			return true;
	return (in->contact_id & 0xFFFFFFu) == dst;
}

// An SPDR call or position packet, after its destination was decrypted with the channel's key: this radio's ID, the
// Contact's number, or a number of the RX Group List. The call's type is not asked, and neither Monitor nor Private
// Calls nor All Call widens or narrows it
static inline bool s6_rxf_spdr(const s6_rxf_t *in)
{
	uint32_t dst = in->dst & 0xFFFFFFu;

	if (dst == (in->own_id & 0xFFFFFFu) || dst == (in->contact_id & 0xFFFFFFu))
		return true;
	for (uint16_t i = 0; in->groups != NULL && i < in->group_count; i++)
		if ((in->groups[i] & 0xFFFFFFu) == dst)
			return true;
	return false;
}
