// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR: the receiver of an SPDR channel. Pure
 * logic: bursts and the time in, calls and voice out. It alone decides on an SPDR channel; the DMR call rules see
 * nothing there.
 *
 * Waiting. A reception keeps up to 3 LCs and 3 PI headers (their public bytes) and one start value from the late-entry
 * bits, and tries every pair. A pair opens a call when, with the channel's key, the destination is one of ours (that
 * 24-bit match is the key check) and the flags are valid. A pair that fails keeps listening.
 *
 * Time. Superframe l of the call begins at grid + 360 l ms. From a PI header the grid is its time + 60, 180 or 300 ms, as
 * its countdown says; the same header again before the first voice burst sets it anew. From late
 * entry it is the grid of the bursts, moved by the l they carry. A burst more than 90 ms off is not the call's.
 *
 * Playing. The 12 clear late-entry bits of a burst are known in advance. A burst that does not fit them is muted; after
 * one the test is stricter until a burst fits in all 12 or two in a row do, the first of them held silent. The call ends by its own terminator, by a burst that does not fit
 * 390 ms or more after the last that did, or 390 ms after anything was heard. It may then resume for 5 s, only on bursts that fit its timing and its bits, and through the key
 * check again. A new header takes over only when its own pair opens.
 *
 * The superframe check of 7.3 step 6 (more than 14 of 72 clear bits wrong, twice in a row) needs no code here: only a
 * superframe of six fitting bursts is judged, and those have 12 wrong bits at most.
 *
 * Nothing secret is kept after a call: c0, E and the IDs are wiped with it.
 */
#ifndef S6_SPDR_RX_H
#define S6_SPDR_RX_H

#include "spdr/spdr_core.h"

#define SPDR_RX_CANDIDATES	3
#define SPDR_RX_TIMER_MS	390u	// 13 slots: both the reception timer and the call timer
#define SPDR_RX_RESUME_MS	5000u
#define SPDR_RX_RESUME_TRIES	6
#define SPDR_RX_WINDOW_MS	90
#define SPDR_VOICE_BYTES	27	// a voice burst: 3 frames

typedef struct {
	// Is this destination ours: the channel's contact, a group of its RX list, or (private) our own ID (7.6). Nothing
	// else may pass here, a monitor function neither: with a wrong key the destination is noise.
	// src: our own over echoed by the repeater is not a call for us
	bool (*match)(uint32_t dst, uint32_t src, bool private_call, void *ctx);
	void (*begin)(uint32_t dst, uint32_t src, bool private_call, uint8_t rate, bool late, void *ctx);
	void (*voice)(const uint8_t v[SPDR_VOICE_BYTES], uint8_t burst, void *ctx);	// decrypted, places 45-48 zero
	void (*lost)(void *ctx);	// a burst of the call that is not played: 3 erasures
	void (*end)(void *ctx);
	void *ctx;
	// A position packet that passed every check and whose destination is ours (packet_dst). v0: its call's public
	// start value. fix false: "no fix" inside. May be NULL
	void (*position)(uint64_t v0, uint32_t src, bool fix, int32_t lat_e7, int32_t lon_e7, void *ctx);
	// Is a position packet's destination ours: our own ID, the channel's contact (group or private), or a group of
	// its RX list, as the UV390 1.5.0 has it (its crypto/spdr_rx.c, destinationOk). NULL: match, as either call type
	bool (*packet_dst)(uint32_t dst, void *ctx);
	// 3200 (spdr_rx32.h): a block of the call, 6 coder frames of 8 bytes, decrypted. NULL: it could not be repaired
	void (*block)(const uint8_t *frames, void *ctx);
} spdr_rx_host_t;

typedef struct {
	uint8_t raw[SPDR_PI_BYTES];	// with the plain mark
	uint32_t ms;			// the voice starts 60 ms after this
} spdr_rx_pi_t;

typedef struct {
	// The reception
	bool active;		// something of a call is being heard
	uint32_t heard_ms;	// the reception timer
	uint8_t lc[SPDR_RX_CANDIDATES][SPDR_LC_BYTES];
	uint8_t lcs;
	spdr_rx_pi_t pi[SPDR_RX_CANDIDATES];
	uint8_t pis;
	// Its time grid and late entry (while waiting)
	bool have_grid;
	uint32_t grid;		// burst A of the grid's superframe 0
	int32_t last_pos;	// 6 s + b of the last burst taken
	int32_t air_s;		// the superframe being gathered
	spdr_le_air_rx_t air;
	spdr_le_rx_t le;
	int32_t le_off;		// l - s of the pieces
	bool have_le;		// a whole start value
	uint64_t le_v0;
	uint8_t le_flags;
	int32_t le_v0_off;

	// The call that plays
	bool playing;
	uint8_t call_lc[SPDR_LC_BYTES];	// public
	uint64_t call_v0;		// public
	uint8_t call_flags;		// public: encrypted
	uint64_t c0;			// secret
	uint32_t call_grid;		// burst A of superframe 0
	uint32_t fit_ms;		// the call timer
	int32_t pos;			// 6 l + b of the last fitting burst, -1 none
	int32_t out_pos;		// of the last one given out, as voice or as lost
	bool strict;			// after a muted burst
	uint8_t fits;			// fitting bursts in a row since

	// The last start value refused for its rate code: its position packet shows nothing either (public)
	bool have_bad_v0;
	uint64_t bad_v0;

	// The call that ended without a terminator: public bytes only
	bool resume;
	uint32_t resume_ms;
	uint8_t resume_tries, resume_near;
	uint8_t resume_lc[SPDR_LC_BYTES];
	uint64_t resume_v0;
	uint8_t resume_flags;
	uint32_t resume_grid;
	int32_t resume_pos;
} spdr_rx_t;

void spdr_rx_init(spdr_rx_t *r);
// The channel is left, the key changes, or we transmit: the call ends, everything is forgotten
void spdr_rx_stop(spdr_rx_t *r, const spdr_rx_host_t *h);
// key NULL: no key in the radio: nothing opens. An LC (of a voice LC header, or embedded in the voice)
void spdr_rx_lc(spdr_rx_t *r, const spdr_key_t *key, const uint8_t lc[SPDR_LC_BYTES], bool embedded, uint32_t now,
		const spdr_rx_host_t *h);
void spdr_rx_pi(spdr_rx_t *r, const spdr_key_t *key, const uint8_t pi[SPDR_PI_BYTES], uint32_t now, const spdr_rx_host_t *h);
void spdr_rx_voice(spdr_rx_t *r, const spdr_key_t *key, const uint8_t v[SPDR_VOICE_BYTES], uint8_t burst, uint32_t now,
		   const spdr_rx_host_t *h);
void spdr_rx_terminator(spdr_rx_t *r, const uint8_t lc[SPDR_LC_BYTES], const spdr_rx_host_t *h);
// What is ours changed (another RX list or contact) with the call still on the air: every pair is tried again
void spdr_rx_retry(spdr_rx_t *r, const spdr_key_t *key, uint32_t now, const spdr_rx_host_t *h);
// Was the call with this start value refused for its rate code?
bool spdr_rx_refused(const spdr_rx_t *r, uint64_t v0);
// The timers. Call it often (every 20 ms or so)
void spdr_rx_poll(spdr_rx_t *r, uint32_t now, const spdr_rx_host_t *h);

#endif
