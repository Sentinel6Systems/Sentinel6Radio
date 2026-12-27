/*
 * Sentinel6 SPDR stage 3: the SPDR channel in the codeplug, and the PTT decision on it. Pure, header only,
 * host-tested. Used only with ENABLE_SPDR.
 *
 * Channel record (56 bytes, the TYT channel):
 *   byte 24  Channel Type: 0 Analog, 1 Digital, 2 SPDR (R1). The radio keeps 2: the loader marks the channel as SPDR
 *            in RAM (S6_SPDR_RAM_FLAG in NOT_IN_CODEPLUG_flag, outside the 56 bytes) and the radio's own save writes 2.
 *            In RAM an SPDR channel is RADIO_MODE_DIGITAL: it runs on the digital hardware path.
 *   byte 38  bit 0x80, the channel's own Radio ID: cleared on load, so it is ignored (R45). Bytes 39-41 are then not
 *            an ID, and byte 42 is not the own-ID key mark.
 *   byte 41  Key: 1..12; anything else is "No Key" (R14). No Off, no TX Key.
 *   byte 42  SPDR Rate, for sending only: 1 = 2400, 2 = 1600, 3 = 1200, 4 = 3200 in both time slots (spec 8b.16); anything
 *            else is 1600, the standard. The CPS sets it; the radio does not show or change it and keeps it as stored.
 *   byte 27  TOT in 15 s steps: on an SPDR channel 0 (no limit) or 24 min or more reads as 95 (23 min 45 s) (R67).
 */
#ifndef _S6_SPDR_CHANNEL_H_
#define _S6_SPDR_CHANNEL_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_SPDR_RECORD_TYPE        2U
#define S6_SPDR_RAM_FLAG           0x80U   // in NOT_IN_CODEPLUG_flag (0x01 VFO, 0x02 VFO B)
#define S6_SPDR_REC_MODE           24U
#define S6_SPDR_REC_TOT            27U
#define S6_SPDR_REC_FLAG1          38U
#define S6_SPDR_REC_OWN_ID_BIT     0x80U
#define S6_SPDR_REC_KEY            41U
#define S6_SPDR_REC_RATE           42U
#define S6_SPDR_TOT_MAX_STEPS      95U     // 95 x 15 s = 23 min 45 s, under 24 min

// Load: after the record is read into rec (the channel struct, whose first 56 bytes are the record), with the byte 24
// value as it was read. Returns true for an SPDR channel. Marks or unmarks the RAM flag.
static inline bool s6SpdrChannelLoad(uint8_t *rec, uint8_t rawType, uint8_t *ramFlags)
{
	if (rawType != S6_SPDR_RECORD_TYPE)
	{
		*ramFlags = (uint8_t)(*ramFlags & ~S6_SPDR_RAM_FLAG);
		return false;
	}
	*ramFlags = (uint8_t)(*ramFlags | S6_SPDR_RAM_FLAG);
	rec[S6_SPDR_REC_FLAG1] = (uint8_t)(rec[S6_SPDR_REC_FLAG1] & ~S6_SPDR_REC_OWN_ID_BIT); // R45
	if ((rec[S6_SPDR_REC_TOT] == 0U) || (rec[S6_SPDR_REC_TOT] > S6_SPDR_TOT_MAX_STEPS))
	{
		rec[S6_SPDR_REC_TOT] = S6_SPDR_TOT_MAX_STEPS; // R67
	}
	return true;
}

// Save: the byte 24 value for a channel; analog stays 0 whatever the flag (the radio's own type change wins).
static inline uint8_t s6SpdrChannelTypeByte(bool analog, uint8_t ramFlags)
{
	if (analog)
	{
		return 0U;
	}
	return (((ramFlags & S6_SPDR_RAM_FLAG) != 0U) ? S6_SPDR_RECORD_TYPE : 1U);
}

static inline bool s6SpdrChannelIs(uint8_t ramFlags)
{
	return ((ramFlags & S6_SPDR_RAM_FLAG) != 0U);
}

// S6 1.5.2 (spec 8b.1): a value that is no rate is 1600.
// The rate of a call sent on this channel, as the call's flags have it (SPDR_RATE_2400, _1600, _1200 of crypto/spdr_core.h, _3200 of crypto/spdr_3200.h)
static inline uint8_t s6SpdrChannelRate(uint8_t rateByte)
{
	return (((rateByte == 1U) || (rateByte == 3U) || (rateByte == 4U)) ? rateByte : 2U);
}

// 3200 fills both time slots of the channel (the badge is then "SPDR+")
static inline bool s6SpdrRateIsBoth(uint8_t rate)
{
	return (rate == 4U);
}

static inline bool s6SpdrKeyNumberOk(uint8_t keyByte)
{
	return ((keyByte >= 1U) && (keyByte <= 12U));
}

// The PTT on an SPDR channel (R14). 1.3.55: no time counter any more (T13): no LEAD wait, "Clock Not Set" or
// "Memory Error"; the key is checked, then the sender draws c0 (s6SpdrTxBegin).
typedef enum
{
	S6_SPDR_PTT_GO,            // the key is usable: the sender may set the call up
	S6_SPDR_PTT_NO_KEY,        // "No Key"
	S6_SPDR_PTT_NO_SENDER      // the key is usable, but this build has no SPDR sender: nothing is sent, no text
} s6SpdrPtt_t;

// S6 1.3.54: an SPDR call is only ever sent with the radio and the channel record in Digital mode. Anything
// else (an SPDR channel left in FM by any path) is refused with "SPDR Error" and nothing keys up: the FM transmitter
// would send the microphone in clear. Checked by the TX screen before the SPDR checks and again by the sender before
// it opens the TX gate.
static inline bool s6SpdrModeOk(bool radioDigital, bool recordDigital)
{
	return (radioDigital && recordDigital);
}

static inline s6SpdrPtt_t s6SpdrPttStep(uint8_t keyByte, bool keyLoaded, bool senderBuilt)
{
	if ((s6SpdrKeyNumberOk(keyByte) == false) || (keyLoaded == false))
	{
		return S6_SPDR_PTT_NO_KEY;
	}
	return (senderBuilt ? S6_SPDR_PTT_GO : S6_SPDR_PTT_NO_SENDER);
}

#endif
