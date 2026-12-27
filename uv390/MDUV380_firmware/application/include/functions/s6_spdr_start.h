/*
 * Sentinel6 1.5.2: the start of an SPDR over (spec 5.2, protocol 8.1). Pure logic, host-tested.
 *
 * One burst every other 30 ms slot, 60 ms apart. P1 is at 0 ms:
 *   P1, P2      voice LC header; more of them at the front with a longer Talk Permit Delay
 *   P3 to P5    position packet. GPS off: voice LC header, voice LC header, PI header with mark 0x56
 *   P6          voice LC header
 *   P7          PI header, mark 0x55
 *   P8          voice LC header
 *   P9          PI header, 0x53
 *   P10         the first voice burst, 540 ms after P1, when the talk permit tone ends. The microphone opens as P10 ends
 * The TX screen tells when the voice is to start (the end of the tone); the slot machine sends headers until then.
 */
#ifndef S6_SPDR_START_H
#define S6_SPDR_START_H

#include <stdint.h>
#include <stdbool.h>
#include "crypto/spdr_core.h"
#include "functions/s6_mic_hold.h"
#include "functions/s6_talk_permit.h"

#define S6_SPDR_START_SLOT_MS      60U   // one burst every other slot
#define S6_SPDR_START_HEADERS_MIN   2U   // P1 and P2
#define S6_SPDR_START_BURSTS        7U   // P3 to P9
#define S6_SPDR_START_PACKET        3U   // the first of them: the position packet's place
// From the slot of P3 to the slot of the first voice burst
#define S6_SPDR_START_AFTER_MS    (S6_SPDR_START_BURSTS * S6_SPDR_START_SLOT_MS)
// From the first header to the first voice burst with the fewest headers
#define S6_SPDR_START_MIN_MS      ((S6_SPDR_START_HEADERS_MIN * S6_SPDR_START_SLOT_MS) + S6_SPDR_START_AFTER_MS)
// The sound is taken in from the slot of P8 on (DMR_STATE_TX_START_6), two bursts before the first voice burst. Until that
// burst it is silence; one block more, because a block is kept or replaced as a whole, at its end
#define S6_SPDR_START_MIC_MS      ((2U * S6_SPDR_START_SLOT_MS) + S6_MIC_BLOCK_MS)
#define S6_SPDR_START_HEADERS_MAX  40U   // never more headers than this (2.4 s), whatever the clock says

typedef enum
{
	S6_SPDR_BURST_HEADER = 0,
	S6_SPDR_BURST_KEY,
	S6_SPDR_BURST_PACKET
} s6SpdrStartBurst_t;

// Burst i (0 to 6) of P3 to P9. packet: the position packet goes out in this over
static inline s6SpdrStartBurst_t s6SpdrStartBurst(unsigned i, bool packet)
{
	if (packet && (i < S6_SPDR_START_PACKET))
	{
		return S6_SPDR_BURST_PACKET;
	}
	return (((i >= 2U) && ((i & 1U) == 0U)) ? S6_SPDR_BURST_KEY : S6_SPDR_BURST_HEADER);
}

// Byte 1 of a key burst, its mark: how long until the voice: 300 ms in P5, 180 ms in P7, 60 ms in P9
static inline uint8_t s6SpdrStartMark(unsigned i)
{
	return (uint8_t)((i == 2U) ? SPDR_PI_300MS : ((i == 4U) ? SPDR_PI_180MS : SPDR_PI_60MS));
}

// From "transmission up" to the start of the pips on SPDR: the Talk Permit Delay in whole bursts, rounded up, so the
// pips end with P9 whatever the delay is
static inline uint16_t s6SpdrStartToneDelay(uint16_t toneDelayMs)
{
	if (toneDelayMs <= S6_TALK_PERMIT_LINK_MS)
	{
		return S6_TALK_PERMIT_LINK_MS;
	}
	return (uint16_t)(S6_TALK_PERMIT_LINK_MS + ((((toneDelayMs - S6_TALK_PERMIT_LINK_MS) + S6_SPDR_START_SLOT_MS - 1U) /
			S6_SPDR_START_SLOT_MS) * S6_SPDR_START_SLOT_MS));
}

// The slot machine, at a slot that could take one more header (headersSent of them are out): true = send a header,
// false = P3 is now. The voice then starts within half a slot of voiceAtMs, or later when the fewest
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

// A short press (spec 8b.10): PTT can be let go before the voice starts. The start is still followed by two whole rounds
// (encrypted silence), then the end mark. May the call end now, at the end of a round? roundsSent: whole rounds sent
#define S6_SPDR_ROUNDS_MIN          2U
static inline bool s6SpdrMayEnd(uint32_t roundsSent)
{
#if defined(S6_SPDR_START_NEG_NO_ROUNDS)
#if defined(__arm__)
#error S6_SPDR_START_NEG_NO_ROUNDS is for the host test only
#endif
	(void)roundsSent;
	return true; // negative control: the end mark right after P9
#else
	return (roundsSent >= S6_SPDR_ROUNDS_MIN);
#endif
}

// The talk permit pips end when the voice can start, not sooner (the pips' time is the same in FM and DMR)
#if ((S6_TALK_PERMIT_LINK_MS + S6_TALK_PERMIT_TONE_MS) != S6_SPDR_START_MIN_MS)
#error S6_TALK_PERMIT_LINK_MS does not fit the start of an SPDR over
#endif

#endif
