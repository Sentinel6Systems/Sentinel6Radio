/*
 * Sentinel6 SPDR at 3200, one call in both time slots (spec 8b.16): what goes out in each slot, and the guard of the
 * transmitter. Pure logic, no hardware; host-tested. The bits are in crypto/spdr_3200.h.
 *
 * Slot 1 always comes first, then slot 2, 30 ms later, without a pause of the carrier:
 *   P1            call header in both; more of them here with a longer Talk Permit Delay
 *   P2 to P9      the start (spdr32_start_plan); the voice is due in P10, as at the other rates
 *   P10 and later slot 1 the repair bits, slot 2 the voice, always whole rounds of 360 ms, two at least
 *   the end       end mark in both; with a location: its three parts in slot 1, end marks in slot 2
 * After PTT is let go the call ends with the next round whose last two blocks were silence, and after S6_BOTH_CLOSE_ROUNDS
 * more rounds whatever the sender still has.
 */
#ifndef S6_SPDR_BOTH_H
#define S6_SPDR_BOTH_H

#include <stdint.h>
#include <stdbool.h>
#include "crypto/spdr_3200.h"

#define S6_BOTH_CLOSE_ROUNDS   3U
#define S6_BOTH_SILENT_MS      75U   // no slot interrupt for so long while the transmitter is on: it goes off
#define S6_BOTH_SYNC_MS        22U   // from a slot interrupt to the sync word of the next burst
#define S6_BOTH_KEY_1_MS       480U  // from slot 1 of P2 to slot 1 of P10

typedef enum { S6_BOTH_HEADER = 0, S6_BOTH_KEY, S6_BOTH_LOCATION, S6_BOTH_VOICE, S6_BOTH_END, S6_BOTH_OVER } s6BothWhat_t;

typedef struct
{
	s6BothWhat_t what;
	uint8_t slot;        // 1 or 2
	uint8_t info;        // KEY: the countdown; LOCATION: its part, 0 to 2
	bool firstEnd;       // the first end mark: the call is over, its secrets go
	bool micStart;       // the sound is to be taken in from now on
} s6BothStep_t;

typedef struct
{
	uint8_t stage;
	uint8_t slot;        // the next one
	uint8_t period;      // 1 to 9 while the start runs
	uint8_t headers;     // periods P1 sent
	uint8_t closing;     // rounds since PTT was let go
	uint8_t end;         // bursts of the end sent
	uint32_t half;       // voice bursts sent, both slots
	bool gps;
} s6BothPlan_t;

void s6BothPlanStart(s6BothPlan_t *p, bool gps);
// The burst of the next slot. voiceAtMs: when the talk permit tone ends. wanted: PTT is held. mayEnd: spdr32_tx_may_end()
s6BothStep_t s6BothPlanNext(s6BothPlan_t *p, uint32_t now, uint32_t voiceAtMs, bool wanted, bool mayEnd);

// The transmitter stays on from slot to slot. The slot interrupt says that it has written a burst; the tick looks every ms
void s6BothOn(uint32_t now);
void s6BothOff(void);
bool s6BothIsOn(void);
bool s6BothTickMustStop(uint32_t now);   // true, once: the amplifier off now

// The sync word of a burst. The chip has one place for it, and with no pause between the bursts it must change there from burst to
// burst. The burst on the air has its sync 12 to 17 ms after its slot interrupt, the next one starts at about 30 ms. A word
// written at the slot interrupt, as the rest of the next burst is, went out in the burst before it.
// So the tick writes it between the two: right if the chip reads the word at the sync, and right if it takes it at the start
void s6BothSyncPlan(uint32_t now, uint8_t slot);
uint8_t s6BothSyncPlanned(void);         // the slot whose word is not written yet, or 0
uint8_t s6BothSyncDue(uint32_t now);     // the same, from its time on
void s6BothSyncDone(void);               // it is written, or not needed any more

// The sync words from radio to radio (ETSI TS 102 361-1, direct mode), and a handheld's, for a repeater
extern const uint8_t s6BothSyncSlot[2][6];
extern const uint8_t s6BothSyncHandheld[6];

#endif
