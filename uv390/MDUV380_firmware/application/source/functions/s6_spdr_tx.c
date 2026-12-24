/*
 * Sentinel6 SPDR stage 3, points 4-6: the radio side of the SPDR sender. See include/functions/s6_spdr_tx.h.
 */
#include "functions/s6_spdr_tx.h"
#include "functions/s6_spdr_rx.h"

#if defined(S6_SPDR_SENDER)

#include <string.h>
#include "main.h"
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "functions/sound.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "functions/s6_spdr_channel.h"
#include "functions/s6_spdr_gate.h"
#include "hardware/HR-C6000.h"
#include "crypto/dmr_aes.h"
#include "functions/s6_spdr_rng.h"
#include "crypto/spdr_pos.h"

static spdrTx_t s6Tx;
static int16_t s6Pcm[320];          // up to one 40 ms Codec 2 frame of microphone sound
static uint16_t s6PcmCount;
static volatile bool s6C2Wanted;    // the encoder is to be opened by hrc6000Task (Codec 2 needs that task's stack)
static bool s6C2Open;
static volatile uint32_t s6CallGen;   // counts calls set up; the encoder is opened afresh for each
static uint32_t s6C2Gen;
static volatile bool s6MicMuted;      // 1.3.38 (M9): PTT is up (main task sets, hrc6000Task reads); until the call ends
// 1.3.63: the position packet. s6OwnFix: the last own fix (gps.c, main task).
// 1.3.66: the packet is built once per call, at the PTT press (main task, before any burst), for the call set up then
// (s6PosGen): s6PosPkt, the 3 bursts. It goes out before the PI header and again after the terminator: the same 36
// bytes both times (protocol 9.1: one packet content per call; a second position under the same c0 would leak).
// s6PosBuilt: the packet is there. s6PosPending: TX_END_1 passed, the 3 bursts after the terminator are to send.
static spdrPosOwn_t s6OwnFix;
static volatile bool s6PosBuilt;
static volatile uint32_t s6PosGen;
static uint8_t s6PosPkt[SPDR_POS_PACKET_BYTES];
static volatile bool s6PosPending;
static volatile uint32_t s6VoiceAtMs; // 1.3.66: when the voice is to start (the end of the talk permit tone)
static volatile bool s6VoiceAtSet;    // the TX screen gave that time for this call (tone off: it gives none)

s6SpdrTxBegin_t s6SpdrTxBegin(void)
{
	s6SpdrTxEnd();
	if (currentChannelData == NULL)
	{
		return S6_SPDR_TX_NO_KEY;
	}
	// 1.3.54 (leak fix, layer 3): the gate opens only for a call the radio sends in Digital mode
	if (s6SpdrModeOk((trxGetMode() == RADIO_MODE_DIGITAL), (currentChannelData->chMode == RADIO_MODE_DIGITAL)) == false)
	{
		return S6_SPDR_TX_NOT_DIGITAL;
	}
	uint8_t keyNo = currentChannelData->encrypt;
	const uint8_t *key = (s6SpdrKeyNumberOk(keyNo) ? dmr_aes_key_ptr(keyNo) : NULL);
	uint8_t rate = SPDR_RATE_ONLY; // 1.3.65: always 1200; the channel's byte 42 is not read
	bool privateCall = (((trxTalkGroupOrPcId >> 24) & 0xFFU) == PC_CALL_FLAG);
	// R45: the radio's own ID is the source (an SPDR channel never has its own ID). 1.3.55 (R50, R55): c0 is 64
	// random bits from the hardware generator, drawn again on a reserved value (R43), at most SPDR_DRAW_MAX times.
	switch (spdr_tx_setup_draw(&s6Tx, key, s6SpdrRandom64, NULL, trxTalkGroupOrPcId & 0xFFFFFFU, trxDMRID, rate, privateCall))
	{
		case SPDR_TX_OK:
			break;
		case SPDR_TX_RESERVED:   // SPDR_DRAW_MAX reserved values in a row
		case SPDR_TX_NO_RANDOM:  // the generator refused (not ready, seed or clock error, a repeated word)
			return S6_SPDR_TX_RANDOM_ERROR;
		default:
			return S6_SPDR_TX_NO_KEY;
	}
	s6PcmCount = 0;
	s6CallGen++;
	s6SpdrTxPositionWipe(); // 1.3.63: one position per call (c0); 1.3.66: built by s6SpdrTxPositionLatch right after this
	s6VoiceAtSet = false; // 1.3.66: the fewest headers, until the TX screen times the tone
	s6C2Wanted = true;
	s6SpdrGateOpen(); // the one place that opens the gate (check_spdr_gate.py)
	return S6_SPDR_TX_OK;
}

