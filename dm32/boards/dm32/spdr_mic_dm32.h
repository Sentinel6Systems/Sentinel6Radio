// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// The DM32's own correction of its microphone, only for SPDR (hal_radio_t.spdr_mic)
//
// This microphone sounds duller than the UV390's: with the same speech, +3 to +4 dB at 160 to 400 Hz and -3 to -4 dB at
// 1.6 to 3.15 kHz. So: a peak cut of 5 dB at 200 Hz (Q 1.0), a high shelf of +3 dB at 1600 Hz, and 0.8 dB more level
// It comes before the step common to all radios (core/dmr_codec/s6_spdr_mic.c), which stays the same everywhere
#ifndef SPDR_MIC_DM32_H
#define SPDR_MIC_DM32_H
#include <stdbool.h>
#include <stdint.h>

// One block, in place. first: nothing came before it (an over's first open block, or the first after a held one): the
// filters start as if its first sample had always been there, so the converter's constant offset is no step
void dm32_spdr_mic(int16_t *pcm, uint16_t n, bool first);

#endif
