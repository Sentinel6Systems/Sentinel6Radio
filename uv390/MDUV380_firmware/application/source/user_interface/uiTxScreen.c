/*
 * Copyright (C) 2019-2025 Roger Clark, VK3KYY / G4KYF
 *                         Daniel Caujolle-Bert, F1RMB
 *
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer
 *    in the documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * 4. Use of this source code or binary releases for commercial purposes is strictly forbidden. This includes, without limitation,
 *    incorporation in a commercial product or incorporation into a product or project which allows commercial use.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
 * USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */
#include "hardware/HR-C6000.h"
#include "functions/sound.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "interfaces/clockManager.h"
#if defined(HAS_GPS)
#include "interfaces/gps.h"
#endif
#if !defined(PLATFORM_GD77S)
#include "user_interface/uiTelemetry.h"
#include "crypto/dmr_aes_hook.h" // TYT project: dmrAesTxKeyMissing()
#include "functions/s6_ptt.h" // S6 1.3.21: PTT pressed again while ending; the refused PTT tone
#include "functions/s6_dmr_busy.h"
#include "functions/s6_tx_end.h" // S6 1.5.1: the TOT
#include "functions/s6_shown.h"
#if defined(ENABLE_SPDR)
#include "functions/s6_spdr_channel.h"
#include "functions/s6_spdr_tx.h"
#include "functions/s6_spdr_start.h"
#include "crypto/dmr_aes.h"
#endif
#endif

static void updateScreen(void);
static void txScreenKeyUp(int radioMode);
static void handleEvent(uiEvent_t *ev);
static void txScreenStopSending(void);
static void txScreenFinish(void);

#define PIT_COUNTS_PER_SECOND    1000U

static int timeInSeconds;
static ticksTimer_t nextSecondTimer = { 0, 0 };
static bool isShowingLastHeard;
static bool startBeepPlayed;
static bool startBeepTimed; // S6 1.3.20: the Talk Permit Delay has started
static uint32_t startBeepAt;
static bool fmMicHeld; // S6 1.5.1: FM: the microphone input is off (menuTxScreenMicTick)
static bool endToneDue; // S6 1.5.1: the call was keyed up and not refused: the End-of-TX tone comes when it has ended
static s6Tot_t s6Tot; // S6 1.5.1: what follows when the TOT is over (functions/s6_tx_end.h)
static uint32_t m = 0, micm = 0;
#if defined(ENABLE_SPDR)
// SPDR PTT (R14; 1.3.55: c0 from the hardware random generator, no time counter): true when the PTT is refused
// (nothing is sent), false to key up.
static bool s6SpdrPtt(uiEvent_t *ev)
{
	uint8_t key = currentChannelData->encrypt;
	bool loaded = (s6SpdrKeyNumberOk(key) && (dmr_aes_key_ptr(key) != NULL));
	txTerminationReason_t reason;

	// 1.3.54: an SPDR channel not in Digital mode sends nothing, before any other SPDR check
	if (s6SpdrModeOk((trxGetMode() == RADIO_MODE_DIGITAL), (currentChannelData->chMode == RADIO_MODE_DIGITAL)) == false)
	{
		menuTxScreenHandleTxTermination(ev, TXSTOP_SPDR_ERROR);
		return true;
	}

#if defined(S6_SPDR_SENDER)
	const bool senderBuilt = true;
#else
	const bool senderBuilt = false; // the Codec 2 timing image has no sender
#endif

	switch (s6SpdrPttStep(key, loaded, senderBuilt))
	{
		case S6_SPDR_PTT_GO:
#if defined(S6_SPDR_SENDER)
			// Point 4: the call, all before any burst (protocol 8.1). 1.3.55: c0 is drawn here (R50, R55); a
			// generator fault or SPDR_DRAW_MAX reserved values in a row: "SPDR Error", nothing sent (R55a).
			switch (s6SpdrTxBegin())
			{
				case S6_SPDR_TX_OK:
					// S6 1.3.66: the position packet of this over, built now from the last own fix: it goes out before the
					// PI header and, the same bytes, after the terminator. GPS off: no packet.
					s6SpdrTxPositionLatch(SETTINGS_GPS_MODE_GET(nonVolatileSettings) == GPS_MODE_ON);
					return false;
				case S6_SPDR_TX_NOT_DIGITAL:
				case S6_SPDR_TX_RANDOM_ERROR:
					reason = TXSTOP_SPDR_ERROR;
					break;
				default:
					reason = TXSTOP_NO_KEY;
					break;
			}
			break;
#else
			return false;
#endif
		case S6_SPDR_PTT_NO_KEY:
			reason = TXSTOP_NO_KEY;
			break;
		default:
			reason = TXSTOP_SPDR_NO_SENDER;
			break;
	}
	menuTxScreenHandleTxTermination(ev, reason);
	return true;
}
#endif
static bool pttWasReleased = false;
static bool isTransmittingTone = false;
static bool transmitError = false;
static bool busyWaiting = false; // S6 1.3.26: refused as busy, PTT still held: keys up when the channel is free
uint32_t xmitErrorTimer = 0;

