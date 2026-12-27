// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: the settings record of the codeplug (0x604B, 116 bytes, mark 0x4781: the UV390's settingsStruct_t as the S6 CPS
 * writes it) as the values the radio works with. Without a record: the UV390's defaults
 * (its settingsRestoreDefaultSettings). Nothing here asks the radio, so the host test runs it (s6SettingsTest);
 * ui_s6_menu.c reads the record at power-on and after every codeplug write and puts the values in force.
 */
#ifndef S6_SETTINGS_H
#define S6_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>
#include "radio/s6_sound.h"

#define S6_SETTINGS_LEN	116u

// The record's bytes the radio reads (the option bits are 32 bits at byte 36, low byte first)
enum { S6_REC_BEEPS = 13, S6_REC_VFO_LOW = 20, S6_REC_VFO_HIGH = 28 /* the VFO scan's limits, 10 Hz units, A and B */, S6_REC_BITS = 36, S6_REC_TOT_BEEP = 71, S6_REC_BEEP_VOLUME = 72, S6_REC_MIC_DMR = 73, S6_REC_MIC_FM = 74, S6_REC_LIGHT_MODE = 75, S6_REC_LIGHT = 76, S6_REC_DAY = 78,
       S6_REC_NIGHT = 79, S6_REC_OFF = 80, S6_REC_SCAN_DELAY = 85, S6_REC_CAPTURE = 91, S6_REC_CC_TS = 92, S6_REC_ANALOG = 93,
       S6_REC_PRIVATE = 94, S6_REC_CONTACT_ORDER = 95, S6_REC_BATTERY = 101, S6_REC_SQUELCH = 102, S6_REC_ECO = 105, S6_REC_KEY_LONG = 107, S6_REC_APO = 106, S6_REC_KEY_REPEAT = 108, S6_REC_LOCK = 109,
       S6_REC_GPS = 111 };
#define S6_BIT_INVERTED		0u	// Screen Inverted
#define S6_BIT_PTT_LATCH		1u
#define S6_BIT_LEDS_OFF		6u
#define S6_BIT_SCAN_ON		7u	// Scan is on (the UV390's BIT_SCAN_ON_BOOT_ENABLED)
#define S6_BIT_METRIC		8u
#define S6_BIT_VOLUME_HIDDEN	10u
#define S6_BIT_APO_RF		13u	// Auto Power Off "with RF": a call that is heard counts as use
// Bit 15 is not read and left as it is
#define S6_BIT_NIGHT_SET	16u	// Display Mode was chosen by hand; clear: Day
#define S6_BIT_NIGHT		17u	// ... the choice is Night
#define S6_BIT_KEY_BEEP_OFF	18u
#define S6_BIT_VOLUME_MONO	22u
#define S6_BIT_KNOB_FREE		29u

typedef struct s6_settings {
	// Display
	bool night;		// Display Mode, by hand only: Night when it was chosen; no choice made: Day
	bool inverted;		// Screen Inverted: every color its opposite, in Day and in Night
	uint8_t bright[2];	// Day, Night, percent 0-100
	uint8_t bright_off;	// Timeout Brt: the level after the Light Time
	uint8_t light_s;	// Light Time, 0 = the light never goes down
	uint8_t light_mode;	// Backlight Mode: 0 Auto, 3 Buttons, 4 None
	// Radio
	uint8_t auto_lock;	// steps of 30 s, 0 = off, at most 30
	uint8_t eco;		// Batt Saver: 0 Off, 1 On (any other stored byte)
	uint8_t gps;		// 0 Not Detected, 1 Off, 2 On, 3 On with NMEA output
	uint8_t apo;		// Auto Power Off, steps of 30 min, 0 = off
	bool apo_rf;		// ... a call that is heard counts as use
	bool leds_off;
	bool knob_free;		// Channel Knob When Locked: the knob still changes the channel while the keys are locked
	bool ptt_latch;		// PTT Latch: any other key ends a latched over (the radio core does the latch itself)
	uint8_t key_long, key_repeat;	// Key Long Press Time and Key Repeat Time, in 0.1 s
	int8_t mic_dmr_db;	// DMR Mic Gain, 3 dB a step from the record's 5
	uint8_t private_calls;	// Private Calls: 0 Off, 1 On, 2 PTT (the box that asks; with PTT, PTT answers Yes)
	uint8_t contact_order;	// Contact Display Order: 0 contact, database, alias; 1 database, contact, alias;
				// 2 alias, contact, database; 3 alias, database, contact (the UV390's CONTACT_DISPLAY_PRIO)
	// The volume indicator
	bool volume_hidden, volume_mono;
	s6_sound_t sound;
} s6_settings_t;

// The record the UV390 makes when it has none (its settingsRestoreDefaultSettings), the bytes the radio reads: Day,
// 100 % and 100 %, Timeout Brt 0 %, the light never down, no lock, Batt Saver On, GPS not detected, TX Beep Start and
// Stop, Beep Volume 4, TOT Beep 10 s, Key Beep on, LEDs on, the volume indicator shown in color, the long press 0.5 s
// and the repeat 0.3 s. And what the radio core reads from the record (codeplug.c, radio_sm.c s6_options_load): the CC
// and TS filters on, Private Calls Off, the analog filter CTCSS / DCS, no battery correction, the capture time 10 s.
// With them, not read here: the scan delay 5 s and the three squelch levels 10. The record's other bytes are 0
void s6_settings_default_rec(uint8_t rec[S6_SETTINGS_LEN]);
// The record's values. A codeplug without the record: decode s6_settings_default_rec's
void s6_settings_decode(const uint8_t rec[S6_SETTINGS_LEN], s6_settings_t *out);
bool s6_settings_bit(const uint8_t *rec, uint8_t n);
void s6_settings_set_bit(uint8_t *rec, uint8_t n, bool on);

#endif
