// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The application: the start-up task brings up the board and starts the core tasks, then stays on as housekeeping
// (power switch watch).
//
// Tasks (FreeRTOS, configMAX_PRIORITIES 7, heap 28 KB on the STM32F405 radios, shared by stacks and queues; stack sizes in
// words):
//   timer service   6   256   FreeRTOS
//   start / house   5   512   this file: start-up, then a 100 ms power switch poll, the settings saves and the
//                             UI's codeplug writes (storage_job_poll; sleeps nearly always)
//   audio           5   1280  board (DMR): PCM blocks, the vocoder runs here (created at the first DMR call)
//   dmr             5   512   board (DMR): modem events to the DMR call stack's queue or the hotspot's
//   radio           4   768   core/radio: requests, 25 ms status poll, squelch, PTT, TX time-out; 10 ms DMR call
//                             stack poll (512 without DMR); the voice sink / source and the hotspot radio ops
//   input           3   256   core/input: 10 ms key scan, gestures, PTT / monitor straight to the radio core
//   host            3   512   core/hostlink: the host port (USB CDC or a UART): MMDVM hotspot, CPS
//   usb             3   256   drivers/usb: TinyUSB device stack (tud_task)
//   ui              2   -     core/ui: chosen there (keep it at or below 2 and within about 1024 words)
//   c2              2   512   this file (S6, SPDR): the Codec 2 voice coder, above the UI, below input and host
//   idle            0   128   FreeRTOS
// The radio task is above input so a PTT edge is acted on as soon as it is queued; input is above the UI so a busy
// redraw never delays a key scan.
#include "board.h"
#include "hal_time.h"
#include "codeplug/codeplug.h"
#include "storage/storage.h"
#include "settings/settings.h"
#include "radio/radio.h"
#include "radio/beep.h"
#include "input/input.h"
#include "ui/ui.h"
#include "ui/ui_svc.h"
#include "config.h"
#include "debuglink/dl_frame.h"
#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
#include "radio/radio_aes.h"
#endif
#if CONFIG_SPDR
#include "radio/radio_spdr.h"
#include "spdr/spdr_c2_voice.h"
#include "dmr/ambe/ambeVoice.h"
#endif
#if CONFIG_S6_HOME && CONFIG_S6_KEYS
#include "ui/ui_s6.h"
#include "app/s6_power.h"
#include "position/s6_wmm.h"
#endif
#if CONFIG_S6_CODEPLUG && CONFIG_S6_HOME && CONFIG_S6_KEYS && CONFIG_HOSTLINK && CONFIG_CPS_OPENFW
#include "app/s6_wipe.h"
#endif
#if CONFIG_HOSTLINK
#include "hostlink/hostlink.h"
#endif
#if CONFIG_TFTP
#include "net/tftp_codeplug.h"
#endif
#if CONFIG_CPS_OPENFW
#include "cps/cps_openfw.h"
#endif
#if CONFIG_CRASH_LOG
#include "crash/crash.h"
#endif
#if CONFIG_CPS_FAST
#include "cps/cps_fast.h"
#endif
#include "FreeRTOS.h"
#include "task.h"

#define START_TASK_PRIORITY	5
// words: the radio core's set-up runs here at boot (radio_sm_init, 584 bytes of frame on an HR_C7000 radio, then the APRS
// identity load or a DMR VFO's contact search down to the flash driver); 512 left that radio 88 bytes (make stack-check).
// A board whose deepest start chain needs more (tools/stack_check.py) passes its own START_TASK_STACK
#ifndef START_TASK_STACK
#define START_TASK_STACK	640
#endif
#define HOUSEKEEPING_MS		100
#define S6_LOW_BATTERY_MS	2000	// "LOW BATTERY !!!" is up, before the switch-off
#define S6_LOW_BATTERY_TONE_MS	300	// ... its tone, once a transmission has ended
#define POWER_OFF_TX_MS		200	// after the PTT release, before the latch drops
#define POWER_OFF_DEREG_MS	3000	// at most this long for the ARS deregistration (gotcha 7.4)
#define POWER_OFF_STAY_MS	2000	// auto power off: still running this long after the latch dropped = the knob holds it

