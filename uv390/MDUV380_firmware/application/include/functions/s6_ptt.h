/*
 * S6 1.3.21: PTT pressed again while a DMR transmission is still ending.
 * The TX screen ignores PTT from its release until the end of the DMR call has been sent (up to the end of the
 * voice superframe and the terminator, about 0.5 s); the main loop keys up only on a PTT change. A second press
 * held through that time therefore never transmitted. This remembers the second press and keys up once the
 * TX screen has closed, if PTT is still held.
 */
#ifndef _S6_PTT_H_
#define _S6_PTT_H_

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
	bool released;       // PTT was let go during this transmission (the TX screen ignores it from then on)
	bool pressedAgain;   // and pressed again, still held
	bool pending;        // the TX screen has closed with it held: key up again
	bool spent;          // S6 1.5.1: it has closed with PTT held all the time: that press sends nothing any more
	bool asked;          // S6 1.5.1: the main loop opens the TX screen for a PTT press
} s6PttRekey_t;

void s6PttRekeyTxStart(s6PttRekey_t *r);                // the TX screen opens
bool s6PttRekeyTxTick(s6PttRekey_t *r, bool pttDown);   // every TX screen tick: true = PTT ignored this tick
void s6PttRekeyTxEnded(s6PttRekey_t *r);                // the TX screen closes
bool s6PttRekeyTake(s6PttRekey_t *r, bool pttDown);     // main loop: true once = key up as for a new press
// S6 1.5.1: main loop, every round: true = this PTT has had its transmission or refusal; it counts as let go until it is
void s6PttSpend(s6PttRekey_t *r); // this press is used up: refused, or it only stopped a scan
bool s6PttSpentTick(s6PttRekey_t *r, bool pttDown);
// S6 1.5.1: the TX screen sends only when the main loop opened it for a PTT press
void s6PttKeyUpAsk(s6PttRekey_t *r);
bool s6PttKeyUpTake(s6PttRekey_t *r);


/*
 * S6 1.3.21: a refused PTT gives the channel busy tone (330 Hz, MELODY_TX_DENY's
 * pitch), sounding all the time PTT is held and stopping when it is let go; at least 450 ms (MELODY_TX_DENY's
 * length) for a quick tap. The tone is one long note, renewed every S6_PTT_DENY_NOTE_MS, so it has no gaps.
 */
#define S6_PTT_DENY_MIN_MS    450U
#define S6_PTT_DENY_NOTE_MS   30000U
#define S6_PTT_DENY_AGAIN_MS  100U    // S6 1.5.1: another tone took the note's place: it comes back after it

typedef enum { S6_PTT_TONE_NONE = 0, S6_PTT_TONE_START, S6_PTT_TONE_STOP } s6PttTone_t;

typedef struct
{
	bool sounding;
	uint32_t startedAt;
	uint32_t noteAt;
} s6PttDeny_t;

void s6PttDenyRefused(s6PttDeny_t *d, uint32_t now);                     // a PTT press was refused
// every main loop tick; silent: no tone sounds now
s6PttTone_t s6PttDenyTick(s6PttDeny_t *d, uint32_t now, bool pttDown, bool silent);
bool s6PttDenyIsSounding(const s6PttDeny_t *d);                         // the note has started and not stopped

// S6 1.3.26: a PTT refused because the channel is busy (Admit Criteria) keeps watching while it
// is held, and keys up as soon as the channel is free; let go before that, nothing is sent.
typedef enum { S6_PTT_BUSY_HOLD = 0, S6_PTT_BUSY_KEY_UP, S6_PTT_BUSY_GIVE_UP } s6PttBusy_t;
s6PttBusy_t s6PttBusyWait(bool pttDown, bool channelBusy);

// S6 1.5.3 (spec 4.5): a repeater that sleeps. Let go or held, all the tries to wake it are made; when none is answered the
// text and the tone come once. pttDown: as the TX screen counts it (a press made again after the release does not count).
typedef enum { S6_PTT_WAKE_GO_ON = 0, S6_PTT_WAKE_TRY, S6_PTT_WAKE_NO_REPEATER } s6PttWake_t;
s6PttWake_t s6PttWakeStep(bool pttDown, bool triesRun, bool failed);

/*
 * S6 1.3.37: on an SPDR channel a PTT release
 * shorter than S6_PTT_HOLD_MS does not end the call. A weak or bouncing press (chatter) stays one call: no new key-up,
 * no new headers and key check at the other radio. While the release lasts the microphone is muted (encrypted
 * silence goes out), so nothing said after letting go is sent. Every real end of an over comes S6_PTT_HOLD_MS later.
 */
#define S6_PTT_HOLD_MS        300U

typedef struct
{
	bool releasing;      // PTT is up, the hold is running
	uint32_t upSince;
} s6PttHold_t;

void s6PttHoldStart(s6PttHold_t *h);                                          // the TX screen opens
// every TX screen tick: true = act as if PTT were held (the hold is running). enabled: an SPDR call is being sent.
bool s6PttHoldTick(s6PttHold_t *h, uint32_t now, bool pttDown, bool enabled);
static inline bool s6PttHoldMuting(const s6PttHold_t *h) { return h->releasing; }

// The radio's three (main loop, TX screen)
extern s6PttRekey_t s6PttRekey;
extern s6PttDeny_t s6PttDeny;
extern s6PttHold_t s6PttHold;

#endif
