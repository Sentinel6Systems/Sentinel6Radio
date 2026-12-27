// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// SPDR: the receiver of an SPDR channel (spdr_rx.h)

#include <string.h>
#include "spdr/spdr_rx.h"
#include "dmr/dmrPrivacy.h"

#define SF_MS		360
#define BURST_MS	60

void spdr_rx_init(spdr_rx_t *r)
{
	memset(r, 0, sizeof(*r));
}

// Longer ago than limit. A negative age (a timer restarted between two reads) is no age at all (R66)
static bool over(uint32_t now, uint32_t since, uint32_t limit)
{
	int32_t age = (int32_t)(now - since);

	return age >= 0 && (uint32_t)age >= limit;
}

// Which superframe burst b at time t is in, on a grid. False: more than 90 ms off, not of this grid
static bool on_grid(uint32_t t, uint8_t b, uint32_t grid, int32_t *s, int32_t *off)
{
	int32_t d = (int32_t)(t - grid) - BURST_MS * b;
	int32_t n = d >= 0 ? (d + SF_MS / 2) / SF_MS : -((-d + SF_MS / 2) / SF_MS);

	*s = n;
	*off = d - n * SF_MS;
	return *off <= SPDR_RX_WINDOW_MS && *off >= -SPDR_RX_WINDOW_MS;
}

static void le_forget(spdr_rx_t *r)
{
	spdr_le_reset(&r->le);
	r->have_le = false;
}

static void collection_reset(spdr_rx_t *r)
{
	r->have_grid = false;
	r->last_pos = -1;
	spdr_le_air_reset(&r->air);
	le_forget(r);
}

static void reception_reset(spdr_rx_t *r)
{
	r->active = false;
	r->lcs = r->pis = 0;
	collection_reset(r);
}

static void call_wipe(spdr_rx_t *r)
{
	dmrAesWipe(&r->c0, sizeof(r->c0));
	r->playing = false;
}

static void call_end(spdr_rx_t *r, const spdr_rx_host_t *h)
{
	if (!r->playing)
		return;
	call_wipe(r);
	h->end(h->ctx);
}

// The call ends with no terminator: its public bytes stay for a while (resume), nothing secret does
static void call_fade(spdr_rx_t *r, uint32_t now, const spdr_rx_host_t *h)
{
	r->resume = true;
	r->resume_ms = now;
	r->resume_tries = r->resume_near = 0;
	memcpy(r->resume_lc, r->call_lc, SPDR_LC_BYTES);
	r->resume_v0 = r->call_v0;
	r->resume_flags = r->call_flags;
	r->resume_grid = r->call_grid;
	r->resume_pos = r->pos;
	call_end(r, h);
}

bool spdr_rx_refused(const spdr_rx_t *r, uint64_t v0)
{
	return r->have_bad_v0 && r->bad_v0 == v0;
}

void spdr_rx_stop(spdr_rx_t *r, const spdr_rx_host_t *h)
{
	call_end(r, h);
	spdr_rx_init(r);
}

static void heard(spdr_rx_t *r, uint32_t now)
{
	r->active = true;
	r->heard_ms = now;
}

