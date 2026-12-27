// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// SPDR at 3200: the receiver of a call in both time slots (spdr_rx32.h)

#include <string.h>
#include "spdr/spdr_rx32.h"

#define BURST_MS	60
#define ROUND_MS	360
#define SLOT_MS		30
#define NONE		(-1)

// Longer ago than limit. A time still to come is no age
static bool over(uint32_t now, uint32_t since, uint32_t limit)
{
	int32_t age = (int32_t)(now - since);

	return age >= 0 && (uint32_t)age >= limit;
}

// A time of slot 1, as slot 2 counts
static uint32_t slot2_time(uint32_t now, uint8_t slot)
{
	return slot == 1 ? now + SLOT_MS : now;
}

static int32_t floor_div(int32_t a, int32_t b)
{
	return a >= 0 ? a / b : -((-a + b - 1) / b);
}

static void bursts_forget(spdr_rx32_t *r)
{
	for (int i = 0; i < 6; i++)
		r->vpos[i] = r->rpos[i] = NONE;
	r->newest = NONE;
	r->next = 0;
	r->raw_have = r->part_have = 0;
	r->have_grid = false;
	r->have_le = false;
}

static void reception_reset(spdr_rx32_t *r)
{
	r->active = false;
	r->lcs = r->pis = 0;
	bursts_forget(r);
}

void spdr_rx32_init(spdr_rx32_t *r)
{
	memset(r, 0, sizeof(*r));
	bursts_forget(r);
}

static void call_end(spdr_rx32_t *r, const spdr_rx_host_t *h)
{
	if (!r->playing)
		return;
	dmrAesWipe(&r->c0, sizeof(r->c0));
	r->playing = false;
	h->end(h->ctx);
}

static void call_fade(spdr_rx32_t *r, uint32_t now, const spdr_rx_host_t *h)
{
	call_end(r, h);
	reception_reset(r);
}

void spdr_rx32_stop(spdr_rx32_t *r, const spdr_rx_host_t *h)
{
	call_end(r, h);
	spdr_rx32_init(r);
}

static void heard(spdr_rx32_t *r, uint32_t now)
{
	r->active = true;
	r->heard_ms = now;
}

// One pair. On success the call plays, burst A of its round 0 at grid. The bursts already heard are the caller's to keep or not
static bool open_call(spdr_rx32_t *r, const spdr_key_t *key, const uint8_t lc[SPDR_LC_BYTES], uint64_t v0, uint8_t flags_enc,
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
	ok = spdr_pi_flags_open(e, flags_enc, &f) && f.rate == SPDR_RATE_3200 && dst != 0 && src != 0 &&
	     h->match(dst, src, f.private_call, h->ctx);
	dmrAesWipe(e, sizeof(e));
	if (!ok) {
		dmrAesWipe(&c0, sizeof(c0));
		return false;
	}
	memcpy(new_lc, lc, sizeof(new_lc));	// lc may be a candidate that is cleared now
	call_end(r, h);
	r->lcs = r->pis = 0;
	r->have_le = false;
	r->raw_have = r->part_have = 0;
	heard(r, now);
	memcpy(r->call_lc, new_lc, SPDR_LC_BYTES);
	r->call_v0 = v0;
	r->call_flags = flags_enc;
	r->c0 = c0;
	dmrAesWipe(&c0, sizeof(c0));
	r->grid = grid;
	r->have_grid = true;
	r->fit_ms = (int32_t)(grid - now) > 0 ? grid : now;	// 390 ms from the time the voice is due
	r->playing = true;
	h->begin(dst, src, f.private_call, f.rate, late, h->ctx);
	return true;
}

static bool open_pi(spdr_rx32_t *r, const spdr_key_t *key, const uint8_t *lc, const spdr_rx32_pi_t *pi, uint32_t now,
		    const spdr_rx_host_t *h)
{
	uint32_t start = pi->start;
	uint64_t v0;
	uint8_t flags_enc;

	if (!spdr_pi_parse(pi->raw, &v0, &flags_enc) || !open_call(r, key, lc, v0, flags_enc, start, false, now, h))
		return false;
	for (int i = 0; i < 6; i++)	// what was heard before is of another count
		r->vpos[i] = r->rpos[i] = NONE;
	r->newest = NONE;
	// The header may have come under the voice already: the blocks that are past are past
	int32_t p = floor_div((int32_t)(now - start), BURST_MS);
	r->next = p > 0 ? (p + 1) / 2 : 0;
	return true;
}

