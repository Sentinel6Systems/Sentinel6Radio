/*
 * Sentinel6 1.3.11: the DMR receive filter by destination. The RX Group List is always the
 * filter, as on Motorola radios. The old "DMR Filter" setting (None / TG / Ct / TGL) is gone: the
 * channel's RX Group List is always the filter. Kept apart from HR-C6000.c so the host test can
 * run it.
 *
 * Played:
 *  - a group call to a talkgroup of the channel's RX Group List, or to the selected Contact's group
 *    (a channel without a list: the Contact's group only);
 *  - All Call (16777215), always;
 *  - a private call to this radio's ID, when Private Calls are allowed or the selected Contact is
 *    a private one;
 *  - while Monitor is on: every group call, and every private call when private calls are allowed.
 * Everything else is silent. Colour Code and Time Slot are checked elsewhere, unchanged.
 */
#ifndef _S6_RXFILTER_H_
#define _S6_RXFILTER_H_

#include <stdint.h>
#include <stdbool.h>

#define S6_RXF_PC_CALL_FLAG    0x03U       // = PC_CALL_FLAG (HR-C6000.h), checked there at compile time
#define S6_RXF_ALL_CALL_VALUE  0x00FFFFFFU // = ALL_CALL_VALUE (uiGlobals.h), checked likewise

typedef struct
{
	uint32_t        receivedTgOrPcId;  // destination of the call heard, call type in the top byte
	uint32_t        ownDmrId;          // this radio's DMR ID (trxDMRID)
	uint32_t        selectedTgOrPcId;  // the selected Contact (trxTalkGroupOrPcId), type in the top byte
	bool            privateCallsAllowed;
	bool            monitor;           // Monitor held: no destination filter
	const uint32_t *rxGroupTGs;        // the channel's RX Group List (NULL when numTGs is 0)
	int             numTGs;
	bool            spdrChannel;       // S6 1.3.34: the receiver is on an SPDR channel
	bool            callIsSpdr;        // S6 1.3.34: the call heard is an SPDR call (LC FID 0x53)
} s6RxFilterIn_t;

#define S6_RXF_SPDR_FID        0x53U

// S6 1.5.2: byte 1 of a call header or key header: SPDR. A key header's byte 1 is 0x53, 0x55 or 0x56 (its mark), and its
// byte 0 can look like a group or private call. 0x54 is another maker's
static inline bool s6RxFidIsSpdr(uint8_t fid)
{
	return ((fid == S6_RXF_SPDR_FID) || (fid == 0x55U) || (fid == 0x56U));
}

// S6 1.3.34 (SPDR ignores other signals that do not fit its protocol or selected key; SPDR guide R3,
// R2): which receiver a call may reach, before the destination filter, Monitor included.
//  - An SPDR channel never plays a DMR call, clear or encrypted, voice or data (R3). Its own receiver (the key and
//    destination check of R40) is stage 4: until then an SPDR channel plays nothing.
//  - A DMR channel never plays an SPDR call (R2).
bool s6RxRouteAccept(bool spdrChannel, bool callIsSpdr);

bool s6RxFilterAccept(const s6RxFilterIn_t *in);

#endif
