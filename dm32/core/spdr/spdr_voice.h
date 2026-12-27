// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR voice between the call stack (72-bit air frames, already decrypted on receive and not yet encrypted on send) and
 * the voice coder. Codec 2 at 3200, 2400, 1600 or 1200. Everything here goes in units of
 * 40 ms, a pair of 20 ms DMR frames: F1 the even frame of the superframe, F2 the odd one. A pair never crosses a
 * superframe. 1600 and 1200: the pair carries one coder frame. 2400: each DMR frame carries one of its own, and is lost or
 * played by itself.
 * 3200 (both time slots, spdr_32.h) has no DMR frames and its own repair code: a frame here is the codec frame's 8 bytes in the
 * first 8 of the 9, a lost one was not repaired, and each is played or lost by itself, as at 2400.
 *
 * The coder (spdr_c2.c) is reached through spdr_coder_t, whole units in and out.
 *
 * Sending: the source gives the call stack a frame for every 20 ms place, always: a pair when the coder has one,
 * else two silence frames, which go out encrypted like any other. So a pair always starts on an even frame.
 * Receiving: a pair plays when both frames came, neither is the silence frame and at least one C0 decoded (1600: and the
 * copy in place of the other one has the right parity); a 2400 frame when it came, is not the silence frame and its C0
 * decoded. Anything else is an erasure: the last good coder frame again at 1/2, 1/4 and 1/8 of the sound, then nothing (as the UV390).
 */
#ifndef S6_SPDR_VOICE_H
#define S6_SPDR_VOICE_H

#include <stdbool.h>
#include <stdint.h>
#include "dmr/call/dmr_call.h"

// 40 ms as Codec 2's encoder packs them, b0 = the top bit of byte 0. 1200: 6 bytes, b47 spare; 1600: 8 bytes; 2400: two
// frames of 6 bytes, b46 and b47 of each spare; 3200: two frames of 8. The bytes behind are 0
#define SPDR_C2_BYTES		16
#define SPDR_C2_HALF		6	// 2400: where the second frame starts
#define SPDR_PLACES		49
#define SPDR_ERASURE_REPEATS	3	// erasures in a row covered by the last good frame

// The 49 places of F1 and F2 for a unit (4.3, 4.5, 4.6), one place a byte, places 45-48 zero (the late-entry bits go there)
void spdr_places_pair(uint8_t rate, const uint8_t c2[SPDR_C2_BYTES], uint8_t f1[SPDR_PLACES], uint8_t f2[SPDR_PLACES]);
// And back, 1600 and 1200. f1_ok, f2_ok: the frame's C0 decoded; a frame whose C0 failed takes its places 0-11 from the
// copy in the other one. False: both failed, or (1600) the copy's parity is wrong: nothing to trust
bool spdr_unplaces_pair(uint8_t rate, const uint8_t f1[SPDR_PLACES], bool f1_ok, const uint8_t f2[SPDR_PLACES], bool f2_ok,
			uint8_t c2[SPDR_C2_BYTES]);
// 2400: one DMR frame's coder frame. L7.4 (b37) is never on the air and stays 0
void spdr_unplaces_2400(const uint8_t p[SPDR_PLACES], uint8_t c2[SPDR_C2_HALF]);
// Places 0-44 are the silence frame's (7.2): never played
bool spdr_places_silence(const uint8_t p[SPDR_PLACES]);

typedef struct {
	// Sending: the next 40 ms, if one is ready (false: silence goes out in its place)
	bool (*pull)(uint8_t c2[SPDR_C2_BYTES], void *ctx);
	// Receiving: 40 ms to play. gain_q8 of the first and of the second 20 ms, the same twice at 1600 and 1200. 256: a good
	// frame; 128, 64, 32: the last good one again, quieter; 0: nothing (its bytes are 0 and must not be decoded)
	void (*play)(const uint8_t c2[SPDR_C2_BYTES], const uint16_t gain_q8[2], void *ctx);
	// Sending, optional: PTT is up and the over goes on (the 300 ms hold, and from its end to the over's): the coder
	// takes in silence in place of the microphone, as the UV390 (its s6SpdrTxMicMute). An over starts not muted
	void (*mute)(bool mute, void *ctx);
	// A call or an over starts (fresh coder state, at this rate) and ends. Both optional
	void (*start)(bool tx, uint8_t rate, void *ctx);
	void (*stop)(bool tx, void *ctx);
	void *ctx;
} spdr_coder_t;

// NULL: no coder: every over is silence and nothing plays
void spdr_voice_set_coder(const spdr_coder_t *c);
bool spdr_voice_has_coder(void);
// The rate of the next over (SPDR_RATE_*; 1600 until set): the over's start sets it (spdr_call.c), so flags and voice agree. A received call's comes with its caller (dmr_caller_t.voice_rate)
void spdr_voice_set_tx_rate(uint8_t rate);
// The frame that goes out when none is ready (9 bytes): AMBE's silence, at 3200 the coder's own
const uint8_t *spdr_voice_silence(uint8_t rate);
// For dmr_call_set_voice on an SPDR channel. Never the AMBE path's: Codec 2 bits are noise to an AMBE decoder
const dmr_voice_sink_t *spdr_voice_sink(void);
const dmr_voice_source_t *spdr_voice_source(void);

#endif
