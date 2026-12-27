// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: Last Heard on the radio, as the UV390 1.5.0 has it (its functions/s6_lastheard_radio.c). The list logic is
 * s6_lastheard.c (host-tested); here the flash ring, the clock and the hooks.
 *
 * The flash: the ring at hal_flash_map_t.s6_heard_addr, s6_heard_size bytes (DM-32: 0xF10000-0xF1FFFF, 64 KB), slots
 * of 2 KB, one saved list in each in turn. Saved when the list changed: at most once a minute while the radio is idle,
 * and at power-off. Clear List erases the whole ring. Wipe Radio must erase this area too (s6_lh_radio_clear).
 * Never read over the cable (core/cps/cps_openfw.c refuses the area).
 *
 * Tasks: the UI task feeds and reads the list; the housekeeping task writes the flash (a storage job, and the
 * power-off save). The list is changed only under storage_quick_lock.
 *
 * The clock: this radio has no clock that keeps time when it is off. The time is taken from the GPS (date and UTC of
 * a fix) and counted on with the radio's running time; until a fix came this session it is not true, and the list
 * says so ("Heard: time unknown" for callers from before power-on).
 */
#ifndef S6_LASTHEARD_RADIO_H
#define S6_LASTHEARD_RADIO_H

#include "app/s6_lastheard.h"

// Power-on, once the flash works: reads the newest saved list
void s6_lh_radio_init(void);
// A call whose caller the radio decodes; a position that came with it; a call that turned out not decryptable
void s6_lh_radio_heard(uint32_t now_ms, uint32_t id, s6_lh_kind_t kind, bool private_call, const char *name, const char *chan);
void s6_lh_radio_position(uint32_t now_ms, uint32_t id, int32_t lat_e7, int32_t lon_e7);
void s6_lh_radio_drop(uint32_t now_ms, uint32_t id);
// Often (the UI task): the clock, the 30 days, and a save when one is due. idle: nothing is received or sent
void s6_lh_radio_tick(uint32_t now_ms, bool idle);
// Power-off (the housekeeping task): the list into the flash if it changed
void s6_lh_radio_power_off(void);
// Clear List: the list empty now, the whole ring erased by the housekeeping task
void s6_lh_radio_clear(void);
// The list for the screens (the UI task), and the clock's seconds for s6_lh_age
const s6_lh_t *s6_lh_radio_list(void);
uint32_t s6_lh_radio_rtc(uint32_t now_ms);
// The GPS's date (ddmmyy) and UTC (hhmmss) taken at running time at_ms: the clock is true from here
void s6_lh_radio_gps_time(uint32_t now_ms, uint32_t date_ddmmyy, uint32_t utc_hms, uint32_t at_ms);
// The CPS (C 6 7, from the host link's task): the clock for the radio information, UTC seconds, 0 while it is not true;
// and the time the CPS wrote, taken at the next tick: the clock is true from there, as on the UV390 (its usb_com.c).
// Kept in RAM only: this radio has no clock that runs with the power off, so it is lost at power-off
uint32_t s6_lh_radio_clock(uint32_t now_ms);
void s6_lh_radio_clock_set(uint32_t now_ms, uint32_t utc);
// The name kept for a caller, as the UV390 makes it: a contact's name whole; a database entry or a talker alias: its
// first word; nothing usable: the ID. is_name: source is a contact's name
void s6_lh_radio_name(uint32_t id, const char *source, bool is_name, char out[S6_LH_NAME_LEN + 1]);

#endif