static bool open_le(spdr_rx32_t *r, const spdr_key_t *key, const uint8_t *lc, uint32_t now, const spdr_rx_host_t *h)
{
	int32_t off = r->le_off;

	if (!r->have_le || !open_call(r, key, lc, r->le_v0, r->le_flags, r->grid - (uint32_t)(off * ROUND_MS), true, now, h))
		return false;
	// The bursts that wait get the call's numbers: whole rounds, so each keeps its place
	for (int i = 0; i < 6; i++) {
		if (r->vpos[i] != NONE)
			r->vpos[i] += 6 * off;
		if (r->rpos[i] != NONE)
			r->rpos[i] += 6 * off;
	}
	r->newest += 6 * off;
	r->next = r->newest >= 5 ? (r->newest - 4) / 2 : 0;	// the oldest block still here
	return true;
}

static bool try_all(spdr_rx32_t *r, const spdr_key_t *key, uint32_t now, const spdr_rx_host_t *h)
{
	for (uint8_t i = r->lcs; i-- > 0;) {
		for (uint8_t j = r->pis; j-- > 0;)
			if (open_pi(r, key, r->lc[i], &r->pi[j], now, h))
				return true;
		if (!r->playing && open_le(r, key, r->lc[i], now, h))
			return true;
	}
	return false;
}