// One pair: an LC, and V0 with the encrypted flags byte. On success the call plays, its superframe 0 at grid
static bool open_call(spdr_rx_t *r, const spdr_key_t *key, const uint8_t lc[SPDR_LC_BYTES], uint64_t v0, uint8_t flags_enc,
		      uint32_t grid, bool late, uint32_t now, const spdr_rx_host_t *h)
{
	uint8_t e[16], new_lc[SPDR_LC_BYTES];
	spdr_flags_t f = { 0, false, false };
	uint32_t dst = 0, src = 0;
	uint64_t c0;
	bool ok;

	if (key == NULL)
		return false;
	c0 = spdr_p_inv(key, v0);
	spdr_e(key, c0, e);
	spdr_lc_open(e, lc, &dst, &src);
	// A rate that is none of ours is refused as a call under another key is: muted, no caller, no message (3)
	ok = spdr_pi_flags_open(e, flags_enc, &f);
	if (!ok) {
		r->have_bad_v0 = true;
		r->bad_v0 = v0;
	}
	ok = ok && f.rate != SPDR_RATE_3200 && dst != 0 && src != 0 &&	// 3200, in both slots, is spdr_rx32.c's
	     h->match(dst, src, f.private_call, h->ctx);
	dmrAesWipe(e, sizeof(e));
	if (!ok) {
		dmrAesWipe(&c0, sizeof(c0));
		return false;
	}
	memcpy(new_lc, lc, sizeof(new_lc));	// lc may be in the reception that is cleared now
	call_end(r, h);
	reception_reset(r);
	heard(r, now);
	r->resume = false;
	memcpy(r->call_lc, new_lc, SPDR_LC_BYTES);
	r->call_v0 = v0;
	r->call_flags = flags_enc;
	r->c0 = c0;
	dmrAesWipe(&c0, sizeof(c0));
	r->call_grid = grid;
	r->fit_ms = now;
	r->pos = r->out_pos = -1;
	r->strict = false;
	r->fits = 0;
	r->playing = true;
	h->begin(dst, src, f.private_call, f.rate, late, h->ctx);
	return true;
}

static bool open_pi(spdr_rx_t *r, const spdr_key_t *key, const uint8_t *lc, const spdr_rx_pi_t *pi, uint32_t now,
		    const spdr_rx_host_t *h)
{
	uint64_t v0;
	uint8_t flags_enc;

	return spdr_pi_parse(pi->raw, &v0, &flags_enc) && open_call(r, key, lc, v0, flags_enc, pi->ms + BURST_MS, false, now, h);
}

static bool open_le(spdr_rx_t *r, const spdr_key_t *key, const uint8_t *lc, uint32_t now, const spdr_rx_host_t *h)
{
	return r->have_le && open_call(r, key, lc, r->le_v0, r->le_flags, r->grid - (uint32_t)(r->le_v0_off * SF_MS), true, now, h);
}

void spdr_rx_lc(spdr_rx_t *r, const spdr_key_t *key, const uint8_t lc[SPDR_LC_BYTES], bool embedded, uint32_t now,
		const spdr_rx_host_t *h)
{
	heard(r, now);
	if (!embedded)
		r->resume = false;	// a header: what follows is not the call that faded
	if (!spdr_lc_is_spdr(lc) || !spdr_lc_air_ok(lc))
		return;
	if (r->playing && (embedded || memcmp(lc, r->call_lc, SPDR_LC_BYTES) == 0))
		return;
	for (uint8_t i = 0; i < r->lcs; i++)
		if (memcmp(r->lc[i], lc, SPDR_LC_BYTES) == 0)
			return;		// every pair with it was tried
	if (r->lcs == SPDR_RX_CANDIDATES) {
		memmove(r->lc[0], r->lc[1], sizeof(r->lc[0]) * (SPDR_RX_CANDIDATES - 1));
		r->lcs--;
	}
	memcpy(r->lc[r->lcs++], lc, SPDR_LC_BYTES);
	for (uint8_t i = r->pis; i-- > 0;)
		if (open_pi(r, key, lc, &r->pi[i], now, h))
			return;
	if (!r->playing)
		(void)open_le(r, key, lc, now, h);
}

