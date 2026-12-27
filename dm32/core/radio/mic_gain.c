// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Microphone gain (mic_gain.h; docs/spec/radio-features.md 3.6)
#include "radio/mic_gain.h"
#include "dsp/miclimit.h"
#if CONFIG_DMR
#include "dmr/ambe/ambeVoice.h"
#endif
#if CONFIG_P25 && CONFIG_IMBE
#include "p25/p25Voice.h"
#endif

static volatile uint8_t mic_step = MIC_GAIN_UNITY;
#if CONFIG_S6_CODEPLUG
static volatile int8_t s6_db;

void radio_set_mic_gain_s6(int8_t db)
{
	s6_db = db;
	radio_set_mic_gain(mic_step);
}
#else
enum { s6_db = 0 };
#endif

void radio_set_mic_gain(uint8_t step)
{
	if (step > MIC_GAIN_STEPS) {
		step = MIC_GAIN_STEPS;
	}
	mic_step = step;
	bool hw = mic_gain_on_board();
	if (hw) {
		board.radio->mic_gain(mic_gain_offset_db(step));
	}
#if CONFIG_DMR
	ambeVoiceSetMicGainQ8(radio_mic_pcm_q8());
#if CONFIG_SPDR
	ambeVoiceSetPcmMicDb((int8_t)(radio_mic_pcm_db() + SPDR_MIC_MORE_DB));
#endif
#endif
#if CONFIG_P25 && CONFIG_IMBE
	p25VoiceSetMicGainQ8(radio_mic_pcm_q8());
#endif
}

uint8_t radio_mic_gain(void)
{
	return mic_step;
}

int radio_mic_pcm_db(void)
{
	// With the board's gain the step isn't in the samples: scaling them too would count it twice
	return mic_gain_board_pcm_db() + (mic_gain_on_board() ? 0 : mic_gain_offset_db(mic_step)) + s6_db;
}

uint16_t radio_mic_pcm_q8(void)
{
	return miclimit_db_q8(radio_mic_pcm_db());
}
