// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: an SPDR channel in the radio (CONFIG_SPDR). The channel's key comes from
 * the radio's one key store, as a DMR channel's does (radio_aes.c); the start number of every over from the serial
 * number and the saved call counter (spdr/spdr_start.h), which has its own two places in the data flash
 * (spdr/spdr_counter.h). Radio task only, but radio_spdr_boot and radio_spdr_housekeeping.
 */
#ifndef S6_RADIO_SPDR_H
#define S6_RADIO_SPDR_H

#include "config.h"
#include "codeplug/codeplug.h"
#include "dmr/call/dmr_call.h"

// TOT of an SPDR channel: an over ends before its superframe number passes 4095 (24.5 min). As the UV390: no limit, or
// 24 minutes and more, reads as 23 min 45 s
#define RADIO_SPDR_TOT_MAX_S	1425u

#if CONFIG_SPDR
static inline bool radio_spdr_channel(const channel_t *ch)
{
	return ch->s6_type == S6_TYPE_SPDR;
}
// At power-on, from the start-up task before the radio core starts (it writes the data flash): reads the call counter
// and saves its next block, so the first press of PTT finds start numbers ready (protocol 7.4: "ready within the
// radio's normal start-up")
void radio_spdr_boot(void);
// The radio core starts: the serial number, and the counter as radio_spdr_boot left it
void radio_spdr_start(void);
// The housekeeping task, every pass: writes the block the radio task asked for between overs
void radio_spdr_housekeeping(void);
// Why PTT is refused on this SPDR channel (tx_deny_t), in the UV390's order: the key ("No Key"), then the start number
// ("SPDR Error"). TXDENY_NONE: the over may be set up
uint8_t radio_spdr_tx_deny(const channel_t *ch);
// The call set-up of an SPDR channel: only the scheme, never AES, basic privacy, an alias or a position
void radio_spdr_configure(const channel_t *ch, dmr_call_config_t *cfg);
// Off SPDR channels: the key is forgotten
void radio_spdr_leave(void);
// Between overs: the counter's next block is asked for ahead (radio_spdr_housekeeping saves it)
void radio_spdr_poll(uint32_t now_ms);
#else
static inline bool radio_spdr_channel(const channel_t *ch)
{
	(void)ch;
	return false;
}
#endif

#endif
