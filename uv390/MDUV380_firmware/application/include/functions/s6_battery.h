/*
 * S6 1.3.43: the battery percent shown on the screen, smooth (the
 * percent frozen while transmitting and for 30 s after).
 *
 * Until 1.3.42 the averaged voltage was an average of whole 0.1 V steps, so the percent on the 6.4-8.2 V line moved in
 * steps of 100/18 = 5.6 points. From 1.3.43 the average takes the voltage with its fraction (raw ADC / 40.3 plus the
 * calibration, about 2.5 mV a step) and the shown percent moves 1 point at a time:
 * - it changes only when the exact percent is S6_BAT_HOLD_POINTS or more away from it (no flicker on a boundary);
 * - it does not change while transmitting or for S6_BAT_TX_SETTLE_MS after (the voltage sags under the transmitter).
 * The warnings and the 6.2 V switch-off keep the 0.1 V number; 'C' 0xC0 reports the live values.
 *
 * 1.3.60: the percent from the discharge table of run 1 (a 2200 mAh stock pack) in place of the line;
 * the 6.2 V / 30 s switch-off and the 15 / 5 / 2 % beeps unchanged.
 *
 * No hardware here: host-tested.
 */
#ifndef _S6_BATTERY_H_
#define _S6_BATTERY_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_BAT_EMPTY_DECIVOLTS   64      // the 1.3.43-1.3.59 line's 0 % (6.4 V); from 1.3.60 only the negative control uses it
#define S6_BAT_FULL_DECIVOLTS    82      // the 1.3.43-1.3.59 line's 100 % (8.2 V); from 1.3.60 only the negative control uses it
#define S6_BAT_HOLD_POINTS       0.75f   // the shown percent changes when the exact one is this far from it
#define S6_BAT_TX_SETTLE_MS      30000U  // frozen while transmitting and this long after (as the low battery beeps)

typedef struct
{
	bool ready;          // shown is valid
	bool txSeen;         // a transmission has been seen (txEndAt is valid)
	uint32_t txEndAt;    // the last time a transmission was seen
	int shown;           // the percent shown, 0..100
} s6BatShown_t;

// The voltage in 0.1 V units with its fraction: raw / coeff + (calibration nibble - 5)
float s6BatteryDeciVolts(uint16_t raw, float coeff, uint8_t calibration);
// The percent, not rounded, 0..100. From 1.3.60 the discharge table of run 1 (s6_battery.c): 100 % from 8.25 V, 0 % at
// 6.9 V and below, straight lines between the points (was the 6.4-8.2 V line)
float s6BatteryExactPercent(float deciVolts);
void s6BatShownInit(s6BatShown_t *s);
// One step of the shown percent: returns it
int s6BatShownTick(s6BatShown_t *s, uint32_t nowMs, float exactPercent, bool transmitting);

// S6 1.3.64 (battery run 2, cycle 49: rest 7.12 V, 10 s after a
// TX 7.04 V but the average 6.81 V, 0 % on the table): the running average of the ADC interrupt (adc.c) takes in no
// reading made while transmitting or within S6_BAT_TX_SETTLE_MS after; it carries on from the last value at rest.
// The switch-off (6.2 V / 5.8 V, s6_cutoff.h) and the low warning use the raw reading, never this average.
typedef struct
{
	bool txSeen;         // a transmission has been seen (txEndAt is valid)
	uint32_t txEndAt;    // the last time a transmission was seen
} s6BatAvgHold_t;

// One reading: returns the new average. stabilising (the first 1.5 s after power-on or resume): the reading itself.
float s6BatAvgStep(s6BatAvgHold_t *h, uint32_t nowMs, float average, float reading, bool transmitting, bool stabilising, float window);

#endif
