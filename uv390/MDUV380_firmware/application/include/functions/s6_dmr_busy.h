/*
 * Sentinel6 1.5.1: Admit Criteria on DMR: is a call in progress?
 *
 * A repeater keeps sending for a while after a call (its "tail": idle bursts on both time slots,
 * with the channel's Color Code). These bursts are no call: the hang time is
 * exactly when a reply is meant to be sent.
 *
 *   a call        voice, a voice header, a PI header, data (a header or its blocks)
 *   no call       a terminator (the call is over at once), idle bursts, control blocks (CSBK)
 * A call whose terminator was not heard is over S6_DMR_BUSY_MS after its last burst (the receiver's own limit is 390 ms).
 * Pure logic, host-tested.
 */
#ifndef S6_DMR_BUSY_H
#define S6_DMR_BUSY_H

#include <stdint.h>
#include <stdbool.h>

#define S6_DMR_BUSY_MS  400U

typedef struct
{
	volatile bool     call;
	volatile uint32_t at;
} s6DmrBusy_t;

// The data types of a data sync burst (ETSI TS 102 361-1, 9.3.6)
enum { S6_DT_PI = 0, S6_DT_VOICE_HEADER = 1, S6_DT_TERMINATOR = 2, S6_DT_CSBK = 3, S6_DT_MBC_HEADER = 4, S6_DT_MBC = 5,
	   S6_DT_DATA_HEADER = 6, S6_DT_RATE12 = 7, S6_DT_RATE34 = 8, S6_DT_IDLE = 9, S6_DT_RATE1 = 10 };

// Every good burst with the channel's Color Code
static inline void s6DmrBusyBurst(s6DmrBusy_t *b, uint32_t now, bool dataSync, int dataType)
{
	if (dataSync)
	{
		switch (dataType)
		{
			case S6_DT_TERMINATOR:
				b->call = false;
				return;

			case S6_DT_PI:
			case S6_DT_VOICE_HEADER:
			case S6_DT_DATA_HEADER:
			case S6_DT_RATE12:
			case S6_DT_RATE34:
			case S6_DT_RATE1:
				break;

			default: // idle, control blocks: a repeater that keeps itself on the air
				return;
		}
	}
	else if (((dataType & 7) < 1) || ((dataType & 7) > 6)) // voice: the burst's place in the superframe
	{
		return;
	}
	b->at = now;
	b->call = true;
}

static inline void s6DmrBusyClear(s6DmrBusy_t *b)
{
	b->call = false;
}

static inline bool s6DmrBusySamePlace(uint32_t freq, uint32_t freqNow, uint8_t color, uint8_t colorNow, uint8_t slot, uint8_t slotNow)
{
	return ((freq == freqNow) && (color == colorNow) && (slot == slotNow));
}

static inline bool s6DmrBusyNow(const s6DmrBusy_t *b, uint32_t now)
{
	return (b->call && ((int32_t)(now - b->at) < (int32_t)S6_DMR_BUSY_MS)); // a burst may come after now was read: busy
}

// Admit Criteria. synced: the receiver is locked to a DMR signal with the channel's Color Code.
static inline bool s6AdmitBusy(bool channelFree, bool digital, bool call, bool synced, bool carrier)
{
	if (digital == false)
	{
		return carrier; // FM: Color Code Free acts as Channel Free
	}
	return (call || (channelFree && carrier && (synced == false))); // synced without a call: the repeater's tail
}

#endif
