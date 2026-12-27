/*
 * Sentinel6 1.3.38 (M1): the SPDR TX gate. See include/functions/s6_spdr_gate.h.
 */
#include "functions/s6_spdr_gate.h"

// The checks of the host test must fail with this, never on the radio: 1.3.37's order (the
// gate closed at TX_END_1, before the terminator's key-up).
#if defined(S6_SPDR_GATE_NEG_1337) || defined(S6_SPDR_GATE_NEG_POS_ALL) || defined(S6_SPDR_GATE_NEG_POS_NONE)
#if defined(__arm__)
#error S6_SPDR_GATE_NEG_* is for the host test only
#endif
#endif
// 1.3.63 negative controls: POS_ALL, no limit on the position's key-ups (the ticket never closes by count);
// POS_NONE, no tickets for the position packet (only the terminator keys up)

volatile uint8_t s6SpdrGate = S6_SPDR_GATE_CLOSED;
volatile uint32_t s6SpdrGateLastMs;
volatile uint8_t s6SpdrGateTickets;
static volatile uint32_t s6SpdrGateWindowMs; // how long after TX_END_1 the tickets last

void s6SpdrGateOpen(void)
{
	s6SpdrGate = S6_SPDR_GATE_CALL;
}

void s6SpdrGateLastBurst(uint32_t now)
{
	if (s6SpdrGate == S6_SPDR_GATE_CALL)
	{
		s6SpdrGateLastMs = now;
		s6SpdrGateTickets = 1U; // the terminator's
		s6SpdrGateWindowMs = S6_SPDR_GATE_LAST_MS;
#if defined(S6_SPDR_GATE_NEG_1337)
		s6SpdrGate = S6_SPDR_GATE_CLOSED;
#else
		s6SpdrGate = S6_SPDR_GATE_LAST_BURST;
#endif
	}
}

void s6SpdrGatePositionTickets(void)
{
#if !defined(S6_SPDR_GATE_NEG_POS_NONE)
	if ((s6SpdrGate == S6_SPDR_GATE_LAST_BURST) && (s6SpdrGateTickets == 1U))
	{
		s6SpdrGateTickets = (uint8_t)(1U + S6_SPDR_GATE_POS_BURSTS);
		s6SpdrGateWindowMs = S6_SPDR_GATE_LAST_MS + (S6_SPDR_GATE_POS_BURSTS * S6_SPDR_GATE_POS_STEP_MS);
	}
#endif
}

void s6SpdrGateBothTickets(bool location)
{
	if (s6SpdrGate == S6_SPDR_GATE_LAST_BURST)
	{
		s6SpdrGateTickets = (uint8_t)(location ? (2U + (2U * S6_SPDR_GATE_POS_BURSTS)) : 2U);
		s6SpdrGateWindowMs = S6_SPDR_GATE_LAST_MS + (s6SpdrGateTickets * (S6_SPDR_GATE_POS_STEP_MS / 2U));
	}
}

void s6SpdrGateClose(void)
{
	s6SpdrGate = S6_SPDR_GATE_CLOSED;
}

void s6SpdrGateEndTicket(void)
{
	if (s6SpdrGate == S6_SPDR_GATE_LAST_BURST)
	{
		s6SpdrGate = S6_SPDR_GATE_CLOSED;
	}
}

bool s6SpdrGateMayKey(uint32_t now, bool consume)
{
	switch (s6SpdrGate)
	{
		case S6_SPDR_GATE_CALL:
			return true;
		case S6_SPDR_GATE_LAST_BURST:
			if ((uint32_t)(now - s6SpdrGateLastMs) <= s6SpdrGateWindowMs)
			{
				if (consume)
				{
#if !defined(S6_SPDR_GATE_NEG_POS_ALL)
					s6SpdrGateTickets = (uint8_t)((s6SpdrGateTickets > 0U) ? (s6SpdrGateTickets - 1U) : 0U);
#endif
					if (s6SpdrGateTickets == 0U)
					{
						s6SpdrGate = S6_SPDR_GATE_CLOSED; // the last key-up: the terminator's, or the position packet's last
					}
				}
				return true;
			}
			s6SpdrGate = S6_SPDR_GATE_CLOSED; // too late: the terminator never came
			return false;
		default:
			return false;
	}
}
