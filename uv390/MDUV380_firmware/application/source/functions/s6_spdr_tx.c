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
#include "dmr_codec/s6_spdr_mic.h"

static spdrTx_t s6Tx;
#if defined(__arm__)
#define S6_TX32_CCM __attribute__((section(".ccmram")))
#else
#define S6_TX32_CCM
#endif
// A call at 3200: s6Tx has its key, its start number and its headers as at the other rates; s6Tx32 makes the voice bursts
static spdr32Tx_t s6Tx32 S6_TX32_CCM;
static s6BothPlan_t s6Plan;
static uint8_t s6EndLc[9];          // the end mark's bytes, public: the call is wiped before the last end mark is out
static bool s6PcmSaid;              // something of s6Pcm was taken in with PTT down
static int16_t s6Pcm[320];          // up to one 40 ms Codec 2 frame of microphone sound
static uint16_t s6PcmCount;
static s6SpdrMic_t s6Mic;           // 1.5.2: the low cut, gain and limiter before Codec 2 (hrc6000Task only)
static volatile bool s6C2Wanted;    // the encoder is to be opened by hrc6000Task (Codec 2 needs that task's stack)
static bool s6C2Open;
static volatile uint32_t s6CallGen;   // counts calls set up; the encoder is opened afresh for each
static uint32_t s6C2Gen;
static volatile bool s6MicMuted;      // 1.3.38 (M9): PTT is up (main task sets, hrc6000Task reads); until the call ends
// 1.3.63: the position packet. s6OwnFix: the last own fix (gps.c, main task).
// 1.3.66: the packet is built once per call, at the PTT press (main task, before any burst), for the call set up then
// (s6PosGen): s6PosPkt, the 3 bursts. It goes out before the PI header and again after the terminator: the same 36
// bytes both times (protocol 9.1: one packet content per call).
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
	// 1.3.54: the gate opens only for a call the radio sends in Digital mode
	if (s6SpdrModeOk((trxGetMode() == RADIO_MODE_DIGITAL), (currentChannelData->chMode == RADIO_MODE_DIGITAL)) == false)
	{
		return S6_SPDR_TX_NOT_DIGITAL;
	}
	uint8_t keyNo = currentChannelData->encrypt;
	const uint8_t *key = (s6SpdrKeyNumberOk(keyNo) ? dmr_aes_key_ptr(keyNo) : NULL);
	uint8_t rate = s6SpdrChannelRate(currentChannelData->_UNUSED_2); // 1.5.2: the channel's SPDR Rate (byte 42)
	bool privateCall = (((trxTalkGroupOrPcId >> 24) & 0xFFU) == PC_CALL_FLAG);
	if (s6SpdrRateIsBoth(rate))
	{
		if (key == NULL)
		{
			return S6_SPDR_TX_NO_KEY;
		}
		if (spdr32_tx_setup(&s6Tx32, key, s6SpdrRandom64, NULL, trxTalkGroupOrPcId & 0xFFFFFFU, trxDMRID, privateCall) != SPDR_SETUP_OK)
		{
			return S6_SPDR_TX_RANDOM_ERROR;
		}
		spdr_tx_end(&s6Tx);
		s6Tx.key = key;
		s6Tx.call = s6Tx32.call;
		memcpy(s6Tx.pi10, s6Tx32.pi10, sizeof(s6Tx.pi10));
		s6Tx.rate = rate;
		s6Tx.active = true;
	}
	else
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
	spdr32_tx_end(&s6Tx32);
	s6PcmSaid = false;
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
	if (s6SpdrTxIsBoth())
	{
		return ((uint8_t)(s6Tx32.qIn - s6Tx32.qOut) >= SPDR32_TXQ);
	}
	return ((SPDR_TXQ_FRAMES - spdr_tx_queued(&s6Tx)) < spdr_frames_per_c2(s6Tx.rate));
}

void s6SpdrTxMicMute(bool mute)
{
	s6MicMuted = mute;
}

// S6 1.5.2 (spec 8b.10): hrc6000Task, every tick, in every mode: when the call has ended, the encoder's memory (the last
// sound of the call) and the microphone step's are emptied at once, not at the next call
void s6SpdrTxEncoderClose(void)
{
	if (s6C2Open && ((s6Tx.active == false) || (s6C2Wanted == false)))
	{
		spdrC2TxClose(); // not when the receiver has the area already: it emptied it
		s6C2Open = false;
		memset(&s6Mic, 0, sizeof(s6Mic));
	}
}