// knob: the user switched off (or the battery is flat), so the supply is going away whatever happens; otherwise this
// is the UI's auto power off, and the knob may still hold the supply: then the radio carries on and says so
static void power_off(bool knob)
{
#if CONFIG_S6_HOME && CONFIG_S6_KEYS
	// S6: the UV390's order (app/s6_power.h). No wait for an ARS deregistration: the UV390 has none, and the radio
	// sends nothing by itself at switch-off (the radio core starts none in this build)
	s6_power_off_stop();
	s6_power_off_sent(POWER_OFF_TX_MS);
	s6_power_off_jobs();
	s6_power_off_save();
#else
	radio_req_ptt(false);		// stop any transmission first
	radio_req_power_off();		// then what has to go out before the supply drops (ARS deregistration)
	hal_delay_ms(POWER_OFF_TX_MS);
	for (unsigned t = 0; t < POWER_OFF_DEREG_MS && radio_power_off_busy(); t += 50) {
		hal_delay_ms(50);
	}
	settings_flush();		// unsaved changes (the debounce hadn't run out yet)
#endif
	board.display->set_backlight(0);
	board.power->latch(false);
	for (uint32_t t = 0; knob || t < POWER_OFF_STAY_MS; t += 100) {	// the supply goes away; nothing more to do
		hal_delay_ms(100);
	}
	board.power->latch(true);	// still here: the knob is on
	radio_req_power_off_cancel();
	input_inject_wake();		// the backlight comes back for the UI's banner
	ui_event_t ev = { .kind = UI_EV_POWER_OFF_FAILED };
	ui_notify(&ev);			// "Couldn't switch off"; the UI waits a whole period again
}

#if CONFIG_S6_HOME && CONFIG_S6_KEYS
// S6 (the UV390's uiPowerOff.c): the knob went off. "Powering Down" for half a second, no tone; turned back on
// in that time, the radio carries on. False: it carries on. True: power_off() now, which saves and drops the latch
static bool s6_power_down(void)
{
	for (;;) {
		s6_off_t s = ui_s6_power_down(board.power->switch_on(), hal_millis());

		if (s != S6_OFF_WAIT)
			return s == S6_OFF_GO;
		input_inject_wake();	// the UI task draws it now, with the backlight on
		storage_job_poll();	// and hands over what is still to be saved
		hal_delay_ms(HOUSEKEEPING_MS);
	}
}
#endif

// The stored "Use anyway" (settings_t.cp_flags) mirrors the codeplug's: set when the owner chose it, cleared when a
// codeplug was written since (codeplug_written) or a factory reset (docs/spec/codeplug-native.md 2)
static void accept_sync(void)
{
	codeplug_accept_t a;
	if (!codeplug_accept_take(&a)) {
		return;
	}
	settings_t *st = settings_begin();
	st->cp_flags = a == CODEPLUG_ACCEPT_YES ? (uint8_t)(st->cp_flags | SETTINGS_CP_ACCEPTED)
						: (uint8_t)(st->cp_flags & ~SETTINGS_CP_ACCEPTED);
	settings_end(hal_millis());
}

#if CONFIG_SPDR
// S6: the SPDR coder task (spdr/spdr_c2_voice.h). It has a frame to code every 40 ms and 40 ms to do it in; estimated on
// the PC: 15 ms (at worst 33) to encode, 10 (20) to decode. Above the UI and the GPS task (1): a redraw takes 30 to 140 ms
// of processor time, so beside or below it frames would be lost whenever the screen changes. Below everything that has
// a deadline: the modem's interrupts and tasks (5, 6), the audio blocks (5), the radio core (4), keys and the host link
// (3); in a call they take a few ms of the 40 (SPDR runs no AMBE) and interrupt the coder whenever they have work. What
// it can hold up is the UI and the idle task, which feeds the watchdog. A coder that keeps up waits for its next frame
// and leaves them the rest: 7 ms of 40 even at 33 ms a frame. Over 36 ms (on the clock, so with the time of the tasks above
// it) it rests 4 ms, so they always get about a tenth. One that does not keep up would never wait, so after a frame's
// time (40 ms) without a wait it sleeps for a quarter of what it worked, and they get a fifth (spdr_c2_rest_ms): the
// frames it misses are dropped, the screen gets slow, the watchdog is fed
#define C2_TASK_STACK		512	// words
#define C2_TASK_PRIORITY	(tskIDLE_PRIORITY + 2)
static TaskHandle_t c2_handle;

static void c2_wake(void)
{
	if (c2_handle != NULL) {
		xTaskNotifyGive(c2_handle);	// the call task and the audio task: never an interrupt
	}
}