bool s6SpdrTxActive(void)
{
	return s6Tx.active;
}

// The call's secrets and sound are wiped; the gate is left to the caller
static void wipeCall(void)
{
	s6C2Wanted = false;
	s6MicMuted = false;
	spdr_tx_end(&s6Tx);
	memset(s6Pcm, 0, sizeof(s6Pcm));
	s6PcmCount = 0;
}

void s6SpdrTxEnd(void)
{
	s6SpdrGateClose();
	s6SpdrTxPositionWipe(); // 1.3.66: a packet built for a call that ends here is never sent later
	wipeCall();
}

void s6SpdrTxLastBurst(uint32_t now)
{
	s6SpdrGateLastBurst(now); // M1: one more key-up, the terminator's (its LC is already in the chip)
	// 1.3.66: the position packet of this call (protocol 9.1) goes out again after the terminator: the 36 bytes built
	// at the PTT press, unchanged. The gate then keeps its 3 key-ups too. No packet built (GPS off): nothing.
	if (s6Tx.active && s6PosBuilt && (s6PosGen == s6CallGen) && (s6Tx.key != NULL))
	{
		s6PosPending = true;
		s6SpdrGatePositionTickets();
	}
	else
	{
		s6SpdrTxPositionWipe();
	}
	s6PosBuilt = false;
	wipeCall();
}

void s6SpdrTxOwnFix(uint32_t now, double latDeg, double lonDeg, bool hasHdop, uint16_t hdop100)
{
	spdr_pos_own_feed(&s6OwnFix, now, latDeg, lonDeg, hasHdop, hdop100);
}

void s6SpdrTxOwnFixClear(void)
{
	spdr_pos_own_clear(&s6OwnFix);
}

void s6SpdrTxPositionLatch(bool gpsOn)
{
	// Main task, at the PTT press, right after s6SpdrTxBegin() and before any burst: once per call (a PTT pressed
	// again that continues the call keeps the packet, 9.1). GPS off: no packet at all (no dummy packets).
	uint8_t pos7[7];

	if ((s6Tx.active == false) || s6PosBuilt || s6PosPending || (gpsOn == false) || (s6Tx.key == NULL))
	{
		return;
	}
	spdr_pos_latch(&s6OwnFix, ticksGetMillis(), pos7);
	spdr_pos_packet(s6Tx.key, &s6Tx.call, pos7, s6PosPkt); // encrypted with the call's key and c0; never in clear
	memset(pos7, 0, sizeof(pos7));
	s6PosGen = s6CallGen;
	s6PosBuilt = true;
}

bool s6SpdrTxPositionStartBurst(int i, uint8_t out12[12])
{
	// HR-C6000 interrupt, before the PI header: burst i of the packet of the call being sent. The packet stays for
	// the resend after the terminator. false: no packet (GPS off); the slot takes a voice LC header.
	if (s6Tx.active && s6PosBuilt && (s6PosGen == s6CallGen) && (i >= 0) && (i < (int)SPDR_POS_BURSTS))
	{
		memcpy(out12, &s6PosPkt[12 * i], 12);
		return true;
	}
	memset(out12, 0, 12);
	return false;
}

bool s6SpdrTxPositionPending(void)
{
	return s6PosPending;
}

void s6SpdrTxPositionBurst(int i, uint8_t out12[12])
{
	if (s6PosPending && (i >= 0) && (i < (int)SPDR_POS_BURSTS))
	{
		memcpy(out12, &s6PosPkt[12 * i], 12);
		memset(&s6PosPkt[12 * i], 0, 12);
	}
	else
	{
		memset(out12, 0, 12);
	}
}

