/*
 * S6 1.3.62: the two-limit low battery switch-off. The limit is lower while transmitting, so that the radio does
 * not switch off too early under the load, and higher when idle, so that the battery is not drained flat and
 * damaged.
 *
 * - Idle: 6.2 V, as before (adc.c CUTOFF_VOLTAGE_LOWER_HYST).
 * - While transmitting and for S6_CUTOFF_TX_TAIL_MS after (the voltage climbs back once the PA stops): 5.8 V. A
 *   starting value: a battery run at the bench sets the final one.
 * - The rest is unchanged: the switch-off comes after 30 s in total of readings below the limit in force
 *   (batteryAndPowerManagement.c's counter, one step a main loop pass, up and down).
 * - While the radio is off or suspended (no transmission there) the 6.2 V check runs as before.
 *
 * Header only (static inline), so the host test runs the code the radio runs.
 * Negative controls: S6_CUTOFF_NEG_ONE_LIMIT (6.2 V while transmitting too), S6_CUTOFF_NEG_NO_TAIL (6.2 V the moment
 * the transmission ends).
 */
#ifndef _S6_CUTOFF_H_
#define _S6_CUTOFF_H_

#include <stdbool.h>
#include <stdint.h>

#if defined(__arm__) && (defined(S6_CUTOFF_NEG_ONE_LIMIT) || defined(S6_CUTOFF_NEG_NO_TAIL))
#error "S6_CUTOFF_NEG_* are host test negative controls only"
#endif

#define S6_CUTOFF_IDLE_DV     62    // tenths of a volt: 6.2 V (the same as adc.c CUTOFF_VOLTAGE_LOWER_HYST)
#if defined(S6_CUTOFF_NEG_ONE_LIMIT)
#define S6_CUTOFF_TX_DV       62    // negative control: one limit
#else
#define S6_CUTOFF_TX_DV       58    // 5.8 V while transmitting: starting value, set by the bench battery run
#endif
#if defined(S6_CUTOFF_NEG_NO_TAIL)
#define S6_CUTOFF_TX_TAIL_MS  1U    // negative control: the idle limit the next millisecond
#else
#define S6_CUTOFF_TX_TAIL_MS  3000U // the TX limit holds 3 s after the transmission ends
#endif

typedef struct
{
	bool     tx;      // transmitting, or inside the tail after it
	uint32_t txEnd;   // ticksGetMillis() of the last pass that was transmitting
} s6Cutoff_t;

// The limit in force now, in tenths of a volt. Call once a pass; now = ticksGetMillis().
static inline int s6CutoffLimitDv(s6Cutoff_t *st, uint32_t now, bool transmitting)
{
	if (transmitting)
	{
		st->tx = true;
		st->txEnd = now;
	}
	else if (st->tx && ((uint32_t)(now - st->txEnd) >= S6_CUTOFF_TX_TAIL_MS))
	{
		st->tx = false;
	}
	return (st->tx ? S6_CUTOFF_TX_DV : S6_CUTOFF_IDLE_DV);
}

// One reading against the limit in force: true = below it (counts toward the switch-off).
static inline bool s6CutoffCritical(s6Cutoff_t *st, uint32_t now, bool transmitting, int voltageDv)
{
	return (voltageDv < s6CutoffLimitDv(st, now, transmitting));
}

#endif
