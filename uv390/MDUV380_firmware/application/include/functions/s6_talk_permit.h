/*
 * S6 1.3.20: Talk Permit Delay, one codeplug byte after the button table.
 * The radio transmits from the PTT press; the talk permit pips play this long after the transmission is up.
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

#endif