// TYT project: Admit Criteria. True when the channel's setting refuses a transmission now.
// Color Code Free (digital only): a DMR call with the channel's Color Code is being received (with the TS Filter on, only
// on the channel's Time Slot).
// Channel Free: that, or any other signal over the squelch level.
// S6 1.5.1: a repeater's tail (idle bursts after a call) is no call on either: functions/s6_dmr_busy.h
static bool admitCriteriaChannelIsBusy(int radioMode)
{
	uint8_t admit = codeplugChannelGetAdmitCriteria(currentChannelData);
	bool synced = ((slotState >= DMR_STATE_RX_1) && (slotState <= DMR_STATE_RX_END));

#if defined(S6_SPDR_SENDER)
	// S6 1.5.2 (spec 8b.16): a call at 3200 fills both time slots: both must be free, whatever the Admit Criteria
	if (s6SpdrTxIsBoth() && HRC6000CallInEitherSlot())
	{
		return true;
	}
#endif
	if ((admit != CODEPLUG_ADMIT_CHANNEL_FREE) && (admit != CODEPLUG_ADMIT_COLOR_CODE_FREE))
	{
		return false;
	}
	bool channelFree = (admit == CODEPLUG_ADMIT_CHANNEL_FREE);
	bool digital = (radioMode == RADIO_MODE_DIGITAL);
	bool carrier = (((digital == false) || (channelFree && (synced == false))) && trxCarrierDetected(RADIO_DEVICE_PRIMARY)); // read when it counts

	return s6AdmitBusy(channelFree, digital, HRC6000CallInProgress(), synced, carrier);
}

// S6 1.3.26 (the VFO stands alone): RX Only is a channel's setting; the VFO never carries it (it came
// with "Channel to VFO", which copied a channel's flags: a NOAA channel made the VFO RX Only)
static bool s6TxRxOnly(void)
{
	return ((menuSystemGetRootMenuNumber() != UI_VFO_MODE) && (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_RX_ONLY) != 0));
}

// S6 1.5.1: whether this call has a talk permit tone. Without one nothing waits for it, in any mode
static bool txScreenPermitToneComes(void)
{
	return (((nonVolatileSettings.beepOptions & BEEP_TX_START) != 0) &&
			(codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_NO_BEEP) == 0));
}

// S6 1.5.1: the microphone gives silence until the talk permit tone of this call is over (functions/s6_mic_hold.h)
static void txScreenMicHoldStart(void)
{
	soundMicHoldStart(txScreenPermitToneComes(), tytTalkPermitToneDelayMs());
}

// S6 1.5.1: FM: the chip's microphone input follows the hold: off until the talk permit tone is over, while any tone
// sounds, and from the moment PTT is let go. The main loop calls this just before a tone set in the same round starts.
// While the 1750 Hz tone is sent, radioSetTone1 keeps the input off.
void menuTxScreenMicTick(void)
{
	if (trxTransmissionEnabled && (trxGetMode() == RADIO_MODE_ANALOG) && (isTransmittingTone == false))
	{
		bool held = soundMicHoldIsOn();

		if (held != fmMicHeld)
		{
			fmMicHeld = held;
			HRC6000SetMic(held == false);
		}
	}
}

