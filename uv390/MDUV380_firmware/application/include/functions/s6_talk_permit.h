/*
 * S6 1.3.20: Talk Permit Delay, one codeplug byte after the button table.
 * The radio transmits from the PTT press; the talk permit pips play this long after the transmission is up.
 *
 * S6 1.5.1: the talk permit rule, the same in FM, DMR and SPDR.
 * It feels the same to the user in every mode:
 *   1. PTT: the transmission comes up, and what a call sends before its voice goes out (SPDR: headers, position, key).
 *   2. The pips start when the time that takes is over and the Talk Permit Delay is over, both counted from
 *      "transmission up". DMR and SPDR count a longer delay in whole bursts, rounded up (s6SpdrStartToneDelay). The time is that of the mode that needs the most (SPDR), in every mode.
 *   3. The microphone opens 60 ms after the pips have ended (functions/s6_mic_hold.h).
 */
#ifndef _S6_TALK_PERMIT_H_
#define _S6_TALK_PERMIT_H_

#include <stdint.h>

#define S6_TALK_PERMIT_DELAY_ADDR   0x756A
#define S6_TALK_PERMIT_DELAY_NUM    6U

// Byte 0..5 = 0, 250, 500, 750, 1000, 1500 ms. Standard 0 (0 ms); 0xFF and any byte from 6 up read as 0 ms.
static inline uint16_t s6TalkPermitDelayFromByte(uint8_t b)
{
	static const uint16_t ms[S6_TALK_PERMIT_DELAY_NUM] = { 0U, 250U, 500U, 750U, 1000U, 1500U };

	return ((b < S6_TALK_PERMIT_DELAY_NUM) ? ms[b] : 0U);
}

#define S6_TALK_PERMIT_TONE_MS     146U   // the pips (MELODY_TX_PERMIT)
#define S6_TALK_PERMIT_LINK_MS     394U   // the pips never start sooner; s6_spdr_start.h checks that it is enough

// From "transmission up" to the start of the pips, in every mode
static inline uint16_t s6TalkPermitToneDelay(uint16_t talkPermitDelayMs)
{
#if defined(S6_TALK_PERMIT_NEG_NO_LINK)
#if defined(__arm__)
#error S6_TALK_PERMIT_NEG_NO_LINK is for the host test only
#endif
	return talkPermitDelayMs; // negative control: the delay alone
#else
	return ((talkPermitDelayMs > S6_TALK_PERMIT_LINK_MS) ? talkPermitDelayMs : S6_TALK_PERMIT_LINK_MS);
#endif
}

#endif
