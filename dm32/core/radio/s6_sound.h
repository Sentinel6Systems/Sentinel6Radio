// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the sound settings and which of them turns a tone off. All are set in the CPS only; the
// radio reads them from the settings record at power-on and after a codeplug write (ui/s6_settings.h); with no record
// they are the defaults
#ifndef S6_SOUND_H
#define S6_SOUND_H

#include <stdbool.h>
#include <stdint.h>
#include "radio/beep.h"

typedef struct {
	bool key_beep;		// Key Beep: every key click, the long press clicks too
	uint8_t volume;		// Beep Volume: 0 = 0 dB, each step 6 dB less, 10 = -60 dB
	uint8_t tot_beep_s;	// TOT Beep: 0 = off, else 5, 10, 15 or 20: a beep every 5 s in the last seconds
	bool tx_start, tx_stop;	// TX Beep: Start (the talk permit), Stop (the end of our transmission)
	bool rx_carrier, rx_talker;	// RX Beep
	bool talker_begin;	// Talker Beep: Start and End (off: End only)
} s6_sound_t;

#define S6_SOUND_VOLUME_MAX	10
#define S6_SOUND_POWER_ON	4	// the power-on tone's step, whatever Beep Volume says: -24 dB, its standard

extern s6_sound_t s6_sound;	// in force
// The record's "LEDs" setting, Off: the radio core lights no LED (the UV390's BIT_ALL_LEDS_DISABLED, its Leds.c)
extern bool s6_leds_off;
void s6_sound_default(s6_sound_t *s);
// Whether tone b sounds under these settings on a channel with or without the No Beep flag. Low battery, the
// power-on tone and the error tone of "Wipe Failed" always do: only the volume knob silences them. Key Beep Off silences the key's tones and the TOT warning (the UV390's key tone)
bool s6_sound_on(const s6_sound_t *s, beep_t b, bool no_beep);
// The receive tone for a signal or a caller that begins or ends, BEEP_NONE for none. FM has no caller ID, so there the
// squelch stands in for the talker, and with both settings on only the carrier tones play. On DMR a call that plays has
// the caller's tones, one that doesn't the carrier's
beep_t s6_sound_rx(const s6_sound_t *s, bool fm, bool plays, bool begins);
// Whether a TOT warning is due elapsed_ms into a transmission that ends after tot_ms; *given is the caller's memory
// (0 at the start of the transmission)
// The Talk Permit Delay in ms from its codeplug byte, as the UV390 reads it (its s6_talk_permit.h): 0..5 = 0, 250,
// 500, 750, 1000, 1500 ms; any other byte: 0
uint16_t s6_talk_permit_ms(uint8_t byte);
bool s6_sound_tot_due(const s6_sound_t *s, uint32_t tot_ms, uint32_t elapsed_ms, uint8_t *given);

// The codeplug's boot tune (named block type 2, as the UV390's soundCreateSong reads it): pairs of a note number
// (0 a rest, 1-63; above 63 is 63) and a length in units of 27 ms; a length of 0 ends it; at most 63 notes. Returns the
// notes put into out (BEEP_TUNE_MAX steps). 0: a tune of no length, which is silence
#define S6_TUNE_UNIT_MS	27u
#define S6_TUNE_BYTES	(2u * BEEP_TUNE_MAX)
uint8_t s6_sound_tune(const uint8_t *melody, uint16_t len, beep_seg_t *out);
// How long n steps play, ms
uint32_t s6_sound_tune_ms(const beep_seg_t *segs, uint8_t n);

#endif