// The transmission starts (S6 1.3.26: from the first run, or once a busy channel is free while PTT is held)
static void txScreenKeyUp(int radioMode)
{
	ticksTimerStart(&nextSecondTimer, PIT_COUNTS_PER_SECOND);
	timeInSeconds = currentChannelData->tot * 15;

#if defined(HAS_GPS)
	if (SETTINGS_GPS_MODE_GET(nonVolatileSettings) > GPS_MODE_OFF)
	{
		gpsDataInputStartStop(false);
	}
#endif

	LedWrite(LED_GREEN, 0);
	LedWrite(LED_RED, 1);

	HRC6000ClearIsWakingState();
	HRC6000WakeCallReset();
	if (soundMelodyIsPlaying())
	{
		soundStopMelody(); // a tone that still sounds ends here
	}
	txScreenMicHoldStart();
	(void)hrc6000SpdrRestartRefusedTake(); // S6 1.5.2: one of an earlier call is not this call's
	endToneDue = true;

	if (radioMode == RADIO_MODE_ANALOG)
	{
		// S6 1.5.2 (spec 4.5): Talkaround: the radios on that frequency listen for the RX Tone; without one, the TX Tone
		trxSetTxCSS((uiDataGlobal.talkaround && (codeplugGetCSSType(currentChannelData->rxTone) != CSS_TYPE_NONE)) ?
				currentChannelData->rxTone : currentChannelData->txTone);
		trxSetTX(); // the microphone input stays off while the hold is on (radioSetTx)
		fmMicHeld = true; // menuTxScreenMicTick turns it on when the hold is over, or at once
	}
	else
	{
		// S6 1.3.5 "DMR Pos": the position goes out with this call only when the setting is on
		// and the GPS has a fix right now. A stored location is never sent.
		{
			bool posLive = false;
#if defined(HAS_GPS)
			posLive = ((nonVolatileSettings.dmrPosOff != S6_DMR_POS_OFF_MARK) &&
					(SETTINGS_GPS_MODE_GET(nonVolatileSettings) > GPS_MODE_OFF) &&
					((gpsData.Status & (GPS_STATUS_HAS_FIX | GPS_STATUS_HAS_POSITION)) == (GPS_STATUS_HAS_FIX | GPS_STATUS_HAS_POSITION)));
			HRC6000SetDmrPosition(posLive, gpsData.Latitude, gpsData.Longitude);
#else
			HRC6000SetDmrPosition(posLive, 0, 0);
#endif
		}

		// RADIO_MODE_DIGITAL
		if (!((slotState >= DMR_STATE_REPEATER_WAKE_1) && (slotState <= DMR_STATE_REPEATER_WAKE_3)) )
		{
			trxSetTX();
		}
	}

	updateScreen();
}