void spdr_rx_pi(spdr_rx_t *r, const spdr_key_t *key, const uint8_t air[SPDR_PI_BYTES], uint32_t now, const spdr_rx_host_t *h)
{
	uint8_t pi[SPDR_PI_BYTES], flags_enc;
	uint32_t at = now;	// when the plain header, 60 ms before the voice, is due
	uint64_t v0;

	heard(r, now);
	r->resume = false;
	// The countdown: its time is taken, then the byte is as in the plain header: the forms are one candidate
	memcpy(pi, air, sizeof(pi));
	if (air[1] == SPDR_PI_180MS || air[1] == SPDR_PI_300MS) {
		pi[1] = SPDR_PI_60MS;
		at += air[1] == SPDR_PI_180MS ? 120u : 240u;
	}
	if (!spdr_pi_parse(pi, &v0, &flags_enc))
		return;
	if (r->playing && v0 == r->call_v0) {
		// The playing call's key again: before its first voice the latest one gives the time, after that none does
		if (r->pos < 0 && flags_enc == r->call_flags) {
			r->call_grid = at + BURST_MS;
			r->fit_ms = at + BURST_MS;
		}
		return;
	}
	for (uint8_t i = 0; i < r->pis; i++) {
		if (memcmp(r->pi[i].raw, pi, SPDR_PI_BYTES) == 0) {
			r->pi[i].ms = at;	// the last one before the voice gives the time
			return;
		}
	}
	if (r->pis == SPDR_RX_CANDIDATES) {
		memmove(&r->pi[0], &r->pi[1], sizeof(r->pi[0]) * (SPDR_RX_CANDIDATES - 1));
		r->pis--;
	}
	spdr_rx_pi_t *p = &r->pi[r->pis++];

	memcpy(p->raw, pi, SPDR_PI_BYTES);
	p->ms = at;
	for (uint8_t i = r->lcs; i-- > 0;)
		if (open_pi(r, key, r->lc[i], p, now, h))
			return;
}

void spdr_rx_retry(spdr_rx_t *r, const spdr_key_t *key, uint32_t now, const spdr_rx_host_t *h)
{
	if (r->playing)
		return;
	for (uint8_t i = r->lcs; i-- > 0;) {
		for (uint8_t j = r->pis; j-- > 0;)
			if (open_pi(r, key, r->lc[i], &r->pi[j], now, h))
				return;
		if (open_le(r, key, r->lc[i], now, h))
			return;
	}
}

// The late-entry nibbles of a burst as received: bit 0 = place 45
static void clear_bits(const uint8_t v[SPDR_VOICE_BYTES], uint8_t nib[SPDR_LE_WORDS])
{
	for (int f = 0; f < SPDR_LE_WORDS; f++) {
		uint8_t bits[DMR_PRIVACY_AMBE_FRAME_BITS];

		dmrPrivacyAmbeExtract(&v[f * SPDR_FRAME_BYTES], bits);
		nib[f] = (uint8_t)(bits[45] | bits[46] << 1 | bits[47] << 2 | bits[48] << 3);
	}
}

// How many of a burst's 12 clear bits are not the call's
static uint8_t bits_off(const uint8_t nib[SPDR_LE_WORDS], uint64_t v0, uint8_t flags_enc, int32_t l, uint8_t burst)
{
	uint8_t want[SPDR_LE_WORDS], n = 0;

	spdr_le_air(v0, flags_enc, (uint16_t)l, burst, want);
	for (int f = 0; f < SPDR_LE_WORDS; f++)
		for (uint8_t x = nib[f] ^ want[f]; x; x &= (uint8_t)(x - 1))
			n++;
	return n;
}

static void play_burst(spdr_rx_t *r, const spdr_key_t *key, const uint8_t v[SPDR_VOICE_BYTES], int32_t l, uint8_t burst,
		       const spdr_rx_host_t *h)
{
	uint8_t ks[DMR_AES_BURST_KS_BYTES], out[SPDR_VOICE_BYTES];

	memcpy(out, v, sizeof(out));
	spdr_voice_ks(key, r->c0, (uint16_t)l, burst, ks);
	for (int f = 0; f < 3; f++)
		spdr_frame_open(&out[f * SPDR_FRAME_BYTES], &ks[f * DMR_AES_FRAME_KS_BYTES]);
	h->voice(out, burst, h->ctx);
	dmrAesWipe(ks, sizeof(ks));
	dmrAesWipe(out, sizeof(out));
}

