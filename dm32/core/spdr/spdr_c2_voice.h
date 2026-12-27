// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR's voice coder on the radio: Codec 2 (spdr_c2.h) behind spdr_coder_t (spdr_voice.h), between the call
 * task and the sound stream's 20 ms blocks.
 *
 * Three tasks meet here and none waits for another:
 *   call task   start, stop, pull, play, mute (spdr_coder_t)
 *   audio task  spdr_c2_voice_mic and spdr_c2_voice_spk, once per 20 ms block
 *   coder task  spdr_c2_voice_work: opens and closes the coder, encodes and decodes. Codec 2 runs only here, on this
 *               task's stack, and this task is the lowest of the three. After each frame it rests as long as
 *               spdr_c2_rest_ms says: a coder that is too slow for the frame rate costs sound, never the call itself
 * A frame the coder has no time for is dropped and counted: the air gets the silence frame in its place and the
 * speaker a gap, never late sound (as the UV390: a full line drops the frame). An over's first frames are coded while its
 * headers go out and wait for them, up to 320 ms, as on the UV390: the whole over then runs that much behind.
 */
#ifndef S6_SPDR_C2_VOICE_H
#define S6_SPDR_C2_VOICE_H

#include <stdbool.h>
#include <stdint.h>

#define SPDR_C2_BLOCK	160	// the stream's block: 20 ms (hal_audio.h AUDIO_BLOCK_SAMPLES), half a frame
#define SPDR_C2_FRAME_MS	40	// a coder that takes longer than this for a frame can't keep up

// Times of one kind of work, in microseconds, since the start or the last reset. The mean is sum / n (the sum wraps
// after 71 minutes of work)
typedef struct {
	uint32_t n, min, max, sum;
} spdr_c2_time_t;

typedef struct {
	uint32_t tx_frames;	// frames encoded, here always 40 ms (2400 and 3200: two coder frames)
	uint32_t tx_dropped;	// frames of microphone sound not sent: the coder was still at an earlier one, or no room to wait
	uint32_t rx_frames;	// frames decoded (or played as nothing: gain 0)
	uint32_t rx_dropped;	// received frames not decoded: the coder was still at an earlier one
	uint32_t rx_gaps;	// 20 ms blocks of a call that played with no sound ready
	// One frame's encode and decode: the coder task's own time (interrupts included, no other task), and on the clock
	spdr_c2_time_t enc_run, dec_run, enc_wall, dec_wall;
} spdr_c2_stats_t;

// Makes this the coder of spdr_voice. wake: the coder task has work (call and audio task; NULL: none). stream: a call
// or an over starts, the sound stream must run and bring its blocks here (call task; NULL: none). run_us, wall_us:
// microseconds the coder task has run, and on the clock, for the statistics (NULL, the release: no times)
void spdr_c2_voice_init(void (*wake)(void), void (*stream)(void), uint32_t (*run_us)(void), uint32_t (*wall_us)(void));
// The coder task's step: one thing that waits. True: something was done, call again; false: sleep until wake
bool spdr_c2_voice_work(void);
// How long the coder task must sleep now, after busy_ms without a sleep. It runs above the screen and the idle task
// (which feeds the watchdog): while it keeps up it sleeps by itself, waiting for the next frame, and never comes here
// with more than a frame's time. Slower than that it would never sleep, so it leaves the others a fifth of the time.
// Just fast enough it would leave them next to nothing: they get 4 ms of every frame's time, a tenth, for at most one
// frame in 14 dropped (busy_ms is on the clock: the sound, modem and radio tasks' time is in it)
#define SPDR_C2_REST_MIN_MS	4u
static inline uint32_t spdr_c2_rest_ms(uint32_t busy_ms)
{
	return busy_ms <= SPDR_C2_FRAME_MS - SPDR_C2_REST_MIN_MS ? 0 :
	       busy_ms < SPDR_C2_FRAME_MS ? SPDR_C2_REST_MIN_MS : busy_ms / 4u;
}
// The stream's block, audio task. mic: the microphone's samples. spk: the block to play; false: no call plays
bool spdr_c2_voice_sending(void);	// an over runs
void spdr_c2_voice_mic(const int16_t pcm[SPDR_C2_BLOCK]);
bool spdr_c2_voice_spk(int16_t pcm[SPDR_C2_BLOCK]);
void spdr_c2_voice_stats(spdr_c2_stats_t *out);
void spdr_c2_voice_reset_stats(void);

#endif
