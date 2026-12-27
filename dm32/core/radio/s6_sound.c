// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the sound settings (s6_sound.h)
#include "radio/s6_sound.h"

#if CONFIG_S6_TONES

s6_sound_t s6_sound = { .key_beep = true, .volume = 4, .tot_beep_s = 10, .tx_start = true, .tx_stop = true };

bool s6_leds_off;

void s6_sound_default(s6_sound_t *s)
{
	*s = (s6_sound_t){ .key_beep = true, .volume = 4, .tot_beep_s = 10, .tx_start = true, .tx_stop = true };
}

bool s6_sound_on(const s6_sound_t *s, beep_t b, bool no_beep)
{
	if (b == BEEP_BATTERY_LOW || b == BEEP_BATTERY_CRIT || b == BEEP_POWER_ON || b == BEEP_WIPE_FAILED)
		return true;
	if (no_beep)
		return false;
	switch (b) {
	case BEEP_KEY:
	case BEEP_LONG:
		return s->key_beep;
	case BEEP_TX_PERMIT:
	case BEEP_TX_PERMIT_SHORT:
		return s->tx_start;
	case BEEP_TX_END:
		return s->tx_stop;
	case BEEP_TOT_WARN:
		return s->tot_beep_s != 0;	// Key Beep Off does not silence it
	case BEEP_CARRIER_ON:
	case BEEP_CARRIER_OFF:
		return s->rx_carrier;
	case BEEP_CALLER_ON:
		return s->rx_talker && s->talker_begin;
	case BEEP_CALL_END:
		return s->rx_talker;
	default:
		return true;
	}
}

beep_t s6_sound_rx(const s6_sound_t *s, bool fm, bool plays, bool begins)
{
	bool talker = s->rx_talker && (fm ? !s->rx_carrier : plays);

	if (talker && (!begins || s->talker_begin))
		return begins ? BEEP_CALLER_ON : BEEP_CALL_END;
	if (s->rx_carrier)
		return begins ? BEEP_CARRIER_ON : BEEP_CARRIER_OFF;
	return BEEP_NONE;
}

uint16_t s6_talk_permit_ms(uint8_t byte)
{
	static const uint16_t ms[] = { 0, 250, 500, 750, 1000, 1500 };

	return byte < sizeof(ms) / sizeof(ms[0]) ? ms[byte] : 0;
}

bool s6_sound_tot_due(const s6_sound_t *s, uint32_t tot_ms, uint32_t elapsed_ms, uint8_t *given)
{
	// The UV390 counts the seconds left down and beeps at each multiple of 5 of them that is within TOT Beep
	// (uiTxScreen.c): with 5 m, ..., 10, 5 s left, m the most that TOT Beep and a TOT shorter than it allow. Never with the
	// whole time left, never at the end
	uint32_t m = s->tot_beep_s / 5u, most = tot_ms == 0 ? 0 : (tot_ms - 1u) / 5000u;

	if (m > most)
		m = most;
	if (*given >= m || elapsed_ms < tot_ms - (m - *given) * 5000u)
		return false;
	(*given)++;
	return true;
}

// The UV390's note table (its sound.c, freqs[]): note 0 is a rest, 1 to 63 are G#2 to A#7
static const uint16_t note_hz[64] = {
	0, 104, 110, 117, 123, 131, 139, 147, 156, 165, 175, 185, 196, 208, 220, 233,
	247, 262, 277, 294, 311, 330, 349, 370, 392, 415, 440, 466, 494, 523, 554, 587,
	622, 659, 698, 740, 784, 831, 880, 932, 988, 1047, 1109, 1175, 1245, 1319, 1397, 1480,
	1568, 1661, 1760, 1865, 1976, 2093, 2217, 2349, 2489, 2637, 2794, 2960, 3136, 3322, 3520, 3729,
};

uint8_t s6_sound_tune(const uint8_t *melody, uint16_t len, beep_seg_t *out)
{
	uint8_t n = 0;

	for (; n < BEEP_TUNE_MAX && 2u * n + 1u < len && melody[2u * n + 1u] != 0; n++) {
		out[n].hz = note_hz[melody[2u * n] > 63u ? 63u : melody[2u * n]];
		out[n].ms = (uint16_t)(melody[2u * n + 1u] * S6_TUNE_UNIT_MS);
	}
	return n;
}

uint32_t s6_sound_tune_ms(const beep_seg_t *segs, uint8_t n)
{
	uint32_t ms = 0;

	for (uint8_t i = 0; i < n; i++)
		ms += segs[i].ms;
	return ms;
}

#endif