void s6SpdrTxPositionWipe(void)
{
	s6PosPending = false;
	s6PosBuilt = false;
	memset(s6PosPkt, 0, sizeof(s6PosPkt));
}

void s6SpdrTxPositionDropPending(void)
{
	// The slot machine was reset: a packet waiting for its place after the terminator is dropped. A packet just built
	// for a call that has not started stays (the reset may come between the PTT press and the first burst).
	if (s6PosPending)
	{
		s6SpdrTxPositionWipe();
	}
}

void s6SpdrTxVoiceAt(uint32_t ms)
{
	s6VoiceAtMs = ms;
	s6VoiceAtSet = true;
}

uint32_t s6SpdrTxVoiceAtGet(void)
{
	return (s6VoiceAtSet ? s6VoiceAtMs : ticksGetMillis()); // no time given (tone off): now, the fewest headers
}

bool s6SpdrTxLineFull(void)
{
	return ((SPDR_TXQ_FRAMES - spdr_tx_queued(&s6Tx)) < spdr_frames_per_c2(s6Tx.rate));
}

void s6SpdrTxMicMute(bool mute)
{
	s6MicMuted = mute;
}

void s6SpdrTxEncode(void)
{
	// hrc6000Task only. Opening and closing the encoder happen here too, never in the interrupt.
	if ((s6Tx.active == false) || (s6C2Wanted == false))
	{
		if (s6C2Open)
		{
			spdrC2TxClose();
			s6C2Open = false;
		}
		soundRetrieveBuffer();
		soundRetrieveBuffer();
		return;
	}
	if (s6C2Open && ((s6C2Gen != s6CallGen) || (spdrC2TxOwned() == false))) // stage 4: or the receiver took the area
	{
		spdrC2TxClose(); // the encoder of an earlier call (perhaps at another rate)
		s6C2Open = false;
	}
	if (s6C2Open == false)
	{
		s6C2Gen = s6CallGen;
		s6C2Open = spdrC2TxOpen(s6Tx.rate);
		if (s6C2Open == false)
		{
			s6C2Wanted = false; // no encoder: the call goes on with encrypted silence frames only (R30)
		}
	}
	for (int b = 0; b < 2; b++)
	{
		soundRetrieveBuffer();
		if (s6PcmCount <= ((sizeof(s6Pcm) / sizeof(s6Pcm[0])) - (WAV_BUFFER_SIZE / 2U)))
		{
			if (s6MicMuted)
			{
				memset(&s6Pcm[s6PcmCount], 0, WAV_BUFFER_SIZE); // M9: taken in while PTT is up: silence, never the microphone
			}
			else
			{
				memcpy(&s6Pcm[s6PcmCount], (const void *)currentWaveBuffer, WAV_BUFFER_SIZE);
			}
			s6PcmCount += (WAV_BUFFER_SIZE / 2U);
		}
	}
	int n = (s6C2Open ? spdrC2TxSamples() : 0);
	if ((n > 0) && (s6PcmCount >= (uint16_t)n))
	{
		uint8_t bits[8];
		spdrC2TxEncode(bits, s6Pcm);
		spdr_tx_push(&s6Tx, bits); // a full line drops this frame (counted); the air gets silence, never late frames
		memset(bits, 0, sizeof(bits));
		s6PcmCount = 0;
	}
	else if (n == 0)
	{
		s6PcmCount = 0;
	}
}

const uint8_t *s6SpdrTxLc9(void)
{
	return spdr_tx_lc9(&s6Tx);
}

const uint8_t *s6SpdrTxPi10(void)
{
	return spdr_tx_pi10(&s6Tx);
}

const uint8_t *s6SpdrTxWakeSrc3(void)
{
	return spdr_tx_wake_src3(&s6Tx);
}

void s6SpdrTxBurst(int burst, uint8_t out27[27])
{
	spdr_tx_burst(&s6Tx, burst, out27);
}

#endif /* S6_SPDR_SENDER */
