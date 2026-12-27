// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// SPDR in the DMR call stack (spdr_call.h)

#include <string.h>
#include "spdr/spdr_call.h"
#include "spdr/spdr_voice.h"
#include "dmr/dmrPrivacy.h"

void spdr_call_init(spdr_call_t *c, spdr_rng_t *rng)
{
	memset(c, 0, sizeof(*c));
	c->rng = rng;
	c->tx_rate = SPDR_RATE_STANDARD;
	spdr_rx32_init(&c->rx32);
	c->own_slot = true;
}

void spdr_call_set_rate(spdr_call_t *c, uint8_t rate)
{
	c->tx_rate = spdr_rate_or_standard(rate);
}

// The over's c0, E, IDs and packet
static void tx_end(void *ctx)
{
	spdr_call_t *c = (spdr_call_t *)ctx;

	c->tx_on = false;
	dmrAesWipe(&c->tx, sizeof(c->tx));
	c->tx_flags_enc = 0;
	memset(c->repair, 0, sizeof(c->repair));
	c->tx_pkt_have = false;
	dmrAesWipe(c->tx_pkt, sizeof(c->tx_pkt));
}

void spdr_call_set_channel(spdr_call_t *c, const uint8_t key[DMR_AES_KEY_BYTES])
{
	spdr_key_wipe(&c->key);
	tx_end(c);
	dmrAesWipe(&c->rx, sizeof(c->rx));	// all zero: as spdr_rx_init leaves it
	dmrAesWipe(&c->rx32.c0, sizeof(c->rx32.c0));
	spdr_rx32_init(&c->rx32);
	c->rx_slot = 0;
	c->own_slot = true;
	c->slot = 0;
	c->soft = NULL;
	spdr_gps_asm_wipe(&c->pos_asm[0]);
	spdr_gps_asm_wipe(&c->pos_asm[1]);
	c->have_key = key != NULL;
	if (key != NULL)
		spdr_key_init(&c->key, key);
}

void spdr_call_wipe(spdr_call_t *c)
{
	spdr_call_set_channel(c, NULL);
}

void spdr_call_gps(spdr_call_t *c, bool on)
{
	if (!on)
		dmrAesWipe(&c->own, sizeof(c->own));
	c->gps_on = on;
}

void spdr_call_own_fix(spdr_call_t *c, uint32_t now_ms, int32_t lat_e7, int32_t lon_e7, bool has_hdop, uint16_t hdop100)
{
	c->own.have = true;
	c->own.lat_e7 = lat_e7;
	c->own.lon_e7 = lon_e7;
	c->own.has_hdop = has_hdop;
	c->own.hdop100 = hdop100;
	c->own.ms = now_ms;
}

static bool deny(spdr_call_t *c, spdr_deny_t why)
{
	tx_end(c);
	c->deny = why;
	return false;
}

// The start of an over: everything is decided here, before a burst goes out
static bool tx_start(uint32_t dst, bool private_call, bool emergency, uint32_t src, uint8_t lc[DMR_LC_BYTES],
		     uint8_t pi[10], void *ctx)
{
	spdr_call_t *c = (spdr_call_t *)ctx;
	spdr_flags_t f = { c->tx_rate, private_call, false };

	(void)emergency;	// this flag is reserved: sent as 0
	if (!c->have_key)
		return deny(c, SPDR_DENY_NO_KEY);
	if (!spdr_over_draw(&c->key, c->rng, dst, src, &c->tx))
		return deny(c, SPDR_DENY_RNG);
	if (!spdr_pi_build(c->tx.e, c->tx.v0, &f, pi))
		return deny(c, SPDR_DENY_RNG);
	spdr_voice_set_tx_rate(f.rate);	// the coder takes the rate the flags name, whatever the channel gets later
	c->tx_flags_enc = pi[0];
	memcpy(lc, c->tx.lc, DMR_LC_BYTES);
	c->tx_on = true;
	c->deny = SPDR_DENY_NONE;
	// The over's one position packet, made here with the over: encrypted with its key and c0, never in the clear.
	// The GPS off: no packet at all. On with no fix, or a fix of 5 minutes or more: "no fix" inside
	c->tx_pkt_have = false;
	if (c->gps_on) {
		uint8_t pos[SPDR_GPS_POS_BYTES];

		spdr_pos_latch(&c->own, c->now_ms, pos);
		spdr_gps_packet(&c->key, &c->tx, pos, c->tx_pkt);
		dmrAesWipe(pos, sizeof(pos));
		c->tx_pkt_have = true;
	}
	return true;
}

