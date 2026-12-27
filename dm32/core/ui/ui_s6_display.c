// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: the display's light, by the settings record. Backlight Mode:
 *   Auto      a key, a note, a call that starts or a new caller lights it; the Light Time then runs, during the call too;
 *   Buttons   only the keys, the side buttons and notes light it: not the knob, PTT or a call;
 *   None      dark, but for the button below.
 * An over sent holds it on (Auto), and so do a call on P1 and its cooldown bar while the zone scan runs. "Off" is the
 * Timeout Brt level.
 * A button with the function Backlight switches it over in every mode: on, and the Light Time runs; off, until the next
 * thing that lights it. With None it stays as the button left it.
 */
#include "config.h"
#if CONFIG_S6_HOME && CONFIG_S6_KEYS
#include "ui/s6_settings.h"
#include "ui/ui_s6.h"

enum { LIGHT_AUTO, LIGHT_BUTTONS = 3, LIGHT_NONE };

static uint32_t lit_at, dark_at, caller;
static bool in_call, sent;
static bool dark;		// switched off with the button
static bool by_button;		// None: switched on with the button
static bool lit;		// as it is now

void ui_s6_display_init(void)
{
	in_call = sent = dark = by_button = lit = false;
	caller = 0;
	lit_at = 0;
}

void ui_s6_light_on(uint32_t now_ms)
{
	lit_at = now_ms;
	dark = false;
}

// The light for something a received call opens (the private call box): as for the call itself, so dark while the zone
// scan is stopped on a channel that is not P1, and not with Buttons (the UV390's displayLightForCall)
void ui_s6_light_for_call(const radio_view_t *v)
{
	if (radio_view_wakes(v) && ui_s6_settings()->light_mode != LIGHT_BUTTONS)
		ui_s6_wake();
}

void ui_s6_light_switch(uint32_t now_ms)
{
	if (ui_s6_settings()->light_mode == LIGHT_NONE) {
		by_button = !by_button;
	} else if (lit) {
		dark = true;
		dark_at = now_ms;
	} else {
		ui_s6_light_on(now_ms);
	}
}

uint8_t ui_s6_light(const radio_view_t *v, uint8_t pct, uint32_t now_ms, uint32_t key_idle_ms)
{
	const s6_settings_t *s = ui_s6_settings();
	uint8_t off = s->bright_off < pct ? s->bright_off : pct;
	uint32_t idle, who = v->ch.mode == RADIO_MODE_DMR ? v->dmr.call.src : 0;
	bool call = radio_view_wakes(v), sends = v->state == RS_TX || v->state == RS_TX_DENIED, hold = false;

	if (ui_s6_flat())
		return pct;		// "LOW BATTERY" is seen in every mode
	if (s->light_mode == LIGHT_NONE)
		return by_button ? pct : 0;
	by_button = false;
#if CONFIG_S6_SCAN
	if (v->s6scan.run && v->s6scan.cool != 0xFFu && v->s6scan.cool_p1)
		hold = call = true;
#endif
	if (s->light_mode != LIGHT_BUTTONS) {
		if ((sends && !sent) || (call && (!in_call || (who != 0 && who != caller))))
			ui_s6_light_on(now_ms);
		else if (sends || hold)
			lit_at = now_ms;
	}
	sent = sends;
	in_call = call;
	caller = who;
	if (dark && now_ms - key_idle_ms - dark_at - 1u < 0x7FFFFFFFu)
		dark = false;		// a key since then
	idle = now_ms - lit_at;
	if (key_idle_ms < idle)
		idle = key_idle_ms;
	lit = !dark && (s->light_s == 0 || idle < s->light_s * 1000u);
	return lit ? pct : off;
}
#endif
