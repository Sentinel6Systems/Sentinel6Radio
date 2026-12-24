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

#define PIT_COUNTS_PER_SECOND    1000U

static int timeInSeconds;
static ticksTimer_t nextSecondTimer = { 0, 0 };
static bool isShowingLastHeard;
static bool startBeepPlayed;
static bool startBeepTimed; // S6 1.3.20: the Talk Permit Delay has started
static uint32_t startBeepAt;
static uint32_t m = 0, micm = 0, mto = 0;
static bool keepScreenShownOnError = false;
#if defined(ENABLE_SPDR)
// SPDR PTT (R14; 1.3.55: c0 from the hardware random generator, no time counter): true when the PTT is refused
// (nothing is sent), false to key up.
static bool s6SpdrPtt(uiEvent_t *ev)
{
	uint8_t key = currentChannelData->encrypt;
	bool loaded = (s6SpdrKeyNumberOk(key) && (dmr_aes_key_ptr(key) != NULL));
	txTerminationReason_t reason;

	// 1.3.54 (leak fix, layer 2): an SPDR channel not in Digital mode sends nothing, before any other SPDR check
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
// Channel Free: any signal over the squelch level, or a DMR call being received.
// Color Code Free (digital only): a DMR call with the channel's Color Code being received (the receiver only
// enters an RX state for that Color Code, and with the TS Filter on, only for the channel's Time Slot).
static bool admitCriteriaChannelIsBusy(int radioMode)
{
	uint8_t admit = codeplugChannelGetAdmitCriteria(currentChannelData);
	bool dmrCall = ((radioMode == RADIO_MODE_DIGITAL) && (slotState >= DMR_STATE_RX_1) && (slotState <= DMR_STATE_RX_END));

	switch (admit)
	{
		case CODEPLUG_ADMIT_CHANNEL_FREE:
			return (dmrCall || trxCarrierDetected(RADIO_DEVICE_PRIMARY));
		case CODEPLUG_ADMIT_COLOR_CODE_FREE:
			return ((radioMode == RADIO_MODE_DIGITAL) ? dmrCall : trxCarrierDetected(RADIO_DEVICE_PRIMARY)); // analog has no Color Code: acts as Channel Free
		default:
			return false;
	}
}

// S6 1.3.26 (the VFO stands alone): RX Only is a channel's setting; the VFO never carries it (it came
// with "Channel to VFO", which copied a channel's flags: a NOAA channel made the VFO RX Only)
static bool s6TxRxOnly(void)
{
	return ((menuSystemGetRootMenuNumber() != UI_VFO_MODE) && (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_RX_ONLY) != 0));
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

	if (radioMode == RADIO_MODE_ANALOG)
	{
		trxSetTxCSS(currentChannelData->txTone);
		trxSetTX();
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
	int radioMode = trxGetMode();

	if (isFirstRun)
	{
		monitorModeData.isEnabled = false;
		startBeepPlayed = false;
		startBeepTimed = false;
		transmitError = false;
		uiDataGlobal.Scan.active = false;
		isTransmittingTone = false;
		isShowingLastHeard = false;
		keepScreenShownOnError = false;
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
				(radioMode == RADIO_MODE_DIGITAL) && (dmrAesTxKeyMissing() != 0))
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

		// Keep displaying the "RX Only" or "Out Of Band" error message
		if (xmitErrorTimer > 0)
		{
			xmitErrorTimer--;

			if (xmitErrorTimer == 0)
			{
				ev->buttons &= ~BUTTON_PTT; // prevent screen lockout if the operator keeps pressing the PTT button.
			}
			else
			{
				return MENU_STATUS_SUCCESS;
			}
		}

		// S6 1.3.42:
		// the DMR chip stopped this key-up before anything went out (hrc6000KeyedTxRefusedTake): end it as a refused PTT
		if (trxTransmissionEnabled && hrc6000KeyedTxRefusedTake())
		{
			trxTransmissionEnabled = false;
			menuTxScreenHandleTxTermination(ev, TXSTOP_NO_KEY);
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
					if (timeInSeconds <= (nonVolatileSettings.txTimeoutBeepX5Secs * 5))
					{
						if ((timeInSeconds % 5) == 0)
						{
							soundSetMelody(MELODY_KEY_BEEP);
						}
					}
				}

				if ((currentChannelData->tot != 0) && (timeInSeconds == 0))
				{
					menuTxScreenHandleTxTermination(ev, TXSTOP_TIMEOUT);
					keepScreenShownOnError = true;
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
					// S6 1.3.20: the Talk Permit Delay runs from the moment the transmission is up (FM: the key; DMR: the
					// DMR transmission); the radio transmits all the time, the pips say when to talk
					if ((nonVolatileSettings.beepOptions & BEEP_TX_START) &&
							(startBeepPlayed == false) && ((radioMode == RADIO_MODE_ANALOG) || trxIsTransmitting) &&
							(startBeepTimed == false))
					{
						startBeepTimed = true;
						startBeepAt = ticksGetMillis() + tytTalkPermitDelayMs();
#if defined(S6_SPDR_SENDER)
						// S6 1.3.66: an SPDR over starts with its headers, position packet and PI header; the voice starts
						// when the tone ends, so the tone never ends sooner than that takes (functions/s6_spdr_start.h)
						if ((radioMode == RADIO_MODE_DIGITAL) && s6SpdrChannelIs(currentChannelData->NOT_IN_CODEPLUG_flag) && s6SpdrTxActive())
						{
							startBeepAt = ticksGetMillis() + s6SpdrStartToneDelay(tytTalkPermitDelayMs());
							s6SpdrTxVoiceAt(startBeepAt + S6_SPDR_START_TONE_MS);
						}
#endif
					}

					if ((nonVolatileSettings.beepOptions & BEEP_TX_START) &&
							(startBeepPlayed == false) && ((radioMode == RADIO_MODE_ANALOG) || trxIsTransmitting)
							&& startBeepTimed && ((int32_t)(ticksGetMillis() - startBeepAt) >= 0)
							&& (melody_play == NULL))
					{
						startBeepPlayed = true;
						soundSetMelody(MELODY_TX_PERMIT);
					}
				}

				// Do not update Mic level on Timeout.
#if !defined(PLATFORM_GD77S)
				if (((((currentChannelData->tot != 0) && (timeInSeconds == 0)) == false) && (ev->time - micm) > 100))
				{
					if (radioMode == RADIO_MODE_DIGITAL)
					{
						uiUtilityDrawDMRMicLevelBarGraph();
					}
					else
					{
						uiUtilityDrawFMMicLevelBarGraph();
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

		// Timeout happened, postpone going further otherwise timeout
		// screen won't be visible at all.
		if (((currentChannelData->tot != 0) && (timeInSeconds == 0)) || keepScreenShownOnError)
		{
			if ((ev->time - mto) < 500)
			{
				return MENU_STATUS_SUCCESS;
			}

			keepScreenShownOnError = false;
			ev->buttons &= ~BUTTON_PTT; // prevent screen lockout if the operator keeps pressing the PTT button.
		}

		// Once the PTT key has been released, it is forbidden to re-key before the whole TX chain
		// has finished (see the first statement in handleEvent())
		// That's important in DMR mode, otherwise quickly press/release the PTT key will left
		// the system in an unexpected state (RED led on, displayed TXScreen, but PA off).
		// It doesn't have any impact on FM mode.
#if defined(S6_SPDR_SENDER)
		// S6 1.3.37: on an SPDR channel a release shorter than S6_PTT_HOLD_MS keeps the call (functions/s6_ptt.c). Not
		// after a timeout or an error (the TX screen ends the call then). 1.3.38 (M9): the microphone is muted whenever
		// PTT is up, from the release until the call ends (the superframe tail included), and the sound is blanked as
		// it is taken in.
		{
			bool pttDown = ((ev->buttons & BUTTON_PTT) != 0);
			bool holdOn = (trxTransmissionEnabled && (keepScreenShownOnError == false) &&
					((currentChannelData->tot == 0) || (timeInSeconds != 0)) &&
					s6SpdrChannelIs(currentChannelData->NOT_IN_CODEPLUG_flag) && s6SpdrTxActive());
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

		// Got an event, or
		if (ev->hasEvent || // PTT released, Timeout triggered,
				( (((ev->buttons & BUTTON_PTT) == 0) || ((currentChannelData->tot != 0) && (timeInSeconds == 0))) ||
						// or waiting for DMR ending (meanwhile, updating every 100ms)
						((trxTransmissionEnabled == false) && ((ev->time - m) > 100))))
		{
			handleEvent(ev);
			m = ev->time;
		}
		else
		{
			if ((HRC6000GetIsWakingState() == WAKING_MODE_FAILED) && trxTransmissionEnabled)
			{
				trxTransmissionEnabled = false;
				menuTxScreenHandleTxTermination(ev, TXSTOP_TIMEOUT);
				keepScreenShownOnError = true;
			}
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

static void handleEvent(uiEvent_t *ev)
{
	// Xmiting ends (normal or timeouted)
	if (((ev->buttons & BUTTON_PTT) == 0) || (((currentChannelData->tot != 0) && (timeInSeconds == 0))))
	{
		if (trxTransmissionEnabled)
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

				s6PttRekeyTxEnded(&s6PttRekey); // S6 1.3.21
				menuSystemPopPreviousMenu();
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN; // we need immediate redraw
			}
			else
			{
				HRC6000ClearIsWakingState();

				if (isShowingLastHeard)
				{
					isShowingLastHeard = false;
					updateScreen();
				}
			}
			// When not in analog mode, only the trxIsTransmitting flag is cleared
			// This screen keeps getting called via the handleEvent function and goes into the else clause - below.
		}
		else
		{
			// In DMR mode, wait for the DMR system to finish before exiting
			if (trxIsTransmitting == false)
			{
				if ((nonVolatileSettings.beepOptions & BEEP_TX_STOP) && (melody_play == NULL) && (HRC6000GetIsWakingState() != WAKING_MODE_FAILED))
				{
					soundSetMelody(MELODY_DMR_TX_STOP_BEEP);
				}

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

				s6PttRekeyTxEnded(&s6PttRekey); // S6 1.3.21: PTT pressed again and held: the main loop keys up again
				menuSystemPopPreviousMenu();
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN; // we need immediate redraw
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
	}

	// S6 1.3.17: the Last Heard list is gone, so SK1 no longer shows it over the TX screen (isShowingLastHeard stays false)

}

void menuTxScreenHandleTxTermination(uiEvent_t *ev, txTerminationReason_t reason)
{
	PTTToggledDown = false;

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
			displayPrintCentered(4 + (DISPLAY_V_EXTRA_PIXELS / 4), currentLanguage->error, FONT_SIZE_4);
			displayPrintCentered((DISPLAY_SIZE_Y - 24) - (DISPLAY_V_EXTRA_PIXELS / 4), currentLanguage->rx_only, FONT_SIZE_3);
#endif
			xmitErrorTimer = (100 * 10U);
			break;

		case TXSTOP_NO_KEY: // TYT project: the key of the channel is not in the radio
			displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG_NOTIFICATION);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) - 12), "No Key", FONT_SIZE_4);
			xmitErrorTimer = (100 * 10U);
			break;

#if defined(ENABLE_SPDR)
		case TXSTOP_SPDR_ERROR: // 1.3.54: "SPDR Error"; 1.3.55: also a random
			                    // generator fault (R55a); nothing was sent
			displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG_NOTIFICATION);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) - 26), "SPDR", FONT_SIZE_4);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) + 2), "Error", FONT_SIZE_4);
			xmitErrorTimer = (100 * 10U);
			break;

		case TXSTOP_SPDR_NO_SENDER: // SPDR: no text (none approved); the deny tone only
			xmitErrorTimer = (100 * 10U);
			break;

