/*
 * Sentinel6 SPDR at 3200, the receiving side on the radio (spec 8b.16). The receiver itself is crypto/spdr_3200.c.
 *
 * The interrupt of the DMR chip hears both time slots of an SPDR channel and only puts what it hears into a line
 * (s6R32Lc, _Pi, _Burst, _End, _Channel). hrc6000Task takes it out (s6R32Task) and does all the work: a repair takes it
 * some ms. The sound of the last block still plays after the end mark: the reception ends when s6R32DrainedTake() says so.
 */
#ifndef S6_SPDR_BOTH_RX_H
#define S6_SPDR_BOTH_RX_H

#include <stdint.h>
#include <stdbool.h>
#include "crypto/spdr_3200.h"

#define S6_R32_DRAIN_MS    400U   // the sound of the last block is over by then, whatever happens
#define S6_R32_ENDED_MS    600U   // end marks and location packets of a call that has ended

// Interrupt
void s6R32Channel(const uint8_t *key, uint32_t ownId, uint32_t contactId, const uint32_t *groups, int numGroups);
void s6R32Lc(const uint8_t lc9[9]);
void s6R32Pi(const uint8_t pi10[10]);
void s6R32Burst(uint8_t letter, const int8_t soft216[SPDR32_BURST_BITS]);
bool s6R32End(const uint8_t lc9[9]);       // true: an end mark of the call that plays, or of the one that just ended
bool s6R32DrainedTake(void);               // true, once: the call has ended and its sound is out

// Any context
bool s6R32Playing(void);                   // a call at 3200 is heard (until its last sound is out)

// hrc6000Task (the main task only in a critical section: it never runs in the middle of the other one's work)
void s6R32Task(void);
bool s6R32OpenedTake(void);                // true, once: a call at 3200 has opened
void s6R32Stop(void);                      // the call and all that waits go
bool s6R32Ids(uint32_t *dst, uint32_t *src, bool *privateCall, uint8_t v0[8]);
bool s6R32KnowsV0(const uint8_t v0[8]);    // the call with this start number is at 3200
uint8_t s6R32CallNo(void);
spdr32Sound_t s6R32Take(uint8_t c2[SPDR32_FRAME], uint16_t *gainQ8);

// The certainty of the 216 voice bits from the DMR chip. hard27: the bits as the chip decided them. raw: 216 values of the
// chip as candidates. Returns how many of n signs agree with hard27 from bit 'first' on (values of 0 count as agreeing)
unsigned s6R32Agree(const uint8_t *hard27, const uint8_t *raw, unsigned first, unsigned n);
static inline int8_t s6R32Value(uint8_t raw) // 6 bits, two's complement, below 0: a 1 -> above 0: a 1
{
	int v = (int)(raw & 0x3FU);

	return (int8_t)((v >= 32) ? (64 - v) : -v);
}
void s6R32Hard(const uint8_t *hard27, int8_t soft216[SPDR32_BURST_BITS]); // no certainty: every bit counts the same

#endif
