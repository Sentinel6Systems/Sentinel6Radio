// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// The screen table of the S6 build (CONFIG_S6_HOME with CONFIG_S6_KEYS): Home only. The S6 screens (menu, zone list,
// Last Heard, Contact Setup, Location Info) are drawn over Home by ui_s6.c, and no key reaches RadioFoundry's own
// screens, so ui_menus.c and ui_find.c are not in the image (Makefile). ui_push() of a screen that is not in the table
// does nothing. The functions below are those two files' part for ui_app.c, with nothing to do here
#include "config.h"

#if CONFIG_S6_HOME && CONFIG_S6_KEYS
#include "ui/ui_nav.h"

static const ui_scr_def_t home_screen = {
	.name = "home", .flags = SF_FIELD, .key = ui_home_key, .draw = ui_home_draw,
};

const ui_scr_def_t *const ui_scr[SCR_COUNT] = { [SCR_HOME] = &home_screen };

bool ui_t9_match(const char *text, const char *keys) { (void)text; (void)keys; return false; }
void ui_find_set(const char *q) { (void)q; }
const char *ui_find_query(void) { return ""; }
bool ui_about_busy(void) { return false; }
void ui_crash_reset(void) {}
void ui_crash_tick(uint32_t now_ms) { (void)now_ms; }
void ui_menus_save_failed(void) {}
#if CONFIG_ZONE_EDIT
void ui_menus_resume(void) {}
void ui_menus_codeplug(void) {}
#endif
#if CONFIG_ZONE_WRITE
uint8_t ui_menus_zones_moved(ui_frame_t *stack, uint8_t sp, uint32_t from, uint32_t to)
{
	(void)stack; (void)from; (void)to;
	return sp;
}
#endif
#endif