static bool tx_packet(uint8_t out[SPDR_GPS_PACKET_BYTES], void *ctx)
{
	spdr_call_t *c = (spdr_call_t *)ctx;

	if (!c->tx_on || !c->tx_pkt_have)
		return false;
	memcpy(out, c->tx_pkt, SPDR_GPS_PACKET_BYTES);
	return true;
}

// A received data burst of the channel: a whole position packet is opened with the channel's key
static void rx_data(spdr_call_t *c, const spdr_key_t *key, bool header, const uint8_t *bytes, uint32_t now_ms,
		    const spdr_rx_host_t *host)
{
	uint8_t pkt[SPDR_GPS_PACKET_BYTES];
	spdr_pos_t pos;
	uint64_t v0;
	uint32_t dst, src;

	if (!spdr_gps_asm_feed(&c->pos_asm[c->slot == 2], header, bytes, now_ms, pkt))
		return;
	spdr_pos_result_t r = spdr_gps_packet_open(key, pkt, &v0, &dst, &src, &pos);

	// The destination must be one of ours (packet_dst)
	if (r != SPDR_POS_REFUSED && src != 0 && host->position != NULL &&
	    (host->packet_dst != NULL ? host->packet_dst(dst, host->ctx) :
	     host->match(dst, src, false, host->ctx) || host->match(dst, src, true, host->ctx)))
		host->position(v0, src, r == SPDR_POS_FIX, pos.lat_e7, pos.lon_e7, host->ctx);
	dmrAesWipe(pkt, sizeof(pkt));
	dmrAesWipe(&pos, sizeof(pos));
	v0 = 0;
	dst = src = 0;
}

static uint64_t rx_v0(void *ctx)
{
	spdr_call_t *c = (spdr_call_t *)ctx;

	return c->rx.playing ? c->rx.call_v0 : c->rx32.playing ? c->rx32.call_v0 : 0;
}

static bool rx_refused(uint64_t v0, void *ctx)
{
	return spdr_rx_refused(&((spdr_call_t *)ctx)->rx, v0);
}

// A voice burst of the over: places 0-44 of each frame under the keystream, the late-entry nibble in places 45-48
static bool tx_voice(uint8_t v[DMR_VOICE_BYTES], uint32_t superframe, uint8_t voice_index, void *ctx)
{
	spdr_call_t *c = (spdr_call_t *)ctx;
	uint8_t ks[DMR_AES_BURST_KS_BYTES], nib[SPDR_LE_WORDS];

	if (!c->tx_on || !c->have_key || superframe >= SPDR_L_MOD || voice_index >= 6)
		return false;	// the caller sends silence: never the frames as they came
	spdr_voice_ks(&c->key, c->tx.c0, (uint16_t)superframe, voice_index, ks);
	spdr_le_air(c->tx.v0, c->tx_flags_enc, (uint16_t)superframe, voice_index, nib);
	for (int f = 0; f < DMR_PRIVACY_AMBE_BURST_FRAMES; f++)
		spdr_frame_seal(&v[f * SPDR_FRAME_BYTES], &ks[f * DMR_AES_FRAME_KS_BYTES], nib[f]);
	dmrAesWipe(ks, sizeof(ks));
	return true;
}