#endif
		case TXSTOP_CHANNEL_BUSY: // TYT project: Admit Criteria
			displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG_NOTIFICATION);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) - 26), "Channel", FONT_SIZE_4);
			displayPrintCentered(((DISPLAY_SIZE_Y / 2) + 2), "Busy", FONT_SIZE_4);
			xmitErrorTimer = (100 * 10U);
			break;

		case TXSTOP_TIMEOUT:
#if !defined(PLATFORM_GD77S)
			displayThemeApply(THEME_ITEM_FG_WARNING_NOTIFICATION, THEME_ITEM_BG_NOTIFICATION);
			displayPrintCentered(((DISPLAY_SIZE_Y - FONT_SIZE_4_HEIGHT) / 2), currentLanguage->timeout, FONT_SIZE_4);
#endif

			if (menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN)
			{
				mto = ev->time;
			}
			break;
	}

#if !defined(PLATFORM_GD77S)
	displayThemeResetToDefault();
	displayRender();
	displayLightOverrideTimeout(-1);
#endif

	// S6 1.3.21: a refused PTT gives the channel busy tone until PTT is let go (functions/s6_ptt.c,
	// played from the main loop); a timeout gives its own melody first
	if (reason == TXSTOP_TIMEOUT)
	{
		soundSetMelody(MELODY_TX_TIMEOUT_BEEP);
	}
	s6PttDenyRefused(&s6PttDeny, ticksGetMillis());
}
