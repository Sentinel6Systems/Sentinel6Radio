/*
 * S6 1.5.1: the TOT. No sound of the TOT
 * is ever sent. While it runs down: a warning beep every 5 s in the last TOT Beep seconds (the microphone is silent
 * during it: s6_mic_hold.h). At 0 the call ends first, as when PTT is let go; when the transmitter is down the text
 * "Timeout" and its tone come, for S6_TOT_TEXT_MS; then the TX screen closes.
 * Pure logic, host-tested.
 */
#ifndef S6_TX_END_H
#define S6_TX_END_H

#include <stdint.h>
#include <stdbool.h>

#define S6_TOT_TEXT_MS   500U

typedef enum { S6_TOT_RUNS = 0, S6_TOT_ENDING, S6_TOT_TEXT } s6TotPhase_t;
typedef enum { S6_TOT_WAIT = 0, S6_TOT_SHOW, S6_TOT_CLOSE } s6TotAct_t;

typedef struct
{
	s6TotPhase_t phase;
	uint32_t shownAt;
} s6Tot_t;

// A second has passed: does the warning beep sound? beepX5: the TOT Beep setting (0 = off, else x 5 s)
static inline bool s6TotWarns(int secondsLeft, uint8_t beepX5)
{
	return ((secondsLeft > 0) && (secondsLeft <= (beepX5 * 5)) && ((secondsLeft % 5) == 0));
}

static inline void s6TotStart(s6Tot_t *t)
{
	t->phase = S6_TOT_RUNS;
	t->shownAt = 0;
}

// The TOT is over: the call is told to end
static inline void s6TotExpired(s6Tot_t *t)
{
	t->phase = S6_TOT_ENDING;
}

// The text is on the screen already (a repeater that did not wake: nothing was sent)
static inline void s6TotShown(s6Tot_t *t, uint32_t now)
{
	t->shownAt = now;
	t->phase = S6_TOT_TEXT;
}

// Every tick of the TX screen once the TOT is over. transmitting: the transmitter still sends the end of the call.
static inline s6TotAct_t s6TotTick(s6Tot_t *t, uint32_t now, bool transmitting)
{
	if (t->phase == S6_TOT_ENDING)
	{
		if (transmitting)
		{
			return S6_TOT_WAIT;
		}
		s6TotShown(t, now);
		return S6_TOT_SHOW;
	}
	return ((((uint32_t)(now - t->shownAt) < S6_TOT_TEXT_MS) || transmitting) ? S6_TOT_WAIT : S6_TOT_CLOSE);
}

#endif
