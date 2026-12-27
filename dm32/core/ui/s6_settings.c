// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the settings record as values (s6_settings.h)
#include "config.h"
#if CONFIG_S6_HOME && CONFIG_S6_TONES
#include <string.h>
#include "ui/s6_settings.h"

// The UV390's beepOptions bits (its settings.h)
#define BEEP_TX_START		0x01u
#define BEEP_TX_STOP		0x02u
#define BEEP_RX_CARRIER		0x04u
#define BEEP_RX_TALKER		0x08u
#define BEEP_RX_TALKER_BEGIN	0x10u

bool s6_settings_bit(const uint8_t *rec, uint8_t n)
{
	return (rec[S6_REC_BITS + n / 8u] >> (n % 8u) & 1u) != 0;
}

void s6_settings_set_bit(uint8_t *rec, uint8_t n, bool on)
{
	uint8_t *p = &rec[S6_REC_BITS + n / 8u], m = (uint8_t)(1u << (n % 8u));

	*p = (uint8_t)(on ? *p | m : *p & ~m);
}

void s6_settings_default_rec(uint8_t rec[S6_SETTINGS_LEN])
{
	memset(rec, 0, S6_SETTINGS_LEN);
	rec[0] = 0x81;
	rec[1] = 0x47;
	rec[7] = 0x7F;			// the UV390's "no place" (SETTINGS_UNITIALISED_LOCATION_LAT), not read here
	rec[12] = 64;			// SETTINGS_TIMEZONE_UTC, not read here (0 is no time zone the CPS knows)
	rec[S6_REC_BEEPS] = BEEP_TX_START | BEEP_TX_STOP;
	rec[S6_REC_TOT_BEEP] = 2;
	rec[S6_REC_BEEP_VOLUME] = 4;
	rec[S6_REC_MIC_DMR] = 5;	// SETTINGS_DMR_MIC_ZERO: 0 dB
	rec[S6_REC_MIC_FM] = 4;		// SETTINGS_FM_MIC_ZERO, not read here
	rec[S6_REC_DAY] = rec[S6_REC_NIGHT] = 100;
	rec[S6_REC_ECO] = 1;
	rec[S6_REC_KEY_LONG] = 5;
	rec[S6_REC_KEY_REPEAT] = 3;
	// What the radio core reads (codeplug_s6_filters, s6_options_load): 0 there would, with the menu's first save,
	// switch the CC and TS filters off, let any signal open the squelch, take 0.5 V off the
	// battery reading and hold no time slot. The scan delay and the squelch levels the DM32 does not read: the
	// UV390's values, for the CPS that reads the record
	rec[S6_REC_CC_TS] = 3;		// DMR_CCTS_FILTER_CC_TS
	rec[S6_REC_PRIVATE] = 0;	// Off
	rec[S6_REC_ANALOG] = 1;		// ANALOG_FILTER_CSS
	rec[S6_REC_BATTERY] = 0x75;	// (0x05) + (0x07 << 4): no correction
	rec[S6_REC_SCAN_DELAY] = 5;
	rec[S6_REC_CAPTURE] = 10;
	rec[S6_REC_SQUELCH] = rec[S6_REC_SQUELCH + 1] = rec[S6_REC_SQUELCH + 2] = 10;
}

static uint8_t pct(uint8_t v)
{
	return v > 100u ? 100u : v;
}

void s6_settings_decode(const uint8_t rec[S6_SETTINGS_LEN], s6_settings_t *out)
{
	uint8_t beeps;

	memset(out, 0, sizeof(*out));
	out->night = s6_settings_bit(rec, S6_BIT_NIGHT_SET) && s6_settings_bit(rec, S6_BIT_NIGHT);
	out->inverted = s6_settings_bit(rec, S6_BIT_INVERTED);
	out->bright[0] = pct(rec[S6_REC_DAY]);
	out->bright[1] = pct(rec[S6_REC_NIGHT]);
	out->bright_off = pct(rec[S6_REC_OFF]);
	out->light_s = rec[S6_REC_LIGHT];
	// 1 and 2 were Squelch and Manual (gone): Auto, as every other value
	out->light_mode = rec[S6_REC_LIGHT_MODE] == 3u || rec[S6_REC_LIGHT_MODE] == 4u ? rec[S6_REC_LIGHT_MODE] : 0;
	out->auto_lock = rec[S6_REC_LOCK] > 30u ? 30u : rec[S6_REC_LOCK];
	out->eco = rec[S6_REC_ECO] != 0 ? 1 : 0;	// what was Low, Med or High is On
	out->gps = (uint8_t)(rec[S6_REC_GPS] & 0x0Fu);
	out->mic_dmr_db = (int8_t)(((int)(rec[S6_REC_MIC_DMR] > 15u ? 15u : rec[S6_REC_MIC_DMR]) - 5) * 3);
	out->apo = rec[S6_REC_APO];
	out->apo_rf = s6_settings_bit(rec, S6_BIT_APO_RF);
	out->leds_off = s6_settings_bit(rec, S6_BIT_LEDS_OFF);
	out->knob_free = s6_settings_bit(rec, S6_BIT_KNOB_FREE);
	out->ptt_latch = s6_settings_bit(rec, S6_BIT_PTT_LATCH);
	out->private_calls = rec[S6_REC_PRIVATE] > 2u ? 0 : rec[S6_REC_PRIVATE];
	out->contact_order = rec[S6_REC_CONTACT_ORDER] > 3u ? 0 : rec[S6_REC_CONTACT_ORDER];
	out->key_long = rec[S6_REC_KEY_LONG];
	out->key_repeat = rec[S6_REC_KEY_REPEAT];
	out->volume_hidden = s6_settings_bit(rec, S6_BIT_VOLUME_HIDDEN);
	out->volume_mono = s6_settings_bit(rec, S6_BIT_VOLUME_MONO);
	beeps = rec[S6_REC_BEEPS];
	out->sound.key_beep = !s6_settings_bit(rec, S6_BIT_KEY_BEEP_OFF);
	out->sound.volume = rec[S6_REC_BEEP_VOLUME] > S6_SOUND_VOLUME_MAX ? S6_SOUND_VOLUME_MAX : rec[S6_REC_BEEP_VOLUME];
	out->sound.tot_beep_s = (uint8_t)(rec[S6_REC_TOT_BEEP] > 51u ? 255u : rec[S6_REC_TOT_BEEP] * 5u);
	out->sound.tx_start = (beeps & BEEP_TX_START) != 0;
	out->sound.tx_stop = (beeps & BEEP_TX_STOP) != 0;
	out->sound.rx_carrier = (beeps & BEEP_RX_CARRIER) != 0;
	out->sound.rx_talker = (beeps & BEEP_RX_TALKER) != 0;
	out->sound.talker_begin = (beeps & BEEP_RX_TALKER_BEGIN) != 0;
}
#endif