menuStatus_t menuTxScreen(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		monitorModeEnd(); // the checks below use the channel's own mode
	}

	int radioMode = trxGetMode();

	if (isFirstRun)
	{
		bool asked = s6PttKeyUpTake(&s6PttRekey);

		if ((asked == false) && trxTransmissionEnabled)
		{
			txScreenStopSending();
		}
		startBeepPlayed = false;
		startBeepTimed = false;
		transmitError = false;
		uiDataGlobal.Scan.active = false;
		isTransmittingTone = false;
		fmMicHeld = false;
		endToneDue = false;
		isShowingLastHeard = false;
		s6TotStart(&s6Tot);
		timeInSeconds = 0;
		pttWasReleased = false;
		busyWaiting = false;
		s6PttRekeyTxStart(&s6PttRekey);
		s6PttHoldStart(&s6PttHold); // S6 1.3.37
		// S6 1.3.21: the refused PTT tone of an earlier press ends here (it may be in its 450 ms after a quick tap)
		if (s6PttDenyIsSounding(&s6PttDeny) && (melody_play == (volatile int16_t *)MELODY_TX_DENY_HOLD))
		{
			soundStopMelody();
		}
		s6PttDeny.sounding = false;
		xmitErrorTimer = 0;
		ticksTimerReset(&nextSecondTimer);

		// S6 1.5.1: a screen that lay over this one has closed: nobody asked to send, the TX screen closes too
		if (asked == false)
		{
			PTTToggledDown = false; // nor does a latched PTT send again
			transmitError = true;
			xmitErrorTimer = 1;
			m = micm = ev->time;
			return MENU_STATUS_SUCCESS;
		}

		if (radioMode == RADIO_MODE_DIGITAL)
		{
			clockManagerSetRunMode(kAPP_PowerModeHsrun, CLOCK_MANAGER_SPEED_HS_RUN);
		}

#if defined(PLATFORM_GD77S)
		uiChannelModeHeartBeatActivityForGD77S(ev); // Dim all lit LEDs
#endif

		// If the user was currently entering a new frequency and the PTT get pressed, "leave" that input screen.
		if (uiDataGlobal.FreqEnter.index > 0)
		{
			freqEnterReset();
			updateScreen();
		}

#if defined(ENABLE_SPDR)
		// SPDR: an SPDR channel has its own checks (mode, key, the random draw) and never takes the DMR ones below
		if ((s6TxRxOnly() == false) && s6SpdrChannelIs(currentChannelData->NOT_IN_CODEPLUG_flag))
		{
			if (s6SpdrPtt(ev))
			{
				transmitError = true;
				m = micm = ev->time;
				return MENU_STATUS_SUCCESS;
			}
		}
		else
#endif
		// TYT project: a channel set to a key that the radio does not hold never transmits (it would be in clear)
		if ((s6TxRxOnly() == false) &&
				s6TxKeyRefused((currentChannelData->chMode == RADIO_MODE_DIGITAL), (radioMode == RADIO_MODE_DIGITAL),
						s6ChannelNamesKey((codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_OPTIONAL_DMRID) != 0), currentChannelData->encrypt),
						(dmrAesTxKeyMissing() != 0)))
		{
			menuTxScreenHandleTxTermination(ev, TXSTOP_NO_KEY);
			transmitError = true;
			m = micm = ev->time;
			return MENU_STATUS_SUCCESS;
		}

		// TYT project: Admit Criteria, after RX Only. A refused PTT gives the deny tone while it is held.
		// S6 1.3.26: it keeps watching, and keys up as soon as the channel is free (busyWaiting)
		if ((s6TxRxOnly() == false) && admitCriteriaChannelIsBusy(radioMode))
		{
			menuTxScreenHandleTxTermination(ev, TXSTOP_CHANNEL_BUSY);
			transmitError = true;
			busyWaiting = true;
			m = micm = ev->time;
			return MENU_STATUS_SUCCESS;
		}

		// S6 1.3.24: no band limits (unlocked firmware): only RX Only refuses here
		if (s6TxRxOnly() == false)
		{
			txScreenKeyUp(radioMode);
		}
		else
		{
			menuTxScreenHandleTxTermination(ev, TXSTOP_RX_ONLY);
			transmitError = true;
		}

		m = micm = ev->time;
	}
	else
	{
		bool pttDown = ((ev->buttons & BUTTON_PTT) != 0);

		// S6 1.5.1: the microphone is on only while PTT is held and the TOT runs.
		// On SPDR a release shorter than the hold below is silent, and the call goes on.
		soundMicHoldPtt(pttDown && (s6PttRekey.released == false) && (s6Tot.phase == S6_TOT_RUNS));
		menuTxScreenMicTick();

		// S6 1.5.1: the TOT is over: the call ends first, then the text and its tone, then the screen closes. A press made
		// meanwhile and still held then keys up again, as after a normal end; PTT held all the time does not.
		if (s6Tot.phase != S6_TOT_RUNS)
		{
			(void)s6PttRekeyTxTick(&s6PttRekey, pttDown);
			switch (s6TotTick(&s6Tot, ev->time, trxIsTransmitting))
			{
				case S6_TOT_SHOW:
					LedWrite(LED_RED, 0);
					menuTxScreenHandleTxTermination(ev, TXSTOP_TIMEOUT);
					break;

				case S6_TOT_CLOSE:
					txScreenFinish();
					break;

				default:
					break;
			}
			return MENU_STATUS_SUCCESS;
		}

		// S6 1.3.26: refused as busy with PTT held: the channel is watched, the deny tone sounds until it is free
		if (busyWaiting)
		{
			switch (s6PttBusyWait(((ev->buttons & BUTTON_PTT) != 0), admitCriteriaChannelIsBusy(radioMode)))
			{
				case S6_PTT_BUSY_HOLD:
					return MENU_STATUS_SUCCESS;

				case S6_PTT_BUSY_KEY_UP:
					busyWaiting = false;
					xmitErrorTimer = 0;
					transmitError = (radioMode == RADIO_MODE_DIGITAL); // as on the first run
					if (s6PttDenyIsSounding(&s6PttDeny) && (melody_play == (volatile int16_t *)MELODY_TX_DENY_HOLD))
					{
						soundStopMelody();
					}
					s6PttDeny.sounding = false;
					txScreenKeyUp(radioMode);
					m = micm = ev->time;
					return MENU_STATUS_SUCCESS;

				default: // let go: nothing is sent, the screen closes as after a refusal
					busyWaiting = false;
					xmitErrorTimer = 0;
#if defined(S6_SPDR_SENDER)
					s6SpdrTxEnd(); // an SPDR call set up before the busy refusal is never sent: wiped, the gate closed
#endif
					break;
			}
		}

		// The refusal text. S6 1.5.2 (spec 2.8): it stays as long as PTT is held; after a quick tap as long as its tone
		if (xmitErrorTimer > 0)
		{
			// S6 1.5.1: PTT pressed again: the text goes at once, and the main loop takes it as a new press (with its own tone)
			if (s6PttRekeyTxTick(&s6PttRekey, pttDown))
			{
				xmitErrorTimer = 1;
			}
			else if (pttDown && (xmitErrorTimer == 2))
			{
				return MENU_STATUS_SUCCESS; // the last ticks run when PTT is let go
			}
			if ((xmitErrorTimer > 1) || (trxIsTransmitting == false))
			{
				xmitErrorTimer--;
			}
			if (xmitErrorTimer == 0)
			{
				txScreenFinish(); // also with PTT still held: that press is spent (s6PttSpentTick)
			}
			return MENU_STATUS_SUCCESS;
		}

		// S6 1.3.42:
		// the DMR chip stopped this key-up before anything went out (hrc6000KeyedTxRefusedTake): end it as a refused PTT
		if (trxTransmissionEnabled && hrc6000KeyedTxRefusedTake())
		{
			trxTransmissionEnabled = false;
			menuTxScreenHandleTxTermination(ev, (hrc6000SpdrRestartRefusedTake() ? TXSTOP_SPDR_ERROR : TXSTOP_NO_KEY));
			transmitError = true;
			m = micm = ev->time;
			return MENU_STATUS_SUCCESS;
		}

		if (trxTransmissionEnabled && ((HRC6000GetIsWakingState() == WAKING_MODE_NONE) || (HRC6000GetIsWakingState() == WAKING_MODE_AWAKEN)))
		{
			if (ticksTimerHasExpired(&nextSecondTimer))
			{
				ticksTimerStart(&nextSecondTimer, PIT_COUNTS_PER_SECOND);

				if (currentChannelData->tot == 0)
				{
					timeInSeconds++;
				}
				else
				{
					timeInSeconds--;
					if (s6TotWarns(timeInSeconds, nonVolatileSettings.txTimeoutBeepX5Secs))
					{
						soundSetMelody(MELODY_TOT_WARNING); // S6 1.5.1: never sent: the microphone is silent while it sounds
					}
				}

				if ((currentChannelData->tot != 0) && (timeInSeconds == 0))
				{
					// S6 1.5.1: the call ends now, as when PTT is let go; the text and the tone come when it has ended
					s6TotExpired(&s6Tot);
					soundMicHoldPtt(false);
					txScreenStopSending();
					return MENU_STATUS_SUCCESS;
				}
				else
				{
					if (!isShowingLastHeard)
					{
						updateScreen();
					}
				}
			}
			else
			{
				uiUtilityKeyIconCheck(); // S6 1.3.42: the key icon as soon as the transmission is set up (key or crossed-out key)

				// TYT project: the talk permit tone is given in analog too
				{
					// S6 1.5.1: one rule for FM, DMR and SPDR (functions/s6_talk_permit.h): the pips come this long after the
					// transmission is up (FM: the key; DMR and SPDR: the DMR transmission, after a repeater was woken)
					if (txScreenPermitToneComes() &&
							(startBeepPlayed == false) && ((radioMode == RADIO_MODE_ANALOG) || trxIsTransmitting) &&
							(startBeepTimed == false))
					{
						startBeepTimed = true;
						startBeepAt = ticksGetMillis() + tytTalkPermitToneDelayMs();
#if defined(S6_SPDR_SENDER)
						// S6 1.5.2: the bursts before the voice of an SPDR over end with the tone; the voice starts then
						// (functions/s6_spdr_start.h). A longer Talk Permit Delay counts in whole bursts, in DMR too (spec 5.2)
						if (radioMode == RADIO_MODE_DIGITAL)
						{
							startBeepAt = ticksGetMillis() + s6SpdrStartToneDelay(tytTalkPermitToneDelayMs());
							if (s6SpdrChannelIs(currentChannelData->NOT_IN_CODEPLUG_flag) && s6SpdrTxActive())
							{
								s6SpdrTxVoiceAt(startBeepAt + S6_TALK_PERMIT_TONE_MS);
							}
						}
#endif
					}

					if (txScreenPermitToneComes() &&
							(startBeepPlayed == false) && ((radioMode == RADIO_MODE_ANALOG) || trxIsTransmitting)
							&& startBeepTimed && ((int32_t)(ticksGetMillis() - startBeepAt) >= 0)
							&& (melody_play == NULL))
					{
						startBeepPlayed = true;
						soundSetMelody(MELODY_TX_PERMIT);
					}
				}

#if !defined(PLATFORM_GD77S)
				if ((ev->time - micm) > 100)
				{
					if (radioMode == RADIO_MODE_DIGITAL)
					{
						uiUtilityDrawDMRMicLevelBarGraph();
					}
					else
					{
						uiUtilityDrawFMMicLevelBarGraph(fmMicHeld == false); // S6 1.5.1: empty while the microphone is off, as on DMR
					}

#if defined(HAS_TELEMETRY)
					uiUtilityRenderLevelBarRows();//return;// don't do anything as it will affect the transmission !
#else
					displayRenderRows(1, 2);;//return;// don't do anything as it will affect the transmission !
#endif

					micm = ev->time;
				}
#endif
			}
		}

		// Once the PTT key has been released, it is forbidden to re-key before the whole TX chain
		// has finished (see the first statement in handleEvent())
		// That's important in DMR mode, otherwise quickly press/release the PTT key will left
		// the system in an unexpected state (RED led on, displayed TXScreen, but PA off).
		// It doesn't have any impact on FM mode.
#if defined(S6_SPDR_SENDER)
		// S6 1.3.37: on an SPDR channel a release shorter than S6_PTT_HOLD_MS keeps the call (functions/s6_ptt.c). 1.3.38:
		// the microphone is muted whenever PTT is up, and the sound is blanked as it is taken in.
		{
			bool holdOn = (trxTransmissionEnabled && s6SpdrChannelIs(currentChannelData->NOT_IN_CODEPLUG_flag) && s6SpdrTxActive());
			if (s6PttHoldTick(&s6PttHold, ticksGetMillis(), pttDown, holdOn))
			{
				ev->buttons |= BUTTON_PTT;
			}
			s6SpdrTxMicMute(pttDown == false);
		}
#endif
		// S6 1.3.21: the same rule (functions/s6_ptt.c), which also remembers a press made again after the release
		if (s6PttRekeyTxTick(&s6PttRekey, ((ev->buttons & BUTTON_PTT) != 0)))
		{
			ev->buttons &= ~BUTTON_PTT;
		}
		pttWasReleased = s6PttRekey.released;

		// S6 1.5.3 (spec 4.5): a repeater that sleeps: PTT let go early ends nothing before all the tries are made. If the
		// repeater answers while PTT is up (also in the hold of an SPDR call), no call starts.
		if (trxTransmissionEnabled && (radioMode == RADIO_MODE_DIGITAL))
		{
			HRC6000WakeHoldBackCall((pttDown == false) || s6PttRekey.released);

			switch (s6PttWakeStep(((ev->buttons & BUTTON_PTT) != 0), HRC6000WakeTriesRun(), (HRC6000GetIsWakingState() == WAKING_MODE_FAILED)))
			{
				case S6_PTT_WAKE_NO_REPEATER: // nothing of the call was sent
					trxTransmissionEnabled = false;
					menuTxScreenHandleTxTermination(ev, TXSTOP_NO_REPEATER);
					s6TotShown(&s6Tot, ev->time);
					return MENU_STATUS_SUCCESS;

				case S6_PTT_WAKE_TRY:
					return MENU_STATUS_SUCCESS;

				default:
					break;
			}
		}

		// Got an event, or
		if (ev->hasEvent || // PTT released,
				( ((ev->buttons & BUTTON_PTT) == 0) ||
						// or waiting for DMR ending (meanwhile, updating every 100ms)
						((trxTransmissionEnabled == false) && ((ev->time - m) > 100))))
		{
			handleEvent(ev);
			m = ev->time;
		}
	}
	return MENU_STATUS_SUCCESS;
}

