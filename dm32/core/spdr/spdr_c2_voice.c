// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// SPDR's voice coder on the radio: see spdr_c2_voice.h
#include "spdr/spdr_c2_voice.h"
#include <string.h>
#include "dmr/dmrAes.h"
#include "spdr/spdr_c2.h"
#include "spdr/spdr_voice.h"

#define LOAD(x)		__atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v)	__atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

enum { M_IDLE, M_SEND, M_RECEIVE };
#define QUEUE	4u	// received frames that wait (160 ms: at 3200 three come at once), power of two: what does not fit is dropped, not played late
// Coded frames that wait to be sent, power of two: 320 ms, as the UV390's line (its SPDR_TXQ_FRAMES). The coder starts
// with the over and the first voice burst is filled about 240 ms later, after the headers: what is said meanwhile waits
#define TXQUEUE	8u
#define RING	4u	// decoded blocks that wait for the stream (two frames), power of two
// Blocks a call waits before its first sound plays. A burst brings one coder frame, the next one two: 40 ms of sound for
// the first 60 ms
#define START_WAIT	2u

static void (*wake_fn)(void);
static void (*stream_fn)(void);
static uint32_t (*run_fn)(void);
static uint32_t (*wall_fn)(void);
static spdr_c2_stats_t stats;

// What the call task wants: every start and stop is a new number, so sound of an earlier call is never used
static uint8_t want_mode, want_rate, want_gen;
static bool tx_muted;

// Sending. The audio task gathers two blocks and hands the frame over when the place is free
static int16_t mic_frame[SPDR_C2_SAMPLES];
static uint16_t mic_n;
static uint8_t mic_gen;
static int16_t enc_in[SPDR_C2_SAMPLES];
static uint8_t enc_in_gen;
static bool enc_in_full;	// set by the audio task, cleared by the coder task
static struct {
	uint8_t c2[SPDR_C2_BYTES];
	uint8_t gen;
} txq[TXQUEUE];
static uint8_t txq_head, txq_tail;	// coder task, call task

// Receiving
static struct {
	uint8_t c2[SPDR_C2_BYTES];
	uint16_t gain_q8[2];
	uint8_t gen;
} rxq[QUEUE];
static uint8_t rxq_head, rxq_tail;	// call task, coder task
static struct {
	int16_t pcm[SPDR_C2_BLOCK];
	uint8_t gen;
} ring[RING];
static uint8_t ring_head, ring_tail;	// coder task, audio task
static uint8_t spk_gen;
static bool spk_playing;	// audio task: a block of this call has played
static uint8_t spk_wait;	// audio task: blocks still to wait before the first

// The coder task's own
static uint8_t w_gen, w_mode;
static int16_t w_pcm[SPDR_C2_SAMPLES];
static bool w_out;		// w_pcm is decoded sound that waits for room in the ring

static void wake(void)
{
	if (wake_fn != NULL)
		wake_fn();
}

// --- call task ---

static void set_mode(uint8_t mode, uint8_t rate)
{
	STORE(tx_muted, false);
	STORE(want_rate, rate);
	STORE(want_mode, mode);
	STORE(want_gen, (uint8_t)(want_gen + 1));
	wake();
}

// Coded frames an over's end left behind
static void drop_coded(void)
{
	while (txq_tail != LOAD(txq_head)) {
		memset(txq[txq_tail & (TXQUEUE - 1)].c2, 0, SPDR_C2_BYTES);
		STORE(txq_tail, (uint8_t)(txq_tail + 1));
	}
}

static void coder_start(bool tx, uint8_t rate, void *ctx)
{
	(void)ctx;
	set_mode(tx ? M_SEND : M_RECEIVE, rate);
	drop_coded();	// one the coder task was just handing over when the last over stopped
	if (stream_fn != NULL)
		stream_fn();
}

static void coder_stop(bool tx, void *ctx)
{
	(void)ctx;
	// The other side's late stop must not end what started after it
	if (want_mode == (tx ? M_SEND : M_RECEIVE))
		set_mode(M_IDLE, 0);
	if (tx)
		drop_coded();
}

static bool coder_pull(uint8_t c2[SPDR_C2_BYTES], void *ctx)
{
	(void)ctx;
	while (txq_tail != LOAD(txq_head)) {
		uint8_t t = txq_tail;
		bool ours = txq[t & (TXQUEUE - 1)].gen == want_gen;
		if (ours)
			memcpy(c2, txq[t & (TXQUEUE - 1)].c2, SPDR_C2_BYTES);
		memset(txq[t & (TXQUEUE - 1)].c2, 0, SPDR_C2_BYTES);
		STORE(txq_tail, (uint8_t)(t + 1));
		if (ours)
			return true;
	}
	return false;
}

