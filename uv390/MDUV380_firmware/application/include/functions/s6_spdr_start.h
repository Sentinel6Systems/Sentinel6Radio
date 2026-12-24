/*
 * Sentinel6 1.3.66: the start of an SPDR over (protocol 8.1). Pure logic, host-tested.
 *
 * On the air, every other 30 ms slot (60 ms apart):
 *   voice LC headers   3 at least, more while the Talk Permit Delay runs and the tone plays
 *   position packet    3 bursts (GPS on). GPS off: no packet; 3 more voice LC headers go in its place, so the PTT
 *                      timing is the same whatever the GPS setting is
 *   PI header          one
 *   voice              from the moment the tone ends
 * The TX screen tells when the voice is to start (the end of the tone); the slot machine sends headers until then.
 */
#ifndef S6_SPDR_START_H
#define S6_SPDR_START_H

#include <stdint.h>
#include <stdbool.h>

#define S6_SPDR_START_SLOT_MS      60U   // one burst every other slot
#define S6_SPDR_START_HEADERS_MIN   3U   // voice LC headers before the packet, as a DMR call start
#define S6_SPDR_START_TONE_MS     146U   // the talk permit tone (MELODY_TX_PERMIT)
// From the slot that takes the packet's first burst to the slot that takes the first voice burst: 3 packet bursts
// and the PI header
#define S6_SPDR_START_AFTER_MS    (4U * S6_SPDR_START_SLOT_MS)
// From the first header to the first voice burst with the fewest headers: 3 headers, 3 packet bursts, the PI header
#define S6_SPDR_START_MIN_MS      ((S6_SPDR_START_HEADERS_MIN * S6_SPDR_START_SLOT_MS) + S6_SPDR_START_AFTER_MS)
#define S6_SPDR_START_HEADERS_MAX  40U   // never more headers than this (2.4 s), whatever the clock says

// The slot machine, at a slot that could take one more header (headersSent of them are out): true = send a header,
// false = the packet starts now. The voice then starts within half a slot of voiceAtMs, or later when the fewest
// headers take longer.
static inline bool s6SpdrStartMoreHeaders(uint32_t now, uint32_t voiceAtMs, uint8_t headersSent)
{
	if (headersSent < S6_SPDR_START_HEADERS_MIN)
	{
		return true;
	}
	if (headersSent >= S6_SPDR_START_HEADERS_MAX)
	{
		return false;
	}
#if defined(S6_SPDR_START_NEG_NO_WAIT)
#if defined(__arm__)
#error S6_SPDR_START_NEG_NO_WAIT is for the host test only
#endif
	(void)now;
	(void)voiceAtMs;
	return false; // negative control: the Talk Permit Delay is not waited for
#else
	return ((int32_t)(voiceAtMs - now) > (int32_t)(S6_SPDR_START_AFTER_MS + (S6_SPDR_START_SLOT_MS / 2U)));
#endif
}

// The TX screen: how long after the transmission is up the tone starts on an SPDR channel. The tone never ends
// before the voice can start.
static inline uint32_t s6SpdrStartToneDelay(uint32_t talkPermitDelayMs)
{
	uint32_t least = (S6_SPDR_START_MIN_MS - S6_SPDR_START_TONE_MS);

	return ((talkPermitDelayMs > least) ? talkPermitDelayMs : least);
}

#endif