bool menuTxScreenDisplaysLastHeard(void)
{
	return isShowingLastHeard;
}

static void updateScreen(void)
{
#if !defined(PLATFORM_GD77S)
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;

	if (menuSystemGetRootMenuNumber() == UI_VFO_MODE)
	{
		uiVFOModeUpdateScreen(timeInSeconds);
	}
	else
	{
		uiChannelModeUpdateScreen(timeInSeconds);
	}

	if (nonVolatileSettings.backlightMode != BACKLIGHT_MODE_BUTTONS)
	{
		displayLightOverrideTimeout(-1);
	}
#endif
}

// The call ends: PTT was let go, or the TOT is over. FM: the carrier drops at once. DMR and SPDR: the DMR side finishes the
// call; trxIsTransmitting is true until then.
static void txScreenStopSending(void)
{
	trxTransmissionEnabled = false;

	if (isTransmittingTone)
	{
#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
		trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_MIC);
		audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
#else

#if defined(PLATFORM_MD9600)
		trxDTMFoff(true);
#else // PLATFORM_MD9600
		trxSetTone1(0);
#endif // PLATFORM_MD9600

		if(soundMelodyIsPlaying())
		{
			soundStopMelody();
		}
#endif
		isTransmittingTone = false;
	}

	if (trxGetMode() == RADIO_MODE_ANALOG)
	{
		HRC6000SetMic(false); // S6 1.5.1: the end of the 1750 Hz tone has turned the microphone on, the carrier is still up

		// In analog mode. Stop transmitting immediately
		LedWrite(LED_RED, 0);

#if defined(HAS_GPS)
		if (SETTINGS_GPS_MODE_GET(nonVolatileSettings) > GPS_MODE_OFF)
		{
			gpsDataInputStartStop(true);
		}
#endif

		// Need to wrap this in Task Critical to avoid bus contention on the I2C bus.
		trxSetRxCSS(RADIO_DEVICE_PRIMARY, currentChannelData->rxTone);
		trxActivateRx(true);
		trxIsTransmitting = false;
	}
	else
	{
		if (HRC6000WakeWithoutCall())
		{
			endToneDue = false; // S6 1.5.3: the repeater answered too late: no call was sent
		}
		HRC6000ClearIsWakingState();

		if (isShowingLastHeard)
		{
			isShowingLastHeard = false;
			updateScreen();
		}
	}
}

