// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR at 3200: the receiver of a call in both time slots. Pure logic, beside spdr_rx.h, which has the other
 * rates: this one hears both slots of every SPDR channel and opens only calls whose flags say 3200.
 *
 * Time. Everything is counted in periods of 60 ms, by the time of slot 2: slot 1 comes 30 ms before it. pos = 6 l + b is the
 * burst's number in the call. While no call plays, the count begins at the first burst heard.
 *
 * Blocks. The bursts of the last 6 periods wait. Block n (bursts 2n and 2n + 1 of slot 2) is opened when the second of its
 * repair bursts is due, in period 2n + 5: so the sound of a call is always 240 ms late, with or without slot 1. The steps
 *: with both slots, good when the CRC-6 is right and at most 1/4 of the repair bits do not fit; then without a
 * slot 2 burst that looks like another call's; then from slot 2 alone; else it is lost. In a call, its late join bits must be the call's.
 *
 * Late join: one round's 108 bits, first as heard, then from repaired blocks. The CRC-24 finds wrong bits; the key check decides.
 *
 * Nothing secret is kept after a call.
 */
#ifndef S6_SPDR_RX32_H
#define S6_SPDR_RX32_H

#include "spdr/spdr_32.h"
#include "spdr/spdr_rx.h"

#define SPDR32_WRONG_ONE_IN	4u	// a repaired block is good with at most 1/4 of its known repair bits wrong. The only place
#define SPDR32_LATE_USE		5	// a slot 2 burst with more wrong late join bits (of 18) is another call's: not used
#define SPDR32_LATE_FIT		3	// ... with this many or fewer it keeps the call alive
#define SPDR32_LATE_DOUBT	3	// ... with this many or more, a block that failed is repaired again without it
#define SPDR32_HOLD_MS		150	// a slot 1 burst whose block is still to come holds the call this much longer

typedef struct {
	uint8_t raw[SPDR_PI_BYTES];	// with the plain mark
	uint32_t start;			// burst A of round 0 in slot 2
} spdr_rx32_pi_t;

typedef struct {
	// The reception
	bool active;
	uint32_t heard_ms;
	uint8_t lc[SPDR_RX_CANDIDATES][SPDR_LC_BYTES];
	uint8_t lcs;
	spdr_rx32_pi_t pi[SPDR_RX_CANDIDATES];
	uint8_t pis;
	// The bursts of the last 6 periods, place pos % 6
	bool have_grid;
	uint32_t grid;		// slot 2's burst at pos 0
	int32_t vpos[6], rpos[6];	// whose burst is there, -1: none
	spdr32_soft_t v[6], r[6];
	int32_t newest;		// the last pos heard of
	int32_t next;		// the next block to open
	// Late join
	uint32_t raw[6], part[6];	// as heard, and repaired
	int32_t raw_s, part_s;		// their round
	uint8_t raw_have, part_have;
	bool have_le;
	uint64_t le_v0;
	uint8_t le_flags;
	int32_t le_off;		// l - round of our count

	// The call that plays
	bool playing;
	uint8_t call_lc[SPDR_LC_BYTES];
	uint64_t call_v0;
	uint8_t call_flags;
	uint64_t c0;		// secret
	uint32_t fit_ms;	// the call timer. Before the first voice is due: when it is due

	// The call that ended without an end mark: public bytes only

	spdr32_work_t work;
} spdr_rx32_t;

void spdr_rx32_init(spdr_rx32_t *r);
void spdr_rx32_stop(spdr_rx32_t *r, const spdr_rx_host_t *h);
// As spdr_rx.h's. slot: 1 or 2
void spdr_rx32_lc(spdr_rx32_t *r, const spdr_key_t *key, const uint8_t lc[SPDR_LC_BYTES], bool embedded, uint8_t slot, uint32_t now,
		  const spdr_rx_host_t *h);
void spdr_rx32_pi(spdr_rx32_t *r, const spdr_key_t *key, const uint8_t pi[SPDR_PI_BYTES], uint8_t slot, uint32_t now,
		  const spdr_rx_host_t *h);
// soft: how sure each bit is (spdr32_soft_t), NULL: not known
void spdr_rx32_voice(spdr_rx32_t *r, const spdr_key_t *key, const uint8_t v[SPDR_VOICE_BYTES], const int8_t *soft, uint8_t burst,
		     uint8_t slot, uint32_t now, const spdr_rx_host_t *h);
void spdr_rx32_terminator(spdr_rx32_t *r, const uint8_t lc[SPDR_LC_BYTES], const spdr_rx_host_t *h);
void spdr_rx32_retry(spdr_rx32_t *r, const spdr_key_t *key, uint32_t now, const spdr_rx_host_t *h);
void spdr_rx32_poll(spdr_rx32_t *r, const spdr_key_t *key, uint32_t now, const spdr_rx_host_t *h);

#endif