// 3200: block 0-2 of a round, 6 coder frames: the two bursts of slot 1 (the repair bits of the block two before it; in the over's
// first two blocks its own) and the two of slot 2
static bool tx_block(const uint8_t frames[SPDR32_BLOCK_VOICE], uint32_t superframe, uint8_t block, uint8_t slot1[2][DMR_VOICE_BYTES],
		     uint8_t slot2[2][DMR_VOICE_BYTES], void *ctx)
{
	spdr_call_t *c = (spdr_call_t *)ctx;
	uint8_t ks[SPDR32_KS_BYTES], late[SPDR32_LATE_BYTES];

	if (!c->tx_on || !c->have_key || superframe >= SPDR_L_MOD || block >= 3)
		return false;
	spdr32_ks(&c->key, c->tx.c0, (uint16_t)superframe, ks);
	for (int i = 0; i < SPDR32_BLOCK_VOICE; i++)
		ks[SPDR32_BLOCK_VOICE * block + i] ^= frames[i];
	spdr32_late(c->tx.v0, c->tx_flags_enc, (uint16_t)superframe, late);
	memmove(c->repair[0], c->repair[1], SPDR32_LATER * sizeof(c->repair[0]));
	spdr32_make(&ks[SPDR32_BLOCK_VOICE * block], late, block, slot2, c->repair[SPDR32_LATER]);
	memcpy(slot1, c->repair[superframe == 0 && block < SPDR32_LATER ? SPDR32_LATER : 0], sizeof(c->repair[0]));
	dmrAesWipe(ks, sizeof(ks));
	return true;
}

static bool tx_both(void *ctx)
{
	return ((spdr_call_t *)ctx)->tx_rate == SPDR_RATE_3200;
}

static void rx_burst(uint8_t slot, bool own, const int8_t *soft, void *ctx)
{
	spdr_call_t *c = (spdr_call_t *)ctx;

	c->slot = slot;
	c->own_slot = own;
	c->soft = soft;
}

// The two receivers' way up to the call stack: a call that opens in one ends the other's
static bool up_match(uint32_t dst, uint32_t src, bool priv, void *ctx) { spdr_call_t *c = ctx; return c->up->match(dst, src, priv, c->up->ctx); }
static void up_voice(const uint8_t v[SPDR_VOICE_BYTES], uint8_t burst, void *ctx) { spdr_call_t *c = ctx; c->up->voice(v, burst, c->up->ctx); }
static void up_lost(void *ctx) { spdr_call_t *c = ctx; c->up->lost(c->up->ctx); }
static void up_end(void *ctx) { spdr_call_t *c = ctx; c->up->end(c->up->ctx); }
static void up_block(const uint8_t *frames, void *ctx) { spdr_call_t *c = ctx; if (c->up->block != NULL) c->up->block(frames, c->up->ctx); }
static const spdr_rx_host_t from_rx, from_rx32;
static void up_begin(uint32_t dst, uint32_t src, bool priv, uint8_t rate, bool late, void *ctx)
{
	spdr_call_t *c = ctx;
	spdr_rx_host_t h = rate == SPDR_RATE_3200 ? from_rx : from_rx32;

	h.ctx = c;
	if (rate == SPDR_RATE_3200)
		spdr_rx_stop(&c->rx, &h);
	else
		spdr_rx32_stop(&c->rx32, &h);
	c->up->begin(dst, src, priv, rate, late, c->up->ctx);
}
static const spdr_rx_host_t from_rx = { .match = up_match, .begin = up_begin, .voice = up_voice, .lost = up_lost, .end = up_end };
static const spdr_rx_host_t from_rx32 = { .match = up_match, .begin = up_begin, .lost = up_lost, .end = up_end, .block = up_block };

// Does the receiver of one-slot calls take this burst? On a channel that hears one slot: the channel's. On one that hears both
// (3200, or radio to radio): one slot at a time, that of the first SPDR call header; without one, that of the first burst
static bool rx_takes(spdr_call_t *c, dmr_scheme_ev_t ev, const uint8_t *bytes)
{
	bool head = (ev == DMR_SCHEME_EV_LC || ev == DMR_SCHEME_EV_LC_EMBEDDED) && spdr_lc_is_spdr(bytes);

	if (!c->own_slot)
		return false;
	if (c->slot == 0 || c->slot == c->rx_slot)
		return true;
	if (c->rx.playing || (c->rx.active && c->rx_slot != 0 && !(head && c->rx.lcs == 0)))
		return false;
	if (c->rx.active)
		spdr_rx_init(&c->rx);	// what the other slot gave is not this one's
	c->rx_slot = c->slot;
	return true;
}