// The transmitter is down: the TX screen closes. S6 1.5.1: the End-of-TX tone in FM too, and only after a call that was
// keyed up (not after a refused PTT or a timeout). A tone that still sounds (the pips, a TOT warning) gives way to it.
static void txScreenClose(void)
{
	if (endToneDue && (nonVolatileSettings.beepOptions & BEEP_TX_STOP))
	{
		soundSetMelody(MELODY_DMR_TX_STOP_BEEP);
	}
	endToneDue = false;

	s6PttRekeyTxEnded(&s6PttRekey); // S6 1.3.21: PTT pressed again and held: the main loop keys up again
	menuSystemPopPreviousMenu();
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN; // we need immediate redraw
}

// S6 1.5.1: a screen is about to cover the TX screen (the CPS, power off), or the power goes: the call ends first, as when
// PTT is let go. DMR and SPDR: the end of the call goes out before this returns (S6_TX_END_WAIT_MS at most).
#define S6_TX_END_WAIT_MS 3000U // an SPDR over let go during its start (Talk Permit Delay 1500 ms) needs about 2.7 s
void menuTxScreenEndCall(void)
{
	uint32_t start = ticksGetMillis();

	PTTToggledDown = false;
	endToneDue = false;
	if (trxTransmissionEnabled)
	{
		soundMicHoldPtt(false);
		txScreenStopSending();
	}
	while ((menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN) && trxIsTransmitting && ((ticksGetMillis() - start) < S6_TX_END_WAIT_MS))
	{
		vTaskDelay(1);
	}
}