// What the listener gets for burst pos: first the ones missed before it (3 at most: more is muted by then)
static void give(spdr_rx_t *r, int32_t pos, const spdr_rx_host_t *h)
{
	if (r->out_pos >= 0)
		for (int32_t p = r->out_pos + 1, n = 0; p < pos && n < 3; p++, n++)
			h->lost(h->ctx);
	if (pos > r->out_pos)
		r->out_pos = pos;
}

// A burst of the call that is not heard
static void silent(spdr_rx_t *r, int32_t pos, const spdr_rx_host_t *h)
{
	if (pos > r->out_pos) {
		give(r, pos, h);
		h->lost(h->ctx);
	}
}

// A burst while a call plays. Returns false when the call ended with it. The burst is judged first; only one that does
// not fit asks the call timer (R66), so a burst that fits at 420 ms still keeps the call
static bool playing_burst(spdr_rx_t *r, const spdr_key_t *key, const uint8_t v[SPDR_VOICE_BYTES], const uint8_t nib[3],
			  uint8_t burst, uint32_t now, const spdr_rx_host_t *h)
{
	int32_t l, off, pos;
	uint8_t wrong;

	if (!on_grid(now, burst, r->call_grid, &l, &off) || l < 0 || l >= (int32_t)SPDR_L_MOD) {
		// Another call's, before the call, or past its longest
		if (!over(now, r->fit_ms, SPDR_RX_TIMER_MS))
			return true;
		call_fade(r, now, h);
		return false;
	}
	pos = 6 * l + burst;
	if (pos <= r->pos)
		return true;		// repeated or out of order
	wrong = bits_off(nib, r->call_v0, r->call_flags, l, burst);
	if (wrong > (r->strict ? 1 : 2)) {
		// Muted. It moves neither the place nor the superframe count, and its bits are not kept
		if (over(now, r->fit_ms, SPDR_RX_TIMER_MS)) {
			call_fade(r, now, h);
			return false;
		}
		r->strict = true;
		r->fits = 0;
		silent(r, pos, h);
		return true;
	}
	r->pos = pos;
	if (r->strict && wrong != 0 && ++r->fits < 2) {
		// The first of two after a muted burst is held (R66a): it keeps its place, but is not heard and moves
		// neither the call timer nor the grid
		silent(r, pos, h);
		return true;
	}
	r->strict = false;
	r->fits = 0;
	r->fit_ms = now;
	off /= 8;	// the grid follows the sender's clock, 4 ms a burst at most
	r->call_grid += (uint32_t)(off > 4 ? 4 : off < -4 ? -4 : off);
	give(r, pos, h);
	play_burst(r, key, v, l, burst, h);
	return true;
}

// A burst on the timing of the call that faded: its bits decide, then the key check again
static bool try_resume(spdr_rx_t *r, const spdr_key_t *key, const uint8_t nib[3], uint8_t burst, uint32_t now,
		       const spdr_rx_host_t *h)
{
	int32_t l, off;
	uint8_t wrong, lc[SPDR_LC_BYTES];

	if (over(now, r->resume_ms, SPDR_RX_RESUME_MS)) {
		r->resume = false;
		return false;
	}
	if (!on_grid(now, burst, r->resume_grid, &l, &off) || l < 0 || l >= (int32_t)SPDR_L_MOD || 6 * l + burst <= r->resume_pos)
		return false;
	wrong = bits_off(nib, r->resume_v0, r->resume_flags, l, burst);
	if (wrong == 0 || (wrong == 1 && ++r->resume_near >= 2)) {
		r->resume = false;
		memcpy(lc, r->resume_lc, sizeof(lc));
		return open_call(r, key, lc, r->resume_v0, r->resume_flags, r->resume_grid, true, now, h);
	}
	if (++r->resume_tries >= SPDR_RX_RESUME_TRIES)
		r->resume = false;
	return false;
}

