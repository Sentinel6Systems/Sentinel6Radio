// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors (MIT)
// Copyright (c) 2026 Sentinel6 Systems (changes, GPL-3.0-or-later)
#ifndef RFOUNDRY_RADIO_AES_H
#define RFOUNDRY_RADIO_AES_H

#include "codeplug/codeplug.h"
#include "codeplug/codeplug_modes.h"
#include "dmr/call/dmr_call.h"

// The channel is one whose overs must be encrypted: bound to a traffic key, or (S6) with a key byte. The key itself may
// be missing: then nothing is sent and no call played
static inline bool radio_aes_channel(const channel_t *ch)
{
#if CONFIG_S6_CODEPLUG
	if (ch->s6_key != 0)
		return true;
#endif
	return ch->kind == CODEPLUG_KIND_DMR_AES;
}

#if CONFIG_S6_CODEPLUG
// S6, at power-on, from the start-up task before the radio core starts (it writes to the flash): takes the next block of
// start numbers from the counter in the flash and saves the counter past it, so that radio_aes_start can use the block at
// once. No counter there (both copies damaged or not readable), or no Hardware ID: nothing is ever sent with a key
void radio_aes_boot(void);
// S6, the housekeeping task's pass: writes the counter when the radio task asked for the next block
void radio_aes_housekeeping(void);
#endif
// Radio-task-only integration for conventional DMR AES (docs/spec/dmr-voice.md 5.1).
// saved: the settings' aes_mi_res (S6: not used, the start numbers have a place of their own)
void radio_aes_start(uint32_t saved);
uint8_t radio_aes_tx_deny(const channel_t *ch);
bool radio_aes_configure(const channel_t *ch, dmr_call_config_t *cfg);
// What an AES channel does with packet data (docs/spec/dmr-data.md 13): false, out untouched, off AES channels. AES
// has no data form yet, so packets are held back (DMR_DATA_PRIVACY_BLOCK), never sent in the clear; signaling still goes
struct dmrDataPrivacy_s;
bool radio_aes_data_config(const channel_t *ch, struct dmrDataPrivacy_s *out);
// Call between overs only, including while tuned to another mode.
void radio_aes_poll(const channel_t *ch, uint32_t own_id, uint32_t now_ms);
#if CONFIG_S6_CODEPLUG
// S6: a key was stored or emptied (the CPS) since the channel took its key: true once, and the channel is set up again
bool radio_aes_keys_changed(void);
#endif

#endif