// Nothing is being sent any more (the end of a DMR or SPDR call, a refused PTT, a timeout in any mode)
static void txScreenFinish(void)
{
	LedWrite(LED_RED, 0);

#if defined(HAS_GPS)
	if (SETTINGS_GPS_MODE_GET(nonVolatileSettings) > GPS_MODE_OFF)
	{
		gpsDataInputStartStop(true);
	}
#endif

	// If there is a signal, lit the Green LED
	if ((LedRead(LED_GREEN) == 0) && (trxCarrierDetected(RADIO_DEVICE_PRIMARY) || (audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF)))
	{
		LedWrite(LED_GREEN, 1);
	}

	if (trxGetMode() == RADIO_MODE_DIGITAL)
	{
		clockManagerSetRunMode(kAPP_PowerModeRun, CLOCK_MANAGER_SPEED_RUN);
	}

#if defined(S6_SPDR_SENDER)
	s6SpdrTxEnd(); // the DMR side has finished: no SPDR call is left set up (the TX gate is closed)
#endif
	HRC6000ClearIsWakingState();
	HRC6000WakeCallReset();
	txScreenClose();
}

static void handleEvent(uiEvent_t *ev)
{
	// Xmiting ends
	if ((ev->buttons & BUTTON_PTT) == 0)
	{
		if (trxTransmissionEnabled)
		{
			txScreenStopSending();
			if (trxGetMode() == RADIO_MODE_ANALOG)
			{
				txScreenClose();
			}
			// When not in analog mode, only the trxIsTransmitting flag is cleared
			// This screen keeps getting called via the handleEvent function and goes into the else clause - below.
		}
		else
		{
			// In DMR mode, wait for the DMR system to finish before exiting
			if (trxIsTransmitting == false)
			{
				txScreenFinish();
			}
		}

		// Waiting for TX to end, no need to go further.
		return;
	}

	// Key action while xmitting (ANALOG), Tone triggering. S6 1.3.24: the keypad sends no DTMF any more; SK2 the 1750 Hz tone
	if ((isTransmittingTone == false) &&
			((ev->buttons & BUTTON_PTT) != 0) && trxTransmissionEnabled && (trxGetMode() == RADIO_MODE_ANALOG))
	{
#if defined(PLATFORM_MD9600)
		int keyval = menuGetKeypadKeyValue(ev, false);
#endif
		// Send 1750Hz
		if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
		{
#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
			trxSetTone1(1750);
			trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_TONE1);
			audioAmpEnable(AUDIO_AMP_CHANNEL_RF);
			GPIO_PinWrite(GPIO_RX_audio_mux, Pin_RX_audio_mux, 1);
			isTransmittingTone = true;
#elif ! defined(PLATFORM_MD9600)
			//send 1750
			trxSetTone1(1750);
			soundSetMelody(MELODY_1750);
			isTransmittingTone = true;
#endif
		}
#if defined(PLATFORM_MD9600)
		else if (keyval == 16) // A/B key
		{	//send 1750
			trxSetTone1(1750);
			soundSetMelody(MELODY_1750);
			isTransmittingTone = true;
		}
#endif
	}

	// Stop xmitting Tone
	if (isTransmittingTone && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) && ((ev->keys.key == 0) || (ev->keys.event & KEY_MOD_UP)))
	{
#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
		trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_MIC);
		audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
