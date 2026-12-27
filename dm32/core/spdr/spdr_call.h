// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR in the DMR call stack: what an SPDR channel hands
 * the call stack through its scheme hooks (dmr_call_scheme_t). The call stack keeps the timing, the bursts and the
 * channel access; everything an SPDR call says on the air beyond that comes from here.
 *
 * An over: one start number c0 from the hardware random generator (spdr_rng.h); the LC 00 53 40 with the encrypted IDs, the same
 * in the headers, the embedded LC and the terminator; the SPDR PI header; every voice frame with places 0-44 under
 * the keystream and the late-entry bits in places 45-48. No key or no random number: no over.
 *
 * Receiving is spdr_rx.h: every burst of the slot goes there.
 */
#ifndef S6_SPDR_CALL_H
#define S6_SPDR_CALL_H

#include "spdr/spdr_core.h"
#include "spdr/spdr_rx.h"
#include "spdr/spdr_rx32.h"
#include "spdr/spdr_gps.h"
#include "dmr/call/dmr_call.h"

typedef enum {
	SPDR_DENY_NONE = 0,
	SPDR_DENY_NO_KEY,	// the channel's key is not in the radio
	SPDR_DENY_RNG,		// no start number: no serial number, the counter not saved, or only reserved draws ("SPDR Error")
} spdr_deny_t;

typedef struct {
	spdr_key_t key;
	bool have_key;
	spdr_rng_t *rng;	// the radio's hardware random generator

	// The over, from tx_start to tx_end: nothing secret of it is kept after
	bool tx_on;
	spdr_over_t tx;
	uint8_t tx_rate;	// SPDR_RATE_*: our overs' (the channel's)
	// 3200: the repair bursts of the last two blocks, and of the one that goes out (spdr32_make)
	uint8_t repair[SPDR32_LATER + 1][2][SPDR32_BURST];
	uint8_t tx_flags_enc;	// PI header byte 0, again in late-entry piece 2
	spdr_deny_t deny;	// why the last over was refused

	spdr_rx_t rx;		// calls in one slot
	spdr_rx32_t rx32;	// calls at 3200, in both
	const spdr_rx_host_t *up;	// the call stack, while an event is handled
	// The burst handed over next: its slot (0: not known), whether that slot is the channel's, how sure its bits are
	uint8_t slot;
	bool own_slot;
	const int8_t *soft;
	uint8_t rx_slot;	// on a channel that hears both slots, the one rx listens to
	// The position packet (spdr_gps.h). Ours: built with the over when the GPS is on, from the last own fix
	bool gps_on;
	spdr_pos_own_t own;
	bool tx_pkt_have;
	uint8_t tx_pkt[SPDR_GPS_PACKET_BYTES];
	uint32_t now_ms;	// the time of the last event
	spdr_gps_asm_t pos_asm[2];	// a received one, burst by burst, for each time slot
} spdr_call_t;

void spdr_call_init(spdr_call_t *c, spdr_rng_t *rng);
// The channel's key. key NULL: no key (every over is refused)
void spdr_call_set_channel(spdr_call_t *c, const uint8_t key[DMR_AES_KEY_BYTES]);
// The rate of our next over (SPDR_RATE_*, anything else is the standard one, 1600; so is it until set): its flags, and at its start its voice
void spdr_call_set_rate(spdr_call_t *c, uint8_t rate);
// Forget the key and the over
void spdr_call_wipe(spdr_call_t *c);
// The radio's GPS setting: off, no position packet is sent and the last own fix is forgotten
void spdr_call_gps(spdr_call_t *c, bool on);
// An own fix (every one the receiver gives): 1e-7 degree, HDOP x 100 if known
void spdr_call_own_fix(spdr_call_t *c, uint32_t now_ms, int32_t lat_e7, int32_t lon_e7, bool has_hdop, uint16_t hdop100);

// The hooks for dmr_call_config_t.scheme, ctx = the spdr_call_t
extern const dmr_call_scheme_ops_t spdr_call_ops;

#endif
