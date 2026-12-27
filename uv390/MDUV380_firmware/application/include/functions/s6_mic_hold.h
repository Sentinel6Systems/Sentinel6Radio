/*
 * S6 1.5.1: when the microphone gives silence while the radio sends.
 * The same in FM, DMR and SPDR. Silent:
 *   1. from the PTT press until the talk permit tone is over (nothing said before it is sent);
 *   2. while any tone of the radio sounds, and 40 ms after it for its echo (60 ms after the talk permit tone): no tone is ever sent, except
 *      the 1750 Hz tone the user asks for;
 *   3. from the moment PTT is let go, or the TOT is over, until the call has ended.
 * DMR and SPDR: the samples taken in from the microphone are replaced with silence (functions/sound.c); the encoder
 * gets as many as before. FM: the chip's microphone input is off (radioSetTx, menuTxScreenMicTick).
 * Pure logic, host-tested.
 *   4. SPDR, with or without a tone: until the first voice burst (s6MicHoldFor).
 *
 * 1. does not hold when no talk permit tone will sound (switched off, a channel with No Beep). If the tone never comes,
 * it ends by itself (the delay + S6_MIC_HOLD_SPARE_MS): the microphone never stays shut.
 */
#ifndef S6_MIC_HOLD_H
#define S6_MIC_HOLD_H

#include <stdint.h>
#include <stdbool.h>

// Sound comes in blocks of 20 ms; a block is replaced or kept as a whole, at its end. With 40 ms after the tone, the
// block that holds the end of the tone is always replaced, and about 20 ms or more after the tone as well.
// S6 1.5.2 (spec 5.2): 60 ms after the talk permit tone, the end of P10 of an SPDR call.
#define S6_MIC_BLOCK_MS          20U
#define S6_MIC_HOLD_TAIL_MS      40U
#define S6_MIC_HOLD_PERMIT_MS    60U
// How long after the microphone opened the tone may be late (on top of its delay) before the hold is given up
#define S6_MIC_HOLD_SPARE_MS   1000U

// The sound interrupt reads this at any moment: every change below goes from silent to silent, or in one write
typedef struct
{
	volatile bool waiting;     // 1. the talk permit tone of this call has not started
	volatile uint32_t since;   // the wait is counted from here
	volatile uint32_t limit;   // and is given up after this
	volatile bool sounding;    // 2. a tone sounds (not the 1750 Hz tone)
	volatile bool sounded;     //    one has sounded, until quietAt
	volatile uint32_t quietAt;
	volatile uint32_t tail;    //    and the silence after it
	volatile bool letGo;       // 3. PTT was let go, or the TOT is over
	volatile bool opening;     // 4. silence for openMs from openAt
	volatile uint32_t openAt;
	volatile uint32_t openMs;
} s6MicHold_t;

// PTT pressed, before the transmission is up. toneComes: a talk permit tone will sound in this call, toneDelayMs
// after the transmission is up. A tone that still sounds, or its echo, is not forgotten.
static inline void s6MicHoldStart(s6MicHold_t *h, uint32_t now, bool toneComes, uint32_t toneDelayMs)
{
	h->waiting = false;
	h->since = now;
	h->limit = toneDelayMs + S6_MIC_HOLD_SPARE_MS;
	h->waiting = toneComes;
	h->letGo = false;
	h->opening = false;
}

// The microphone opens. Waking a repeater can take seconds, so the wait for the tone counts from here.
static inline void s6MicHoldMicOpens(s6MicHold_t *h, uint32_t now)
{
	h->since = now;
}

// The sound is taken in from now on, but the call sends voice only ms later: silence until then
static inline void s6MicHoldFor(s6MicHold_t *h, uint32_t now, uint32_t ms)
{
	h->openAt = now;
	h->openMs = ms;
	h->opening = true;
}

// The speaker changes: a tone sounds from now on, or none does. permit: it is the talk permit tone.
static inline void s6MicHoldTone(s6MicHold_t *h, uint32_t now, bool sounds, bool permit)
{
	if (sounds)
	{
		h->sounding = true;
		h->tail = (permit ? S6_MIC_HOLD_PERMIT_MS : S6_MIC_HOLD_TAIL_MS);
		if (permit)
		{
			h->waiting = false;
		}
	}
	else if (h->sounding)
	{
		h->quietAt = now;
		h->sounded = true;
		h->sounding = false;
	}
}

// Every tick of the TX screen: held = PTT is held and has been since the call began, and the TOT is not over
static inline void s6MicHoldPtt(s6MicHold_t *h, bool held)
{
	h->letGo = (held == false);
}

// Every block of microphone sound, at its end: true = put silence in its place
static inline bool s6MicHoldSilent(const s6MicHold_t *h, uint32_t now)
{
#if defined(S6_MIC_HOLD_NEG_NONE)
#if defined(__arm__)
#error S6_MIC_HOLD_NEG_NONE is for the host test only
#endif
	(void)h; // negative control: no hold
	(void)now;
	return false;
#else
	if (h->letGo)
	{
		return true;
	}
	if (h->sounding)
	{
		return true;
	}
	if (h->opening && ((uint32_t)(now - h->openAt) < h->openMs))
	{
		return true;
	}
	if (h->sounded && ((uint32_t)(now - h->quietAt) < h->tail))
	{
		return true;
	}
	return (h->waiting && ((uint32_t)(now - h->since) < h->limit));
#endif
}

#endif
