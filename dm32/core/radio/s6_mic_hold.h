// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the start of the talk permit, and when the microphone gives silence while the radio sends (the UV390's functions/s6_talk_permit.h and s6_mic_hold.h). The same in FM, DMR and SPDR. Silent:
//   1. from the PTT press until S6_PERMIT_GAP_MS after the talk permit; with the tone off on an SPDR channel until its first
//      voice burst: nothing said before it is sent;
//   2. while any tone of the radio sounds, and S6_MIC_HOLD_TAIL_MS after it for its echo;
//   3. from the moment PTT is let go, or the time-out, until the call has ended.
// Only for a board that plays tones while it sends. 1 does not hold when no talk permit will sound; if it never comes the
// hold ends by itself, so the microphone never stays shut. Pure logic
#ifndef S6_MIC_HOLD_H
#define S6_MIC_HOLD_H

#include <stdbool.h>
#include <stdint.h>

#define S6_PERMIT_TONE_MS	146u	// the pips
#define S6_PERMIT_LINK_MS	394u	// they never start sooner after the first burst on the air: they end with an SPDR call's start
#define S6_PERMIT_GAP_MS	60u	// from their end to the open microphone: an SPDR call's first voice burst, silent
#define S6_PERMIT_PERIOD_MS	60u	// a burst
#define S6_SPDR_VOICE_MS	540u	// an SPDR call's first voice burst with no extra header
#define S6_MIC_HOLD_TAIL_MS	40u
#define S6_MIC_HOLD_SPARE_MS	1000u	// how late the tone may be, on top of its delay

static inline uint16_t s6_permit_start_ms(uint16_t delay_ms)
{
	return delay_ms > S6_PERMIT_LINK_MS ? delay_ms : S6_PERMIT_LINK_MS;
}

// SPDR: a longer delay puts whole periods of call headers in front, so the tone still ends with them
static inline uint8_t s6_permit_lead(uint16_t delay_ms)
{
	return delay_ms > S6_PERMIT_LINK_MS ? (uint8_t)((delay_ms - S6_PERMIT_LINK_MS + S6_PERMIT_PERIOD_MS - 1u) / S6_PERMIT_PERIOD_MS) : 0;
}

// DMR and SPDR count a longer delay in whole bursts, rounded up (the UV390's s6SpdrStartToneDelay)
static inline uint16_t s6_permit_start_bursts_ms(uint16_t delay_ms)
{
	return (uint16_t)(S6_PERMIT_LINK_MS + s6_permit_lead(delay_ms) * S6_PERMIT_PERIOD_MS);
}

// Written by the radio task, read by the audio side at any moment: every change goes from silent to silent, or in one write
typedef struct {
	volatile bool waiting, sounding, sounded, let_go;
	volatile bool timed, up;	// silent for open_ms after the transmission is up
	volatile uint32_t since, limit, quiet_at, open_ms;
} s6_mic_hold_t;

// PTT pressed. comes: a talk permit will sound, delay_ms after the transmission is up. open_ms: silent for this long after
// it is up whatever sounds, 0 = no such time
static inline void s6_mic_hold_start(s6_mic_hold_t *h, uint32_t now, bool comes, uint32_t delay_ms, uint32_t open_ms)
{
	h->waiting = h->timed = false;
	h->up = false;
	h->since = now;
	h->limit = (open_ms > delay_ms ? open_ms : delay_ms) + S6_MIC_HOLD_SPARE_MS;
	h->open_ms = open_ms;
	h->timed = open_ms != 0;
	h->waiting = comes;
	h->let_go = false;
}

// The transmission is up: waking a repeater can take seconds, so the wait counts from here
static inline void s6_mic_hold_up(s6_mic_hold_t *h, uint32_t now)
{
	h->since = now;
	h->up = true;
}

// The talk permit is asked for now and sounds from starts on: late (another tone was in its way), the microphone opens later too
static inline void s6_mic_hold_late(s6_mic_hold_t *h, uint32_t starts)
{
	uint32_t open = starts - h->since + S6_PERMIT_TONE_MS + S6_PERMIT_GAP_MS;

	if (h->timed && h->up && open > h->open_ms)
		h->open_ms = open;
}

// A tone sounds from now on, or none does. permit: it is the talk permit
static inline void s6_mic_hold_tone(s6_mic_hold_t *h, uint32_t now, bool sounds, bool permit)
{
	if (sounds) {
		h->sounding = true;
		if (permit)
			h->waiting = false;
	} else if (h->sounding) {
		h->quiet_at = now;
		h->sounded = true;
		h->sounding = false;
	}
}

static inline void s6_mic_hold_ptt(s6_mic_hold_t *h, bool held)
{
	h->let_go = !held;
}

static inline bool s6_mic_hold_silent(const s6_mic_hold_t *h, uint32_t now)
{
	return h->let_go || h->sounding || (h->sounded && now - h->quiet_at < S6_MIC_HOLD_TAIL_MS) ||
	       (h->waiting && now - h->since < h->limit) ||
	       (h->timed && now - h->since < (h->up ? h->open_ms : h->limit));
}

#endif
