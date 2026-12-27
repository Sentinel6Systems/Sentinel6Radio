/*
 * S6 1.3.32: an audible low battery warning, a beep-beep tone. Until 1.3.59: from 15 % once every 5 minutes, from
 * 5 % once every 2 minutes, from 2 % once every 15 seconds.
 * The tone (after hearing samples): 587 Hz, 100 ms on, 100 ms off, 100 ms on (MELODY_LOW_BATTERY).
 *
 * The percent is the radio's battery percent (the one on the screen, from the averaged voltage). A level is entered
 * when the percent has stayed at or below its line for 30 s without a break: one beep-beep at once, then one every
 * interval. A deeper level takes over at once (after its own 30 s). A level is left when the percent has stayed 3
 * points over its line for 60 s; then the level that fits the percent applies (no beep at that moment). Readings
 * during a transmission and for 30 s after it are not used (the voltage sags while transmitting). 1.5.2:
 * a beep that falls due while the user talks plays at once and the voice goes on; one
 * that falls due as a transmission ends plays 1 s after it.
 * 1.3.60: the levels are 10 % every 10 min, 2 % every 5 min, 0 % every 30 s (an S6 rule for every battery powered
 * radio);
 * everything else as above.
 * 1.5.1: the 30 s and 60 s counts stand still while no reading counts and then go on.
 * Which readings count: s6_bat_rest.h.
 * No hardware here: the caller gives the time, the percent and the transmit state, and plays the tone.
 */
#ifndef _S6_LOWBAT_H_
#define _S6_LOWBAT_H_

#include <stdbool.h>
#include <stdint.h>
#include "functions/s6_bat_rest.h"

#define S6_LOWBAT_LEVELS          3
#define S6_LOWBAT_HOLD_MS         30000U  // the percent at or below a line this long enters the level
#define S6_LOWBAT_RECOVER_POINTS  3       // a level is left at its line + 3 points ...
#define S6_LOWBAT_RECOVER_MS      60000U  // ... held this long
#define S6_LOWBAT_TX_SETTLE_MS    S6_BAT_REST_MS // readings not used during a transmission and this long after it (1.5.1: s6_bat_rest.h)
#define S6_LOWBAT_AFTER_TX_MS     1000U   // a beep due just after a transmission: this long after it

typedef struct
{
	uint8_t level;                          // 0 none, 1 (10 %), 2 (2 %), 3 (0 %)
	bool below[S6_LOWBAT_LEVELS + 1];       // the percent at or below line[i] since belowAt[i] (no break)
	uint32_t belowAt[S6_LOWBAT_LEVELS + 1];
	bool above;                             // the percent at the current level's line + 3 or more since aboveAt
	uint32_t aboveAt;
	bool due;                               // a beep-beep is to play (s6LowBatPlayed() clears it)
	uint32_t nextAt;                        // the next beep-beep of the level
	bool txSeen;                            // a transmission has been seen (txEndAt is valid)
	bool inTx;
	uint32_t txEndAt;
	s6BatRest_t rest;
	uint32_t lastAt;                        // 1.5.1: the last tick: the counts stand still while no reading counts
} s6LowBat_t;

void s6LowBatInit(s6LowBat_t *s);
uint8_t s6LowBatLine(uint8_t level);        // 10, 2, 0 (0 for level 0 too: use the level, not the line)
uint32_t s6LowBatIntervalMs(uint8_t level); // 10 min, 5 min, 30 s
// Every tick: true when the beep-beep is to play now. The caller plays it (when the speaker is free) and then calls
// s6LowBatPlayed(); while it cannot, it keeps returning true.
bool s6LowBatTick(s6LowBat_t *s, uint32_t nowMs, int percent, bool transmitting);
void s6LowBatPlayed(s6LowBat_t *s, uint32_t nowMs);

#endif
