// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the home screens in the app (CONFIG_S6_HOME with CONFIG_S6_KEYS): what the radio does as an s6_home_view_t, and the
// commands of s6_keys.h carried out. The menus are still RadioFoundry's
#ifndef UI_S6_H
#define UI_S6_H

#include <stdbool.h>
#include "hal_input.h"
#include "app/s6_version.h"
#include "radio/radio.h"
#include "ui/s6_home.h"
#include "ui/ui_screens.h"

void ui_s6_draw(const radio_view_t *v, const ui_state_t *s);
// Last Heard (ui_s6_heard.c). Feed: every pass, from what the radio core shows. The screens lie over everything else
// while open; key and draw say whether they took it; tick: true when they must be drawn again
void ui_s6_heard_feed(const radio_view_t *v, uint32_t now_ms);
void ui_s6_heard_open(void);
void ui_s6_heard_close(void);
bool ui_s6_heard_is_open(void);
// The caller's name in the CPS's Contact Display Order into out. False: no name anywhere, and out is the ID
bool ui_s6_caller(uint32_t id, const char *alias, char out[S6_NAME_MAX + 1]);
bool ui_s6_heard_key(const input_event_t *ev);
bool ui_s6_heard_tick(uint32_t now_ms);
bool ui_s6_heard_draw(void);
void ui_s6_heard_let_go(void);	// the radio sends: Menu held on "Clear List?" counts no more
// Location Info (ui_s6_location.c), over the menu
void ui_s6_location_open(void);
void ui_s6_location_page(uint8_t n);	// 0 or 1
void ui_s6_location_close(void);
bool ui_s6_location_is_open(void);
bool ui_s6_location_key(const radio_view_t *v, const input_event_t *ev);
bool ui_s6_location_tick(uint32_t now_ms);
bool ui_s6_location_draw(void);
// The contact list (ui_s6_contacts.c): from Contact Setup, over the menu, to look at only; _quick: from Side Button 2 + #
// on the VFO screen, one call type at a time, Menu chooses who the VFO calls
void ui_s6_contacts_open(void);
void ui_s6_contacts_quick(void);
void ui_s6_contacts_close(void);
bool ui_s6_contacts_is_open(void);
bool ui_s6_contacts_key(const radio_view_t *v, const input_event_t *ev);
bool ui_s6_contacts_draw(void);
void ui_s6_contacts_init(void);
bool ui_s6_contacts_on_first(void);	// the mark is on the first line
// A menu, a list, a page or a box is up: Auto Lock's time does not run
bool ui_s6_no_auto_lock(void);
// The Quick Keys (ui_s6_quick.c): a side button with a digit. The menu numbers are the UV390's (its MENU_SCREENS)
enum { S6_QK_ZONE = 1, S6_QK_LOCATION, S6_QK_CONTACTS, S6_QK_CONTACTS_QUICK /* gone: as empty */, S6_QK_HEARD = 7 };
void ui_s6_quick_init(void);
// On the home screen. Use: false, refused (the error tone). Clear: false, not possible now
bool ui_s6_quick_use(const radio_view_t *v, uint8_t key);
bool ui_s6_quick_clear(uint8_t key);
// In a list: puts entry on the digit, with its tone; menu 0: entry is a contact's number. False: not such a key
bool ui_s6_quick_key(const input_event_t *ev, uint8_t menu, uint16_t entry);
bool ui_s6_quick_held(const input_event_t *ev);	// a digit held with a side button in a menu: refused, true
bool ui_s6_quick_failed(void);	// once true after a write that failed: "Not saved"
void ui_s6_quick_tick(void);	// every UI pass: a write that waits for the storage job
void ui_s6_quick_drop(void);	// the CPS wrote the codeplug: such a write is dropped
bool ui_s6_quick_unsaved(void);	// such a write is still to come, or in the storage job
// The radio's one menu (ui_s6_menu.c; the pages and the rules are in s6_menu.h). It lies over everything else while
// open, under Last Heard; key and draw say whether they took it
void ui_s6_menu_open(const radio_view_t *v);
void ui_s6_menu_close(void);
void ui_s6_menu_zones(const radio_view_t *v);	// the zone list on its own: Back goes home
// The menu is left without a key (Auto Lock ran out): its changes are saved first
void ui_s6_menu_leave(const radio_view_t *v);
bool ui_s6_menu_on_first(void);	// the menu is open with the mark on a page's first line
bool ui_s6_menu_is_open(void);
bool ui_s6_menu_key(const radio_view_t *v, const input_event_t *ev);
bool ui_s6_menu_draw(void);
bool ui_s6_menu_tick(uint32_t now_ms);	// "Wipe Radio?": its countdown; saves that wait for the storage job; true: draw
void ui_s6_menu_let_go(void);	// the radio sends: Green held for "Wipe Radio?" counts no more
// The over is over: VFO Setup shows what the radio has (a key pressed as the over began was refused by the radio core)
void ui_s6_menu_after_tx(const radio_view_t *v);
bool ui_s6_menu_failed(void);	// once true after a save that failed: "Not saved"
// The S6 settings record of the codeplug in force (ui_s6_menu.c, ui/s6_settings.h). ui_s6_settings_load: every UI
// pass; true once after power-on and after each codeplug write, when the record was read again and put in force (not
// while the menu is open: it works on the record). Without a record: the UV390's defaults
struct s6_settings;
void ui_s6_settings_init(void);
void ui_s6_settings_colors(void);
bool ui_s6_settings_load(void);
void ui_s6_settings_drop(void);	// the CPS wrote the codeplug: the menu closes, a save that waits is dropped
// Channel n's record, written as soon as the storage job is free. False: another channel's still waits
bool ui_s6_channel_write(uint16_t n, const channel_t *c);
// Channel n without Zone Skip: its record is read when the job is free, with what was written before in it. False: as above
bool ui_s6_channel_unskip(uint16_t n);
bool ui_s6_channel_waits(void);	// posts what can be posted; true: a channel still waits
void ui_s6_steps_into(uint16_t n, channel_t *c);	// a TX Power step on channel n that may not be in the flash yet
void ui_s6_menu_save(void);	// the settings an open menu changed, with the menu left open
bool ui_s6_menu_unsaved(void);	// a setting or a channel is still to be written, or in the storage job
// Something waits to be saved or is being saved: the switch-off gives it time (app/s6_power.h). Not in a CPS session,
// where nothing is written
bool ui_s6_saves_wait(void);
const struct s6_settings *ui_s6_settings(void);
// The display's level now, percent: Day Bright or Nite Bright by the Display Mode
uint8_t ui_s6_brightness(void);
// The light (ui_s6_display.c), every UI pass: the level now, pct when lit. key_idle_ms: since the last key
uint8_t ui_s6_light(const radio_view_t *v, uint8_t pct, uint32_t now_ms, uint32_t key_idle_ms);
void ui_s6_light_on(uint32_t now_ms);	// a note or a screen that came up lights it
void ui_s6_light_switch(uint32_t now_ms);	// the button function Backlight: on or off, in every mode
// A key event lights the display (ui_s6.c): not the knob and PTT with Backlight Mode Buttons, nor a button's own press
// that is there for Backlight
bool ui_s6_light_key(const input_event_t *ev);
void ui_s6_display_init(void);
// Day / Night chosen with the side button and Back: in force with that mode's brightness, and kept in the record. _day:
// Back held, no choice any more, so Day. _mode: the side button's function Display Mode: the other one, kept
void ui_s6_settings_night(bool night);
void ui_s6_settings_day(void);
void ui_s6_settings_mode(void);
// Scan on / off as the user set it, into the settings record (the UV390's "scan on at power-on" bit, which it sets
// and clears with every Scan on / off). False: the menu has the record now, ask again
bool ui_s6_settings_scan(bool on);
// GPS on or off, in force and into the settings record at once
void ui_s6_settings_gps(bool on);
// The VFO scan's limits in the settings record, in Hz (0: none set)
void ui_s6_settings_vfo_limits(uint8_t vfo, uint32_t *lo, uint32_t *hi);
void ui_s6_settings_vfo_limits_set(uint8_t vfo, uint32_t lo, uint32_t hi);
// About: the brand screen until Menu or Back, no tone
void ui_s6_about_open(void);
// Scan on or off, on the VFO screen the VFO's own scan between its limits
bool ui_s6_scan_set(const radio_view_t *v, bool on);
// A tone the UV390 plays in place of the key's own (its nextKeyBeepMelody: a list's first line, "List empty"): as the
// key's tone it is silent with Key Beep Off. A tone asked from the radio core directly sounds with Key Beep Off too
// A key that does nothing on the screen open: the error tone once, and none at its release
void ui_s6_dead_key(const input_event_t *ev);
void ui_s6_tone(uint8_t b);	// a tone for this key event, whatever Key Beep says
void ui_s6_key_tone(uint8_t b);
// The tone of a key in a list: the first line's (800 Hz) when the mark is on it, else the key's
void ui_s6_list_tone(bool first);
// The codeplug's three location settings (Units, Bearing, Coordinate Format), read once a codeplug
void ui_s6_location_settings(bool *metric, uint8_t *bearing, uint8_t *coord);
// The bearing to show by the Bearing setting, and its letter (the UI task)
char ui_s6_bearing(uint8_t ref, double lat, double lon, int true_bearing, int *shown);
// The distance and bearing from this radio's live GPS fix to a place, "12.4 km  47\xB0T NE", into out (32 bytes).
// False: no live fix or no receiver, and out is S6_NO_DISTANCE
#define S6_NO_DISTANCE	"---  ---"
bool ui_s6_distance_line(int32_t lat_e7, int32_t lon_e7, char out[32]);
// A key other than PTT. home: the home screen is up. False: not ours, the menus take it
bool ui_s6_key(const radio_view_t *v, const input_event_t *ev, bool home);
// PTT went down on a radio whose lock keeps PTT too: the lock card comes up
void ui_s6_ptt_locked(void);
// Every UI pass: the hold that unlocks, notes that go. True: draw again
bool ui_s6_tick(const radio_view_t *v, uint32_t now_ms);

