/*
 * Sentinel6 1.5.2: Batt Saver Off / On (spec 9.3), the same in FM, DMR and SPDR. Pure logic, host-tested.
 * On: fully awake for 30 s after the last activity (a received signal, sending, a key) and during a scan; then the
 * receiver is 0.30 s off, 0.12 s on, over and over. Off: it never sleeps.
 */
#ifndef S6_BATT_SAVER_H
#define S6_BATT_SAVER_H

#include <stdint.h>
#include <stdbool.h>

#define S6_SAVER_AWAKE_MS   30000U
#define S6_SAVER_OFF_MS       300U
#define S6_SAVER_ON_MS        120U

// The stored value (settings "ecoLevel"): 0 = Off, 1 = On; any other (an old Low, Med or High) is On
static inline uint8_t s6SaverStored(uint8_t stored)
{
	return ((stored != 0U) ? 1U : 0U);
}

#endif
