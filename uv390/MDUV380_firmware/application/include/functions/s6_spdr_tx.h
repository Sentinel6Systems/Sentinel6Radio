/*
 * Sentinel6 SPDR stage 3, points 4-6: the radio side of the SPDR sender (crypto/spdr_tx.c is the pure part).
 * Built only with ENABLE_SPDR=1 and not in the Codec 2 timing image (S6_SPDR_SENDER).
 *
 * Who calls what:
 *   TX screen (main task)    s6SpdrTxBegin() once the key is checked (point 4; c0 drawn there from 1.3.55);
 *                            it opens the TX gate (functions/s6_spdr_gate.h) only for a call that was set up.
 *   hrc6000Task              s6SpdrTxEncode() for each 20 ms of microphone sound (Codec 2, point 5).
 *   HR-C6000 interrupt       s6SpdrTxLc9/Pi10/WakeSrc3 and s6SpdrTxBurst() for the bursts (point 6),
 *                            s6SpdrTxLastBurst() at the terminator (1.3.38: the gate keeps one key-up for it).
 */
#ifndef S6_SPDR_TX_H
#define S6_SPDR_TX_H

#include <stdint.h>
#include <stdbool.h>

#if defined(ENABLE_SPDR) && !defined(SPDR_C2_TIMING)
#define S6_SPDR_SENDER 1
#endif

#if defined(S6_SPDR_SENDER)
#include "crypto/spdr_tx.h"
#include "functions/s6_spdr_both.h"

// 1.3.54: + NOT_DIGITAL; 1.3.55: RANDOM_ERROR (the generator refused, or SPDR_DRAW_MAX reserved values) for RESERVED
typedef enum { S6_SPDR_TX_OK = 0, S6_SPDR_TX_RANDOM_ERROR, S6_SPDR_TX_NO_KEY, S6_SPDR_TX_NOT_DIGITAL } s6SpdrTxBegin_t;

s6SpdrTxBegin_t s6SpdrTxBegin(void);         // point 4: the call from a random c0 (1.3.55); opens the gate only on OK
bool s6SpdrTxActive(void);                   // an SPDR call is set up (from Begin until End)
void s6SpdrTxEnd(void);                      // wipes the call, closes Codec 2, closes the gate (any task, interrupt)
void s6SpdrTxLastBurst(uint32_t now);       // 1.3.38 (M1), TX_END_1: wipes the call; the gate keeps the terminator's key-up

void s6SpdrTxMicMute(bool mute);             // 1.3.38 (M9): PTT is up while a call is set up: sound is taken in as silence

// 1.3.63: the SPDR position packet (protocol 9, crypto/spdr_pos.h). Sent only on an SPDR channel with GPS on.
void s6SpdrTxOwnFix(uint32_t now, double latDeg, double lonDeg, bool hasHdop, uint16_t hdop100); // gps.c, every fix
void s6SpdrTxOwnFixClear(void);              // gps.c: GPS switched off
// 1.3.66: the packet is built at the PTT press and sent twice, the same bytes: before the PI header and after the
// terminator (functions/s6_spdr_start.h).
void s6SpdrTxPositionLatch(bool gpsOn);      // TX screen, right after Begin (main task): builds the packet, once per call
bool s6SpdrTxPositionStartBurst(int i, uint8_t out12[12]); // HR-C6000 interrupt, before the PI header; false: no packet
bool s6SpdrTxPositionPending(void);          // TX_END_1 passed with a packet: 3 bursts to send after the terminator
void s6SpdrTxPositionBurst(int i, uint8_t out12[12]); // HR-C6000 interrupt: burst i (0 header, 1, 2 the blocks)
void s6SpdrTxPositionWipe(void);             // after the last burst, and when the call ends
void s6SpdrTxPositionDropPending(void);      // a reset of the slot machine: a packet waiting after the terminator is dropped
void s6SpdrTxVoiceAt(uint32_t ms);           // TX screen: when the voice is to start (the end of the talk permit tone)
uint32_t s6SpdrTxVoiceAtGet(void);
void s6SpdrTxEncoderClose(void);             // hrc6000Task, every tick: empties the encoder when the call has ended
void s6SpdrTxEncode(void);                   // hrc6000Task: two microphone buffers (20 ms) are waiting
bool s6SpdrTxLineFull(void);

const uint8_t *s6SpdrTxLc9(void);
const uint8_t *s6SpdrTxPi10(void);
const uint8_t *s6SpdrTxWakeSrc3(void);
void s6SpdrTxBurst(int burst, uint8_t out27[27]);
bool s6SpdrTxVoiceSent(void);                 // HR-C6000 interrupt: this call has sent voice: it never starts again
uint32_t s6SpdrTxRounds(void);               // HR-C6000 interrupt: whole rounds (superframes) of this call sent

// SPDR at 3200, one call in both time slots (spec 8b.16, functions/s6_spdr_both.h). The call is set up by s6SpdrTxBegin()
// as at the other rates; the HR-C6000 interrupt asks here for the burst of each slot.
typedef struct
{
	s6BothWhat_t what;
	uint8_t slot;        // 1 or 2
	uint8_t letter;      // VOICE: 0 (A) to 5 (F)
	uint8_t part;        // LOCATION: 0 to 2
	bool micStart;
	uint8_t data[27];    // 9 bytes (HEADER, END), 10 (KEY), 12 (LOCATION) or 27 (VOICE)
	uint8_t lc9[9];      // VOICE, burst A of slot 1: the call header for the middle fields of the round
} s6SpdrBothBurst_t;
bool s6SpdrTxIsBoth(void);                    // the call set up is one at 3200
void s6SpdrTxBothStart(void);                 // HR-C6000 interrupt, before the first burst
bool s6SpdrTxBothNext(uint32_t now, bool wanted, s6SpdrBothBurst_t *out); // false: the last one was the call's last burst

// Codec 2 for the sender (dmr_codec/spdr_c2_tx.c): one encoder at a time in its own fixed area.
bool spdrC2TxOpen(uint8_t spdrRate);         // false: no encoder (the call sends silence frames only)
int spdrC2TxSamples(void);                   // samples per Codec 2 frame (160 or 320), 0 when closed
void spdrC2TxEncode(uint8_t *bits, const int16_t *pcm);
void spdrC2TxClose(void);
#endif

#endif
