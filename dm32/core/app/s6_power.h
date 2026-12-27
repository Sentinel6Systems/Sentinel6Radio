// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: what the radio does between "Powering Down" (or "LOW BATTERY !!!") and the power latch, in the UV390's order
// (its batteryAndPowerManagement.c, powerOffFinalStage): back to receive, the last channel, Last Heard, the settings.
// Header only, so the host test (uiS6Test) runs the code the radio runs
#ifndef S6_POWER_H
#define S6_POWER_H

#include <stdbool.h>
#include "app/s6_lastheard_radio.h"
#include "radio/radio.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include "hal_time.h"
#include "ui/ui_s6.h"

// Last Heard into the flash if it changed since its last save (the UV390's s6LhRadioPowerOff)
static inline void s6_last_heard_power_off(void)
{
	s6_lh_radio_power_off();
}

// Back to receive, and no tone. Nothing is sent: no ARS deregistration, no message, no position (the radio core's
// RREQ_POWER_OFF only ends a transmission in this build). s6_power_off_sent then waits until it has ended
static inline void s6_power_off_stop(void)
{
	radio_req_ptt(false);
	radio_req_power_off();		// also ends a tone burst, which PTT does not hold
	radio_req_beep_stop();
}

// The call ends properly before the supply goes (the UV390's S6_TX_END_WAIT_MS): at least min_ms, for the
// receiver to be back, and at most 2.5 s: an SPDR over let go during its start needs about 2 s
#define S6_OFF_TX_MS	2500u
#define S6_OFF_TURN_MS	20u
static inline void s6_power_off_sent(uint32_t min_ms)
{
	for (uint32_t t = 0; t < min_ms || (t < S6_OFF_TX_MS && radio_power_off_busy()); t += S6_OFF_TURN_MS)
		hal_delay_ms(S6_OFF_TURN_MS);
}

// What the UI still has to write (a setting of an open menu, a side button's, a channel, a Quick Key): it hands its saves
// to the storage job, which runs here, on the housekeeping task. Done when nothing waited for two turns: this task may
// have come between two lines of the UI's. At most S6_OFF_SAVES_MS, should the UI not get to it
#define S6_OFF_SAVES_MS	1000u
static inline void s6_power_off_jobs(void)
{
	uint8_t quiet = 0;

	for (uint32_t t = 0; t < S6_OFF_SAVES_MS && quiet < 2; t += S6_OFF_TURN_MS) {
		quiet = storage_job_busy() || ui_s6_saves_wait() ? 0 : (uint8_t)(quiet + 1u);
		storage_job_poll();
		hal_delay_ms(S6_OFF_TURN_MS);
	}
}

// The save list. The UV390 also puts back the monitor's filters and the talkgroup from before a private call: on the
// DM-32 the monitor and a channel's talk override are not in the settings record, so there is nothing to put back.
// False: the settings did not reach the flash
static inline bool s6_power_off_save(void)
{
	// 1. The last channel: the zone and the position are in the settings record already (the radio core notes them at
	//    every change), so step 3 saves them
	s6_last_heard_power_off();	// 2. Last Heard
	return settings_flush();	// 3. the settings, with what the save delay still held back
}

#endif
