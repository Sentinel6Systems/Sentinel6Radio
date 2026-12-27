// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
//
// The open-firmware CPS engine on the host
// link (cps_openfw.h): replies through hostlink_write, ticks from the host link task while a CPS session lasts, reboot
// through board.system
#include "cps/cps_openfw.h"
#include "hostlink/hostlink.h"
#include "board.h"
#include "crash/crash.h"
#include "hal_time.h"
#if CONFIG_S6_CODEPLUG
#include <stddef.h>
#include "radio/radio_sm.h"
#include "ui/s6_home.h"
#include "ui/ui_svc.h"
#endif
#include "debuglink/dlog.h"
#if CONFIG_S6_CODEPLUG && CONFIG_S6_HOME && CONFIG_S6_KEYS
#include "app/s6_lastheard_radio.h"
#endif

#define REBOOT_DELAY_MS		500	// the reply drains, the PC closes the port (open-firmware-cps.md 2.3)

static void port_write(const uint8_t *buf, size_t len)
{
	hostlink_write(buf, len);
}

static void port_reboot(bool save)
{
	dlog("cps: %s", save ? "save and reboot" : "reboot");
	hal_delay_ms(REBOOT_DELAY_MS);
	(void)crash_reboot(board.system, HAL_REBOOT_NORMAL, CRASH_WHY_CPS);
}

#if CONFIG_S6_CODEPLUG && CONFIG_S6_HOME && CONFIG_S6_KEYS
// S6: the radio's clock is Last Heard's (app/s6_lastheard_radio.h)
static uint32_t port_clock(void)
{
	return s6_lh_radio_clock(hal_millis());
}

static void port_clock_set(uint32_t utc)
{
	s6_lh_radio_clock_set(hal_millis(), utc);
}

static void put(uint8_t *p, uint32_t v, int n)
{
	for (int i = 0; i < n; i++) {
		p[i] = (uint8_t)(v >> (8 * i));
	}
}

// The battery report ('C' 0xC0): the converter here has 10 bits
static bool port_battery(uint8_t *o)
{
	static radio_view_t v;	// too large for this task's stack
	uint16_t raw = board.power->battery_raw != NULL ? board.power->battery_raw() : 0;

	radio_get_view(&v);
	put(&o[0], raw, 2);
	put(&o[2], v.battery_mv, 2);
	put(&o[4], v.battery_mv, 2);
	o[6] = v.battery_pct;
	o[7] = (uint8_t)((v.s6_batt_cal + 5) & 0x0F);
	o[8] = v.state == RS_TX;
	o[9] = v.s6_low_level;
	put(&o[10], hal_millis(), 4);
	put(&o[14], (v.battery_mv + 50u) / 100u, 2);
	return v.battery_mv != 0;
}

static const cps_io_t io = { .write = port_write, .reboot = port_reboot, .clock = port_clock, .clock_set = port_clock_set,
			     .battery = port_battery };
#else
static const cps_io_t io = { .write = port_write, .reboot = port_reboot };
#endif

static void handler(const uint8_t *buf, size_t len, uint32_t now_ms)
{
	cps_feed(buf, len, now_ms);
}

static uint32_t answered(void)
{
	cps_stats_t s;

	cps_get_stats(&s);
	return s.requests - s.refused;
}

#if CONFIG_S6_CODEPLUG
static bool port_tx_blocked(void)
{
	return cps_session_open();
}

// The UI's side of the session (ui/ui_svc.h): its copy of the CPS's lines has the engine's form
_Static_assert(sizeof(s6_cps_line_t) == sizeof(cps_line_t) && offsetof(s6_cps_line_t, text) == offsetof(cps_line_t, text),
	       "s6_cps_line_t");

bool ui_svc_cps_session(void)
{
	return cps_session_open();
}

uint8_t ui_svc_cps_screen(void *out, uint8_t *count)
{
	return cps_screen(out, count);
}
#endif

void cps_openfw_start(void)
{
	cps_init(&io);
#if CONFIG_S6_CODEPLUG
	radio_sm_set_tx_block(port_tx_blocked);
#endif
	hostlink_set_cps_handler(handler, cps_mid_request, cps_request_start, answered);
}