// A burst while waiting: the grid, and the pieces of the start value
static bool waiting_burst(spdr_rx_t *r, const spdr_key_t *key, const uint8_t nib[3], uint8_t burst, uint32_t now,
			  const spdr_rx_host_t *h)
{
	int32_t s = 0, off = 0, l;
	uint16_t w[SPDR_LE_WORDS];
	bool whole = false;

	if (!r->have_grid || !on_grid(now, burst, r->grid, &s, &off)) {
		collection_reset(r);
		r->have_grid = true;
		r->grid = now - BURST_MS * burst;
		s = 0;
	}
	if (6 * s + burst <= r->last_pos)
		return false;
	if (r->last_pos < 0 || s != r->air_s)
		spdr_le_air_reset(&r->air);
	r->last_pos = 6 * s + burst;
	r->air_s = s;
	spdr_le_air_push(&r->air, burst, nib);
	if (burst != 5 || !spdr_le_air_words(&r->air, w))
		return false;
	l = w[0];
	if (r->le.have != 0 && l - s != r->le_off)
		le_forget(r);		// not our count: another call's
	r->le_off = l - s;
	(void)spdr_le_push(&r->le, w, &whole);
	if (r->le.conflict) {
		le_forget(r);
		(void)spdr_le_push(&r->le, w, &whole);
	}
	if (!whole || r->have_le)
		return false;
	// A PI header with this V0 must have the same flags byte: if not, the pieces are not to be trusted either
	for (uint8_t i = 0; i < r->pis; i++) {
		uint64_t v0;
		uint8_t pi0;

		if (spdr_pi_parse(r->pi[i].raw, &v0, &pi0) && v0 == r->le.v0 && pi0 != r->le.flags_enc) {
			le_forget(r);
			return false;
		}
	}
	r->have_le = true;
	r->le_v0 = r->le.v0;
	r->le_flags = r->le.flags_enc;
	r->le_v0_off = r->le_off;
	for (uint8_t i = r->lcs; i-- > 0;)
		if (open_le(r, key, r->lc[i], now, h))
			return true;
	return false;
}

void spdr_rx_voice(spdr_rx_t *r, const spdr_key_t *key, const uint8_t v[SPDR_VOICE_BYTES], uint8_t burst, uint32_t now,
		   const spdr_rx_host_t *h)
{
	uint8_t nib[SPDR_LE_WORDS];

	if (burst >= 6)
		return;
	spdr_rx_poll(r, now, h);	// what has run out ends before this burst counts
	heard(r, now);
	clear_bits(v, nib);
	if (!r->playing && !(r->resume && try_resume(r, key, nib, burst, now, h)) && !waiting_burst(r, key, nib, burst, now, h))
		return;
	if (key == NULL) {	// taken away under the call
		call_end(r, h);
		return;
	}
	if (!playing_burst(r, key, v, nib, burst, now, h))
		(void)waiting_burst(r, key, nib, burst, now, h);
}

void spdr_rx_terminator(spdr_rx_t *r, const uint8_t lc[SPDR_LC_BYTES], const spdr_rx_host_t *h)
{
	if (r->playing) {
		if (memcmp(lc, r->call_lc, SPDR_LC_BYTES) != 0)
			return;		// another call's
		call_end(r, h);
		reception_reset(r);
		r->resume = false;
		return;
	}
	if (r->lcs == 0) {
		reception_reset(r);
		return;
	}
	for (uint8_t i = 0; i < r->lcs; i++) {
		if (memcmp(lc, r->lc[i], SPDR_LC_BYTES) == 0) {
			reception_reset(r);
			return;
		}
	}
}

void spdr_rx_poll(spdr_rx_t *r, uint32_t now, const spdr_rx_host_t *h)
{
	// Nothing at all heard: a call fades, a reception is over
	if (r->active && over(now, r->heard_ms, SPDR_RX_TIMER_MS)) {
		if (r->playing)
			call_fade(r, now, h);
		reception_reset(r);
	}
	if (r->resume && over(now, r->resume_ms, SPDR_RX_RESUME_MS))
		r->resume = false;
}