// The S6 firmware version (S6_FIRMWARE_VERSION, app/s6_version.h): on the brand screen as "Firmware <version> <type>";
// for the CPS it is "S6-" + this text

// Power-on: the brand screen for 3 s with the power-on tone half a second in, then the codeplug's Welcome
// Text for 1.5 s if it has one; any key ends them, and stops the tone if it plays (the UV390's uiSplashScreen.c).
// ui_s6_boot_early: the brand screen drawn, whole, by the start-up task once the codeplug is read (the UV390 reads its
// codeplug before its screen too). ui_s6_boot_start: from the UI task: its time and the keys start
void ui_s6_boot_early(void);
void ui_s6_boot_start(void);
// A power-on screen, "Powering Down" or "LOW BATTERY !!!" is up, which takes the whole display. ui_s6_screen_key:
// true, the key ends there. ui_s6_screen_draw: true, it is drawn
bool ui_s6_screen_key(const input_event_t *ev);
bool ui_s6_screen_draw(void);
// "Powering Down" or "LOW BATTERY !!!" is up: a PTT press is not handed to the radio (the UV390's applicationMain.c,
// PTT with UI_POWER_OFF up)
bool ui_s6_ptt_blocked(void);
// The volume knob's level, 0..S6_VOLUME_MAX (ui/s6_home.h), below 0 while it is not read. A change shows the volume
// indicator for one second, over any screen but the two above; the first level after power-on only says where the knob is
void ui_s6_volume(int8_t level);
// After a screen that is not the home screen was drawn: the indicator over it
void ui_s6_volume_draw(void);
// Auto Power Off (the UV390's apoTick): the settings record's time without use. Use is any key, button or turn of the
// channel knob, Scan on, a transmission, a CPS session, and with the record's "with RF" bit a call that is heard. In
// the last minute the note "Auto Off" with its tone; use then takes it away. Every UI pass; last_key_ms: when the
// last key came. True: the time is over, switch off (no PTT press is taken from then on)
bool ui_s6_apo(const radio_view_t *v, uint32_t now_ms, uint32_t last_key_ms);
// The switch-off did not happen (the power switch holds the supply): the time starts again
void ui_s6_apo_again(uint32_t now_ms);
// After any screen was drawn: the note over it
void ui_s6_note_over(void);
// The power switch went off (the housekeeping task, every pass until the answer is not S6_OFF_WAIT): "Powering Down"
// for half a second, no tone, a tone that plays stops, PTT presses are not taken. S6_OFF_CANCEL: the switch is on
// again and the battery reads above S6_OFF_CANCEL_MV, carry on. S6_OFF_GO: save and switch off
typedef enum { S6_OFF_WAIT, S6_OFF_CANCEL, S6_OFF_GO } s6_off_t;
s6_off_t ui_s6_power_down(bool switch_on, uint32_t now_ms);
// The UV390 takes the switch back only above 6.2 V (uiPowerOff.c, CUTOFF_VOLTAGE_LOWER_HYST). The DM-32 has the same
// two-cell battery, and 6.2 V is the lower low-battery level its own firmware uses (hardware-dm32.md 3.7)
#define S6_OFF_CANCEL_MV	6200u
// The battery is flat and the radio switches off now (the housekeeping task, once): "LOW BATTERY !!!" to the end, a
// tone that plays stops, no key and no PTT press does anything (the UV390's batteryAndPowerManagement.c)
void ui_s6_low_battery(void);
bool ui_s6_flat(void);	// it is up: the light is on whatever the Backlight Mode
// Auto Lock locked the keys (ui_app_tick): "Auto Lock" for a second
void ui_s6_auto_locked(void);
// The state of all of these as at power-on
void ui_s6_init(void);

// What ui_app.c does for it
void ui_s6_lock(bool on);
void ui_s6_vfo_key(void);
bool ui_s6_entry_digit(char d);	// false: not taken, no band can go on with it
bool ui_s6_entry_commit(void);	// false: not tuned, too few digits or not in a band
void ui_s6_entry_back(void);
void ui_s6_entry_cancel(void);
void ui_s6_light_for_call(const radio_view_t *v);	// ... for what a received call opens
void ui_s6_wake(void);		// the backlight on, as for a key
void ui_s6_ptt_sync(void);	// PTT presses kept from the radio or not, after ui_s6_ptt_blocked changed

// A Wipe Radio screen ("Wiping" + "12%", "NO CODEPLUG", "Finishing Write" + "Please wait") from the start-up task,
// while no UI task runs (app/s6_wipe_boot.c). line2 NULL: one line
void ui_s6_wipe_screen(const char *line1, const char *line2);

#endif