static dmr_scheme_state_t rx(dmr_scheme_ev_t ev, const uint8_t *bytes, uint8_t burst, uint32_t now_ms,
			     const spdr_rx_host_t *host, void *ctx)
{
	spdr_call_t *c = (spdr_call_t *)ctx;
	const spdr_key_t *key = c->have_key ? &c->key : NULL;

	spdr_rx_host_t h1 = from_rx, h32 = from_rx32;
	const uint8_t slot = c->slot;

	h1.ctx = h32.ctx = c;
	c->up = host;
	c->now_ms = now_ms;
	bool one = ev > DMR_SCHEME_EV_TERMINATOR || rx_takes(c, ev, bytes);
	switch (ev) {
	case DMR_SCHEME_EV_LC:
	case DMR_SCHEME_EV_LC_EMBEDDED:
		if (one)
			spdr_rx_lc(&c->rx, key, bytes, ev == DMR_SCHEME_EV_LC_EMBEDDED, now_ms, &h1);
		spdr_rx32_lc(&c->rx32, key, bytes, ev == DMR_SCHEME_EV_LC_EMBEDDED, slot, now_ms, &h32);
		break;
	case DMR_SCHEME_EV_PI:
		if (one)
			spdr_rx_pi(&c->rx, key, bytes, now_ms, &h1);
		spdr_rx32_pi(&c->rx32, key, bytes, slot, now_ms, &h32);
		break;
	case DMR_SCHEME_EV_VOICE:
		if (one)
			spdr_rx_voice(&c->rx, key, bytes, burst, now_ms, &h1);
		if (!c->rx.playing)	// a call at another rate plays: no repair work for nothing
			spdr_rx32_voice(&c->rx32, key, bytes, c->soft, burst, slot, now_ms, &h32);
		break;
	case DMR_SCHEME_EV_TERMINATOR:
		if (one)
			spdr_rx_terminator(&c->rx, bytes, &h1);
		spdr_rx32_terminator(&c->rx32, bytes, &h32);
		break;
	case DMR_SCHEME_EV_POLL:
		spdr_rx_poll(&c->rx, now_ms, &h1);
		spdr_rx32_poll(&c->rx32, key, now_ms, &h32);
		break;
	case DMR_SCHEME_EV_RETRY:
		spdr_rx_retry(&c->rx, key, now_ms, &h1);
		if (!c->rx.playing)
			spdr_rx32_retry(&c->rx32, key, now_ms, &h32);
		break;
	case DMR_SCHEME_EV_STOP:
		spdr_rx_stop(&c->rx, &h1);
		spdr_rx32_stop(&c->rx32, &h32);
		spdr_gps_asm_wipe(&c->pos_asm[0]);
		spdr_gps_asm_wipe(&c->pos_asm[1]);
		break;
	case DMR_SCHEME_EV_DATA_HEADER:
	case DMR_SCHEME_EV_DATA_BLOCK:
		rx_data(c, key, ev == DMR_SCHEME_EV_DATA_HEADER, bytes, now_ms, host);
		break;
	}
	c->soft = NULL;		// the burst's only
	// What only the other slot has is not on this channel, but at 3200 both are the channel's
	return c->rx.playing || c->rx32.playing ? DMR_SCHEME_PLAYING :
	       c->rx.active || (c->tx_rate == SPDR_RATE_3200 && c->rx32.active) ? DMR_SCHEME_HEARING : DMR_SCHEME_IDLE;
}

const dmr_call_scheme_ops_t spdr_call_ops = { .tx_start = tx_start, .tx_voice = tx_voice,
					      .rx = rx, .tx_packet = tx_packet, .rx_v0 = rx_v0,
					      .rx_refused = rx_refused, .tx_end = tx_end,
					      .tx_both = tx_both, .tx_block = tx_block, .rx_burst = rx_burst };