// A call or an over starts: the DMR voice stream runs and brings its blocks to the coder
static void c2_stream(void)
{
	static ambe_voice_pcm_t pcm = { .mic = spdr_c2_voice_mic, .sending = spdr_c2_voice_sending, .spk = spdr_c2_voice_spk };
	pcm.shape = board.radio->spdr_mic;	// (always the same)
	ambeVoiceSetPcm(&pcm);
}

static void c2_task(void *arg)
{
	(void)arg;
	uint32_t slept = hal_millis();	// the last time this task did not want the processor
	for (;;) {
		if (ulTaskNotifyTake(pdTRUE, 0) == 0) {
			(void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
			slept = hal_millis();
		}
		while (spdr_c2_voice_work()) {
			uint32_t rest = spdr_c2_rest_ms(hal_millis() - slept);
			if (rest != 0) {
				hal_delay_ms(rest);
				slept = hal_millis();
			}
		}
	}
}

#if CONFIG_DEBUGLINK
// The time the coder task itself has run, for the debug link's spdr section. The kernel says when the task
// gets and loses the processor (platform FreeRTOSConfig.h traceTASK_SWITCHED_IN and _OUT, interrupts off). A platform
// without that hook gives the time on the clock
void *volatile c2_time_task;
static uint32_t c2_ran_us, c2_since_us;

void c2_time_switch(int in)
{
	uint32_t now = hal_micros();
	if (in) {
		c2_since_us = now;
	} else {
		c2_ran_us += now - c2_since_us;
	}
}

static uint32_t c2_run_us(void)	// the coder task only
{
	taskENTER_CRITICAL();
	uint32_t us = c2_ran_us + (hal_micros() - c2_since_us);
	taskEXIT_CRITICAL();
	return us;
}
#endif
#endif

static void startup_task(void *arg)
{
	(void)arg;
	board_init();
	board.display->init();
#if !(CONFIG_S6_HOME && CONFIG_S6_KEYS)
	board.display->set_backlight(100);
	ui_boot_splash();		// the backlight would show a blank panel until the UI task starts, seconds on some radios
#endif
#if CONFIG_S6_CODEPLUG && CONFIG_S6_HOME && CONFIG_S6_KEYS && CONFIG_HOSTLINK && CONFIG_CPS_OPENFW
	// S6: Wipe Radio (app/s6_wipe.h), before any setting, codeplug or key is read. It comes back only on a radio that
	// was not wiped; else it wipes, or stays locked for the CPS, and restarts
	s6_wipe_boot();
#endif
	board.input->init();
	storage_init();			// finishes a codeplug sector rewrite a power cut interrupted
	bool written = false;		// a commit below wrote a new codeplug
#if CONFIG_CPS_FAST
	written = cps_fast_resume();	// and a fast codeplug protocol commit (docs/spec/cps-fast.md 7)
#endif
#if CONFIG_TFTP
	written = tftp_codeplug_resume() || written;	// and a TFTP codeplug write's commit (before the codeplug is read)
#endif
	settings_init();
	settings_t *cp = settings_begin();
	if (written) {
		cp->cp_flags &= (uint8_t)~SETTINGS_CP_ACCEPTED;	// "Use anyway" was for the codeplug replaced
	}
	codeplug_accept((cp->cp_flags & SETTINGS_CP_ACCEPTED) != 0);
	board_rx_ext_set((cp->cp_flags & SETTINGS_CP_RX_EXT) != 0);	// before the radio core checks the stored VFO against the bands
	settings_end(hal_millis());
	codeplug_init();
#if CONFIG_S6_HOME && CONFIG_S6_KEYS
	// S6: the brand screen once, with all its lines: they come from the codeplug, so it is drawn here and the light
	// goes on with it (the UV390 reads its settings and codeplug before its screen too)
	ui_boot_splash();
	board.display->set_backlight(100);
	s6_lh_radio_init();		// Last Heard as it was saved (app/s6_lastheard_radio.h)
	s6_wmm_load();			// the magnetic model, checked (position/s6_wmm.h)
#endif
	// Channels saved under the radio's former power levels (board_t.power_legacy), then the new count saved at once: a
	// second pass would read levels chosen since as former ones. A pass that failed keeps the old count for a rerun
	codeplug_migrate_t mig = codeplug_power_migrate(settings_power_levels_loaded());
	if (mig == CODEPLUG_MIGRATE_FAILED) {
		settings_power_levels_keep_loaded();
	} else if (mig == CODEPLUG_MIGRATE_DONE && !settings_flush()) {
		// The record stays dirty, so the periodic save retries the new count. Until it lands, a start reruns the
		// migration, which leaves the bytes this pass wrote as they are
	}
#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
	radio_aes_boot();	// before the radio core starts: PTT on a channel with a key never waits
#endif
#if CONFIG_SPDR
	radio_spdr_boot();	// the same for the SPDR call counter's next block (its own two places in the data flash)
	// The voice coder, before the radio core can start a call. No task (no memory for its stack): no coder is set,
	// every over is silence and nothing plays (spdr_voice.h)
	if (xTaskCreate(c2_task, "c2", C2_TASK_STACK, NULL, C2_TASK_PRIORITY, &c2_handle) == pdPASS) {
#if CONFIG_DEBUGLINK
		c2_time_task = c2_handle;
		spdr_c2_voice_init(c2_wake, c2_stream, c2_run_us, hal_micros);
#else
		spdr_c2_voice_init(c2_wake, c2_stream, NULL, NULL);
#endif
	}
#endif
	board.radio->init();
	radio_core_start();
	input_start();
	ui_start();
#if CONFIG_HOSTLINK
	// The two fields read in place: a settings copy here would stay on this task's stack under the radio core's
	// set-up above, its deepest path (stack-check.md)
	const settings_t *st = settings_begin();
	bool hotspot_allowed = st->hotspot_allowed != 0;
	uint8_t net_flags = st->net_flags;
	settings_end(hal_millis());	// nothing changed: nothing to save
	hostlink_set_hotspot_allowed(hotspot_allowed);
#if CONFIG_TFTP
	tftp_codeplug_allow_write((net_flags & SETTINGS_NET_TFTP_NO_WRITE) == 0);
#else
	(void)net_flags;
#endif
#if CONFIG_CPS_OPENFW
	cps_openfw_start();		// registers the CPS handler with the host link
#endif
#if CONFIG_S6_CODEPLUG && (CONFIG_DEBUGLINK || CONFIG_STUB_ENTRY)
	// S6: no debug link command until the PIN is in (the CPS's own protocol answers, as on the UV390)
	dl_gate_set(radio_s6_held);
#endif
	hostlink_start();
#endif	// after the settings: the host link personality depends on them

	for (;;) {
		hal_delay_ms(HOUSEKEEPING_MS);
		settings_poll(hal_millis());	// saves here, so no other task waits for the flash
		storage_job_poll();		// and the codeplug writes the UI asks for (save to channel, factory reset)
#if CONFIG_DMR_AES && CONFIG_S6_CODEPLUG
		radio_aes_housekeeping();	// S6: the DMR AES start numbers' next block, asked for between overs
#endif
#if CONFIG_SPDR
		radio_spdr_housekeeping();	// S6: the SPDR call counter's next block, asked for between overs
#endif
		accept_sync();
#if CONFIG_S6_HOME && CONFIG_S6_KEYS
		bool knob_off = !board.power->switch_on() && s6_power_down();
		if (!knob_off && radio_power_off_wanted()) {
			// S6: a flat battery (the UV390's lowBatteryGoodbye): a transmission ends, "LOW BATTERY !!!" with the
			// light on and the low battery tone for 2 s, then off
			ui_s6_low_battery();
			s6_power_off_stop();
			bool told = false;
			input_inject_wake();
			for (uint32_t t = 0; t < S6_LOW_BATTERY_MS && board.power->switch_on(); t += HOUSEKEEPING_MS) {
				if (!told && t >= S6_LOW_BATTERY_TONE_MS && !radio_power_off_busy()) {
					radio_req_beep(BEEP_BATTERY_LOW);	// the transmitter is off
					told = true;
				}
				hal_delay_ms(HOUSEKEEPING_MS);
			}
		}
#else
		bool knob_off = !board.power->switch_on();
#endif
		if (knob_off || radio_power_off_wanted()) {
			power_off(true);	// the knob, or the radio core after a long critical battery (battery_off_s)
		} else if (ui_app_power_off_due()) {
			power_off(false);	// Settings > Power saving > Auto power off
		}
	}
}

void app_start(void)
{
#if CONFIG_CRASH_LOG
	crash_init();			// the record of a crash before this start, before anything can crash again
#endif
	xTaskCreate(startup_task, "start", START_TASK_STACK, NULL, START_TASK_PRIORITY, NULL);
}