void spdr_rx32_lc(spdr_rx32_t *r, const spdr_key_t *key, const uint8_t lc[SPDR_LC_BYTES], bool embedded, uint8_t slot, uint32_t now,
		  const spdr_rx_host_t *h)
{
	(void)slot;
	heard(r, now);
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

void spdr_rx32_pi(spdr_rx32_t *r, const spdr_key_t *key, const uint8_t air[SPDR_PI_BYTES], uint8_t slot, uint32_t now,
		  const spdr_rx_host_t *h)
{
	uint8_t pi[SPDR_PI_BYTES], flags_enc;
	uint16_t ms = spdr_pi_ms(air[1]);
	uint32_t start = slot2_time(now, slot) + ms;
	uint64_t v0;

	heard(r, now);
	if (ms == 0)
		return;
	memcpy(pi, air, sizeof(pi));
	pi[1] = SPDR_FID;	// the forms are one candidate
	if (!spdr_pi_parse(pi, &v0, &flags_enc))
		return;
	if (r->playing && v0 == r->call_v0) {
		// The playing call's key again: before its first voice the newest one gives the time, after that none does
		if (r->newest == NONE && flags_enc == r->call_flags && (int32_t)(r->grid - now) > 0)
			r->grid = r->fit_ms = start;
		return;
	}
	for (uint8_t i = 0; i < r->pis; i++) {
		if (memcmp(r->pi[i].raw, pi, SPDR_PI_BYTES) == 0) {
			r->pi[i].start = start;
			return;
		}
	}
	if (r->pis == SPDR_RX_CANDIDATES) {
		memmove(&r->pi[0], &r->pi[1], sizeof(r->pi[0]) * (SPDR_RX_CANDIDATES - 1));
		r->pis--;
	}
	spdr_rx32_pi_t *p = &r->pi[r->pis++];

	memcpy(p->raw, pi, SPDR_PI_BYTES);
	p->start = start;
	for (uint8_t i = r->lcs; i-- > 0;)
		if (open_pi(r, key, r->lc[i], p, now, h))
			return;
}

static uint8_t ones(uint32_t v)
{
	uint8_t n = 0;

	for (; v != 0; v &= v - 1)
		n++;
	return n;
}

// The 18 late join bits the call's burst pos must have
static uint32_t late_of(uint64_t v0, uint8_t flags_enc, int32_t pos)
{
	uint8_t late[SPDR32_LATE_BYTES];

	spdr32_late(v0, flags_enc, (uint16_t)(pos / 6), late);
	return spdr32_late_burst(late, (uint8_t)(pos % 6));
}

// A whole round of late join bits: the start number, the flags and the round
static bool take_late(spdr_rx32_t *r, const uint32_t part[6], int32_t s, const spdr_key_t *key, uint32_t now, const spdr_rx_host_t *h)
{
	uint16_t l;
	uint64_t v0;
	uint8_t flags_enc;

	if (r->have_le || !spdr32_late_open(part, &l, &v0, &flags_enc))
		return false;
	r->have_le = true;
	r->le_v0 = v0;
	r->le_flags = flags_enc;
	r->le_off = l - s;
	return try_all(r, key, now, h);
}

// A good block of another call, or one that is right by chance, is none of ours: while a call plays, the block's late join bits must be
// the call's
static bool block_ours(const spdr_rx32_t *r, const spdr32_block_t *b, int32_t n)
{
	return !r->playing || (b->late[0] == late_of(r->call_v0, r->call_flags, 2 * n) && b->late[1] == late_of(r->call_v0, r->call_flags, 2 * n + 1));
}

// A block repaired with slot 1: the CRC-6 is right, and few enough of the known repair bits are wrong
static bool repair_fits(const spdr32_block_t *b)
{
	return b->good && SPDR32_WRONG_ONE_IN * b->wrong <= b->seen;
}

// Block n is due
static void open_block(spdr_rx32_t *r, const spdr_key_t *key, int32_t n, uint32_t now, const spdr_rx_host_t *h)
{
	const int8_t *v[2], *p[2], *none[2] = { NULL, NULL };
	spdr32_block_t b = { .good = false };
	bool any = false, slot1 = true;

	for (int i = 0; i < 2; i++) {
		int32_t at = 2 * n + i, late = at + 2 * SPDR32_LATER;

		v[i] = r->vpos[at % 6] == at ? r->v[at % 6] : NULL;
		p[i] = r->rpos[late % 6] == late ? r->r[late % 6] : NULL;
		any = any || p[i] != NULL;
	}
	// Is the block good? With both slots
	if (any) {
		spdr32_open(v, p, &r->work, &b);
		b.good = repair_fits(&b) && block_ours(r, &b, n);
	}
	// Step 2: again without a slot 2 burst that looks like another call's: it bends the repair
	if (!b.good && r->playing && any) {
		const int8_t *w[2] = { v[0], v[1] };

		for (int i = 0; i < 2; i++)
			if (v[i] != NULL && ones(spdr32_late_raw(v[i]) ^ late_of(r->call_v0, r->call_flags, 2 * n + i)) >= SPDR32_LATE_DOUBT)
				w[i] = NULL;
		if (w[0] != v[0] || w[1] != v[1]) {
			spdr32_open(w, p, &r->work, &b);
			b.good = repair_fits(&b) && block_ours(r, &b, n);
		}
	}
	// Step 3: from slot 2 alone, both bursts of it
	if (!b.good && v[0] != NULL && v[1] != NULL) {
		slot1 = false;
		spdr32_open(v, none, &r->work, &b);
		b.good = b.good && block_ours(r, &b, n);
	}

	if (r->playing) {
		if (b.good) {
			uint8_t ks[SPDR32_KS_BYTES];

			spdr32_ks(key, r->c0, (uint16_t)(n / 3), ks);
			for (int i = 0; i < SPDR32_BLOCK_VOICE; i++)
				b.enc[i] ^= ks[SPDR32_BLOCK_VOICE * (n % 3) + i];
			dmrAesWipe(ks, sizeof(ks));
			if (slot1) {	// so its slot 1 bursts fit: the call timer from the last one heard. Slot 2's counted when they came
				uint32_t t = r->grid + (uint32_t)(BURST_MS * (2 * n + (p[1] != NULL ? 5 : 4)) - 30);

				if ((int32_t)(t - r->fit_ms) > 0)
					r->fit_ms = t;
			}
			h->block(b.enc, h->ctx);
			dmrAesWipe(&b, sizeof(b));
		} else {
			h->block(NULL, h->ctx);
		}
		return;
	}
	if (!b.good)
		return;
	if (r->part_have == 0 || r->part_s != n / 3) {
		r->part_have = 0;
		r->part_s = n / 3;
	}
	r->part[2 * (n % 3)] = b.late[0];
	r->part[2 * (n % 3) + 1] = b.late[1];
	r->part_have |= (uint8_t)(1u << (n % 3));
	if (r->part_have == 7)
		(void)take_late(r, r->part, n / 3, key, now, h);
}

// Every block whose last repair burst is period upto's or an earlier one's
static void open_due(spdr_rx32_t *r, const spdr_key_t *key, int32_t upto, uint32_t now, const spdr_rx_host_t *h)
{
	while (2 * r->next + 5 <= upto) {
		int32_t n = r->next++;

		open_block(r, key, n, now, h);	// (may open a call: next and the count are then the call's, and upto is behind them)
	}
}

// The number of a burst b heard at t (slot 2's time). False: more than 90 ms off, not of this count
static bool locate(const spdr_rx32_t *r, uint32_t t, uint8_t b, int32_t *pos, int32_t *off)
{
	int32_t d = (int32_t)(t - r->grid) - BURST_MS * b, s = floor_div(d + ROUND_MS / 2, ROUND_MS);

	*off = d - s * ROUND_MS;
	*pos = 6 * s + b;
	return r->have_grid && s >= 0 && *off <= SPDR_RX_WINDOW_MS && *off >= -SPDR_RX_WINDOW_MS;
}

void spdr_rx32_voice(spdr_rx32_t *r, const spdr_key_t *key, const uint8_t v[SPDR_VOICE_BYTES], const int8_t *soft, uint8_t burst,
		     uint8_t slot, uint32_t now, const spdr_rx_host_t *h)
{
	const uint32_t t = slot2_time(now, slot);
	int32_t s, off, pos;
	uint32_t raw = 0;
	int8_t *to;

	if (burst >= 6 || slot < 1 || slot > 2)
		return;
	spdr_rx32_poll(r, key, now, h);
	heard(r, now);
	if (slot == 2) {
		for (unsigned j = 192; j < 210; j++) {
			unsigned a = 77 * j % SPDR32_BITS;
			raw = raw << 1 | (v[a >> 3] >> (7 - (a & 7)) & 1u);
		}
	}
	if (!locate(r, t, burst, &pos, &off)) {
		// A playing call's count stays. Before that slot 2 alone gives it: another call in slot 1 must not break it
		if (r->playing || slot == 1)
			return;
		bursts_forget(r);
		r->have_grid = true;
		r->grid = t - (uint32_t)(BURST_MS * burst);
		pos = burst;
		off = 0;
	}
	if (r->playing && pos >= 6 * (int32_t)SPDR_L_MOD)
		return;
	if (r->newest != NONE && pos < r->newest)
		return;			// repeated or out of order
	if ((slot == 2 ? r->vpos : r->rpos)[burst] == pos)
		return;
	// What is due goes out before its places are taken
	open_due(r, key, pos - 1, now, h);
	if (!locate(r, t, burst, &pos, &off))	// a call may have opened: its count
		return;
	s = pos / 6;
	if (slot == 2 && r->playing) {
		uint8_t wrong = ones(raw ^ late_of(r->call_v0, r->call_flags, pos));

		if (wrong > SPDR32_LATE_USE)
			return;		// another call's: as if it were missing
		if (wrong <= SPDR32_LATE_FIT) {
			r->fit_ms = now;
			off /= 8;	// the count follows the sender's clock, 4 ms a burst at most
			r->grid += (uint32_t)(off > 4 ? 4 : off < -4 ? -4 : off);
		}
	}
	r->newest = pos;
	to = slot == 2 ? r->v[burst] : r->r[burst];
	if (soft != NULL)
		memcpy(to, soft, SPDR32_BITS);
	else
		spdr32_hard(v, to);
	(slot == 2 ? r->vpos : r->rpos)[burst] = pos;
	if (slot == 2 && !r->playing) {
		if (r->raw_have == 0 || r->raw_s != s) {
			r->raw_have = 0;
			r->raw_s = s;
		}
		r->raw[burst] = raw;
		r->raw_have |= (uint8_t)(1u << burst);
		if (r->raw_have == 0x3F)
			(void)take_late(r, r->raw, s, key, now, h);
	}
	// Slot 1's burst completes a block. When it was missing, slot 2's of the same period says so
	// (The early copy of the repair bits, in a call's periods 0 to 3, belongs to no block here and is never used)
	open_due(r, key, r->newest, now, h);
}

void spdr_rx32_terminator(spdr_rx32_t *r, const uint8_t lc[SPDR_LC_BYTES], const spdr_rx_host_t *h)
{
	if (r->playing) {
		if (memcmp(lc, r->call_lc, SPDR_LC_BYTES) != 0)
			return;		// another call's
		call_end(r, h);		// the two blocks that still wait are silence
		reception_reset(r);
		return;
	}
	for (uint8_t i = 0; i < r->lcs; i++) {
		if (memcmp(lc, r->lc[i], SPDR_LC_BYTES) == 0) {
			reception_reset(r);
			return;
		}
	}
	if (r->lcs == 0)
		reception_reset(r);
}

void spdr_rx32_retry(spdr_rx32_t *r, const spdr_key_t *key, uint32_t now, const spdr_rx_host_t *h)
{
	if (!r->playing)
		(void)try_all(r, key, now, h);
}

void spdr_rx32_poll(spdr_rx32_t *r, const spdr_key_t *key, uint32_t now, const spdr_rx_host_t *h)
{
	// A period whose bursts did not come: the blocks that waited for them are due 60 ms after its slot 2
	if (r->playing && key == NULL) {	// taken away under the call
		call_end(r, h);
		reception_reset(r);
	}
	if (r->have_grid)
		open_due(r, key, floor_div((int32_t)(now - r->grid), BURST_MS) - 1, now, h);
	if (r->playing && over(now, r->fit_ms, SPDR_RX_TIMER_MS)) {
		// Only the repair of its block shows if a slot 1 burst fits. One that still waits for that holds the call, a block at most
		bool waits = false;

		for (int i = 0; i < 6; i++)
			waits = waits || (r->rpos[i] != NONE && r->rpos[i] >= 2 * (r->next + SPDR32_LATER));
		if (!waits || over(now, r->fit_ms, SPDR_RX_TIMER_MS + SPDR32_HOLD_MS))
			call_fade(r, now, h);
	}
	if (!r->playing && r->active && over(now, r->heard_ms, SPDR_RX_TIMER_MS))
		reception_reset(r);
}