static void coder_play(const uint8_t c2[SPDR_C2_BYTES], const uint16_t gain_q8[2], void *ctx)
{
	(void)ctx;
	if (want_mode != M_RECEIVE)
		return;
	uint8_t h = rxq_head;
	if ((uint8_t)(h - LOAD(rxq_tail)) >= QUEUE) {
		stats.rx_dropped++;
		return;
	}
	memcpy(rxq[h & (QUEUE - 1)].c2, c2, SPDR_C2_BYTES);
	memcpy(rxq[h & (QUEUE - 1)].gain_q8, gain_q8, sizeof(rxq[0].gain_q8));
	rxq[h & (QUEUE - 1)].gen = want_gen;
	STORE(rxq_head, (uint8_t)(h + 1));
	wake();
}

static void coder_mute(bool mute, void *ctx)
{
	(void)ctx;
	STORE(tx_muted, mute);
}

static const spdr_coder_t coder = {
	.pull = coder_pull, .play = coder_play, .mute = coder_mute, .start = coder_start, .stop = coder_stop, .ctx = NULL,
};

void spdr_c2_voice_init(void (*wake_cb)(void), void (*stream)(void), uint32_t (*run_us)(void), uint32_t (*wall_us)(void))
{
	wake_fn = wake_cb;
	stream_fn = stream;
	run_fn = run_us;
	wall_fn = wall_us;
	spdr_voice_set_coder(&coder);
}

// --- audio task ---

bool spdr_c2_voice_sending(void)
{
	return LOAD(want_mode) == M_SEND;
}

void spdr_c2_voice_mic(const int16_t pcm[SPDR_C2_BLOCK])
{
	uint8_t gen = LOAD(want_gen);
	if (LOAD(want_mode) != M_SEND) {
		if (mic_n != 0)
			memset(mic_frame, 0, sizeof(mic_frame));
		mic_n = 0;
		return;
	}
	if (gen != mic_gen) {
		mic_gen = gen;
		mic_n = 0;	// an over starts on a whole frame
	}
	// PTT is up and the over goes on: silence in place of the microphone (spdr_coder_t.mute)
	if (LOAD(tx_muted))
		memset(&mic_frame[mic_n], 0, SPDR_C2_BLOCK * sizeof(int16_t));
	else
		memcpy(&mic_frame[mic_n], pcm, SPDR_C2_BLOCK * sizeof(int16_t));
	mic_n += SPDR_C2_BLOCK;
	if (mic_n < SPDR_C2_SAMPLES)
		return;
	mic_n = 0;
	if (LOAD(enc_in_full)) {
		stats.tx_dropped++;	// the coder is still at an earlier frame: this one goes out as silence
		memset(mic_frame, 0, sizeof(mic_frame));
		return;
	}
	memcpy(enc_in, mic_frame, sizeof(enc_in));
	memset(mic_frame, 0, sizeof(mic_frame));
	enc_in_gen = gen;
	STORE(enc_in_full, true);
	wake();
}

bool spdr_c2_voice_spk(int16_t pcm[SPDR_C2_BLOCK])
{
	uint8_t gen = LOAD(want_gen);
	if (gen != spk_gen) {
		spk_gen = gen;
		spk_playing = false;
		spk_wait = START_WAIT;
	}
	if (LOAD(want_mode) != M_RECEIVE) {
		spk_playing = false;
		return false;
	}
	// Blocks of an earlier call are never played
	uint8_t t = ring_tail, h = LOAD(ring_head);
	while (t != h && ring[t & (RING - 1)].gen != gen)
		t++;
	if (t == h) {
		STORE(ring_tail, t);
		if (spk_playing) {
			stats.rx_gaps++;
			memset(pcm, 0, SPDR_C2_BLOCK * sizeof(int16_t));
		}
		return spk_playing;
	}
	if (spk_wait != 0) {
		STORE(ring_tail, t);
		spk_wait--;
		return false;
	}
	memcpy(pcm, ring[t & (RING - 1)].pcm, SPDR_C2_BLOCK * sizeof(int16_t));
	STORE(ring_tail, (uint8_t)(t + 1));
	spk_playing = true;
	wake();	// room in the ring: decoded sound may wait for it
	return true;
}

// --- coder task ---

static void count(spdr_c2_time_t *t, uint32_t us)
{
	if (t->n == 0 || us < t->min)
		t->min = us;
	if (us > t->max)
		t->max = us;
	t->sum += us;
	t->n++;
}

static void timed_encode(uint8_t bits[SPDR_C2_BYTES])
{
	if (run_fn == NULL || wall_fn == NULL) {
		spdr_c2_encode(bits, w_pcm);
		return;
	}
	uint32_t w0 = wall_fn(), r0 = run_fn();
	spdr_c2_encode(bits, w_pcm);
	count(&stats.enc_run, run_fn() - r0);
	count(&stats.enc_wall, wall_fn() - w0);
}

static void timed_decode(const uint8_t bits[SPDR_C2_BYTES], const uint16_t gain_q8[2])
{
	if (run_fn == NULL || wall_fn == NULL) {
		spdr_c2_decode(w_pcm, bits, gain_q8);
		return;
	}
	uint32_t w0 = wall_fn(), r0 = run_fn();
	spdr_c2_decode(w_pcm, bits, gain_q8);
	count(&stats.dec_run, run_fn() - r0);
	count(&stats.dec_wall, wall_fn() - w0);
}

