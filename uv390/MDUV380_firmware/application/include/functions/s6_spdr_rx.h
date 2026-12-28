/*
 * Sentinel6 SPDR stage 4: the radio side of the SPDR receiver (crypto/spdr_rx.c is the pure part).
 * Built with the sender (S6_SPDR_SENDER: ENABLE_SPDR=1, not the Codec 2 timing image).
 *
 * Who calls what:
 *   HR-C6000 interrupt   s6SpdrRxChannel() when a reception starts on an SPDR channel (the tuned channel's key, the
 *                        radio's ID, the contact, the RX Group List); s6SpdrRxLc(), s6SpdrRxPi(), s6SpdrRxBurst() for
 *                        what the chip received; s6SpdrRxTerminator() with the terminator's LC (R66; 1.3.38, M8: it
 *                        ends only the call it belongs to).
 *   hrc6000Task          s6SpdrRxPlay() in every pass of its receive loop: Codec 2 decoding into the sound buffers,
 *                        outside the critical section; the 390 ms end of a call whose bursts stopped (R66).
 * On a DMR channel none of this runs; on an SPDR channel the DMR receive path plays nothing (Part A, s6_rxfilter.h).
 */
#ifndef S6_SPDR_RX_H
#define S6_SPDR_RX_H

#include <stdint.h>
#include <stdbool.h>
#include "functions/s6_spdr_tx.h"

#if defined(S6_SPDR_SENDER)

#include "functions/s6_spdr_callcard.h"

#define S6_SPDR_RX_END_MS   390U   // R66: 13 time slots without a burst end the call

void s6SpdrRxChannel(const uint8_t *key, uint32_t ownId, uint32_t contactId, const uint32_t *groups, int numGroups);
void s6SpdrRxLc(const uint8_t lc9[9], bool isHeader);
void s6SpdrRxPi(const uint8_t pi10[10]);
void s6SpdrRxBurst(int burst, const uint8_t in27[27]);
bool s6SpdrRxTerminator(const uint8_t lc9[9]); // true: the reception ended
void s6SpdrRxEnd(void);
bool s6SpdrRxPlaying(void);
bool s6SpdrRxWrongKey(void);  // S6 1.5.2: the call being received did not pass the key check
bool s6SpdrRxIsBoth(void);    // the call that plays is one at 3200 (functions/s6_spdr_both_rx.h)
bool s6SpdrRxWantsBoth(void); // listen to both time slots: no call at another rate plays
uint32_t s6SpdrRxCallNumber(void); // changes with each call that starts to play; 0 while none plays
// S6 1.3.63: the SPDR position packet (protocol 9.3). The interrupt hands each data burst of an SPDR channel to
// s6SpdrRxPosData(); s6SpdrRxPlay() (hrc6000Task) opens a whole packet (CRC-32, MAC, form, destination).
// S6 1.3.66: the packet comes before the PI header and again after the terminator. The CALL
// card shows the caller with one of the position states of functions/s6_spdr_callcard.h, while the call plays and
// S6_SPDR_POS_SHOW_MS after the over. The caller and the position are also recorded in Last Heard (the 1.3.39 /
// 1.3.63 rule "on the CALL card only" is replaced).
#define S6_SPDR_POS_SHOW_MS  S6_CC_SHOW_MS // 10 s
void s6SpdrRxPosData(int dataType, const uint8_t in12[12]);
typedef struct
{
	bool     live;         // the call plays now (false: the over ended, or only its packet came)
	bool     privateCall;
	uint32_t src;
	uint8_t  pos;          // s6CcPos_t: PENDING, FIX, NO_FIX, NONE
	double   latDeg, lonDeg; // FIX only
} s6SpdrCardView_t;
bool s6SpdrCardGet(s6SpdrCardView_t *out); // false: no SPDR caller is shown now. Copies only.
void s6SpdrCardForget(void);               // 1.5.1: the channel changed: the call and the card go
void s6SpdrCardWaitRelease(void);          // 1.5.1: the radio transmits: a waiting packet goes to Last Heard only
bool s6SpdrCardLoneTake(s6SpdrCardView_t *out); // 1.5.1: a caller for Last Heard only, once
uint32_t s6SpdrCardNumber(void);           // changes with every change of what is shown; 0 while nothing is shown
uint32_t s6SpdrCardCalls(void); // S6 1.5.1: another number: another call is shown
void s6SpdrWipe(void *p, unsigned int n); // 1.3.40 (M18): zeroes the CALL card's texts (spdr_rx_wipe: not removable)
void s6SpdrRxPlay(void);

// Codec 2 for the receiver (dmr_codec/spdr_c2_tx.c): the same one area as the sender's encoder; whichever side
// opens it last owns it (the radio never sends and receives at once).
bool spdrC2RxOpen(uint8_t spdrRate);
int spdrC2RxSamples(void);                   // 160 or 320 while the receiver owns the area, else 0
void spdrC2RxDecode(int16_t *pcm, const uint8_t *bits);
void spdrC2RxClose(void);
bool spdrC2TxOwned(void);
#endif

#endif
