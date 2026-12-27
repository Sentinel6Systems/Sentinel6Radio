/*
 * Sentinel6 1.3.38 (M1): the SPDR TX gate (R11, R13) as three states, so the terminator goes out (R64, R66).
 * On an SPDR channel the transmitter is keyed only while the gate is not CLOSED (functions/trx.c).
 *   CALL        the SPDR sender set up a call (s6SpdrTxBegin): every burst of the call may key up.
 *   LAST_BURST  the call's secrets are wiped (HR-C6000 DMR_STATE_TX_END_1) and the terminator is in the chip: one more
 *               key-up, the terminator's, within S6_SPDR_GATE_LAST_MS; that key-up uses it up (CLOSED). 1.3.63: with the
 *               call's position packet built, 3 more key-ups for it (s6SpdrGatePositionTickets), the last one CLOSED.
 *   CLOSED      nothing keys up on an SPDR channel.
 * The ticket also ends at TX_END_3 (DMO and RMO), when the TX screen ends the call, when the radio returns to receive
 * or the slot state is reset, and by time: a reset between TX_END_1 and TX_END_3 never leaves the gate open.
 * Pure C, no hardware; host-tested.
 */
#ifndef S6_SPDR_GATE_H
#define S6_SPDR_GATE_H

#include <stdint.h>
#include <stdbool.h>

typedef enum { S6_SPDR_GATE_CLOSED = 0, S6_SPDR_GATE_CALL, S6_SPDR_GATE_LAST_BURST } s6SpdrGateState_t;

#define S6_SPDR_GATE_LAST_MS   90U  // the terminator keys up about 30 ms after TX_END_1; never later than this
#define S6_SPDR_GATE_POS_BURSTS 3U  // 1.3.63: the position packet after the terminator (data header, two blocks)
#define S6_SPDR_GATE_POS_STEP_MS 60U // each of them 60 ms after the one before (every other slot)

extern volatile uint8_t s6SpdrGate;       // s6SpdrGateState_t
extern volatile uint32_t s6SpdrGateLastMs; // when LAST_BURST was set
extern volatile uint8_t s6SpdrGateTickets;  // 1.3.63: key-ups left in LAST_BURST (1, or 1 + S6_SPDR_GATE_POS_BURSTS)

void s6SpdrGateOpen(void);                 // the SPDR sender only, for a call it set up
void s6SpdrGateLastBurst(uint32_t now);    // TX_END_1: CALL -> LAST_BURST (any other state stays)
// 1.3.63, TX_END_1 right after LastBurst, only when the position packet of the call is built: the terminator's key-up
// and the packet's 3, all within S6_SPDR_GATE_LAST_MS + 3 x S6_SPDR_GATE_POS_STEP_MS of TX_END_1. Once per LAST_BURST.
void s6SpdrGatePositionTickets(void);
// 3200 in both time slots, right after LastBurst: the end mark in both slots, and with a location its 3 bursts and 3 more
// end marks: 2 or 8 key-ups, one every 30 ms
void s6SpdrGateBothTickets(bool location);
void s6SpdrGateClose(void);                // -> CLOSED
void s6SpdrGateEndTicket(void);            // LAST_BURST -> CLOSED (CALL stays): receive again, slot state reset
// May the transmitter be keyed on an SPDR channel now? consume: a LAST_BURST key-up uses the ticket up.
bool s6SpdrGateMayKey(uint32_t now, bool consume);

#endif
