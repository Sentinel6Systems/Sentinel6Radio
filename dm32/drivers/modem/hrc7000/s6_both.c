// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
#include "config.h"

#if defined(CONFIG_SPDR) && CONFIG_SPDR	// the whole file
#include <string.h>
#include "s6_both.h"
#include "dmr/call/dmr_lc.h"
#include "dmr/fec/dmrFec.h"

void s6_both_pack(dmr_tx_burst_t *b, uint8_t cc)
{
	uint8_t f[DMR_FEC_BURST_BYTES] = { 0 };

	if (b->kind == DMR_BURST_VOICE) {
		return;
	}
	dmrFecBptcEncode(b->payload, f);
	dmrFecSlotTypeEncode(cc, b->kind, f);
	// Bits 0-107 and 156-263: the seam is in the middle of byte 13
	memcpy(b->payload, f, 13);
	b->payload[13] = (uint8_t)((f[13] & 0xF0u) | (f[19] & 0x0Fu));
	memcpy(&b->payload[14], &f[20], 13);
	b->len = DMR_VOICE_BYTES;
}

void s6_both_middles(uint8_t mid[5][6], uint8_t cc, const uint8_t lc[9])
{
	uint8_t frag[4][4];

	dmr_emb_lc_encode(lc, frag);
	for (uint8_t i = 0; i < 5u; i++) {
		uint16_t emb = dmrFecEmbEncode(cc, false, dmr_emb_lcss((uint8_t)(i + 1u)));

		mid[i][0] = (uint8_t)(emb >> 8);
		mid[i][5] = (uint8_t)emb;
		if (i < 4u) {
			memcpy(&mid[i][1], frag[i], 4);
		} else {
			memset(&mid[i][1], 0, 4);
		}
	}
}

// By dmr_sync_family_t. A voice sync is the data sync with each symbol's sign turned
static const uint8_t data_sync[5][6] = {
	[DMR_SYNC_NONE] = { 0xD5, 0xD7, 0xF7, 0x7F, 0xD7, 0x57 }, [DMR_SYNC_MS] = { 0xD5, 0xD7, 0xF7, 0x7F, 0xD7, 0x57 },
	[DMR_SYNC_BS] = { 0xDF, 0xF5, 0x7D, 0x75, 0xDF, 0x5D }, [DMR_SYNC_TS1] = { 0xF7, 0xFD, 0xD5, 0xDD, 0xFD, 0x55 },
	[DMR_SYNC_TS2] = { 0xD7, 0x55, 0x7F, 0x5F, 0xF7, 0xF5 },
};

// In the slot interrupt, so from RAM as the engine (hrc7000_dmr.c)
__attribute__((section(".ramfunc"), noinline)) void s6_both_raw(const dmr_tx_burst_t *b, const uint8_t mid[5][6], uint8_t out[S6_BOTH_BYTES])
{
	bool voice = b->kind == DMR_BURST_VOICE;
	const uint8_t *m = voice && b->voice_index >= 1u && b->voice_index <= 5u ? mid[b->voice_index - 1u] :
			   data_sync[b->sync_override <= DMR_SYNC_TS2 ? b->sync_override : DMR_SYNC_MS];
	uint8_t turn = voice && b->voice_index == 0u ? 0xAAu : 0u, last = (uint8_t)(b->payload[13] & 0xF0u);

	memset(out, S6_BOTH_GAP, 3);
	memcpy(&out[3], b->payload, 13);
	for (uint8_t i = 0; i < 6u; i++) {	// the middle begins and ends in half a byte
		uint8_t v = (uint8_t)(m[i] ^ turn);

		out[16u + i] = (uint8_t)(last | v >> 4);
		last = (uint8_t)(v << 4);
	}
	out[22] = (uint8_t)(last | (b->payload[13] & 0x0Fu));
	memcpy(&out[23], &b->payload[14], 13);
}

#endif