void s6SpdrTxEncode(void)
{
	// hrc6000Task only. Opening and closing the encoder happen here too, never in the interrupt.
	if ((s6Tx.active == false) || (s6C2Wanted == false))
	{
		s6SpdrTxEncoderClose();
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
		s6SpdrMicOpen(&s6Mic, S6_SPDR_MIC_GAIN_6DB);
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
				s6PcmSaid = (s6PcmSaid || trxTransmissionEnabled);
			}
			s6SpdrMicBlock(&s6Mic, &s6Pcm[s6PcmCount], (WAV_BUFFER_SIZE / 2)); // a held or muted block is zeros and stays so
			s6PcmCount += (WAV_BUFFER_SIZE / 2U);
		}
	}
	int n = (s6C2Open ? spdrC2TxSamples() : 0);
	if ((n > 0) && (s6PcmCount >= (uint16_t)n) && s6SpdrTxIsBoth())
	{
		// 3200: the call ends when all that was said is out, so silence taken in after PTT was let go is not sent as sound
		if (s6PcmSaid || trxTransmissionEnabled)
		{
			uint8_t bits[SPDR32_FRAME];
			spdrC2TxEncode(bits, s6Pcm);
			spdr32_tx_push(&s6Tx32, bits);
			memset(bits, 0, sizeof(bits));
		}
		s6PcmSaid = false;
		s6PcmCount = 0;
	}
	else if ((n > 0) && (s6PcmCount >= (uint16_t)n))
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
	if (s6Tx.active == false)
	{
		// 1.5.2: the interrupt ended and wiped the call while this block was coded: what was put in after the wipe (sound,
		// Codec 2 bits, never sent) is wiped too. No new call can be set up before this task waits: the main task is below it
		wipeCall();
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

bool s6SpdrTxVoiceSent(void)
{
	return (s6Tx.active && s6Tx.voiceSent);
}

uint32_t s6SpdrTxRounds(void)
{
	return s6Tx.l; // counted up as burst F is taken
}

/* ---- 3200, both time slots */

bool s6SpdrTxIsBoth(void)
{
	return (s6Tx.active && s6SpdrRateIsBoth(s6Tx.rate));
}

void s6SpdrTxBothStart(void)
{
	memset(s6EndLc, 0, sizeof(s6EndLc));
	s6BothPlanStart(&s6Plan, (s6PosBuilt && (s6PosGen == s6CallGen))); // the location goes out only with its packet built
}

bool s6SpdrTxBothNext(uint32_t now, bool wanted, s6SpdrBothBurst_t *out)
{
	memset(out, 0, sizeof(*out));
	out->what = S6_BOTH_OVER;
	if ((s6Plan.end == 0U) && (s6SpdrTxIsBoth() == false))
	{
		return false; // the call was wiped: nothing more goes out, the burst on the air ends whole
	}
	if (s6Plan.end == 0U)
	{
		spdr32_tx_closing(&s6Tx32, (wanted == false));
	}
	s6BothStep_t s = s6BothPlanNext(&s6Plan, now, s6SpdrTxVoiceAtGet(), wanted, spdr32_tx_may_end(&s6Tx32));

	out->what = s.what;
	out->slot = s.slot;
	out->micStart = s.micStart;
	switch (s.what)
	{
		case S6_BOTH_HEADER:
			memcpy(out->data, s6Tx.call.lc9, 9);
			break;

		case S6_BOTH_KEY:
			spdr32_tx_pi(&s6Tx32, s.info, out->data);
			break;

		case S6_BOTH_LOCATION:
			out->part = s.info;
			if (s6Plan.end == 0U)
			{
				(void)s6SpdrTxPositionStartBurst((int)s.info, out->data);
			}
			else
			{
				s6SpdrTxPositionBurst((int)s.info, out->data); // the same bytes
			}
			break;

		case S6_BOTH_VOICE:
			spdr32_tx_burst(&s6Tx32, s.slot, out->data, &out->letter);
			memcpy(out->lc9, s6Tx.call.lc9, 9);
			s6Tx.voiceSent = true;
			s6Tx.l = (uint16_t)(s6Tx32.half / 12U);
			break;

		case S6_BOTH_END:
			if (s.firstEnd)
			{
				memcpy(s6EndLc, s6Tx.call.lc9, 9);
				s6SpdrTxLastBurst(now); // the call is wiped; the gate keeps the key-ups of the end
				s6SpdrGateBothTickets(s6Plan.gps);
			}
			memcpy(out->data, s6EndLc, 9);
			break;

		default:
			s6SpdrTxPositionWipe();
			return false;
	}
	return true;
}

#endif /* S6_SPDR_SENDER */