#else

#if defined(PLATFORM_MD9600)
		trxDTMFoff(true);
#else // PLATFORM_MD9600
		trxSetTone1(0);
#endif // PLATFORM_MD9600

		if(soundMelodyIsPlaying())
		{
			soundStopMelody();
		}
#endif

		isTransmittingTone = false;

		// S6 1.5.1: the end of the 1750 Hz tone has turned the microphone on. The talk permit tone may still be to come
		if (startBeepPlayed == false)
		{
			txScreenMicHoldStart();
		}
		fmMicHeld = soundMicHoldIsOn();
		if (fmMicHeld)
		{
			HRC6000SetMic(false);
		}
	}

	// S6 1.3.17: the Last Heard list is gone, so SK1 no longer shows it over the TX screen (isShowingLastHeard stays false)

}

void menuTxScreenHandleTxTermination(uiEvent_t *ev, txTerminationReason_t reason)
{
	PTTToggledDown = false;
	endToneDue = false; // S6 1.5.1: a refused PTT or a timeout has its own tone, no End-of-TX tone after it

#if !defined(PLATFORM_GD77S)
	displayClearBuf();
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG_NOTIFICATION);
	displayDrawRoundRectWithDropShadow(4, 4, 120 + DISPLAY_H_EXTRA_PIXELS, (DISPLAY_SIZE_Y - 6), 5, true);
#endif

	switch (reason)
	{
		case TXSTOP_RX_ONLY:
#if !defined(PLATFORM_GD77S)
			displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG_NOTIFICATION);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) - 12), currentLanguage->rx_only, FONT_SIZE_4); // S6 1.5.2 (spec 2.8): only the text, as the others
#endif
			xmitErrorTimer = S6_PTT_DENY_MIN_MS;
			break;

		case TXSTOP_NO_KEY: // TYT project: the key of the channel is not in the radio
			displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG_NOTIFICATION);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) - 12), "No Key", FONT_SIZE_4);
			xmitErrorTimer = S6_PTT_DENY_MIN_MS;
			break;

#if defined(ENABLE_SPDR)
		case TXSTOP_SPDR_ERROR: // 1.3.54: "SPDR Error"; 1.3.55: also a random
			                    // generator fault (R55a); nothing was sent
			displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG_NOTIFICATION);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) - 26), "SPDR", FONT_SIZE_4);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) + 2), "Error", FONT_SIZE_4);
			xmitErrorTimer = S6_PTT_DENY_MIN_MS;
			break;

		case TXSTOP_SPDR_NO_SENDER: // SPDR: no text (none approved); the deny tone only
			xmitErrorTimer = S6_PTT_DENY_MIN_MS;
			break;

#endif
		case TXSTOP_CHANNEL_BUSY: // TYT project: Admit Criteria
			displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG_NOTIFICATION);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) - 26), "Channel", FONT_SIZE_4);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) + 2), "Busy", FONT_SIZE_4);
			xmitErrorTimer = S6_PTT_DENY_MIN_MS;
			break;

		case TXSTOP_TIMEOUT:
#if !defined(PLATFORM_GD77S)
			displayThemeApply(THEME_ITEM_FG_WARNING_NOTIFICATION, THEME_ITEM_BG_NOTIFICATION);
			displayPrintCentered(((DISPLAY_SIZE_Y - FONT_SIZE_4_HEIGHT) / 2), currentLanguage->timeout, FONT_SIZE_4);
#endif

			break;

		case TXSTOP_NO_REPEATER: // S6 1.5.3 (spec 2.8, 4.5): the colors and the box of "Timeout"
			displayThemeApply(THEME_ITEM_FG_WARNING_NOTIFICATION, THEME_ITEM_BG_NOTIFICATION);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) - 26), "No", FONT_SIZE_4);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) + 2), "Repeater", FONT_SIZE_4);
			break;
	}

#if !defined(PLATFORM_GD77S)
	displayThemeResetToDefault();
	displayRender();
	displayLightOverrideTimeout(-1);
#endif

	// S6 1.3.21: a refused PTT gives the channel busy tone until PTT is let go (functions/s6_ptt.c,
	// played from the main loop); a timeout gives its own melody first
	if ((reason == TXSTOP_TIMEOUT) || (reason == TXSTOP_NO_REPEATER))
	{
		soundSetMelody(MELODY_TX_TIMEOUT_BEEP);
	}
	if (reason == TXSTOP_NO_REPEATER)
	{
		return; // S6 1.5.3 (spec 5): this tone stops by itself, also with PTT held
	}
	s6PttDenyRefused(&s6PttDeny, ticksGetMillis());
}
