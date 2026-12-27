// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: Wipe Radio on the radio (s6_wipe.h): the wipe at power-on with its screens, and the locked radio, which runs
// the cable for the CPS and nothing else: no radio core, no keys, no UI task, so no RF, no sound and no LED. As the
// UV390's s6WipeBootCheck and s6LockedLoop
#include "config.h"
#if CONFIG_S6_CODEPLUG && CONFIG_S6_HOME && CONFIG_S6_KEYS && CONFIG_HOSTLINK && CONFIG_CPS_OPENFW
#include "board.h"
#include "hal_time.h"
#include "app/s6_wipe.h"
#include "cps/cps_openfw.h"
#include "crash/crash.h"
#include "debuglink/dl_frame.h"
#include "hostlink/hostlink.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include <stddef.h>
#include "ui/ui_s6.h"
#if CONFIG_WATCHDOG
#include "app/watchdog.h"
#endif

// The wipe and the clean-up keep the start-up task at work for a long time: the watchdog is fed from here
static void alive(void)
{
#if CONFIG_WATCHDOG
	watchdog_kick(hal_millis());
#endif
}

static void restart(uint8_t why)
{
	(void)crash_reboot(board.system, HAL_REBOOT_NORMAL, why);
}

#if CONFIG_DEBUGLINK || CONFIG_STUB_ENTRY
static bool shut(void)
{
	return true;
}
#endif

bool s6_wipe_start(void)
{
	// (0 in an S6 build: the start numbers are not in the settings, s6_wipe.h)
	if (!s6_wipe_request(settings_read_field(offsetof(settings_t, aes_mi_res), sizeof(uint32_t))))
		return false;
	restart(CRASH_WHY_SETTINGS_RESET);	// the wipe runs at power-on, before anything is read from the flash
	return true;
}

static void progress(uint8_t percent)
{
	char text[5];
	uint8_t n = 0;

	if (percent >= 10)
		text[n++] = (char)('0' + percent / 10);
	text[n++] = (char)('0' + percent % 10);
	text[n++] = '%';
	text[n] = 0;
	ui_s6_wipe_screen(S6_WIPE_TEXT_WIPING, text);
	alive();
}

// The carried number into the fresh settings, in the flash. True: it is there (or there is none)
static bool carry(void)
{
	uint32_t n = s6_wipe_carried();

	if (n == 0 || settings_u32_is_saved(offsetof(settings_t, aes_mi_res), n))
		return true;
	settings_t *st = settings_begin();
	st->aes_mi_res = n;
	settings_end(hal_millis());
	return settings_flush() && settings_u32_is_saved(offsetof(settings_t, aes_mi_res), n);
}

static void finish(void)
{
	ui_s6_wipe_screen(S6_WIPE_TEXT_FINISH, S6_WIPE_TEXT_WAIT);	// the clean-up takes several seconds
	s6_wipe_cleanup(alive);
	restart(CRASH_WHY_CPS);
}

// After a run that did not get every unit blank: the power switch, read five times (a board wants several readings in a
// row before it says off). Off: the latch goes, and nothing works on the flash while the power goes. The mark stays, so
// the wipe goes on at the next start, or here when the knob is turned back on in time
static void knob(void)
{
	bool on = true;

	for (uint8_t i = 0; i < 5; i++) {
		hal_delay_ms(100);
		alive();
		on = board.power->switch_on();
	}
	while (!on) {
		board.display->set_backlight(0);
		board.power->latch(false);
		hal_delay_ms(100);
		alive();
		on = board.power->switch_on();
	}
	board.power->latch(true);
	board.display->set_backlight(100);
}

void s6_wipe_boot(void)
{
	s6_wipe_state_t state = s6_wipe_state();

	if (state == S6_WIPE_NONE)
		return;		// the normal case: no wipe was asked for
	board.display->set_backlight(100);
	if (state == S6_WIPE_CLEANING)
		finish();	// an unlock's clean-up, cut short by a power cut
	if (state == S6_WIPE_RUN) {
		board.power->latch(true);	// the power stays on while the wipe runs, whatever the knob does
		while (!s6_wipe_run(progress, hal_millis()))	// the keys first: until they are gone, nothing else
			knob();		// a unit that never gets blank: the radio can still be switched off
	}
	// Locked: the cable for the CPS only
	s6_wipe_lock();
	ui_s6_wipe_screen(S6_WIPE_TEXT_LOCKED, NULL);
	(void)storage_init();		// the CPS's writes go through it; its own units were erased
	(void)settings_init();		// the defaults: the settings were wiped
	(void)carry();
#if CONFIG_DEBUGLINK || CONFIG_STUB_ENTRY
	dl_gate_set(shut);	// a locked radio: the CPS's own protocol only, no debug link command, no RAM monitor
#endif
	cps_openfw_start();
	hostlink_start();
	for (;;) {
		hal_delay_ms(100);
		if (cps_wipe_end_due()) {
			// The CPS's session has ended. A codeplug was written: lift the lock. Else restart, still locked
			// (also while the carried number is not in the settings: the next start tries again)
			if (carry() && s6_wipe_session_end() == S6_WIPE_END_CLEAN)
				finish();
			restart(CRASH_WHY_CPS);
		}
		if (!board.power->switch_on()) {	// the knob: off, at once (nothing is saved on a locked radio)
			board.display->set_backlight(0);
			board.power->latch(false);
		}
	}
}
#endif