// Decoded sound into the ring, when both of its blocks fit
static bool put_out(void)
{
	uint8_t h = ring_head;
	if ((uint8_t)(RING - (uint8_t)(h - LOAD(ring_tail))) < 2u)
		return false;
	for (unsigned b = 0; b < 2; b++) {
		memcpy(ring[(h + b) & (RING - 1)].pcm, &w_pcm[b * SPDR_C2_BLOCK], SPDR_C2_BLOCK * sizeof(int16_t));
		ring[(h + b) & (RING - 1)].gen = w_gen;
	}
	STORE(ring_head, (uint8_t)(h + 2));
	memset(w_pcm, 0, sizeof(w_pcm));
	w_out = false;
	return true;
}

bool spdr_c2_voice_work(void)
{
	// The call task writes the rate and the mode, then the number: a number read twice the same has its own
	uint8_t gen, mode, rate;
	do {
		gen = LOAD(want_gen);
		mode = LOAD(want_mode);
		rate = LOAD(want_rate);
	} while (gen != LOAD(want_gen));
	if (gen != w_gen) {
		// A call or an over starts or ends: nothing of the one before stays in the coder, in this task's sound, in
		// the ring or in the coded frames (one may have come after coder_stop's look). The other two tasks take
		// nothing of an earlier number, so they may be looking at those meanwhile
		w_gen = gen;
		w_mode = mode;
		spdr_c2_close();
		memset(w_pcm, 0, sizeof(w_pcm));
		w_out = false;
		for (unsigned b = 0; b < RING; b++)
			memset(ring[b].pcm, 0, sizeof(ring[b].pcm));
		for (unsigned b = 0; b < TXQUEUE; b++)
			memset(txq[b].c2, 0, SPDR_C2_BYTES);
		// Half a frame of the microphone. The audio task wipes it at its next block, but the stream may have stopped
		// with the over. That task runs above this one and writes here only while an over is on
		if (mode != M_SEND)
			memset(mic_frame, 0, sizeof(mic_frame));
		if (mode != M_IDLE)
			spdr_c2_open(mode == M_SEND, rate);
		return true;
	}
	if (LOAD(enc_in_full)) {
		uint8_t bits[SPDR_C2_BYTES];
		bool ours = w_mode == M_SEND && enc_in_gen == w_gen;	// else: left behind by an over that has ended
		if (ours)
			memcpy(w_pcm, enc_in, sizeof(w_pcm));
		memset(enc_in, 0, sizeof(enc_in));
		STORE(enc_in_full, false);
		if (ours) {
			timed_encode(bits);
			stats.tx_frames++;
			uint8_t h = txq_head;
			// No room: the call task did not take the frames before it: this one is dropped
			if (LOAD(want_gen) == w_gen && (uint8_t)(h - LOAD(txq_tail)) < TXQUEUE) {
				memcpy(txq[h & (TXQUEUE - 1)].c2, bits, SPDR_C2_BYTES);
				txq[h & (TXQUEUE - 1)].gen = w_gen;
				STORE(txq_head, (uint8_t)(h + 1));
			} else {
				stats.tx_dropped++;
			}
			dmrAesWipe(bits, sizeof(bits));	// (the compiler leaves out a memset here)
			memset(w_pcm, 0, sizeof(w_pcm));
		}
		return true;
	}
	if (w_out)
		return put_out();
	uint8_t t = rxq_tail;
	if (t == LOAD(rxq_head))
		return false;
	uint8_t c2[SPDR_C2_BYTES];
	uint16_t gain_q8[2] = { rxq[t & (QUEUE - 1)].gain_q8[0], rxq[t & (QUEUE - 1)].gain_q8[1] };
	bool ours = w_mode == M_RECEIVE && rxq[t & (QUEUE - 1)].gen == w_gen;
	memcpy(c2, rxq[t & (QUEUE - 1)].c2, SPDR_C2_BYTES);
	memset(rxq[t & (QUEUE - 1)].c2, 0, SPDR_C2_BYTES);
	STORE(rxq_tail, (uint8_t)(t + 1));
	if (ours) {
		// Gain 0: nothing plays for this frame and the decoder is not run (as the UV390's muted frame)
		if (gain_q8[0] == 0 && gain_q8[1] == 0)
			memset(w_pcm, 0, sizeof(w_pcm));
		else
			timed_decode(c2, gain_q8);
		stats.rx_frames++;
		w_out = true;
		(void)put_out();
	}
	dmrAesWipe(c2, sizeof(c2));
	return true;
}

void spdr_c2_voice_stats(spdr_c2_stats_t *out)
{
	*out = stats;
}

void spdr_c2_voice_reset_stats(void)
{
	memset(&stats, 0, sizeof(stats));
}
