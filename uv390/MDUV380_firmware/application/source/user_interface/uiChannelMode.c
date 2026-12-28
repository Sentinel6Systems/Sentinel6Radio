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
#include "user_interface/uiGlobals.h"
#include "functions/trx.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiTelemetry.h"
#include "user_interface/uiHomeScreen.h"
#include "functions/rxPowerSaving.h"
#include "functions/s6_scan.h"
#include "functions/s6_shown.h" // S6 1.3.31
#include "crypto/dmr_aes_hook.h" // S6 1.3.22
#include "crypto/dmr_aes.h"
#if defined(PLATFORM_MD9600) || defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#include "hardware/radioHardwareInterface.h"
#endif
#include "interfaces/gps.h"
#if defined(ENABLE_SPDR)
#include "functions/s6_spdr_channel.h"
#endif

#if defined(HAS_COLOURS)
#define NAME_BUFFER_LEN   25
#else
#define NAME_BUFFER_LEN   22
#endif

typedef struct
{
	uint16_t index;
	int32_t	 distance;
} channelDistance_t;

#if defined(PLATFORM_GD77S)
typedef enum
{
	GD77S_UIMODE_TG_OR_SQUELCH,
	GD77S_UIMODE_SCAN,
	GD77S_UIMODE_TS,
	GD77S_UIMODE_CC,
	GD77S_UIMODE_FILTER,
	GD77S_UIMODE_DTMF_CONTACTS,
	GD77S_UIMODE_ZONE,
	GD77S_UIMODE_POWER,
	GD77S_UIMODE_ECO,
	GD77S_UIMODE_MAX
} GD77S_UIMODES_t;

typedef struct
{
	bool             firstRun;
	GD77S_UIMODES_t  uiMode;
	bool             channelOutOfBounds;
	uint16_t         dtmfListSelected;
	int32_t          dtmfListCount;
} GD77SParameters_t;

static GD77SParameters_t GD77SParameters =
{
		.firstRun = true,
		.uiMode = GD77S_UIMODE_TG_OR_SQUELCH,
		.channelOutOfBounds = false,
		.dtmfListSelected = 0,
		.dtmfListCount = 0
};

static void buildSpeechUiModeForGD77S(GD77S_UIMODES_t uiMode);

static void checkAndUpdateSelectedChannelForGD77S(uint16_t chanNum, bool forceSpeech);
static void handleEventForGD77S(uiEvent_t *ev);
static uint16_t getCurrentChannelInCurrentZoneForGD77S(void);

#else // ! PLATFORM_GD77S

static void selectPrevNextZone(bool nextZone);
static void handleUpKey(uiEvent_t *ev);
static bool tytButtonsHandleKnob(uiEvent_t *ev, bool up);
static void tytButtonsRun(uint8_t function);
static bool s6TakeBackShownChannel(void); // S6 1.3.26
static void handleDownKey(uiEvent_t *ev);

#endif // PLATFORM_GD77S

static void handleEvent(uiEvent_t *ev);
static bool tytChannelPowerIsDirty; // S6 1.3.28: a power change not yet written to the channel (defined below)

static void updateQuickMenuScreen(bool isFirstRun);
static void handleQuickMenuEvent(uiEvent_t *ev);

static void scanning(void);
static bool s6CallHeardNow(void);
static void scanStart(bool longPressBeep);
static void scanStop(bool loadChannel);
static void updateTrxID(void);
static void initSortedChannels(void);

static char currentZoneName[SCREEN_LINE_BUFFER_SIZE];
static int directChannelNumber = 0;

static bool scobAlreadyTriggered = false;
static s6Scan_t s6Scan;              // S6 1.3.18 zone scan, see further down
static s6ScanOutput_t s6ScanOut;
static bool s6ScanOn = false;        // S6 1.3.19: the user's Scan On/Off. While on, the scan may be paused (a key, a menu, VFO mode)
static uint32_t s6ResumeAt;          // a paused scan looks again from then
static bool s6AfterTx = false;       // a transmission while paused: 5 s on the selected channel after it
static int16_t s6ShownNumber;               // channel in channelScreenChannelData
static uint32_t s6NameUntil = 0;     // the knob's new selected channel is shown over a call elsewhere until then
static bool s6SqlDirty = false;      // a squelch changed with Up / Down: written to its channel when the key is released
static int16_t s6SqlIndex = 0;
static bool s6SqlKeyHeld = false;
static bool quickmenuChannelFromVFOHandled = false; // Quickmenu new channel confirmation window
static const uint32_t ROAMING_DISTANCE_KM_ARRAY[] = { 5, 10, 20 };
static const uint32_t ROAMING_POSITION_SAMPLING_PERIOD = 5000U;

static menuStatus_t menuChannelExitStatus = MENU_STATUS_SUCCESS;
static menuStatus_t menuQuickChannelExitStatus = MENU_STATUS_SUCCESS;


static void checkChannelLocation(CodeplugChannel_t *channelData)
{
	if (settingsLocationIsValid() && codeplugChannelGetFlag(channelData, CHANNEL_FLAG_USE_LOCATION))
	{
		uint32_t tmp1 = channelData->locationLat2;
		tmp1 = (tmp1 << 8) + channelData->locationLat1;
		tmp1 = (tmp1 << 8) + channelData->locationLat0;

		if (tmp1 != 0)
		{
			uint32_t tmp2 = channelData->locationLon2;
			tmp2 = (tmp2 << 8) + channelData->locationLon1;
			tmp2 = (tmp2 << 8) + channelData->locationLon0;

			if (tmp2 != 0)
			{
				double lat = latLonFixed24ToDouble(tmp1);
				double lon = latLonFixed24ToDouble(tmp2);

				channelData->NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10 = distanceToLocation(lat, lon) * 10;
				return;
			}
		}
	}

	channelData->NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10 = -1;
}

static menuStatus_t uiChannelModeFirstRun(void)
{
#if ! defined(PLATFORM_GD77S)
		bool isLockMenu = (menuSystemGetPreviouslyPushedMenuNumber(true) == UI_LOCK_SCREEN);
		// We're coming back from the lock screen (hence no channel init is needed, at all).
		if (isLockMenu || lockscreenIsRearming)
		{
			if (isLockMenu)
			{
				menuSystemGetPreviouslyPushedMenuNumber(false); // Clear the previous lock screen trace
			}

			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			uiChannelModeUpdateScreen(0);

			return MENU_STATUS_SUCCESS;
		}

		// GD77S speech can be triggered in main(), so let it ends
#endif

		if (nonVolatileSettings.initialMenuNumber == UI_VFO_MODE)
		{
			channelGroupLeaveVfo(); // S6 1.5.2: the group chosen in the VFO is the VFO's only
		}
		settingsSet(nonVolatileSettings.initialMenuNumber, (uint8_t) UI_CHANNEL_MODE);// This menu.
		uiDataGlobal.Scan.refreshOnEveryStep = false;

		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;

		lastHeardClearLastID();
		uiDataGlobal.displayQSOStatePrev = QSO_DISPLAY_IDLE;
		currentChannelData = &channelScreenChannelData;// Need to set this as currentChannelData is used by functions called by loadChannelData()

		if (currentChannelData->rxFreq != 0U)
		{
			uiChannelModeLoadChannelData(true);
		}
		else
		{
			uiChannelInitializeCurrentZone();
#if defined(PLATFORM_RD5R) || defined(PLATFORM_MD9600)
			settingsSet(nonVolatileSettings.currentChannelIndexInZone, codeplugGetLastUsedChannelInCurrentZone());
#endif
			uiChannelModeLoadChannelData(false);
		}

		if ((uiDataGlobal.displayQSOState == QSO_DISPLAY_CALLER_DATA) && (trxGetMode() == RADIO_MODE_ANALOG))
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
		}

#if defined(PLATFORM_GD77S)
		trxSetPowerFromLevel(nonVolatileSettings.txPowerLevel);// ensure the power level is available for the Power announcement

		//Reset to first UiMode if the radio is in Analog mode and the current UiMode only applies to DMR
		if ((trxGetMode() == RADIO_MODE_ANALOG) &&
			((GD77SParameters.uiMode == GD77S_UIMODE_TS ) ||
			(GD77SParameters.uiMode == GD77S_UIMODE_CC ) ||
			(GD77SParameters.uiMode == GD77S_UIMODE_FILTER )))
		{
			GD77SParameters.uiMode = GD77S_UIMODE_TG_OR_SQUELCH;
		}

		// Ensure the correct channel is loaded, on the very first run
		if (GD77SParameters.firstRun)
		{
			if (voicePromptsIsPlaying() == false)
			{
				GD77SParameters.firstRun = false;
				checkAndUpdateSelectedChannelForGD77S(rotarySwitchGetPosition(), true);
			}


			GD77SParameters.dtmfListCount = codeplugDTMFContactsGetCount();
		}
#endif
		uiChannelModeUpdateScreen(0);

		if (uiDataGlobal.Scan.active == false)
		{
			uiDataGlobal.Scan.state = SCAN_STATE_SCANNING;
		}


		// Scan On Boot is enabled, but has to be run only once.
		// S6 1.3.19: the bit keeps the zone scan's On/Off across a power cycle; it starts
		// like a paused scan, at the next tick.
		if (settingsIsOptionBitSet(BIT_SCAN_ON_BOOT_ENABLED) && (scobAlreadyTriggered == false))
		{
			s6ScanOn = true;
			s6ResumeAt = ticksGetMillis();
		}

		// Disable ScOB for this session, and also prevent false triggering (like exiting the Options screen)
		scobAlreadyTriggered = true;

		return MENU_STATUS_SUCCESS; // Due to Orange Quick Menu
}


static void s6ScanScreenEnter(void);
static void s6ScanScreenLeave(void);
static void s6ScanScreenReentered(void);
static void s6ScanSelectedChanged(void);
static void s6ScanStopRadio(void);
static bool s6ScanActive(void);
static bool s6ScanKey(uiEvent_t *ev);
static void s6ScanResumeCheck(uiEvent_t *ev);
static void s6ScanTurnOff(void);
static void s6ScanWait(uint32_t ms);
static void s6CooldownUpdate(void);
static bool s6ChannelHasZoneSkip(int16_t ch); // S6 1.3.26; S6 1.3.30: also the scan's isSkipped
static void channelSquelchTrack(uiEvent_t *ev);
static bool channelStepSelected(bool up);
static void channelZoneStep(bool up);
static void channelSquelchStep(bool up);
static bool tytUpDownKeys(uiEvent_t *ev);

static menuStatus_t uiChannelModeScreen(uiEvent_t *ev, bool isFirstRun);

// S6 1.3.18: the screen's code runs with the shown channel's data, the scan's receiver work after it (see s6ScanApply())
menuStatus_t uiChannelMode(uiEvent_t *ev, bool isFirstRun)
{
	menuStatus_t status;

	s6ScanScreenEnter();
	status = uiChannelModeScreen(ev, isFirstRun);
	if (isFirstRun)
	{
		s6ScanScreenReentered();
	}
	channelSquelchTrack(ev); // S6 1.3.19: with the shown channel's data, as the keys changed it
	s6ScanScreenLeave();

	if (isFirstRun == false)
	{
		s6ScanResumeCheck(ev); // S6 1.3.19: a paused scan goes on 2 s after the last key
		if (s6ScanActive())
		{
			scanning();
		}
		s6CooldownUpdate(); // S6 1.3.21: the P1 cooldown bar
	}

	return status;
}

static menuStatus_t uiChannelModeScreen(uiEvent_t *ev, bool isFirstRun)
{
	static uint32_t m = 0;

	if (isFirstRun)
	{
		tytButtonsLoad(); // TYT project: the button table of the codeplug
		return uiChannelModeFirstRun();
	}
	else
	{
		menuChannelExitStatus = MENU_STATUS_SUCCESS;

#if defined(PLATFORM_GD77S)
		uiChannelModeHeartBeatActivityForGD77S(ev);
#endif


		uiUtilitySpdrCallScreenCheck(); // S6 1.3.40 (M18): the CALL card follows the SPDR call, outside every gate below
		uiUtilityKeyIconCheck(); // S6 1.3.42: the confirmed key icon

		if (ev->events == NO_EVENT)
		{
			bool updateLHDisplay = ((nonVolatileSettings.lastTalkerOnScreenTimer > 0U) &&
					(uiDataGlobal.lastHeardCount > 0) &&
					(uiDataGlobal.Scan.active == false) &&
					ticksTimerIsEnabled(&uiDataGlobal.DMRLastTalkerOnScreen.timer) &&
					ticksTimerHasExpired(&uiDataGlobal.DMRLastTalkerOnScreen.timer) &&
					((audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) == 0));

#if defined(PLATFORM_GD77S)
			// Just ensure rotary's selected channel is matching the already loaded one
			// as rotary selector could be turned while the GD is OFF, or in hotspot mode.
			if ((uiDataGlobal.Scan.active == false) && ((rotarySwitchGetPosition() != getCurrentChannelInCurrentZoneForGD77S()) || GD77SParameters.firstRun))
			{
				if (voicePromptsIsPlaying() == false)
				{
					checkAndUpdateSelectedChannelForGD77S(rotarySwitchGetPosition(), GD77SParameters.firstRun);

					// Opening channel number announce has not took place yet, probably because it was telling
					// parameter like new hotspot mode selection.
					if (GD77SParameters.firstRun)
					{
						GD77SParameters.firstRun = false;
					}
				}
			}
#endif

			// is there an incoming DMR signal
			if ((uiDataGlobal.displayQSOState != QSO_DISPLAY_IDLE) || updateLHDisplay)
			{
				if (updateLHDisplay)
				{
					uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				}

				uiChannelModeUpdateScreen(0);
			}
			else
			{
				if ((ev->time - m) > RSSI_UPDATE_COUNTER_RELOAD)
				{
					if (rxPowerSavingIsRxOn())
					{
						bool telemetryUpdated = false;

#if defined(HAS_TELEMETRY)
						if (uiUtilityHomeScreenIsActive())
						{
							// Redesigned main screen: S-meter, values and signal strength history, there is no bar graph in its header
							if (uiUtilityDrawTelemetryRx(HOME_Y_POS_TELEMETRY, HOME_Y_POS_HISTORY, HOME_HISTORY_HEIGHT))
							{
								displayRenderRows(TELEMETRY_RX_FIRST_ROW(HOME_Y_POS_TELEMETRY), DISPLAY_NUMBER_OF_ROWS);
							}
							else if (uiNotificationIsVisible())
							{
								displayRender();
							}
						}
						else
#endif
						{
						if (uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state == SCAN_STATE_PAUSED))
						{
#if defined(PLATFORM_RD5R)
							displayClearRows(0, 1, false);
#else
							displayClearRows(0, 2, false);
#endif
							uiUtilityRenderHeader(((ev->buttons & BUTTON_SK1) == BUTTON_SK1));
						}
						else
						{
							uiUtilityDrawRSSIBarGraph();
						}

#if defined(HAS_TELEMETRY)
						telemetryUpdated = uiUtilityDrawTelemetryRx(TELEMETRY_Y_POS_RX_CHANNEL, TELEMETRY_HISTORY_Y_POS_CHANNEL, TELEMETRY_HISTORY_HEIGHT_CHANNEL);
#endif

						if (uiNotificationIsVisible())
						{
							displayRender();
						}
						else
						{
							// Only render the second row which contains the bar graph, if we're not scanning,
							// as there is no need to redraw the rest of the screen
							displayRenderRows(((uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state == SCAN_STATE_PAUSED)) ? 0 : 1), 2);
#if defined(HAS_TELEMETRY)
							if (telemetryUpdated)
							{
								displayRenderRows(TELEMETRY_HISTORY_FIRST_ROW(TELEMETRY_HISTORY_Y_POS_CHANNEL), TELEMETRY_HISTORY_LAST_ROW(TELEMETRY_HISTORY_Y_POS_CHANNEL, TELEMETRY_HISTORY_HEIGHT_CHANNEL));
								displayRenderRows(TELEMETRY_RX_FIRST_ROW(TELEMETRY_Y_POS_RX_CHANNEL), TELEMETRY_RX_LAST_ROW(TELEMETRY_Y_POS_RX_CHANNEL));
							}
#else
							UNUSED_PARAMETER(telemetryUpdated);
#endif
						}
						}
					}
					m = ev->time;
				}
			}
#if ! (defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017))
			if (uiDataGlobal.Scan.active)
			{
				scanning();
			}
#endif

			if ((uiDataGlobal.Scan.active == false) &&
					settingsLocationIsValid() &&
					(settingsIsOptionBitSet(BIT_DISPLAY_CHANNEL_DISTANCE) || (nonVolatileSettings.roaming != ROAMING_OFF))
#if defined(HAS_GPS)
					&& ((SETTINGS_GPS_MODE_GET(nonVolatileSettings) <= GPS_MODE_OFF) ||
							((SETTINGS_GPS_MODE_GET(nonVolatileSettings) >= GPS_MODE_ON) && ((gpsData.Status & (GPS_STATUS_HAS_FIX | GPS_STATUS_POSITION_UPDATED)) != 0)))
#endif
			)
			{
				uint32_t m = ticksGetMillis();

				if ((m - uiDataGlobal.lastDistanceMillis) > ROAMING_POSITION_SAMPLING_PERIOD)
				{
					bool newChannelLoaded = false;

					uiDataGlobal.lastDistanceMillis = m;
#if defined(HAS_GPS)
					gpsData.Status &= ~GPS_STATUS_POSITION_UPDATED; // Clear GPS position updated flag.
#endif

					if ((nonVolatileSettings.roaming >= ROAMING_5KM) &&
							(CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) == false))
					{
						double lat1 = settingsLocationGetLatitude();
						double lon1 = settingsLocationGetLongitude();
						double d = distanceBetweenTwoCoords(lat1, lon1, uiDataGlobal.lastDistanceSortLocationLat, uiDataGlobal.lastDistanceSortLocationLon, true);

						if (d >= (double)ROAMING_DISTANCE_KM_ARRAY[nonVolatileSettings.roaming - ROAMING_5KM])
						{
							codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, 0);

							uint16_t currentChannel = currentZone.channels[0];

							initSortedChannels();

							if (currentChannel != currentZone.channels[0])
							{
								newChannelLoaded = true;
								uiChannelModeLoadChannelData(false);
								displayLightTrigger(true);
								soundSetMelody(MELODY_ACK_BEEP);
							}
						}
					}

					if (newChannelLoaded ||
							(uiDataGlobal.displayQSOStatePrev == QSO_DISPLAY_IDLE) || (uiDataGlobal.displayQSOStatePrev == QSO_DISPLAY_DEFAULT_SCREEN))
					{
						checkChannelLocation(currentChannelData);

						if (newChannelLoaded || (uiDataGlobal.lastDistanceDisplayed != currentChannelData->NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10))
						{
							uiDataGlobal.lastDistanceDisplayed = currentChannelData->NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10;
							uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
							uiChannelModeUpdateScreen(0);
						}
					}
				}
			}
		}
		else
		{
			if (ev->hasEvent)
			{
				handleEvent(ev);
			}
		}


#if defined(PLATFORM_GD77S)
		dtmfSequenceTick(false);
#endif
	}
	return menuChannelExitStatus;
}

void uiChannelModeLoadChannelData(bool useChannelDataInMemory)
{
	int previousSelectedChannelNumber = uiDataGlobal.currentSelectedChannelNumber;

	if (useChannelDataInMemory == false)
	{
		monitorModeEnd(); // S6 1.5.2: what it changed goes back to the channel that it began on
	}

	// S6 1.3.28: a power change not yet written (SK2 still held) goes to the channel it was made on, before another loads
	if (tytChannelPowerIsDirty)
	{
		tytChannelPowerSave();
	}

	uiDataGlobal.currentSelectedChannelNumber = codeplugGetLastUsedChannelNumberInCurrentZone();
	// S6 1.5.2: the channel calls its own Contact; only a private call accepted on it stays (functions/s6_channel_group.h)
	channelGroupLoad(uiDataGlobal.currentSelectedChannelNumber);

	if (!useChannelDataInMemory)
	{
		if (currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone > 0)
		{
			codeplugChannelGetDataForIndex(uiDataGlobal.currentSelectedChannelNumber, &channelScreenChannelData);
		}
		else
		{
			char buffer[SCREEN_LINE_BUFFER_SIZE];

			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "! %.*s !", 12, currentLanguage->zone_empty); // Limits the language string to 12 characters.

			codeplugUtilConvertStringToBuf(buffer, (char *)&channelScreenChannelData.name, 16);
			channelScreenChannelData.chMode = RADIO_MODE_ANALOG;
			channelScreenChannelData.txFreq = channelScreenChannelData.rxFreq = 14400000;
			channelScreenChannelData.txTone = channelScreenChannelData.rxTone = CODEPLUG_CSS_TONE_NONE;
			channelScreenChannelData.flag4 = CODEPLUG_CHANNEL_FLAG4_RX_ONLY;
			channelScreenChannelData.sql = 10U;
			channelScreenChannelData.NOT_IN_CODEPLUG_flag = 0x00;
			channelScreenChannelData.NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10 = -1;
		}
	}

	HRC6000ClearActiveDMRID();

#if defined(PLATFORM_MD9600)
	// This could happen if a MK22 codeplug contains out of band channel(s) (like 220MHz) on an PLATFORM_MD9600.
	if ((trxGetBandFromFrequency(currentChannelData->rxFreq) == FREQUENCY_OUT_OF_BAND) || (trxGetBandFromFrequency(currentChannelData->txFreq) == FREQUENCY_OUT_OF_BAND))
	{
		// Flag it as out of band channel
		if (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_OUT_OF_BAND) == 0)
		{
			codeplugChannelSetFlag(currentChannelData, CHANNEL_FLAG_OUT_OF_BAND, 1);
		}

		trxSetFrequency(OUT_OF_BAND_FALLBACK_FREQUENCY, OUT_OF_BAND_FALLBACK_FREQUENCY, (((currentChannelData->chMode == RADIO_MODE_DIGITAL) && (uiDataGlobal.reverseRepeaterChannel || codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_FORCE_DMO))) ? DMR_MODE_DMO : DMR_MODE_AUTO));
	}
	else
#endif
	{
		// S6 1.3.27: Talkaround is the channel's own, saved in it (flag4 bit 3)
		uiDataGlobal.talkaround = ((codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_TALKAROUND) != 0) &&
				(currentChannelData->txFreq != currentChannelData->rxFreq) && (uiDataGlobal.reverseRepeaterChannel == false));

		uint32_t rxFreq = (uiDataGlobal.reverseRepeaterChannel ? currentChannelData->txFreq : currentChannelData->rxFreq);
		uint32_t txFreq = (uiDataGlobal.talkaround ? rxFreq : (uiDataGlobal.reverseRepeaterChannel ? currentChannelData->rxFreq : currentChannelData->txFreq));

#if defined(PLATFORM_MD9600)
		// Was flagged as out of band channel, it was probably edited and now it's fine, clear the flag
		if (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_OUT_OF_BAND) != 0)
		{
			codeplugChannelSetFlag(currentChannelData, CHANNEL_FLAG_OUT_OF_BAND, 0);
		}
#endif

		// If reverseRepeater mode is enabled (and mode is DIGITAL), force to DMR Active mode.
		trxSetFrequency(rxFreq, txFreq, (((currentChannelData->chMode == RADIO_MODE_DIGITAL) && (uiDataGlobal.reverseRepeaterChannel || codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_FORCE_DMO))) ? DMR_MODE_DMO : DMR_MODE_AUTO));
	}

	trxSetModeAndBandwidth(currentChannelData->chMode, (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K) != 0));

	if (currentChannelData->chMode == RADIO_MODE_ANALOG)
	{
		trxSetRxCSS(RADIO_DEVICE_PRIMARY, currentChannelData->rxTone);
	}
	else
	{
		// S6 1.3.52: the radio's Radio ID (codeplug 0x00E8) is the only
		// ID it transmits, on every digital channel and VFO
		trxDMRID = uiDataGlobal.userDMRId;

		// Set CC when:
		//  - scanning
		//  - CC Filter is ON
		//  - CC Filter is OFF but not held anymore or loading a new channel (this avoids restoring Channel's CC when releasing the PTT key, or getting out of menus)
		if (uiDataGlobal.Scan.active ||
				((nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN) ||
						(((nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN) == 0) &&
								((HRC6000CCIsHeld() == false) || (previousSelectedChannelNumber != uiDataGlobal.currentSelectedChannelNumber)))))
		{
			trxSetDMRColourCode(currentChannelData->txColor);
			HRC6000ClearColorCodeSynchronisation();
		}

		if (currentChannelData->rxGroupList != lastLoadedRxGroup)
		{
			if (codeplugRxGroupGetDataForIndex(currentChannelData->rxGroupList, &currentRxGroupData))
			{
				lastLoadedRxGroup = currentChannelData->rxGroupList;
			}
			else
			{
				lastLoadedRxGroup = -1;// RxGroup Contacts are not valid
			}
		}

		// S6 1.5.2: PTT calls the channel's Contact; the RX Group List only decides what is heard
		codeplugContactGetDataForIndex(currentChannelData->contact, &currentContactData);

		trxUpdateTsForCurrentChannelWithSpecifiedContact(&currentContactData);

		if (nonVolatileSettings.overrideTG == 0)
		{
			trxTalkGroupOrPcId = codeplugContactGetPackedId(&currentContactData);
		}
		else
		{
			trxTalkGroupOrPcId = nonVolatileSettings.overrideTG;
		}
	}

	menuSystemGetPreviouslyPushedMenuNumber(false); // S6 1.3.24: its value went with the voice prompts, the call stays (it empties that place of the menu stack)
#if defined(PLATFORM_GD77S)
	// Force GD77S to always use the Master power level
	currentChannelData->libreDMR_Power = 0x00;
#endif

	if (uiDataGlobal.Scan.active == false)
	{
		checkChannelLocation(currentChannelData);
	}
}

void uiChannelModeUpdateScreen(int txTimeSecs)
{
	char nameBuf[NAME_BUFFER_LEN];

	// S6 1.5.2 (spec 11.3): the knob's channel shows for 2 s during a call on another one: that caller is not on this card. It
	// comes back with the channel of the call
	if ((s6NameUntil != 0) && uiChannelModeScanShowsOther() && (s6ShownNumber == s6Scan.selected) &&
			((uiDataGlobal.displayQSOState == QSO_DISPLAY_CALLER_DATA) || (uiDataGlobal.displayQSOState == QSO_DISPLAY_CALLER_DATA_UPDATE)))
	{
		if (uiDataGlobal.isDisplayingQSOData == false)
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_IDLE;
			return;
		}
		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	}

	// Only render the header, then wait for the next run
	// Otherwise the screen could remain blank if TG and PC are == 0
	// since uiDataGlobal.displayQSOState won't be set to QSO_DISPLAY_IDLE
	if ((trxGetMode() == RADIO_MODE_DIGITAL) && (HRC6000GetReceivedTgOrPcId() == 0) &&
			((uiDataGlobal.displayQSOState == QSO_DISPLAY_CALLER_DATA) || (uiDataGlobal.displayQSOState == QSO_DISPLAY_CALLER_DATA_UPDATE)))
	{
		uiUtilityRedrawHeaderOnly(false);
		return;
	}

	// The main screen (S6 1.3.25: the classic drawing is gone)
	{
		switch(uiDataGlobal.displayQSOState)
		{
			case QSO_DISPLAY_DEFAULT_SCREEN:
				lastHeardClearLastID();
				uiDataGlobal.displayQSOStatePrev = QSO_DISPLAY_DEFAULT_SCREEN;
				uiDataGlobal.isDisplayingQSOData = false;
				uiDataGlobal.receivedPcId = 0x00;

				// The last talker is not alternatively displayed with the contact on this screen
				if (ticksTimerIsEnabled(&uiDataGlobal.DMRLastTalkerOnScreen.timer))
				{
					ticksTimerReset(&uiDataGlobal.DMRLastTalkerOnScreen.timer);
					uiDataGlobal.DMRLastTalkerOnScreen.visible = false;
				}

				if (directChannelNumber > 0)
				{
					snprintfCut(nameBuf, NAME_BUFFER_LEN, "%s %d", currentLanguage->gotoChannel, directChannelNumber);
				}
				else if (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
				{
					snprintf(nameBuf, NAME_BUFFER_LEN, "%.16s %d", currentLanguage->all_channels, codeplugGetLastUsedChannelInCurrentZone());
				}
				else
				{
					snprintfCut(nameBuf, NAME_BUFFER_LEN, "%.16s %d/%d", currentZoneName, (codeplugGetLastUsedChannelInCurrentZone() + 1), currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone);
				}

				uiUtilityHomeScreenDraw(txTimeSecs, false, nameBuf);
				displayRender();
				break;

			case QSO_DISPLAY_CALLER_DATA:
			case QSO_DISPLAY_CALLER_DATA_UPDATE:
				uiDataGlobal.displayQSOStatePrev = QSO_DISPLAY_CALLER_DATA;
				uiDataGlobal.isDisplayingQSOData = true;
				uiUtilityHomeScreenDraw(txTimeSecs, true, NULL);
				displayRender();
				break;

			case QSO_DISPLAY_IDLE:
				break;
		}

	}

	uiDataGlobal.displayQSOState = QSO_DISPLAY_IDLE;
}

static void handleEvent(uiEvent_t *ev)
{
#if defined(PLATFORM_GD77S)
	handleEventForGD77S(ev);
	return;
#else


	// S6 1.5.2 (spec 4.3): a key while Monitor is held ends Monitor, with or without a scan: first, while the channel that it
	// began on is still the one loaded
	if (monitorModeData.isEnabled && (ev->events & KEY_EVENT) && handleMonitorMode(ev))
	{
		return;
	}

	// S6 1.3.19: keys while the scan is on. Only its On/Off turns it off. The knob, * on a channel
	// the scan stopped on and a Long Press of Up / Down with Squelch Up/Down are the scan's; any other key pauses it
	// (the receiver and the screen back on the selected channel) and does its normal job: the scan goes on 2 s after
	// the last key, or when the channel screen is back after a menu.
	if (ev->events & KEY_EVENT)
	{
		if (uiDataGlobal.Scan.active)
		{
			if (s6ScanKey(ev))
			{
				return;
			}
		}
		else if (s6ScanOn)
		{
			s6ScanWait(S6_SCAN_USER_PAUSE_MS);
		}
	}

	if (ev->events & FUNCTION_EVENT)
	{
		if (ev->function == FUNC_START_SCANNING)
		{
			directChannelNumber = 0;
			if (s6ScanOn == false)
			{
				scanStart(false);
			}
			return;
		}
		else if (ev->function == FUNC_REDRAW)
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			uiChannelModeUpdateScreen(0);
			return;
		}
	}

	if (handleMonitorMode(ev))
	{
		return;
	}

	if (tytButtonsHandleSideButtons(ev, NULL)) // TYT project: programmable Short Press / Long Press
	{
		return;
	}

	if (ev->events & KEY_EVENT)
	{
#if defined(PLATFORM_MD9600)
		if (KEYCHECK_LONGDOWN(ev->keys, KEY_GREEN))
		{
			if (uiDataGlobal.Scan.active)
			{
				uiChannelModeStopScanning();
			}

			// S6 1.3.42: the Quick Menu is gone (refused since 1.3.17)

			// Trick to beep (AudioAssist), since ORANGE button doesn't produce any beep event
			ev->keys.event |= KEY_MOD_UP;
			ev->keys.key = 127;
			menuChannelExitStatus |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
			// End Trick
			return;
		}
		else
#endif
		if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
		{
			if (directChannelNumber > 0)
			{
				if(CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
				{
					// All Channels virtual zone
					if (codeplugAllChannelsIndexIsInUse(directChannelNumber))
					{
						codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, directChannelNumber);
						uiChannelModeLoadChannelData(false);

					}
					else
					{
						keyToneInstead(MELODY_ERROR_BEEP);
					}
				}
				else
				{
					if ((directChannelNumber - 1) < currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone)
					{
						codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, (directChannelNumber - 1));
						uiChannelModeLoadChannelData(false);
					}
					else
					{
						keyToneInstead(MELODY_ERROR_BEEP);
					}

				}
				directChannelNumber = 0;
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				uiChannelModeUpdateScreen(0);
			}
			else if (BUTTONCHECK_DOWN(ev, BUTTON_SK1) || BUTTONCHECK_DOWN(ev, BUTTON_SK2))
			{
				keyPressDoesNothing(ev); // S6 1.5.2: neither has a function with Green
			}
			else
			{
				menuSystemPushNewMenu(MENU_MAIN_MENU);
			}
			return;
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_HASH))
		{
			menuChannelExitStatus |= MENU_STATUS_ERROR; // S6 1.5.2: no group is chosen on a programmed channel, with SK2 held neither
			return;
		}
		else if (KEYCHECK_LONGDOWN(ev->keys, KEY_RED) && (KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_RED) == false) && BUTTONCHECK_DOWN(ev, BUTTON_SK1))
		{
			uiChannelModeOrVFOModeThemeDaytimeChange(false, true);
			return;
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
		{
			if (BUTTONCHECK_DOWN(ev, BUTTON_SK1))
			{
				uiChannelModeOrVFOModeThemeDaytimeChange(true, true);
				return;
			}
			else if (BUTTONCHECK_DOWN(ev, BUTTON_SK2) && (nonVolatileSettings.overrideTG != 0))
			{
				// S6 1.5.2: the accepted private call ends: the channel's Contact and time slot
				channelGroupLoad(0);
				updateTrxID();
				trxSetDMRTimeSlot(trxGetDMRTimeSlot(), true);
				uiDataGlobal.displayQSOState= QSO_DISPLAY_DEFAULT_SCREEN;// Force redraw
				uiChannelModeUpdateScreen(0);
				return;// The event has been handled
			}

			if(directChannelNumber > 0)
			{

				directChannelNumber = 0;
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				uiChannelModeUpdateScreen(0);
			}
			else
			{
				// S6 1.3.17: the VFO is opened from the menu (Radio > VFO), not with this key
				keyPressDoesNothing(ev);
				return;
			}
		}
#if defined(PLATFORM_DM1801) || defined(PLATFORM_RD5R)
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_VFO_MR) && false) // S6 1.3.17: the VFO is opened from the menu
		{
			directChannelNumber = 0;
			menuSystemSetCurrentMenu(UI_VFO_MODE);
			return;
		}
#endif
#if defined(PLATFORM_RD5R)
		else if (KEYCHECK_LONGDOWN(ev->keys, KEY_VFO_MR) && (BUTTONCHECK_DOWN(ev, BUTTON_SK1) == 0))
		{
			if (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) // S6 1.3.24: SK2 held did a voice prompt
			{
				// S6 1.3.42: the Quick Menu is gone (refused since 1.3.17)

				// Trick to beep (AudioAssist), since ORANGE button doesn't produce any beep event
				ev->keys.event |= KEY_MOD_UP;
				ev->keys.key = 127;
				menuChannelExitStatus |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
				// End Trick
			}

			return;
		}
#endif
#if defined(PLATFORM_MDUV380)
		else if (((ev->keys.key == KEY_FRONT_UP) || (ev->keys.key == KEY_FRONT_DOWN)) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) &&
				tytUpDownKeys(ev)) // S6 1.3.19: the programmable Up / Down keys
		{
			return;
		}
#endif
		else if (KEYCHECK_LONGDOWN(ev->keys, KEY_INCREASE) // set as KEY_RIGHT on some platforms
#if defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380)
				&& BUTTONCHECK_DOWN(ev, BUTTON_SK2)
#endif
		)
		{
			// Long press allows the 5W+ power setting to be selected immediately
#if defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380)
			if (increasePowerLevel(true))
			{
				uiUtilityRedrawHeaderOnly(false);
				tytChannelPowerIsDirty = true; // S6 1.3.28: saved once, when SK2 is released (tytButtonsHandleSideButtons), not per press
			}
#else
			if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
			{
				if (increasePowerLevel(true))
				{
					uiUtilityRedrawHeaderOnly(false);
				}
			}
#endif
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_INCREASE)) // set as KEY_RIGHT on some platforms
		{
			// SK2 + Up: TX power (without SK2: tytUpDownKeys())
			if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
			{
				if (increasePowerLevel(false))
				{
					uiUtilityRedrawHeaderOnly(false);
					tytChannelPowerIsDirty = true; // S6 1.3.28: saved once, when SK2 is released (tytButtonsHandleSideButtons), not per press
				}
			}
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_DECREASE) || (KEYCHECK_LONGDOWN(ev->keys, KEY_DECREASE) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))) // S6 1.5.2: a held key steps once too, as Up
		{
			if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
			{
				if (decreasePowerLevel())
				{
					uiUtilityRedrawHeaderOnly(false);
					tytChannelPowerIsDirty = true; // S6 1.3.28: saved once, when SK2 is released (tytButtonsHandleSideButtons), not per press
				}

				if (trxGetPowerLevel() == 0)
				{
					menuChannelExitStatus |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
				}
			}
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_STAR) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) && s6TakeBackShownChannel())
		{
			// S6 1.3.26: * on a channel which shows SKIP takes it back into the scan
			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			uiChannelModeUpdateScreen(0);
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_STAR))
		{
			if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
			{
				// S6 1.3.54 (a channel's type is fixed, set in the CPS): SK2 + * no longer toggles FM / DMR.
				// It flipped the mode in memory only, and on an SPDR channel it left the SPDR mark on an FM channel.
				menuChannelExitStatus |= MENU_STATUS_ERROR;
			}
			else
			{
				if (trxGetMode() == RADIO_MODE_DIGITAL)
				{
					// Toggle timeslot
					trxSetDMRTimeSlot(1 - trxGetDMRTimeSlot(), true);
					tsSetManualOverride(CHANNEL_CHANNEL, (trxGetDMRTimeSlot() + 1));

					if ((nonVolatileSettings.overrideTG == 0) && (currentContactData.reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00)
					{
						tsSetContactHasBeenOverriden(CHANNEL_CHANNEL, true);
					}

					audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
					lastHeardClearLastID();
					uiDataGlobal.displayQSOState = uiDataGlobal.displayQSOStatePrev;
					uiChannelModeUpdateScreen(0);

					if (trxGetDMRTimeSlot() == 0)
					{
						menuChannelExitStatus |= MENU_STATUS_FORCE_FIRST;
					}
				}
				else
				{
					uint8_t bw25k = codeplugChannelSetFlag(currentChannelData, CHANNEL_FLAG_BW_25K, !(codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K)));

					nextKeyBeepMelody = (int16_t *)(bw25k ? MELODY_KEY_BEEP_FIRST_ITEM : MELODY_BEEP_LOW_SHORT); // S6 1.5.2: spec 5, Switched on / off
					trxSetModeAndBandwidth(RADIO_MODE_ANALOG, (bw25k != 0));
					headerRowIsDirty = true;
					uiDataGlobal.displayQSOState = uiDataGlobal.displayQSOStatePrev;
					uiChannelModeUpdateScreen(0);
				}
			}
		}
		else if ((KEYCHECK_LONGDOWN(ev->keys, KEY_STAR) || KEYCHECK_LONGDOWN(ev->keys, KEY_HASH)) &&
				(BUTTONCHECK_DOWN(ev, BUTTON_SK1) == 0) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0))
		{
			// TYT project: the Long Press of * and of # is programmable (the standard: * Keypad Lock, # Unassigned).
			// The older jobs of these presses (override reset, Reverse, spectrum) are gone.
			if ((ev->keys.event & KEY_MOD_PRESS) == 0) // once for a press
			{
				tytButtonsRun(tytButtonsGet((ev->keys.key == KEY_STAR) ? TYT_BTN_STAR_LONG : TYT_BTN_HASH_LONG));
			}
			return;
		}
		else if (false && KEYCHECK_LONGDOWN(ev->keys, KEY_HASH) && (KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_HASH) == false)) // TYT project: Reverse is gone
		{
			uiDataGlobal.talkaround = false; // Talkaround and reverseRepeater are mutually exclusive.
			uiDataGlobal.reverseRepeaterChannel = !uiDataGlobal.reverseRepeaterChannel;

			uint32_t rxFreq = (uiDataGlobal.reverseRepeaterChannel ? currentChannelData->txFreq : currentChannelData->rxFreq);
			uint32_t txFreq = (uiDataGlobal.reverseRepeaterChannel ? currentChannelData->rxFreq : currentChannelData->txFreq);

			// If reverseRepeater mode is enabled (and mode is DIGITAL), force to DMR Active mode.
			trxSetFrequency(rxFreq, txFreq, (((currentChannelData->chMode == RADIO_MODE_DIGITAL) && (uiDataGlobal.reverseRepeaterChannel || codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_FORCE_DMO))) ? DMR_MODE_DMO : DMR_MODE_AUTO));

			// Play a special beep when Reverse Repeater is enabled or disabled.
			soundSetMelody((uiDataGlobal.reverseRepeaterChannel ? MELODY_KEY_BEEP_FIRST_ITEM : MELODY_BEEP_LOW_SHORT));
			nextKeyBeepMelody = NULL;
			ev->keys.event &= ~(KEY_MOD_LONG | KEY_MOD_DOWN | KEY_MOD_PRESS | KEY_MOD_UP);
			ev->keys.key = 0;

			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			uiChannelModeUpdateScreen(0);
			return;
		}
		else if (
#if defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_DECREMENT)
#if defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				|| KEYCHECK_SHORTUP(ev->keys, KEY_FRONT_DOWN)
#endif
#else
				(KEYCHECK_SHORTUP(ev->keys, KEY_DOWN) || KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_DOWN))
#endif
		)
		{
			if (tytButtonsHandleKnob(ev, false)) // TYT project
			{
				return;
			}
			uiDataGlobal.talkaround = false;
			handleDownKey(ev);
			return;
		}
		else if (
#if defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_INCREMENT)
#if defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				|| KEYCHECK_SHORTUP(ev->keys, KEY_FRONT_UP)
#endif
#else
				(KEYCHECK_SHORTUP(ev->keys, KEY_UP) || KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_UP))
#endif
		)
		{
			if (tytButtonsHandleKnob(ev, true)) // TYT project
			{
				return;
			}
			uiDataGlobal.talkaround = false;
			handleUpKey(ev);
			return;
		}
		else if (KEYCHECK_LONGDOWN(ev->keys,
#if defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				KEY_FRONT_UP
#else
				KEY_UP
#endif
				) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) && false) // S6 1.3.19: the scan is on SK1 Short Press now (tytUpDownKeys())
		{
			if (uiDataGlobal.Scan.active == false)
			{
				scanStart(true);
#if defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				return;
#endif
			}
		}
		else if (false && KEYCHECK_LONGDOWN(ev->keys, KEY_8) && (KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_8) == false)) // TYT project: bearing to the channel is gone
		{
			// Clear entered numbers
			if (directChannelNumber != 0)
			{
				directChannelNumber = 0;
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				uiChannelModeUpdateScreen(0);
			}

			if (currentChannelData->NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10 != -1)
			{
				uint32_t chanLat = ((currentChannelData->locationLat2 << 16) | (currentChannelData->locationLat1 << 8) | currentChannelData->locationLat0);
				uint32_t chanLon = ((currentChannelData->locationLon2 << 16) | (currentChannelData->locationLon1 << 8) | currentChannelData->locationLon0);
				double myLat = settingsLocationGetLatitude();
				double myLon = settingsLocationGetLongitude();
				double repLat = latLonFixed24ToDouble(chanLat);
				double repLon = latLonFixed24ToDouble(chanLon);
				double bearing = courseTo(myLat, myLon, repLat, repLon);
				uiNotificationBearingInfo_t bearingNotifData = { .bearing = bearing, .distanceX10 = currentChannelData->NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10 };

				uiNotificationBearingShow(&bearingNotifData, 2000U, true);
			}
		}
		else
		{
			// S6 1.5.2 (spec 5.1 no. 8a): a digit shows when it goes down; a number past the end is refused when it is let go
			bool isDigit = ((ev->keys.key >= '0') && (ev->keys.key <= '9'));
			int lastNumber = (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) ? CODEPLUG_CONTACTS_MAX : currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone);

			if ((isDigit == false) || BUTTONCHECK_DOWN(ev, BUTTON_SK1) || BUTTONCHECK_DOWN(ev, BUTTON_SK2))
			{
				keyPressDoesNothing(ev); // an empty Quick Key too
			}
			else if (KEYCHECK_PRESS_NUMBER(ev->keys))
			{
				directChannelNumber = (directChannelNumber * 10) + (ev->keys.key - '0');
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				uiChannelModeUpdateScreen(0);
			}
			else if ((ev->keys.event & KEY_MOD_UP) && (directChannelNumber > lastNumber))
			{
				directChannelNumber = 0;
				keyToneInstead(MELODY_ERROR_BEEP);
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				uiChannelModeUpdateScreen(0);
			}
		}
	}
#endif // ! PLATFORM_GD77S
}

#if ! defined(PLATFORM_GD77S)
static void selectPrevNextZone(bool nextZone)
{
	channelGroupLoad(0); // S6 1.5.2: an accepted private call ends, also when the next zone is on the same channel
	// TYT project: the special 'All Channels' zone (the last one) is not offered, unless the codeplug has no zone at all
	int numZones = ((codeplugZonesGetCount() > 1) ? (codeplugZonesGetCount() - 1) : 1);

	if (nonVolatileSettings.currentZone >= numZones)
	{
		settingsSet(nonVolatileSettings.currentZone, (int16_t)(nextZone ? (numZones - 1) : 0)); // leaving 'All Channels'
	}

	if (nextZone)
	{
		settingsIncrement(nonVolatileSettings.currentZone, 1);

		if (nonVolatileSettings.currentZone >= numZones)
		{
			settingsSet(nonVolatileSettings.currentZone, 0);
		}
	}
	else
	{
		if (nonVolatileSettings.currentZone == 0)
		{
			settingsSet(nonVolatileSettings.currentZone, (int16_t) (numZones - 1));
		}
		else
		{
			settingsDecrement(nonVolatileSettings.currentZone, 1);
		}
	}

	currentChannelData->rxFreq = 0U; // Flag to the Channel screen that the channel data is now invalid and needs to be reloaded
}

// ---------------------------------------------------------------------------------------------
// TYT project: programmable buttons (the table is read in uiUtilities.c, the CPS writes it)
// ---------------------------------------------------------------------------------------------
static bool tytChannelPowerIsDirty = false;

// The channel's power was changed on the radio: write it to the channel in the codeplug, so that it stays.
// Only the power of the stored channel is changed. S6 1.3.23: every channel has its own power.
void tytChannelPowerSave(void)
{
	int index = uiDataGlobal.currentSelectedChannelNumber;

	tytChannelPowerIsDirty = false;

	if ((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && (index > 0) && (index != CH_DETAILS_VFO_CHANNEL) &&
			(currentChannelData->rxFreq != 0U))
	{
		CodeplugChannel_t stored;

		codeplugChannelGetDataForIndex(index, &stored);

		if ((stored.rxFreq == currentChannelData->rxFreq) && (stored.libreDMR_Power != currentChannelData->libreDMR_Power))
		{
			stored.libreDMR_Power = currentChannelData->libreDMR_Power;
			(void)codeplugChannelSaveDataForIndex(index, &stored); // converts 'stored' to the codeplug form
		}
	}
}

static int16_t s6CacheNumber; // the scan's cached channel (defined with the scan, below)

// S6 1.3.27: Talkaround is saved in the channel (flag4 bit 3), from the press function and the
// quick menu as from Channel Setup. Only the flag of the stored channel is changed.
static void s6TalkaroundSave(void)
{
	int index = uiDataGlobal.currentSelectedChannelNumber;

	codeplugChannelSetFlag(currentChannelData, CHANNEL_FLAG_TALKAROUND, (uiDataGlobal.talkaround ? 1 : 0));

	if ((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && (index > 0) && (index != CH_DETAILS_VFO_CHANNEL) &&
			(currentChannelData->rxFreq != 0U))
	{
		CodeplugChannel_t stored;

		codeplugChannelGetDataForIndex(index, &stored);

		if ((stored.rxFreq == currentChannelData->rxFreq) &&
				(codeplugChannelGetFlag(&stored, CHANNEL_FLAG_TALKAROUND) != codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_TALKAROUND)))
		{
			codeplugChannelSetFlag(&stored, CHANNEL_FLAG_TALKAROUND, (uiDataGlobal.talkaround ? 1 : 0));
			(void)codeplugChannelSaveDataForIndex(index, &stored); // converts 'stored' to the codeplug form
			s6CacheNumber = 0; // the scan reads it again
		}
	}
}

static void tytButtonsNotify(const char *name, const char *value)
{
	char buf[SCREEN_LINE_BUFFER_SIZE];

	snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%s: %s", name, value);
	uiNotificationShow(NOTIFICATION_TYPE_MESSAGE, NOTIFICATION_ID_MESSAGE, 1000U, buf, true);
}

static void tytButtonsRedraw(void)
{
	headerRowIsDirty = true;
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	if (menuSystemGetCurrentMenuNumber() == UI_VFO_MODE) // S6 1.3.26: the VFO runs the same functions
	{
		uiVFOModeUpdateScreen(0);
	}
	else if (menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE)
	{
		uiChannelModeUpdateScreen(0);
	}
}

// One function of a Short Press or a Long Press. Monitor is not here: it is active while its button is held (handleMonitorMode()).
static void tytButtonsRun(uint8_t function)
{
	switch (function)
	{
		case TYT_FN_SCAN:
			directChannelNumber = 0;
			if (s6ScanOn) // S6 1.3.19: also a paused scan
			{
				s6ScanTurnOff();
			}
			else
			{
				scanStart(false);
			}
			break;

		case TYT_FN_VFO_CHANNEL: // S6 1.3.19: to the VFO screen; the same press there comes back (uiVFOMode.c)
			directChannelNumber = 0;
			if (uiDataGlobal.Scan.active)
			{
				uiChannelModeStopScanning(); // the scan pauses; it goes on back in channel mode
			}
			tytChannelPowerSave();
			menuSystemPopAllAndDisplaySpecificRootMenu(UI_VFO_MODE, true);
			break;

		default:
			if (tytButtonsRunShared(function) == false)
			{
				tytFunctionDoesNothing();
			}
			break;
	}
}

// The error tone of a function that does nothing now. Key Beep Off silences it for * and #, not for a side button
static bool sideButtonRuns = false;

void tytFunctionDoesNothing(void)
{
	tytButtonsPressDoesNothing(sideButtonRuns == false);
}

// S6 1.3.26:
// the functions which work the same on the channel screen and on the VFO screen. False: not one of them (Unassigned,
// Monitor: active while its button is held, see handleMonitorMode()).
bool tytButtonsRunShared(uint8_t function)
{
	switch (function)
	{
		case TYT_FN_TALKAROUND:
			if (currentChannelData->txFreq != currentChannelData->rxFreq)
			{
				uiDataGlobal.talkaround = !uiDataGlobal.talkaround;
				uiDataGlobal.reverseRepeaterChannel = false;
				if (menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) // S6 1.3.27: the channel keeps it (the VFO's stays until it is left)
				{
					s6TalkaroundSave();
				}
				trxSetFrequency(currentChannelData->rxFreq, (uiDataGlobal.talkaround ? currentChannelData->rxFreq : currentChannelData->txFreq),
						(((currentChannelData->chMode == RADIO_MODE_DIGITAL) && codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_FORCE_DMO)) ? DMR_MODE_DMO : DMR_MODE_AUTO));
				tytButtonsRedraw();
				tytButtonsNotify("Talkaround", (uiDataGlobal.talkaround ? "On" : "Off"));
			}
			else
			{
				tytButtonsNotify("Talkaround", "N/A");
				tytFunctionDoesNothing(); // S6 1.5.2 (spec 2.8)
			}
			break;

		case TYT_FN_KEYPAD_LOCK: // locks; only the hold on the lock message unlocks (uiLockScreen.c)
			if (keypadLocked == false)
			{
				keypadLocked = true;
				uiLockScreenRequireRelease(); // the press that locks does not start the unlock hold
				menuSystemPopAllAndDisplayRootMenu();
				menuSystemPushNewMenu(UI_LOCK_SCREEN);
			}
			break;

		case TYT_FN_DISPLAY_MODE:
			uiChannelModeOrVFOModeThemeDaytimeChange(true, (menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE)); // S6 1.5.2: with its box
			headerRowIsDirty = true;
			break;

		case TYT_FN_GPS:
#if defined(HAS_GPS)
			if (GPS_IS_FITTED() == false)
			{
				return false; // S6 1.5.2: no receiver
			}
			if (SETTINGS_GPS_MODE_GET(nonVolatileSettings) == GPS_MODE_OFF)
			{
				gpsOn();
				settingsSet(nonVolatileSettings.gpsModeAndBaudsIndex, SETTINGS_GPS_MODE_SET(nonVolatileSettings, GPS_MODE_ON));
				tytButtonsNotify("GPS", "On");
			}
			else
			{
				gpsOff();
				settingsSet(nonVolatileSettings.gpsModeAndBaudsIndex, SETTINGS_GPS_MODE_SET(nonVolatileSettings, GPS_MODE_OFF));
				tytButtonsNotify("GPS", "Off");
			}
			tytButtonsRedraw();
#endif
			break;

		case TYT_FN_BACKLIGHT: // S6 1.5.2: the main loop has done it already, on every screen (backlightButtonActs())
			break;

		default: // Unassigned, Monitor, VOX (S6 1.3.24: VOX is gone)
			return false;
	}

	return true;
}

// Short Press and Long Press of the two side buttons, pressed alone. A press that was used with a key or with the
// knob is not a press of its own. With a knob function on the button, its Long Press runs at the release.
// S6 1.3.26: the VFO screen uses it too, with its own runner (uiVFOMode.c); a press set to Unassigned gives the error
// beep (a press that does nothing, 1.3.21). Each screen has its own state (the runner tells them apart).
bool tytButtonsHandleSideButtons(uiEvent_t *ev, void (*run)(uint8_t function))
{
	static bool wasDown[2] = { false, false };
	static bool used[2] = { false, false };
	static bool longSeen[2] = { false, false };
	bool sk1 = (BUTTONCHECK_DOWN(ev, BUTTON_SK1) != 0);
	bool sk2 = (BUTTONCHECK_DOWN(ev, BUTTON_SK2) != 0);
	bool handled = false;

	if (run == NULL)
	{
		run = tytButtonsRun;
	}

	for (int b = 0; b < 2; b++)
	{
		bool down = ((b == 0) ? sk1 : sk2);
		bool shortUp = ((ev->keys.key == 0) && ((ev->buttons & ((b == 0) ? BUTTON_SK1_SHORT_UP : BUTTON_SK2_SHORT_UP)) != 0));
		bool longDown = ((ev->keys.key == 0) && ((ev->buttons & ((b == 0) ? BUTTON_SK1_LONG_DOWN : BUTTON_SK2_LONG_DOWN)) != 0));
		uint8_t fnShort = tytButtonsGet((b == 0) ? TYT_BTN_SB1_SHORT : TYT_BTN_SB2_SHORT);
		uint8_t fnLong = tytButtonsGet((b == 0) ? TYT_BTN_SB1_LONG : TYT_BTN_SB2_LONG);
		bool hasKnob = (tytButtonsGet((b == 0) ? TYT_BTN_SB1_KNOB : TYT_BTN_SB2_KNOB) != TYT_KNOB_UNASSIGNED);

		if (down && (wasDown[b] == false))
		{
			used[b] = false;
			longSeen[b] = false;
		}

		if (down && (((ev->events & KEY_EVENT) && (ev->keys.key != 0)) || (sk1 && sk2) || BUTTONCHECK_DOWN(ev, BUTTON_PTT)))
		{
			used[b] = true;
		}

		if (shortUp)
		{
			if ((used[b] == false) && (longSeen[b] == false) && (fnShort != TYT_FN_MONITOR) && (keypadLocked == false))
			{
				if (fnShort != TYT_FN_UNASSIGNED)
				{
					sideButtonRuns = true;
					run(fnShort);
					sideButtonRuns = false;
				}
				else
				{
					tytButtonsPressDoesNothing(false);
				}
				handled = true;
			}
		}
		else if (down && longDown && (longSeen[b] == false))
		{
			longSeen[b] = true;

			if ((used[b] == false) && (hasKnob == false) && (fnLong != TYT_FN_MONITOR) && (keypadLocked == false))
			{
				if (fnLong != TYT_FN_UNASSIGNED)
				{
					sideButtonRuns = true;
					run(fnLong);
					sideButtonRuns = false;
				}
				else
				{
					tytButtonsPressDoesNothing(false);
				}
				used[b] = true;
				handled = true;
			}
		}
		else if ((down == false) && wasDown[b])
		{
			if (longSeen[b] && (used[b] == false) && hasKnob && (fnLong != TYT_FN_UNASSIGNED) && (fnLong != TYT_FN_MONITOR) && (keypadLocked == false))
			{
				sideButtonRuns = true;
				run(fnLong);
				sideButtonRuns = false;
				handled = true;
			}
		}

		if ((down == false) && wasDown[b] && tytChannelPowerIsDirty) // any release: the knob changed the channel's own power
		{
			tytChannelPowerSave();
		}

		wasDown[b] = down;
	}

	return handled;
}

// The channel knob with a side button held. False: the knob changes the channel as usual.
static bool tytButtonsHandleKnob(uiEvent_t *ev, bool up)
{
	uint8_t function;

	if (BUTTONCHECK_DOWN(ev, BUTTON_SK1) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		tytButtonsPressDoesNothing(true);
		return true; // both held: nothing
	}
	else if (BUTTONCHECK_DOWN(ev, BUTTON_SK1))
	{
		function = tytButtonsGet(TYT_BTN_SB1_KNOB);
	}
	else if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		function = tytButtonsGet(TYT_BTN_SB2_KNOB);
	}
	else
	{
		return false;
	}

	switch (function)
	{
		case TYT_KNOB_ZONE:
			channelZoneStep(up);
			return true;

		case TYT_KNOB_TX_POWER:
			if (up)
			{
				(void)increasePowerLevel(false);
			}
			else
			{
				(void)decreasePowerLevel();
			}
			tytChannelPowerIsDirty = true; // saved when the button is released
			tytButtonsRedraw();
			return true;

		default:
			return false;
	}
}

static void handleUpKey(uiEvent_t *ev)
{
	if (false) // TYT project: the knob with a side button held is in tytButtonsHandleKnob()
	{
		selectPrevNextZone(true);
		menuSystemPopAllAndDisplaySpecificRootMenu(UI_CHANNEL_MODE, false);
		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN; // Force screen redraw

		if (nonVolatileSettings.currentZone == 0)
		{
			menuChannelExitStatus |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
		}
		return;
	}
	else
	{
		(void)channelStepSelected(true); // S6 1.3.19: shared with the knob while scanning

		uiDataGlobal.Scan.timer.timeout = (uiDataGlobal.Scan.active ? 0 : 500); // when scanning is running, don't let it pick another channel
		uiDataGlobal.Scan.state = SCAN_STATE_SCANNING;
	}

	lastHeardClearLastID();
	uiChannelModeLoadChannelData(false);
	s6ScanSelectedChanged(); // S6 1.3.18: the scan goes on with the new selected channel
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	uiChannelModeUpdateScreen(0);
}

static void handleDownKey(uiEvent_t *ev)
{
	if (false) // TYT project: the knob with a side button held is in tytButtonsHandleKnob()
	{
		selectPrevNextZone(false);
		menuSystemPopAllAndDisplaySpecificRootMenu(UI_CHANNEL_MODE, false);
		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN; // Force screen redraw

		if (nonVolatileSettings.currentZone == 0)
		{
			menuChannelExitStatus |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
		}

		return;
	}
	else
	{
		(void)channelStepSelected(false); // S6 1.3.19: shared with the knob while scanning

		uiDataGlobal.Scan.timer.timeout = (uiDataGlobal.Scan.active ? 0 : 500); // when scanning is running, don't let it pick another channel
		uiDataGlobal.Scan.state = SCAN_STATE_SCANNING;
	}

	lastHeardClearLastID();
	uiChannelModeLoadChannelData(false);
	s6ScanSelectedChanged(); // S6 1.3.18: the scan goes on with the new selected channel
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	uiChannelModeUpdateScreen(0);
}

#endif // ! PLATFORM_GD77S


// ---------------------------------------- Quick Menu functions -------------------------------------------------------------------
menuStatus_t uiChannelModeQuickMenu(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		if (quickmenuChannelFromVFOHandled)
		{
			quickmenuChannelFromVFOHandled = false;
			menuSystemPopAllAndDisplayRootMenu();
			return MENU_STATUS_SUCCESS;
		}

		uiChannelModeStopScanning();
		uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel = nonVolatileSettings.dmrCcTsFilter;
		uiDataGlobal.QuickMenu.tmpAnalogFilterLevel = nonVolatileSettings.analogFilterLevel;
		uiDataGlobal.QuickMenu.tmpTalkaround = uiDataGlobal.talkaround;
		uiDataGlobal.QuickMenu.tmpRoaming = nonVolatileSettings.roaming;
		uiDataGlobal.QuickMenu.tmpAudioMute = audioAmpIsMuted();

		menuDataGlobal.numItems = S6_CH_QM_SHOWN; // S6 1.3.11

		menuDataGlobal.menuOptionsSetQuickkey = 0;
		menuDataGlobal.menuOptionsTimeout = 0;
		menuDataGlobal.newOptionSelected = true;


		updateQuickMenuScreen(true);
		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}
	else
	{
		menuQuickChannelExitStatus = MENU_STATUS_SUCCESS;

		if ((ev->hasEvent) || (menuDataGlobal.menuOptionsTimeout > 0))
		{
			handleQuickMenuEvent(ev);
		}
	}

	return menuQuickChannelExitStatus;
}

static bool validateOverwriteChannel(void)
{
	quickmenuChannelFromVFOHandled = true;

	if (uiDataGlobal.MessageBox.keyPressed == KEY_GREEN)
	{
		CodeplugContact_t vfoContact;
		int8_t vfoTS = -1;

		uiVFOLoadContact(&vfoContact);
		memcpy(&currentChannelData->rxFreq, &settingsVFOChannel[nonVolatileSettings.currentVFONumber].rxFreq, CODEPLUG_CHANNEL_DATA_STRUCT_SIZE - 16);// Don't copy the name of the vfo, which are in the first 16 bytes
#if defined(ENABLE_SPDR)
		// SPDR: the type goes with the record bytes it was copied with (byte 24, kept in RAM as a flag)
		currentChannelData->NOT_IN_CODEPLUG_flag = (uint8_t)((currentChannelData->NOT_IN_CODEPLUG_flag & ~S6_SPDR_RAM_FLAG) |
				(settingsVFOChannel[nonVolatileSettings.currentVFONumber].NOT_IN_CODEPLUG_flag & S6_SPDR_RAM_FLAG));
#endif
		// Find out which TS was in use.
		if ((nonVolatileSettings.overrideTG == 0) && (vfoContact.reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00)
		{
			vfoTS = ((vfoContact.reserve1 & CODEPLUG_CONTACT_FLAG_TS_OVERRIDE_TIMESLOT_MASK) != 0);
		}
		else
		{
			vfoTS = tsGetManualOverride((Channel_t)nonVolatileSettings.currentVFONumber);

			// No Override, use the TS from the Channel
			if (vfoTS == 0)
			{
				vfoTS = ((codeplugChannelGetFlag(&settingsVFOChannel[nonVolatileSettings.currentVFONumber], CHANNEL_FLAG_TIMESLOT_TWO) != 0) ? 1 : 0);
			}
			else
			{
				vfoTS--; // convert to real TS
			}
		}

		codeplugChannelSetFlag(currentChannelData, CHANNEL_FLAG_TIMESLOT_TWO, ((vfoTS == 0) ? 0 : 1));
		codeplugChannelSaveDataForIndex(uiDataGlobal.currentSelectedChannelNumber, currentChannelData);
	}

	return true;
}

static void updateQuickMenuScreen(bool isFirstRun)
{
	int mNum = 0;
	char buf[SCREEN_LINE_BUFFER_SIZE];
	const char *leftSide;// initialise to please the compiler
	const char *rightSideConst;// initialise to please the compiler
	char rightSideVar[SCREEN_LINE_BUFFER_SIZE];


	displayClearBuf();
	bool settingOption = uiQuickKeysShowChoices(buf, SCREEN_LINE_BUFFER_SIZE, currentLanguage->quick_menu);

	for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
	{
		if ((settingOption == false) || (i == 0))
		{
			mNum = menuGetMenuOffset(S6_CH_QM_SHOWN, i); // S6 1.3.11: list position here
			if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
			{
				continue;
			}
			else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
			{
				break;
			}
			int mPos = mNum; // S6 1.3.11: position on screen; mNum is the entry number from here on
			mNum = S6_CH_QM_ID(mPos);

			buf[0] = 0;
			rightSideVar[0] = 0;
			rightSideConst = NULL;
			leftSide = NULL;

			switch(mNum)
			{
				case CH_SCREEN_QUICK_MENU_COPY_FROM_VFO:
					rightSideConst = currentLanguage->vfoToChannel;
					break;
				case CH_SCREEN_QUICK_MENU_FILTER_FM:
					leftSide = currentLanguage->filter;
					if (uiDataGlobal.QuickMenu.tmpAnalogFilterLevel == 0)
					{
						rightSideConst = currentLanguage->none;
					}
					else
					{
						snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%s", ANALOG_FILTER_LEVELS[uiDataGlobal.QuickMenu.tmpAnalogFilterLevel - 1]);
					}
					break;
#if 0 // S6 1.3.14: "DMR Filter" is gone (1.3.11), its code is not built
				case CH_SCREEN_QUICK_MENU_FILTER_DMR:
					leftSide = currentLanguage->dmr_filter;
					if (uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel == 0)
					{
						rightSideConst = currentLanguage->none;
					}
					else
					{
						snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%s", DMR_DESTINATION_FILTER_LEVELS[uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel - 1]);
					}
					break;
#endif
				case CH_SCREEN_QUICK_MENU_DMR_CC_SCAN:
					leftSide = currentLanguage->dmr_cc_scan;
					rightSideConst = (uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_CC_FILTER_PATTERN) ? currentLanguage->on : currentLanguage->off; // TYT project: "CC Filter", was "CC Scan" with the opposite sense
					break;
				case CH_SCREEN_QUICK_MENU_FILTER_DMR_TS:
					leftSide = currentLanguage->dmr_ts_filter;
					rightSideConst = (uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_TS_FILTER_PATTERN) ? currentLanguage->on : currentLanguage->off;
					break;
				case CH_SCREEN_QUICK_MENU_TALKAROUND:
					leftSide = currentLanguage->talkaround;
					rightSideConst = ((currentChannelData->txFreq != currentChannelData->rxFreq) ? (uiDataGlobal.QuickMenu.tmpTalkaround ? currentLanguage->on : currentLanguage->off) : currentLanguage->n_a);
					break;
				case CH_SCREEN_QUICK_MENU_ROAMING:
					leftSide = currentLanguage->roaming;
					{
						if (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
						{
							rightSideConst = currentLanguage->n_a;
						}
						else
						{
							switch (uiDataGlobal.QuickMenu.tmpRoaming)
							{
								case ROAMING_OFF:
									rightSideConst = currentLanguage->off;
									break;
								case ROAMING_MANUAL:
									rightSideConst = currentLanguage->manual;
									break;
								default:
									snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%ukm", (unsigned int)ROAMING_DISTANCE_KM_ARRAY[uiDataGlobal.QuickMenu.tmpRoaming - ROAMING_5KM]);
									break;
							}
						}

					}
					break;
				case CH_SCREEN_QUICK_MENU_AUDIO_MUTE:
					leftSide = currentLanguage->mute;
					rightSideConst = (uiDataGlobal.QuickMenu.tmpAudioMute ? currentLanguage->yes : currentLanguage->no);
					break;
				default:
					buf[0] = 0;
			}

			if (leftSide != NULL)
			{
				snprintfCut(buf, SCREEN_LINE_BUFFER_SIZE, "%s:%s", leftSide, (rightSideVar[0] ? rightSideVar : rightSideConst));
			}
			else
			{
				snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%s", (rightSideVar[0] ? rightSideVar : rightSideConst));
			}

			if (i == 0)
			{


				if (rightSideVar[0] != 0)
				{
					if (mNum == CH_SCREEN_QUICK_MENU_ROAMING)
					{
						char numBuf[8];
						snprintf(numBuf, 8, "%u", (unsigned int)ROAMING_DISTANCE_KM_ARRAY[uiDataGlobal.QuickMenu.tmpRoaming - ROAMING_5KM]);
					}
				}

				if (menuDataGlobal.menuOptionsTimeout == -1)
				{
					menuDataGlobal.menuOptionsTimeout = 0;// clear flag indicating that a QuickKey has just been set
				}
			}

			// QuickKeys
			if (menuDataGlobal.menuOptionsTimeout > 0)
			{
				menuDisplaySettingOption(leftSide, (rightSideVar[0] ? rightSideVar : rightSideConst));
			}
			else
			{
				switch (mNum)
				{
					case CH_SCREEN_QUICK_MENU_FILTER_FM:
#if 0 // S6 1.3.14: "DMR Filter" is gone (1.3.11), its code is not built
					case CH_SCREEN_QUICK_MENU_FILTER_DMR:
#endif
					case CH_SCREEN_QUICK_MENU_DMR_CC_SCAN:
					case CH_SCREEN_QUICK_MENU_FILTER_DMR_TS:
					case CH_SCREEN_QUICK_MENU_TALKAROUND:
					case CH_SCREEN_QUICK_MENU_ROAMING:
					case CH_SCREEN_QUICK_MENU_AUDIO_MUTE:
						menuDisplayEntry(i, mPos, buf, (strlen(leftSide) + 1), THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
						break;

					default:
						menuDisplayEntry(i, mPos, buf, 0, THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_COLOUR_NONE, THEME_ITEM_BG);
						break;
				}
			}
		}
	}

	displayRender();
}

static void handleQuickMenuEvent(uiEvent_t *ev)
{
	bool isDirty = false;
	bool executingQuickKey = false;

	if ((menuDataGlobal.menuOptionsTimeout > 0) && (!BUTTONCHECK_DOWN(ev, BUTTON_SK2)))
	{
		menuDataGlobal.menuOptionsTimeout--;
		if (menuDataGlobal.menuOptionsTimeout == 0)
		{
			// Let the QuickKey's VP playback to ends before
			// going back to the previous menu

			menuSystemPopPreviousMenu();
			return;
		}
	}


	if (ev->events & FUNCTION_EVENT)
	{
		isDirty = true;
		if (ev->function == FUNC_REDRAW)
		{
			updateQuickMenuScreen(false);
			return;
		}
		else if ((QUICKKEY_TYPE(ev->function) == QUICKKEY_MENU) && (QUICKKEY_ENTRYID(ev->function) < NUM_CH_SCREEN_QUICK_MENU_ITEMS))
		{
			// S6 1.3.11: a QuickKey holds the entry number. One set on "DMR Filter" now only opens the menu.
			int qkPos = S6_CH_QM_POS(QUICKKEY_ENTRYID(ev->function));
			if (qkPos >= 0)
			{
				menuDataGlobal.currentItemIndex = qkPos;
			}
			else
			{
				ev->function = 0;
			}
		}

		if ((QUICKKEY_FUNCTIONID(ev->function) != 0))
		{
			menuDataGlobal.menuOptionsTimeout = 1000;
			executingQuickKey = true;
		}
	}

	if ((ev->events & KEY_EVENT) && (menuDataGlobal.menuOptionsSetQuickkey == 0) && (menuDataGlobal.menuOptionsTimeout == 0))
	{
		if (KEYCHECK_PRESS(ev->keys, KEY_DOWN) && (menuDataGlobal.numItems != 0))
		{
			isDirty = true;
			menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, S6_CH_QM_SHOWN);
			menuDataGlobal.newOptionSelected = true;
			menuQuickChannelExitStatus |= MENU_STATUS_LIST_TYPE;
		}
		else if (KEYCHECK_PRESS(ev->keys, KEY_UP))
		{
			isDirty = true;
			menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, S6_CH_QM_SHOWN);
			menuDataGlobal.newOptionSelected = true;
			menuQuickChannelExitStatus |= MENU_STATUS_LIST_TYPE;
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
		{
			quickKeyApply: // branching here when to quickkey was used.

			switch(S6_CH_QM_ID(menuDataGlobal.currentItemIndex)) // S6 1.3.11: entry number
			{
				// S6 1.3.26: "Channel to VFO" is gone (the VFO stands alone)

				case CH_SCREEN_QUICK_MENU_COPY_FROM_VFO:
				{
					bool displayMessageBox = false;
					const char *vp1 = NULL;
					const char *vp2 = NULL;

					if (settingsIsOptionBitSet(BIT_CHANNELS_ARE_READ_ONLY) == false)
					{
						if (quickmenuChannelFromVFOHandled == false)
						{
							displayMessageBox = true;
							vp1 = currentLanguage->overwrite_qm;
							vp2 = currentLanguage->please_confirm;
							uiDataGlobal.MessageBox.buttons = MESSAGEBOX_BUTTONS_YESNO;
							uiDataGlobal.MessageBox.validatorCallback = validateOverwriteChannel;
						}
					}
					else
					{
						displayMessageBox = true;
						vp1 = currentLanguage->aprs_channel;
						vp2 = currentLanguage->locked;
						uiDataGlobal.MessageBox.buttons =
#if defined(PLATFORM_MD9600)
								MESSAGEBOX_BUTTONS_ENT;
#else
								MESSAGEBOX_BUTTONS_OK;
#endif
						uiDataGlobal.MessageBox.validatorCallback = NULL;

					}

					if (displayMessageBox)
					{
						snprintf(uiDataGlobal.MessageBox.message, MESSAGEBOX_MESSAGE_LEN_MAX, "%s\n%s", vp1, vp2);
						uiDataGlobal.MessageBox.type = MESSAGEBOX_TYPE_INFO;
						uiDataGlobal.MessageBox.decoration = MESSAGEBOX_DECORATION_FRAME;

						menuSystemPushNewMenu(UI_MESSAGE_BOX);

					}

					return;
				}
					break;

				default:
					// CH_SCREEN_QUICK_MENU_FILTER_FM
					if (nonVolatileSettings.analogFilterLevel != uiDataGlobal.QuickMenu.tmpAnalogFilterLevel)
					{
						settingsSet(nonVolatileSettings.analogFilterLevel, uiDataGlobal.QuickMenu.tmpAnalogFilterLevel);
						trxSetAnalogFilterLevel(nonVolatileSettings.analogFilterLevel);
					}

#if 0 // S6 1.3.14: "DMR Filter" is gone (1.3.11), its code is not built
					// CH_SCREEN_QUICK_MENU_FILTER_DMR
					if (nonVolatileSettings.dmrDestinationFilter != uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel)
					{
						settingsSet(nonVolatileSettings.dmrDestinationFilter, uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel);
						if (trxGetMode() == RADIO_MODE_DIGITAL)
						{
							HRC6000InitDigitalDmrRx();
							audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
						}
					}
#endif

					// CH_SCREEN_QUICK_MENU_FILTER_DMR_CC
					// CH_SCREEN_QUICK_MENU_FILTER_DMR_TS
					if (nonVolatileSettings.dmrCcTsFilter != uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel)
					{
						settingsSet(nonVolatileSettings.dmrCcTsFilter, uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel);
						if (trxGetMode() == RADIO_MODE_DIGITAL)
						{
							HRC6000InitDigitalDmrRx();
							HRC6000ResyncTimeSlot();
							audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
						}
					}

					// CH_SCREEN_QUICK_MENU_TALKAROUND
					if ((currentChannelData->txFreq != currentChannelData->rxFreq) && (uiDataGlobal.talkaround != uiDataGlobal.QuickMenu.tmpTalkaround))
					{
						uiDataGlobal.talkaround = uiDataGlobal.QuickMenu.tmpTalkaround;
						s6TalkaroundSave(); // S6 1.3.27: the channel keeps it

						// Talkaround and reverseRepeater are mutually exclusive.
						if (uiDataGlobal.reverseRepeaterChannel && uiDataGlobal.talkaround)
						{
							uiDataGlobal.reverseRepeaterChannel = false;
						}
					}

					// CH_SCREEN_QUICK_MENU_ROAMING
					if (nonVolatileSettings.roaming != uiDataGlobal.QuickMenu.tmpRoaming)
					{
						nonVolatileSettings.roaming = uiDataGlobal.QuickMenu.tmpRoaming;

						codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, 0);
						currentChannelData->rxFreq = 0U; // force reload of zone
					}
					else if ((nonVolatileSettings.roaming == ROAMING_MANUAL) && (menuDataGlobal.currentItemIndex == CH_SCREEN_QUICK_MENU_ROAMING))
					{
						codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, 0);
						currentChannelData->rxFreq = 0U; // force reload of zone, hence execute distance sort.
					}

					// CH_SCREEN_QUICK_MENU_MUTE
					if (audioAmpIsMuted() != uiDataGlobal.QuickMenu.tmpAudioMute)
					{
						audioAmpMute(uiDataGlobal.QuickMenu.tmpAudioMute);
					}
					break;
			}

			if (executingQuickKey)
			{
				updateQuickMenuScreen(false);
			}
			else
			{
				menuSystemPopPreviousMenu();
			}
			return;
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
		{
			uiChannelModeStopScanning();
			menuSystemPopPreviousMenu();
			return;
		}
		else if (KEYCHECK_SHORTUP_NUMBER(ev->keys) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))
		{
			isDirty = true;
			menuDataGlobal.menuOptionsSetQuickkey = ev->keys.key;
		}
	}

	if ((ev->events & (KEY_EVENT | FUNCTION_EVENT)) && (menuDataGlobal.menuOptionsSetQuickkey == 0))
	{
		if (KEYCHECK_PRESS(ev->keys, KEY_RIGHT)
#if defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				|| KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_INCREMENT)
#endif
				|| (QUICKKEY_FUNCTIONID(ev->function) == FUNC_RIGHT))
		{
			if (menuDataGlobal.menuOptionsTimeout > 0)
			{
				menuDataGlobal.menuOptionsTimeout = 1000;
			}
			isDirty = true;
			menuDataGlobal.newOptionSelected = false;

			switch(S6_CH_QM_ID(menuDataGlobal.currentItemIndex)) // S6 1.3.11: entry number
			{
				case CH_SCREEN_QUICK_MENU_FILTER_FM:
					if (uiDataGlobal.QuickMenu.tmpAnalogFilterLevel < NUM_ANALOG_FILTER_LEVELS - 1)
					{
						uiDataGlobal.QuickMenu.tmpAnalogFilterLevel++;
					}
					break;
#if 0 // S6 1.3.14: "DMR Filter" is gone (1.3.11), its code is not built
				case CH_SCREEN_QUICK_MENU_FILTER_DMR:
					if (uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel < NUM_DMR_DESTINATION_FILTER_LEVELS - 1)
					{
						uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel++;
					}
					break;
#endif
				case CH_SCREEN_QUICK_MENU_DMR_CC_SCAN:
					if (!(uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_CC_FILTER_PATTERN))
					{
						uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel |= DMR_CC_FILTER_PATTERN;
					}
					break;
				case CH_SCREEN_QUICK_MENU_FILTER_DMR_TS:
					if (!(uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_TS_FILTER_PATTERN))
					{
						uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel |= DMR_TS_FILTER_PATTERN;
					}
					break;
				case CH_SCREEN_QUICK_MENU_TALKAROUND:
					if (currentChannelData->txFreq != currentChannelData->rxFreq)
					{
						if (uiDataGlobal.QuickMenu.tmpTalkaround == false)
						{
							uiDataGlobal.QuickMenu.tmpTalkaround = true;
						}
					}
					break;
				case CH_SCREEN_QUICK_MENU_ROAMING:
					if (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) == false)
					{
#if defined(HAS_GPS)
						if (uiDataGlobal.QuickMenu.tmpRoaming < ((SETTINGS_GPS_MODE_GET(nonVolatileSettings) != GPS_NOT_DETECTED) ? (ROAMING_MAX_NUM - 1) : ROAMING_MANUAL))
#else
						if (uiDataGlobal.QuickMenu.tmpRoaming < ROAMING_MANUAL)
#endif
						{
							uiDataGlobal.QuickMenu.tmpRoaming++;
						}
					}
					break;
				case CH_SCREEN_QUICK_MENU_AUDIO_MUTE:
					uiDataGlobal.QuickMenu.tmpAudioMute = true;
					break;
			}

			if (executingQuickKey) // Instantly apply new setting
			{
				goto quickKeyApply;
			}
		}
		else if (KEYCHECK_PRESS(ev->keys, KEY_LEFT)
#if defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				|| KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_DECREMENT)
#endif
				|| (QUICKKEY_FUNCTIONID(ev->function) == FUNC_LEFT))
		{
			if (menuDataGlobal.menuOptionsTimeout > 0)
			{
				menuDataGlobal.menuOptionsTimeout = 1000;
			}
			isDirty = true;
			menuDataGlobal.newOptionSelected = false;

			switch(S6_CH_QM_ID(menuDataGlobal.currentItemIndex)) // S6 1.3.11: entry number
			{
				case CH_SCREEN_QUICK_MENU_FILTER_FM:
					if (uiDataGlobal.QuickMenu.tmpAnalogFilterLevel > ANALOG_FILTER_NONE)
					{
						uiDataGlobal.QuickMenu.tmpAnalogFilterLevel--;
					}
					break;
#if 0 // S6 1.3.14: "DMR Filter" is gone (1.3.11), its code is not built
				case CH_SCREEN_QUICK_MENU_FILTER_DMR:
					if (uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel > DMR_DESTINATION_FILTER_NONE)
					{
						uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel--;
					}
					break;
#endif
				case CH_SCREEN_QUICK_MENU_DMR_CC_SCAN:
					if ((uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_CC_FILTER_PATTERN))
					{
						uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel &= ~DMR_CC_FILTER_PATTERN;
					}
					break;
				case CH_SCREEN_QUICK_MENU_FILTER_DMR_TS:
					if ((uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_TS_FILTER_PATTERN))
					{
						uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel &= ~DMR_TS_FILTER_PATTERN;
					}
					break;
				case CH_SCREEN_QUICK_MENU_TALKAROUND:
					if (currentChannelData->txFreq != currentChannelData->rxFreq)
					{
						if (uiDataGlobal.QuickMenu.tmpTalkaround)
						{
							uiDataGlobal.QuickMenu.tmpTalkaround = false;
						}
					}
					break;
				case CH_SCREEN_QUICK_MENU_ROAMING:
					if (!CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
					{
						if (uiDataGlobal.QuickMenu.tmpRoaming > ROAMING_OFF)
						{
							uiDataGlobal.QuickMenu.tmpRoaming--;
							//codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, 0);
							//currentChannelData->rxFreq = 0U;// force reload of zone
						}
					}
					break;
				case CH_SCREEN_QUICK_MENU_AUDIO_MUTE:
					uiDataGlobal.QuickMenu.tmpAudioMute = false;
					break;
			}

			if (executingQuickKey) // Instantly apply new setting
			{
				goto quickKeyApply;
			}
		}
		else if ((ev->keys.event & KEY_MOD_PRESS) && (menuDataGlobal.menuOptionsTimeout > 0))
		{
			menuDataGlobal.menuOptionsTimeout = 0;
			menuSystemPopPreviousMenu();
			return;
		}
	}

	if (uiQuickKeysIsStoring(ev))
	{
		{
		int s6QmPos = menuDataGlobal.currentItemIndex; // S6 1.3.11: the QuickKey stores the entry number
		menuDataGlobal.currentItemIndex = S6_CH_QM_ID(s6QmPos);
		uiQuickKeysStore(ev, &menuQuickChannelExitStatus);
		menuDataGlobal.currentItemIndex = s6QmPos;
	}
		isDirty = true;
	}

	if (isDirty)
	{
		updateQuickMenuScreen(false);
	}
}

//Scan Mode
// ---- S6 1.3.18: zone scan with P1 (1.3.23: P2 is gone) (functions/s6_scan.c)
// The screen keeps the selected channel (channelScreenChannelData) while the receiver looks at the zone's channels in
// the background. A look loads the channel into the receiver from a record of its own (s6TunedData), the way the old
// scan loaded it, but neither the screen's record nor the zone's last used channel change. While the receiver is on
// another channel than the one shown ("away"), currentChannelData and the talkgroup context (contact, receive group,
// talkgroup) are the tuned channel's between the screen's ticks (trx, squelch and the HR-C6000 use them) and the shown
// channel's during a tick (drawing, keys): uiChannelMode() swaps them around the screen's code.
// While stopped on a call, a higher priority channel is checked by a short retune of the AT1846S alone (trxPeekStart:
// a carrier check, same band only); one on the same DMR frequency, slot and colour code is watched instead through the
// talkgroup of the call received there (no retune at all).
// S6_SCAN_PEEK_MS (s6_scan.h): a sample's carrier check (the receiver's noise reading is good 4-6 ms after a retune)
#define S6_SCAN_PEEK_SETTLE_MS   2U
#define S6_SCAN_LOOK_SETTLE_MS   1U  // as SCAN_FREQ_CHANGE_SETTLING_INTERVAL
#define S6_SCAN_BLINK_MS         500U
#define S6_SCAN_WATCH_IDS        33  // a receive group's 32 talkgroups and the channel's contact

typedef struct
{
	CodeplugContact_t contact;
	CodeplugRxGroup_t group;
	uint32_t tgOrPcId;
	int lastGroup;
} s6ScanContext_t;

typedef struct
{
	int16_t channel;
	int count;
	uint32_t ids[S6_SCAN_WATCH_IDS];
} s6ScanWatchIds_t;

static CodeplugChannel_t s6TunedData;       // the channel in the receiver while away
static s6ScanContext_t s6ParkedContext;     // away: the context not in the globals (shown between ticks, tuned during one)
static bool s6Away;                         // the receiver is on s6LoadedNumber, the screen shows s6ShownNumber
static bool s6InTick;                       // the shown channel's data are in currentChannelData and the globals
static int16_t s6LoadedNumber;              // channel loaded into the receiver (frequency, mode, tone or CC, slot, group)
static bool s6Peeking;                      // the AT1846S alone is on s6PeekNumber for a carrier check
static int16_t s6PeekNumber;
static uint32_t s6TunedAt;
static uint32_t s6SettleMs;
static uint32_t s6BlinkAt;
static bool s6BlinkOn;
static s6ScanIcon_t s6LastIcon;
static CodeplugChannel_t s6CacheData;       // one channel record read for the scan
#define S6_SCAN_NO_ZONE (-1000)
static int s6KeptZone = S6_SCAN_NO_ZONE;    // S6 1.3.19: the left-out channels of a paused scan, kept for its zone
static int16_t s6KeptNuisance[S6_SCAN_MAX_NUISANCE];
static int s6KeptNuisanceCount;
static int s6KeptNuisanceNext;
static int16_t s6CacheNumber;
static s6ScanWatchIds_t s6WatchIds[2];
static uint32_t s6P1CanTakeAt;              // S6 1.5.2: since then P1 can play the call and the channel the radio is on cannot; 0: not so

static bool s6ScanActive(void)
{
	return (uiDataGlobal.Scan.active && (s6Scan.state != S6_SCAN_STATE_OFF));
}

static CodeplugChannel_t *s6ScanChannel(int16_t ch)
{
	if (ch != s6CacheNumber)
	{
		codeplugChannelGetDataForIndex(ch, &s6CacheData);
		s6CacheNumber = ch;
	}

	return &s6CacheData;
}

static int16_t s6ScanMemberAt(int i)
{
	CodeplugChannel_t flags;

	if (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
	{
		int16_t ch = (int16_t)(i + 1);

		if (codeplugAllChannelsIndexIsInUse(ch) == false)
		{
			return 0;
		}

		// S6 1.3.26: All Skip is gone; "All Channels" is only
		// offered when the codeplug has no zone, and then its scan takes every channel. Flag4 0x10 is not read.
		return ch;
	}

	int16_t ch = currentZone.channels[i];

	codeplugChannelGetDataWithOffsetAndLengthForIndex(ch, &flags, CODEPLUG_CHANNEL_FLAG4_OFFSET, 1);
	return ((codeplugChannelGetFlag(&flags, CHANNEL_FLAG_ZONE_SKIP) != 0) ? 0 : ch);
}

static bool s6ScanIsInZone(int16_t ch)
{
	if (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
	{
		return codeplugAllChannelsIndexIsInUse(ch);
	}

	for (int i = 0; i < currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone; i++)
	{
		if (currentZone.channels[i] == ch)
		{
			return true;
		}
	}

	return false;
}

static bool s6ScanIsDirect(CodeplugChannel_t *c)
{
	return ((c->chMode == RADIO_MODE_DIGITAL) &&
			((c->rxFreq == c->txFreq) || (codeplugChannelGetFlag(c, CHANNEL_FLAG_FORCE_DMO) != 0)));
}

// S6 1.5.2 (spec 7): the look while searching, the same on every S6 radio; Scan Dwell Time can only make it longer
static uint16_t s6ScanLookMs(int16_t ch)
{
	int least = (s6ScanIsDirect(s6ScanChannel(ch)) ? (int)S6_SCAN_LOOK_DIRECT_MS : (int)S6_SCAN_LOOK_MS);
	int step = settingsGetScanStepTimeMilliseconds();

	return (uint16_t)((step < least) ? least : step);
}

// The look at P1 while stopped on a call, where the short carrier check is not possible: as before 1.5.2's common times, so
// that the call's sound is not away longer: FM the Scan step time, DMR at least the dwell the HR-C6000 needs
static uint16_t s6ScanStoppedLookMs(int16_t ch)
{
	CodeplugChannel_t *c = s6ScanChannel(ch);
	int step = settingsGetScanStepTimeMilliseconds();

	if (c->chMode == RADIO_MODE_DIGITAL)
	{
		bool simplex = s6ScanIsDirect(c);
		int dwell;

		if (step > 150)
		{
			dwell = (simplex ? SCAN_DMR_SIMPLEX_SLOW_MIN_DWELL_TIME : SCAN_DMR_DUPLEX_SLOW_MIN_DWELL_TIME);
		}
		else
		{
			dwell = (simplex ? SCAN_DMR_SIMPLEX_FAST_MIN_DWELL_TIME : (SCAN_DMR_DUPLEX_FAST_MIN_DWELL_TIME + SCAN_DMR_DUPLEX_FAST_EXTRA_DWELL_TIME));
		}

		// S6 1.5.2 (spec 7): direct mode: the first readings after a retune are not good yet, and 60 ms of good ones are needed
		if (simplex && (dwell < (int)(S6_SCAN_DIRECT_READINGS_MS + S6_SCAN_READING_GOOD_MS)))
		{
			dwell = (int)(S6_SCAN_DIRECT_READINGS_MS + S6_SCAN_READING_GOOD_MS);
		}

		return (uint16_t)((step < dwell) ? dwell : step);
	}

	return (uint16_t)step;
}

static bool s6ScanCanPeek(int16_t ch)
{
	CodeplugChannel_t *c = s6ScanChannel(ch);

	return s6ScanMayPeek((trxGetBandFromFrequency(c->rxFreq) == currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]),
			s6ScanIsDirect(c));
}

// A sample's look: a short carrier check on the same band; another band needs the full load
static uint16_t s6ScanSampleLookMs(int16_t ch)
{
	return (s6ScanCanPeek(ch) ? S6_SCAN_PEEK_MS : s6ScanStoppedLookMs(ch));
}

// S6 1.5.2: DMR and SPDR channels have their own times for a call to open
static bool s6ScanIsDigital(int16_t ch)
{
	return (s6ScanChannel(ch)->chMode == RADIO_MODE_DIGITAL);
}

static bool s6ScanIsSpdr(int16_t ch)
{
#if defined(ENABLE_SPDR)
	return (s6ScanIsDigital(ch) && s6SpdrChannelIs(s6ScanChannel(ch)->NOT_IN_CODEPLUG_flag));
#else
	(void)ch;
	return false;
#endif
}

static uint8_t s6ScanTimeSlot(CodeplugChannel_t *c)
{
	return ((codeplugChannelGetFlag(c, CHANNEL_FLAG_TIMESLOT_TWO) != 0) ? 1 : 0);
}

// S6 1.5.2 (spec 7): the slot the receiver listens in: an accepted private call can move the selected channel, and only that one
static uint8_t s6ScanListenSlot(int16_t ch, CodeplugChannel_t *c)
{
	int8_t moved = ((ch == s6Scan.selected) ? tsGetManualOverride(CHANNEL_CHANNEL) : 0);

	return ((moved != 0) ? (uint8_t)(moved - 1) : s6ScanTimeSlot(c));
}

// S6 1.5.2: what channel ch can play
static s6ScanPlays_t s6ScanPlaysOf(int16_t ch)
{
	bool spdr = s6ScanIsSpdr(ch);
	CodeplugChannel_t *c = s6ScanChannel(ch);
	bool ownId = (codeplugChannelGetFlag(c, CHANNEL_FLAG_OPTIONAL_DMRID) != 0);
	uint8_t key = s6ChannelKeyId(ownId, c->encrypt);
	s6ScanPlays_t plays = { .spdr = spdr, .named = s6ChannelNamesKey(ownId, c->encrypt), .key = ((dmr_aes_key_ptr(key) != 0) ? key : 0U) };

	return plays;
}

// 1.3.18 watches the same slot only: the other slot is not received once the HR-C6000 has locked onto ours
static bool s6ScanSameFrequency(int16_t home, int16_t ch)
{
	CodeplugChannel_t h;

	memcpy(&h, s6ScanChannel(home), sizeof(h));
	CodeplugChannel_t *c = s6ScanChannel(ch);

	return ((h.chMode == RADIO_MODE_DIGITAL) && (c->chMode == RADIO_MODE_DIGITAL) && (h.rxFreq == c->rxFreq) &&
			(h.txFreq == c->txFreq) && (h.txColor == c->txColor) && (s6ScanListenSlot(home, &h) == s6ScanListenSlot(ch, c)));
}

static const s6ScanWatchIds_t *s6ScanWatchIdsFor(int16_t ch)
{
	for (int i = 0; i < 2; i++)
	{
		if (s6WatchIds[i].channel == ch)
		{
			return &s6WatchIds[i];
		}
	}

	s6ScanWatchIds_t *w = &s6WatchIds[(s6WatchIds[0].channel == 0) ? 0 : 1];
	CodeplugChannel_t c;
	CodeplugRxGroup_t group;
	CodeplugContact_t contact;

	memcpy(&c, s6ScanChannel(ch), sizeof(c));
	w->channel = ch;
	w->count = 0;

	if (codeplugRxGroupGetDataForIndex(c.rxGroupList, &group))
	{
		for (int i = 0; (i < group.NOT_IN_CODEPLUG_numTGsInGroup) && (w->count < (S6_SCAN_WATCH_IDS - 1)); i++)
		{
			if (codeplugContactGetDataForIndex(group.contacts[i], &contact))
			{
				w->ids[w->count++] = codeplugContactGetPackedId(&contact);
			}
		}
	}

	if (codeplugContactGetDataForIndex(c.contact, &contact))
	{
		w->ids[w->count++] = codeplugContactGetPackedId(&contact);
	}

	return w;
}

// A call for that channel's talkgroups is being received on this frequency now
static bool s6ScanCallForWatched(int16_t ch)
{
	if (s6Peeking || (trxGetMode() != RADIO_MODE_DIGITAL) || (slotState == DMR_STATE_IDLE))
	{
		return false;
	}

	uint32_t id = HRC6000GetReceivedTgOrPcId();

	if (id == 0)
	{
		return false;
	}

	const s6ScanWatchIds_t *w = s6ScanWatchIdsFor(ch);

	for (int i = 0; i < w->count; i++)
	{
		if (w->ids[i] == id)
		{
			return true;
		}
	}

	return false;
}

// That call takes over, if the watched channel can play it. A call for a talkgroup of P1 only is not for the channel that the
// radio is on, whatever that one makes of it
static bool s6ScanHeardOnFrequency(int16_t ch)
{
	s6ScanPlays_t home = s6ScanPlaysOf(s6Scan.home);
	s6ScanPlays_t p1 = s6ScanPlaysOf(ch);
	uint8_t homeKey = s6ScanChannel(s6Scan.home)->encrypt;

	if ((home.spdr == p1.spdr) && (homeKey == s6ScanChannel(ch)->encrypt))
	{
		// S6 1.5.1: a muted call is no call; what the receiver says of it is true for both channels
		return ((dmrAesRxKnownMuted() == 0) && s6ScanCallForWatched(ch));
	}

	// S6 1.5.2: another key or type
	s6ScanCallIs_t call = { .spdr = HRC6000CallIsSpdr(), .encrypted = (dmrAesRxEncryptedSeen() != 0), .clear = (dmrAesRxClearSeen() != 0),
			.heard = HRC6000CallIsHeard(), .forOther = (s6ScanCallForWatched(s6Scan.home) == false), .otherKey = HRC6000CallHasOtherKey(), .key = dmrAesRxCallKeyId() };
	uint32_t now = ticksGetMillis();

	if ((s6ScanP1CanTake(&home, &p1, &call) == false) || (s6ScanCallForWatched(ch) == false))
	{
		s6P1CanTakeAt = 0;
		return false;
	}
	if (s6P1CanTakeAt == 0)
	{
		s6P1CanTakeAt = (now | 1U);
	}
	return ((int32_t)(now - s6P1CanTakeAt) >= (int32_t)S6_SCAN_CANNOT_PLAY_MS);
}

static void s6ScanContextSave(s6ScanContext_t *c)
{
	memcpy(&c->contact, &currentContactData, sizeof(c->contact));
	memcpy(&c->group, &currentRxGroupData, sizeof(c->group));
	c->tgOrPcId = trxTalkGroupOrPcId;
	c->lastGroup = lastLoadedRxGroup;
}

static void s6ScanContextRestore(const s6ScanContext_t *c)
{
	memcpy(&currentContactData, &c->contact, sizeof(c->contact));
	memcpy(&currentRxGroupData, &c->group, sizeof(c->group));
	trxTalkGroupOrPcId = c->tgOrPcId;
	lastLoadedRxGroup = c->lastGroup;
}

// The talkgroup context a channel would have, without touching the radio (as uiChannelModeLoadChannelData() sets it)
static void s6ScanContextFor(const CodeplugChannel_t *ch, s6ScanContext_t *c)
{
	bool groupValid = codeplugRxGroupGetDataForIndex(ch->rxGroupList, &c->group);

	c->lastGroup = (groupValid ? ch->rxGroupList : -1);

	codeplugContactGetDataForIndex(ch->contact, &c->contact); // S6 1.5.2: the channel's Contact, never the list's entry

	c->tgOrPcId = ((nonVolatileSettings.overrideTG != 0) ? nonVolatileSettings.overrideTG : codeplugContactGetPackedId(&c->contact));
}

// Around the screen's own code (uiChannelMode()): the shown channel's data in, then the tuned channel's back
static void s6ScanScreenEnter(void)
{
	if (s6ShownEnterSwaps(s6Away, s6InTick))
	{
		s6ScanContext_t tuned;

		dmrAesRxHoldTunedKey(); // S6 1.3.22: currentChannelData is still the tuned channel here

		s6ScanContextSave(&tuned);
		s6ScanContextRestore(&s6ParkedContext);
		memcpy(&s6ParkedContext, &tuned, sizeof(tuned));
		currentChannelData = &channelScreenChannelData;
	}
	s6InTick = true;
}

static void s6ScanScreenLeave(void)
{
	if (s6ShownLeaveSwaps(s6Away, s6InTick))
	{
		s6ScanContext_t shown;

		s6ScanContextSave(&shown);
		s6ScanContextRestore(&s6ParkedContext);
		memcpy(&s6ParkedContext, &shown, sizeof(shown));
		currentChannelData = &s6TunedData;
	}
	s6InTick = false;
	dmrAesRxReleaseTunedKey(); // S6 1.3.22: the tuned channel is current again (or was all along)
}

static void s6ScanPeekEnd(void)
{
	if (s6Peeking)
	{
		trxPeekEnd();
		s6Peeking = false;
		s6TunedAt = ticksGetMillis();
		s6SettleMs = S6_SCAN_PEEK_SETTLE_MS;
	}
}

// Channel ch into the receiver (between ticks: currentChannelData and the globals are the tuned channel's)
static void s6ScanLoad(int16_t ch)
{
	uint32_t prevRx = currentRadioDevice->currentRxFrequency;

	s6ScanPeekEnd();

	if (ch == s6ShownNumber)
	{
		if (s6Away)
		{
			s6ScanContextRestore(&s6ParkedContext); // the shown channel's context goes back into the globals
		}
		currentChannelData = &channelScreenChannelData;
		s6Away = false;
	}
	else
	{
		if (s6Away == false)
		{
			s6ScanContextSave(&s6ParkedContext); // the shown channel's context, kept while away
		}
		memcpy(&s6TunedData, s6ScanChannel(ch), sizeof(s6TunedData));
		currentChannelData = &s6TunedData;
		s6Away = true;
	}

	s6LoadedNumber = ch; // S6 1.5.2: before the load, which asks for it (uiChannelModeLoadsSelected())
	s6P1CanTakeAt = 0;
	uiChannelModeLoadChannelData(true);

	// The audio of the channel left must not count as a call on this one (FM reopens it at once when there is one)
	if ((currentRadioDevice->currentRxFrequency != prevRx) && (audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF))
	{
		audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
	}

	s6TunedAt = ticksGetMillis();
	s6SettleMs = S6_SCAN_LOOK_SETTLE_MS;
}

// The screen shows channel ch (the selected one, or the one the scan stopped on)
static void s6ScanShow(int16_t ch)
{
	if (ch == s6ShownNumber)
	{
		return;
	}

	if (ch == s6LoadedNumber)
	{
		// The receiver is on it: its record and context become the shown ones
		if (s6Away)
		{
			memcpy(&channelScreenChannelData, &s6TunedData, sizeof(channelScreenChannelData));
		}
		currentChannelData = &channelScreenChannelData;
		s6Away = false;
	}
	else
	{
		if (s6Away == false)
		{
			// The receiver stays on the channel shown until now: it becomes the tuned record
			memcpy(&s6TunedData, &channelScreenChannelData, sizeof(s6TunedData));
			currentChannelData = &s6TunedData;
			s6Away = true;
		}
		codeplugChannelGetDataForIndex(ch, &channelScreenChannelData);
		s6ScanContextFor(&channelScreenChannelData, &s6ParkedContext);
	}

	s6ShownNumber = ch;
	lastHeardClearLastID();
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
}

// The receiver to what the scan wants: a carrier check of the AT1846S alone, or the whole channel
static void s6ScanReconcile(void)
{
	int16_t want = s6Scan.tuned;

	if (want <= 0)
	{
		return;
	}

	if ((s6Scan.state == S6_SCAN_STATE_SAMPLE_LOOK) && (want != s6LoadedNumber) && s6ScanCanPeek(want))
	{
		if ((s6Peeking == false) || (s6PeekNumber != want))
		{
			CodeplugChannel_t *c = s6ScanChannel(want);

			rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE); // keep the receiver on while looking
			trxPeekStart(c->rxFreq, s6ScanPeekSql((c->chMode == RADIO_MODE_DIGITAL), c->sql), c->rxTone);
			s6Peeking = true;
			s6PeekNumber = want;
			s6TunedAt = ticksGetMillis();
			s6SettleMs = S6_SCAN_PEEK_SETTLE_MS;
		}
		return;
	}

	if (s6Peeking)
	{
		s6ScanPeekEnd();
	}

	if (want != s6LoadedNumber)
	{
		s6ScanLoad(want);
	}
}

static void s6ScanRedraw(bool headerOnly)
{
	(void)headerOnly; // the status bar only
	uiChannelModeHeaderDraw(true, false); // S6 1.3.31: inside the screen's code it stays open
}

// S6 1.3.31: the top bar drawn from anywhere (the main loop too) shows the displayed channel:
// its data are put in place first when they are not already (see s6ShownDrawOpensWindow())
void uiChannelModeHeaderDraw(bool redrawOnly, bool forceBatteryDisplay)
{
	bool opens = s6ShownDrawOpensWindow(s6InTick);

	if (opens)
	{
		s6ScanScreenEnter();
	}

	if (redrawOnly)
	{
		uiUtilityRedrawHeaderOnly(forceBatteryDisplay);
	}
	else
	{
		uiUtilityRenderHeader(forceBatteryDisplay);
	}

	if (opens)
	{
		s6ScanScreenLeave();
	}
}

// After every call into s6_scan.c: the receiver, the screen, the tone, the icon
static void s6ScanApply(void)
{
	int16_t show = s6ScanOut.show;
	bool nameEnds = false;

	s6ScanReconcile();

	// S6 1.3.19: the knob chose a channel during a call elsewhere: its name for 2 s, the call goes on
	if (s6NameUntil != 0)
	{
		if (((int32_t)(ticksGetMillis() - s6NameUntil) < 0) && (s6Scan.selected > 0))
		{
			show = s6Scan.selected;
		}
		else
		{
			s6NameUntil = 0;
			nameEnds = true;
		}
	}

	if (show > 0)
	{
		s6ScanShow(show);
	}

	// S6 1.5.2 (spec 11.3): the channel of the call is back on the card, and so is its caller: the receiver does not tell it again
	if (nameEnds && (s6ShownNumber == s6LoadedNumber) && (trxGetMode() == RADIO_MODE_DIGITAL) && (HRC6000CallIsSpdr() == false) && s6CallHeardNow())
	{
		uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;
	}

	if (s6ScanOut.tone)
	{
		s6ScanOut.tone = false;
		soundSetMelody(MELODY_SCAN_PRIORITY); // S6 1.3.47: no Prompt setting
	}

	// The old scan's states, which the beeps, the LED and the screen code look at
	uiDataGlobal.Scan.state = (((s6Scan.state == S6_SCAN_STATE_CALL) || (s6Scan.state == S6_SCAN_STATE_HOLD)) ? SCAN_STATE_PAUSED : SCAN_STATE_SCANNING);

	// A new channel on the screen is drawn by the screen's next tick (displayQSOState); a new icon now
	if (s6ScanOut.icon != s6LastIcon)
	{
		s6LastIcon = s6ScanOut.icon;
		s6BlinkOn = true;
		s6BlinkAt = ticksGetMillis();
		s6ScanRedraw(true);
	}
}

// The zone scan runs: started by the user, or going on after a pause. False when the zone has nothing to scan.
static bool s6ScanRun(void)
{
	uint8_t block[S6_SCAN_BLOCK_LEN];
	bool hasBlock;
	uint32_t now = ticksGetMillis();


	directChannelNumber = 0;
	uiDataGlobal.Scan.direction = 1;

	hasBlock = codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_ZONE_SCAN, block, sizeof(block));

	memset(&s6Scan, 0, sizeof(s6Scan));
	memset(s6WatchIds, 0, sizeof(s6WatchIds));
	s6CacheNumber = 0;
	s6ScanZoneConfigFromBlock((hasBlock ? block : NULL), (hasBlock ? (int)sizeof(block) : 0), currentZone.NOT_IN_CODEPLUGDATA_indexNumber, &s6Scan.config);
	s6ScanP1InZone(&s6Scan.config, s6ScanIsInZone);
	s6Scan.memberCount = (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) ? currentZone.NOT_IN_CODEPLUGDATA_highestIndex : currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone);
	s6Scan.memberAt = s6ScanMemberAt;
	s6Scan.lookMs = s6ScanLookMs;
	s6Scan.sampleLookMs = s6ScanSampleLookMs;
	s6Scan.isDigital = s6ScanIsDigital;
	s6Scan.isSpdr = s6ScanIsSpdr;
	s6Scan.sameFrequency = s6ScanSameFrequency;
	s6Scan.heardOnFrequency = s6ScanHeardOnFrequency;
	s6Scan.isSkipped = s6ChannelHasZoneSkip; // S6 1.3.30: Skip wins over P1, and counts at once

	int16_t selected = (int16_t)codeplugGetLastUsedChannelNumberInCurrentZone();

	s6LoadedNumber = s6ShownNumber = selected;
	s6Away = false;
	s6Peeking = false;
	s6LastIcon = S6_SCAN_ICON_NONE;
	s6TunedAt = now;
	s6SettleMs = S6_SCAN_LOOK_SETTLE_MS;

	if ((s6Scan.memberCount < 1) || (s6ScanStart(&s6Scan, now, selected, &s6ScanOut) == false))
	{
		s6Scan.state = S6_SCAN_STATE_OFF;
		return false; // S6 1.5.2: nothing to scan: the channel stays as it is, with its Talkaround
	}
	uiDataGlobal.talkaround = false; // each channel sets its own when the scan comes to it

	// After a pause in the same zone: the channels left out with * stay out until the scan is turned off
	if (s6KeptZone == currentZone.NOT_IN_CODEPLUGDATA_indexNumber)
	{
		memcpy(s6Scan.nuisance, s6KeptNuisance, sizeof(s6Scan.nuisance));
		s6Scan.nuisanceCount = s6KeptNuisanceCount;
		s6Scan.nuisanceNext = s6KeptNuisanceNext;
	}
	s6NameUntil = 0;

	uiDataGlobal.Scan.active = true;
	uiDataGlobal.Scan.state = SCAN_STATE_SCANNING;
	uiDataGlobal.Scan.lastIteration = false;

	// uiChannelMode() is in the screen's code when the scan starts from a key: the receiver work waits for its end
	if (s6InTick == false)
	{
		s6ScanApply();
	}

	return true;
}

// Scan On (a side button, a Long Press of * or #, the menu): kept across a power cycle (S6 1.3.19)
static void scanStart(bool longPressBeep)
{
	s6KeptZone = S6_SCAN_NO_ZONE;
	if (s6ScanRun() == false)
	{
		menuChannelExitStatus |= MENU_STATUS_ERROR;
		return;
	}

	s6ScanOn = true;
	settingsSetOptionBit(BIT_SCAN_ON_BOOT_ENABLED, true);

	// Need to set the melody here, otherwise long press will remain silent
	// since beeps aren't allowed while scanning
	if (longPressBeep)
	{
		soundSetMelody(MELODY_KEY_LONG_BEEP);
	}
}

// Scan Off: only the user's On/Off does it (S6 1.3.19)
static void s6ScanTurnOff(void)
{
	s6ScanOn = false;
	s6NameUntil = 0;
	settingsSetOptionBit(BIT_SCAN_ON_BOOT_ENABLED, false);

	if (uiDataGlobal.Scan.active)
	{
		scanStop(true);
	}
	s6KeptZone = S6_SCAN_NO_ZONE;

	if (menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE)
	{
		uiUtilityRedrawHeaderOnly(false); // the icon goes
	}
}

void uiChannelModeScanTurnOff(void)
{
	if (s6ScanOn)
	{
		s6ScanTurnOff();
	}
}

// A call the user hears. S6 1.5.1: a muted call is no call: the scan does not stop on it
static bool s6CallHeardNow(void)
{
	return (((audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) != 0) && ((trxGetMode() != RADIO_MODE_DIGITAL) || HRC6000CallIsHeard()));
}

// A paused scan waits at least ms more
static void s6ScanWait(uint32_t ms)
{
	uint32_t at = ticksGetMillis() + ms;

	if ((int32_t)(s6ResumeAt - at) < 0)
	{
		s6ResumeAt = at;
	}
}

// Every tick of the channel screen: a paused scan goes on when nothing holds it any more
static void s6ScanResumeCheck(uiEvent_t *ev)
{
	if ((s6ScanOn == false) || uiDataGlobal.Scan.active)
	{
		return;
	}

	if ((ev->events & (KEY_EVENT | BUTTON_EVENT)) || BUTTONCHECK_DOWN(ev, BUTTON_SK1) || BUTTONCHECK_DOWN(ev, BUTTON_SK2) ||
			BUTTONCHECK_DOWN(ev, BUTTON_PTT) || (directChannelNumber > 0) ||
			monitorModeData.isEnabled || trxTransmissionEnabled)
	{
		s6ScanWait(S6_SCAN_USER_PAUSE_MS);
		return;
	}

	if (s6CallHeardNow())
	{
		s6ScanWait(S6_SCAN_HOLD_PRIORITY_MS); // a call on the selected channel: 5 s after it, as while scanning
		return;
	}

	if ((int32_t)(ticksGetMillis() - s6ResumeAt) < 0)
	{
		return;
	}

	if (s6ScanRun() == false)
	{
		s6ScanWait(S6_SCAN_USER_PAUSE_MS); // nothing to scan in this zone: the scan stays on, tried again later
	}
}

// The channel knob while the scan runs (S6 1.3.19): the next or previous channel becomes the
// selected one and its name shows for 2 s. A call being heard on another channel goes on; otherwise the receiver
// stays on the new selected channel for 2 s before the scan looks again.
static void s6ScanKnob(bool up)
{
	uint32_t now = ticksGetMillis();

	uiDataGlobal.talkaround = false;
	if (channelStepSelected(up) == false)
	{
		return;
	}
	lastHeardClearLastID();

	int16_t selected = (int16_t)codeplugGetLastUsedChannelNumberInCurrentZone();
	bool callElsewhere = (s6ScanCallInProgress(&s6Scan) && (s6Scan.home != selected));

	channelGroupLoad(selected); // S6 1.5.2: an accepted private call and its slot belong to the channel left

	memset(s6WatchIds, 0, sizeof(s6WatchIds));
	s6ScanSetSelected(&s6Scan, now, selected, &s6ScanOut);

	if (callElsewhere)
	{
		s6NameUntil = (now + S6_SCAN_USER_PAUSE_MS) | 1U; // never 0
	}
	else
	{
		s6NameUntil = ((s6NameUntil != 0) ? (now | 1U) : 0U); // S6 1.5.2: back on the channel of the call: its caller comes back too
		s6ScanUserPause(&s6Scan, now, selected, S6_SCAN_USER_PAUSE_MS, &s6ScanOut);
	}

	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
}

// A key while the scan runs: true when the scan used it. Otherwise the scan is paused and the key does its normal job.
static bool s6ScanKey(uiEvent_t *ev)
{
	int key = ev->keys.key;

	if ((BUTTONCHECK_DOWN(ev, BUTTON_SK1) == 0) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0))
	{
		// * on a channel the scan stopped on leaves it out until the scan is turned off (not the selected or P1 channel)
		if ((key == KEY_STAR) && ((s6Scan.state == S6_SCAN_STATE_CALL) || (s6Scan.state == S6_SCAN_STATE_HOLD)))
		{
			if (s6ScanNuisanceDelete(&s6Scan, ticksGetMillis(), &s6ScanOut) == false)
			{
				keyToneInstead(MELODY_NACK_BEEP); // S6 1.5.2: nothing cuts it off
			}
			keyboardReset();
			return true;
		}

		if ((key == KEY_ROTARY_INCREMENT) || (key == KEY_ROTARY_DECREMENT))
		{
			if (KEYCHECK_SHORTUP(ev->keys, key))
			{
				s6ScanKnob(key == KEY_ROTARY_INCREMENT);
			}
			return true;
		}

		// Up / Down: a Short Press pauses the scan and does its job (Zone Up/Down: the scan goes on in the new zone).
		// A Long Press with Squelch Up/Down changes the squelch of the channel shown, and the receiver stays there.
		if ((key == KEY_FRONT_UP) || (key == KEY_FRONT_DOWN))
		{
			if (KEYCHECK_SHORTUP(ev->keys, key) == false)
			{
				if ((KEYCHECK_LONGDOWN(ev->keys, key) || KEYCHECK_LONGDOWN_REPEAT(ev->keys, key)) &&
						(tytButtonsGet(TYT_BTN_UPDOWN_LONG) == TYT_UPDOWN_LONG_SQUELCH))
				{
					s6ScanUserPause(&s6Scan, ticksGetMillis(), s6ShownNumber, S6_SCAN_USER_PAUSE_MS, &s6ScanOut);
					channelSquelchStep(key == KEY_FRONT_UP);
				}
				return true;
			}
		}
	}

	scanStop(true); // paused: the receiver and the screen back on the selected channel
	s6ScanWait(S6_SCAN_USER_PAUSE_MS);
	return false;
}

// S6 1.3.23: while the zone scan runs, a call lights the screen only on P1
bool uiChannelModeScanLightAllowed(void)
{
	return ((menuSystemGetRootMenuNumber() != UI_CHANNEL_MODE) || (s6ScanActive() == false) || s6ScanCallLightAllowed(&s6Scan));
}

// S6 1.3.23: the light stays on through a P1 call and its cooldown bar; its normal count starts when the
// bar ends (the timer is held at its start value meanwhile). Keys, the knob and PTT light it as before.
static void s6ScanLightHold(void)
{
	int32_t start = (int32_t)nonVolatileSettings.backLightTimeout * 1000;

	if ((displayLightIsSwitchedOff() == false) && s6ScanHoldsLight(&s6Scan, ticksGetMillis()) && ((displayIsBacklightLit() == false) || (menuDataGlobal.lightTimer != start)))
	{
		displayLightTrigger(false);
	}
}

// S6 1.5.2 (spec 7): the green light while a scan runs: off while it searches, on only when it has stopped on a call
bool uiScanGreenLight(bool receiving)
{
	int menu = menuSystemGetCurrentMenuNumber();

	if ((uiDataGlobal.Scan.active == false) || (menu == UI_CPS) || (menu == UI_TX_SCREEN) || (menu == UI_POWER_OFF))
	{
		return receiving;
	}

	if (menuSystemGetRootMenuNumber() == UI_VFO_MODE)
	{
		return (receiving && (uiDataGlobal.Scan.state == SCAN_STATE_PAUSED));
	}

	return s6ScanGreenLight(&s6Scan, receiving);
}

// S6 1.3.21: the cooldown bar (s6ScanCooldown()); -1 when the zone scan is not running here
int16_t uiChannelModeScanCooldown(void)
{
	if ((menuSystemGetRootMenuNumber() != UI_CHANNEL_MODE) || (s6ScanActive() == false))
	{
		return -1;
	}

	return s6ScanCooldown(&s6Scan, ticksGetMillis());
}

// Every 40 ms at most, on the home screen with nothing over it: only the bar's two lines are drawn and shown
static void s6CooldownUpdate(void)
{
	static uint32_t lastAt = 0;
	uint32_t now = ticksGetMillis();

	if ((now - lastAt) < 40U)
	{
		return;
	}
	lastAt = now;

	if ((menuSystemGetCurrentMenuNumber() != UI_CHANNEL_MODE) || (uiUtilityHomeScreenIsActive() == false) ||
			uiNotificationIsVisible())
	{
		return;
	}

	(void)uiHomeScreenUpdateCooldown(uiChannelModeScanCooldown());
}

bool uiChannelModeScanIsOn(void)
{
	return (s6ScanOn && (menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE));
}

void uiChannelModeScanTxStarted(void)
{
	if (s6ScanOn && (uiDataGlobal.Scan.active == false))
	{
		s6AfterTx = true;
	}
}

#define S6_SCAN_SKIP_CHECK_MS  1000U // S6 1.3.30
static uint32_t s6SkipCheckAt = 0;

// Every tick of the channel screen while scanning, outside the screen's own code (see uiChannelMode())
static void scanning(void)
{
	uint32_t now = ticksGetMillis();
	bool settled = ((now - s6TunedAt) >= s6SettleMs);
	s6ScanHeard_t heard = { false, false, false, false };

	if (monitorModeData.isEnabled)
	{
		return; // S6 1.5.2: the scan stands still: no other channel is loaded
	}

	s6ScanApply(); // whatever a key asked for since the last tick

	// S6 1.3.30: a Zone Skip set or cleared while the scan runs counts at once (looked at
	// once a second: the stored record is read, one byte)
	if ((now - s6SkipCheckAt) >= S6_SCAN_SKIP_CHECK_MS)
	{
		s6SkipCheckAt = now;
		s6ScanSkipCheck(&s6Scan, now, &s6ScanOut);
		s6ScanApply();
		settled = ((now - s6TunedAt) >= s6SettleMs);
	}

	if (settled)
	{
		if (s6ScanWantsSignal(&s6Scan))
		{
			bool dmr = ((s6Peeking == false) && (trxGetMode() == RADIO_MODE_DIGITAL));

			// S6 1.5.2: the HR-C6000 starts a reception, and has a timeslot, only on the channel's Color Code
			heard.colorCode = (dmr && HRC6000HasGotSync());
			heard.carrier = (trxCarrierDetected(RADIO_DEVICE_PRIMARY) || heard.colorCode);
			heard.cannotPlay = (dmr && HRC6000CallCannotPlay());
		}

		heard.open = ((s6Peeking == false) && s6CallHeardNow());
	}

	s6ScanTick(&s6Scan, now, &heard, &s6ScanOut);
	s6ScanApply();
	s6ScanLightHold();

	// The priority dot blinks for a call on P1
	if ((s6LastIcon == S6_SCAN_ICON_P1) && ((now - s6BlinkAt) >= S6_SCAN_BLINK_MS))
	{
		s6BlinkAt = now;
		s6BlinkOn = !s6BlinkOn;
		s6ScanRedraw(true);
	}
}

// For the home screen's status bar: 0 no dot, 2 lit phase of the blinking dot (a call on P1). S6 1.3.23: no P2
uint8_t uiChannelModeScanPriorityDot(void)
{
	if (s6ScanActive() == false)
	{
		return 0;
	}

	return (((s6LastIcon == S6_SCAN_ICON_P1) && s6BlinkOn) ? 2 : 0);
}

bool uiChannelModeScanIsActive(void)
{
	return s6ScanActive();
}

// S6 1.3.26: the codeplug number of the channel the screen shows
static int16_t s6ShownChannel(void)
{
	return (s6ScanActive() ? s6ShownNumber : (int16_t)codeplugGetLastUsedChannelNumberInCurrentZone());
}

// S6 1.3.26: the channel has the codeplug's Zone Scan Skip (in a real zone; "All Channels" scans every channel)
static bool s6ChannelHasZoneSkip(int16_t ch)
{
	CodeplugChannel_t flags;

	if ((ch <= 0) || CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) || (codeplugAllChannelsIndexIsInUse(ch) == false))
	{
		return false;
	}

	codeplugChannelGetDataWithOffsetAndLengthForIndex(ch, &flags, CODEPLUG_CHANNEL_FLAG4_OFFSET, 1);
	return (codeplugChannelGetFlag(&flags, CHANNEL_FLAG_ZONE_SKIP) != 0);
}

// S6 1.3.26: the channel is left out with * (the running scan's list, or the one kept for a paused scan of this zone)
static bool s6ChannelIsLeftOut(int16_t ch)
{
	if (s6ScanActive())
	{
		return s6ScanListHas(s6Scan.nuisance, s6Scan.nuisanceCount, ch);
	}

	return (s6ScanOn && (s6KeptZone == currentZone.NOT_IN_CODEPLUGDATA_indexNumber) &&
			s6ScanListHas(s6KeptNuisance, s6KeptNuisanceCount, ch));
}

// S6 1.3.26: SKIP on the card, for the channel shown
bool uiChannelModeShownChannelSkipped(void)
{
	int16_t ch = s6ShownChannel();

	return ((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && (s6ChannelIsLeftOut(ch) || s6ChannelHasZoneSkip(ch)));
}

// S6 1.3.26: * on a channel which shows SKIP takes it back into the scan: out of the * list, and its Zone Scan Skip
// cleared in its record. False: the channel shows no SKIP (* does its usual job).
static bool s6TakeBackShownChannel(void)
{
	int16_t ch = s6ShownChannel();
	bool done = false;

	if (s6ChannelIsLeftOut(ch))
	{
		s6Scan.nuisanceCount = s6ScanListRemove(s6Scan.nuisance, s6Scan.nuisanceCount, &s6Scan.nuisanceNext, ch);
		s6KeptNuisanceCount = s6ScanListRemove(s6KeptNuisance, s6KeptNuisanceCount, &s6KeptNuisanceNext, ch);
		done = true;
	}

	if (s6ChannelHasZoneSkip(ch))
	{
		CodeplugChannel_t stored;

		codeplugChannelGetDataForIndex(ch, &stored);
		codeplugChannelSetFlag(&stored, CHANNEL_FLAG_ZONE_SKIP, 0);
		(void)codeplugChannelSaveDataForIndex(ch, &stored); // converts 'stored' to the codeplug form
		codeplugChannelSetFlag(currentChannelData, CHANNEL_FLAG_ZONE_SKIP, 0);
		s6CacheNumber = 0; // the scan reads it again
		done = true;
	}

	return done;
}

// S6 1.3.27: Channel Setup edits the channel the card shows (while the scan runs, the one it stopped on)
int16_t uiChannelModeCardChannel(void)
{
	if ((menuSystemGetRootMenuNumber() != UI_CHANNEL_MODE) || (currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone <= 0))
	{
		return 0;
	}

	return s6ShownChannel();
}

// S6 1.3.27: Channel Setup saved a channel. The scan reads it again; when it is the channel in use, the channel screen
// takes the new values (it loads the channel in memory when the menu is left).
void uiChannelModeChannelSaved(int16_t index, const CodeplugChannel_t *before, const CodeplugChannel_t *after)
{
	s6CacheNumber = 0;

	if ((index == uiDataGlobal.currentSelectedChannelNumber) && (currentChannelData == &channelScreenChannelData) &&
			(channelScreenChannelData.rxFreq == before->rxFreq) && (s6ScanActive() == false))
	{
		channelScreenChannelData = *after;
	}
}

// The receiver is on another channel than the one shown (its mode, slot and colour code are not the screen's)
// S6 1.3.22: the screen shows a channel the receiver is not on (not the short peeks)
bool uiChannelModeScanShowsOther(void)
{
	return (s6ScanActive() && s6Away);
}

bool uiChannelModeScanIsAway(void)
{
	return (s6ScanActive() && (s6Away || s6Peeking));
}

// S6 1.5.1: the channel the screen shows while the scan's receiver is on another one (for the tones' No Beep setting)
const CodeplugChannel_t *uiChannelModeShownData(void)
{
	return (s6ScanActive() ? &channelScreenChannelData : currentChannelData);
}

// S6 1.5.2 (spec 7): the channel in currentChannelData is the selected one: the Time Slot of an accepted private call is its
// own, not one of the other channels that the scan loads or shows
bool uiChannelModeLoadsSelected(void)
{
	return ((s6ScanActive() == false) || (((currentChannelData == &s6TunedData) ? s6LoadedNumber : s6ShownNumber) == s6Scan.selected));
}

// S6 1.5.1: a short look at the priority channel
bool uiChannelModeScanIsSampling(void)
{
	return (s6ScanActive() && ((s6Scan.state == S6_SCAN_STATE_SAMPLE_LOOK) || (s6Scan.state == S6_SCAN_STATE_SAMPLE_CONFIRM)));
}

bool uiChannelModeScanIsPeeking(void)
{
	return s6Peeking;
}

// S6 1.5.2: the channel that PTT would send on is a digital one with no Contact: PTT is refused, nothing is sent to a group that
// nobody programmed. The record of the selected channel is read: during the scan another one may be loaded. An accepted private
// call is answered; RX Only has its own refusal.
bool uiChannelModeNoContact(void)
{
	int index = codeplugGetLastUsedChannelNumberInCurrentZone();
	CodeplugChannel_t channel;
	CodeplugContact_t contact;

	if ((menuSystemGetRootMenuNumber() != UI_CHANNEL_MODE) || (currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone <= 0) || channelGroupCallIsOn(index))
	{
		return false;
	}

	codeplugChannelGetDataForIndex(index, &channel);

	return ((channel.chMode == RADIO_MODE_DIGITAL) && (codeplugChannelGetFlag(&channel, CHANNEL_FLAG_RX_ONLY) == 0) &&
			((codeplugContactGetDataForIndex(channel.contact, &contact) == false) || ((uint8_t)contact.name[0] == 0xFFU))); // 0xFF: an empty place
}

// S6 1.5.2: a private call that is accepted during a scan is answered on the channel
// where it came in: the channel of the private call whose accept box opens. 0: no scan is on.
static int16_t s6CallChannel = 0;

void uiChannelModeCallNote(void)
{
	s6CallChannel = 0;
	if (s6ScanOn && (menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE))
	{
		// the scan stands still while the box shows; a paused scan hears the selected channel
		s6CallChannel = (s6ScanActive() ? s6LoadedNumber : (int16_t)codeplugGetLastUsedChannelNumberInCurrentZone());
	}
}

// The call is accepted: its channel becomes the selected one, loaded for PTT, and the scan is off, so the radio stays there.
// Before the caller is set (acceptPrivateCall()): a channel load ends the call of another channel.
void uiChannelModeCallAccepted(void)
{
	int16_t ch = s6CallChannel;
	bool other = (ch != (int16_t)codeplugGetLastUsedChannelNumberInCurrentZone());

	s6CallChannel = 0;
	if (ch <= 0)
	{
		return;
	}

	monitorModeEnd(); // before the load: its end sets the Color Code of the channel it began on
	menuMainScanForget();

	if (other && CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
	{
		(void)codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, ch);
	}
	else if (other)
	{
		for (int i = 0; i < currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone; i++)
		{
			if (currentZone.channels[i] == ch)
			{
				(void)codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, (int16_t)i);
				break;
			}
		}
	}

	if (uiDataGlobal.Scan.active)
	{
		uiChannelModeStopScanning(); // loads the selected channel
	}
	else if (other)
	{
		uiChannelModeLoadChannelData(false); // a refused PTT stopped the scan while the box showed
	}

	// Scan Off, as the user's own
	s6ScanOn = false;
	s6AfterTx = false;
	settingsSetOptionBit(BIT_SCAN_ON_BOOT_ENABLED, false);
	s6KeptZone = S6_SCAN_NO_ZONE;
}

// PTT while scanning: true when the scan goes on, with the selected channel loaded for the transmission
bool uiChannelModeScanPtt(void)
{
	if (s6ScanActive() == false)
	{
		return false;
	}

	s6ScanScreenLeave(); // in case: the receiver work is done with the tuned channel's data

	s6ScanPtt(&s6Scan, ticksGetMillis(), true, &s6ScanOut);
	s6ScanPeekEnd();
	if (s6ShownNumber != s6Scan.selected)
	{
		s6ScanShow(s6Scan.selected);
	}
	s6ScanLoad(s6Scan.selected);

	uiDataGlobal.Scan.state = SCAN_STATE_PAUSED;
	return true;
}

// The screen is entered again (after a transmission, a message box ...): the receiver is on the shown channel
static void s6ScanScreenReentered(void)
{
	if (s6ScanOn && (uiDataGlobal.Scan.active == false))
	{
		// S6 1.3.19: back from a menu, VFO mode or a transmission: the paused scan goes on after 2 s (5 s after a transmission)
		s6ScanWait(s6AfterTx ? S6_SCAN_HOLD_PRIORITY_MS : S6_SCAN_USER_PAUSE_MS);
		s6AfterTx = false;
	}

	if (s6ScanActive() == false)
	{
		return;
	}

	s6Away = false;
	s6Peeking = false;
	s6LoadedNumber = s6ShownNumber;
	s6TunedAt = ticksGetMillis();
	s6SettleMs = S6_SCAN_LOOK_SETTLE_MS;

	if (s6Scan.state == S6_SCAN_STATE_TX)
	{
		s6ScanPtt(&s6Scan, ticksGetMillis(), false, &s6ScanOut); // 5 s on the selected channel
	}
}

// The channel knob chose another selected channel (the screen's code has loaded it): the scan goes on
static void s6ScanSelectedChanged(void)
{
	if (s6ScanActive() == false)
	{
		return;
	}

	int16_t selected = (int16_t)codeplugGetLastUsedChannelNumberInCurrentZone();

	// The receiver and the screen are on the new selected channel now, with its data in the globals
	s6Away = false;
	s6Peeking = false;
	s6LoadedNumber = s6ShownNumber = selected;
	s6TunedAt = ticksGetMillis();
	s6SettleMs = S6_SCAN_LOOK_SETTLE_MS;
	memset(s6WatchIds, 0, sizeof(s6WatchIds));
	s6ScanSetSelected(&s6Scan, ticksGetMillis(), selected, &s6ScanOut);
}

static void s6ScanStopRadio(void)
{
	bool wasActive = (s6Scan.state != S6_SCAN_STATE_OFF);

	if (s6InTick)
	{
		s6ScanScreenLeave();
		s6InTick = true; // back in the screen's code: the shown channel is loaded below
	}

	s6ScanPeekEnd();
	if (wasActive)
	{
		// S6 1.3.19: kept for a pause (s6ScanTurnOff() forgets it)
		memcpy(s6KeptNuisance, s6Scan.nuisance, sizeof(s6KeptNuisance));
		s6KeptNuisanceCount = s6Scan.nuisanceCount;
		s6KeptNuisanceNext = s6Scan.nuisanceNext;
		s6KeptZone = currentZone.NOT_IN_CODEPLUGDATA_indexNumber;
	}
	s6ScanStop(&s6Scan);
	s6NameUntil = 0;

	if (wasActive)
	{
		if (s6Away)
		{
			s6ScanContextRestore(&s6ParkedContext);
		}
		s6Away = false;
		currentChannelData = &channelScreenChannelData;

		// Back to the selected channel, on the screen and in the receiver
		uiChannelModeLoadChannelData(false);
		s6LoadedNumber = s6ShownNumber = (int16_t)codeplugGetLastUsedChannelNumberInCurrentZone();
		s6LastIcon = S6_SCAN_ICON_NONE;
	}
}
// ---- end of S6 1.3.18 zone scan ----------------------------------------------------------------------------------

// ---- S6 1.3.19: the keys' jobs, shared by the knob, Up / Down and the side buttons ----------------------------------

// The next (up) or previous channel of the zone becomes the selected one. False when the zone has one channel only.
static bool channelStepSelected(bool up)
{
	int16_t next;

	if (currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone <= 1)
	{
		return false;
	}

	if (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
	{
		// All Channels virtual zone
		next = codeplugGetLastUsedChannelInCurrentZone();
		do
		{
			next = (up ? ((next % currentZone.NOT_IN_CODEPLUGDATA_highestIndex) + 1) :
					((((next - 1) + currentZone.NOT_IN_CODEPLUGDATA_highestIndex - 1) % currentZone.NOT_IN_CODEPLUGDATA_highestIndex) + 1));
		} while (!codeplugAllChannelsIndexIsInUse(next));

		if (codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, next) == CODEPLUG_CHANNELS_MIN)
		{
			menuChannelExitStatus |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
		}
	}
	else
	{
		int n = currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone;

		next = (up ? ((codeplugGetLastUsedChannelInCurrentZone() + 1) % n) : ((codeplugGetLastUsedChannelInCurrentZone() + n - 1) % n));

		if (codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, next) == 0)
		{
			menuChannelExitStatus |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
		}
	}

	return true;
}

// Zone Up/Down (Up / Down Short Press, or a side button held with the knob)
static void channelZoneStep(bool up)
{
	uiDataGlobal.talkaround = false;
	selectPrevNextZone(up);
	menuSystemPopAllAndDisplaySpecificRootMenu(UI_CHANNEL_MODE, false);
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN; // Force screen redraw

	if (nonVolatileSettings.currentZone == 0)
	{
		menuChannelExitStatus |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
	}
}

// One squelch step of the channel shown (FM; a DMR channel has no squelch level). It is written to that channel when
// the key is released.
static void channelSquelchStep(bool up)
{
	if (currentChannelData->chMode != RADIO_MODE_ANALOG)
	{
		if (keyBeepSilentRelease == false) // once for a held key
		{
			tytButtonsPressDoesNothing(true); // S6 1.3.21: a press that does nothing here
		}
		return;
	}

	if (currentChannelData->sql == 0) // If we were using default squelch level, start the adjustment from that point.
	{
		uint32_t band = trxGetBandFromFrequency(currentChannelData->rxFreq);

		if (band >= RADIO_BANDS_TOTAL_NUM_SQUELCH)
		{
			band = currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND];
		}
		currentChannelData->sql = nonVolatileSettings.squelchDefaults[band];
	}

	if (up && (currentChannelData->sql < CODEPLUG_MAX_VARIABLE_SQUELCH))
	{
		currentChannelData->sql++;
	}
	else if ((up == false) && (currentChannelData->sql > CODEPLUG_MIN_VARIABLE_SQUELCH))
	{
		currentChannelData->sql--;
	}

	s6SqlDirty = true;
	s6SqlIndex = (s6ScanActive() ? s6ShownNumber : (int16_t)uiDataGlobal.currentSelectedChannelNumber);


	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	uiNotificationShow(NOTIFICATION_TYPE_SQUELCH, NOTIFICATION_ID_SQUELCH, 1000, NULL, false);
	uiChannelModeUpdateScreen(0);
}

// Every tick, with the shown channel's data: a squelch changed with Up / Down is written to its channel once the key is up
static void channelSquelchTrack(uiEvent_t *ev)
{
	if (ev->events & KEY_EVENT)
	{
		s6SqlKeyHeld = (((ev->keys.key == KEY_FRONT_UP) || (ev->keys.key == KEY_FRONT_DOWN)) && ((ev->keys.event & KEY_MOD_UP) == 0));
	}

	if (s6SqlDirty && (s6SqlKeyHeld == false))
	{
		int index = s6SqlIndex;

		s6SqlDirty = false;

		if ((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && (index > 0) && (index != CH_DETAILS_VFO_CHANNEL) &&
				(currentChannelData->rxFreq != 0U))
		{
			CodeplugChannel_t stored;

			codeplugChannelGetDataForIndex(index, &stored);

			if ((stored.rxFreq == currentChannelData->rxFreq) && (stored.sql != currentChannelData->sql))
			{
				stored.sql = currentChannelData->sql;
				(void)codeplugChannelSaveDataForIndex(index, &stored); // converts 'stored' to the codeplug form
				s6CacheNumber = 0; // the scan reads it again
			}
		}
	}
}

// The front Up and Down keys as the codeplug sets them (standard: Short Press Zone Up/Down, Long Press Squelch Up/Down).
// SK2 with Up / Down stays TX power.
static bool tytUpDownKeys(uiEvent_t *ev)
{
	int key = ev->keys.key;
	bool up = (key == KEY_FRONT_UP);

	if (KEYCHECK_LONGDOWN(ev->keys, key) || KEYCHECK_LONGDOWN_REPEAT(ev->keys, key))
	{
		if (tytButtonsGet(TYT_BTN_UPDOWN_LONG) == TYT_UPDOWN_LONG_SQUELCH)
		{
			channelSquelchStep(up);
		}
		else if (KEYCHECK_LONGDOWN(ev->keys, key))
		{
			tytButtonsPressDoesNothing(true); // S6 1.5.2: Unassigned
		}
		return true;
	}

	if (KEYCHECK_SHORTUP(ev->keys, key))
	{
		if (tytButtonsGet(TYT_BTN_UPDOWN_SHORT) == TYT_UPDOWN_ZONE)
		{
			channelZoneStep(up);
		}
		else
		{
			tytButtonsPressDoesNothing(true); // S6 1.5.2: Unassigned
		}
		return true;
	}

	return false;
}


static void updateTrxID(void)
{
	if (nonVolatileSettings.overrideTG != 0)
	{
		trxTalkGroupOrPcId = nonVolatileSettings.overrideTG;
	}
	else
	{
		/*
		 * VK3KYY
		 * I can't see a compelling reason to remove the TS override when changing TG
		 * The function trxUpdateTsForCurrentChannelWithSpecifiedContact(), used below, is used to handle the TS
		 *
			tsSetManualOverride(CHANNEL_CHANNEL, TS_NO_OVERRIDE);
		*/
		codeplugContactGetDataForIndex(currentChannelData->contact, &currentContactData); // S6 1.5.2: never the list's entry

		tsSetContactHasBeenOverriden(CHANNEL_CHANNEL, false);

		trxUpdateTsForCurrentChannelWithSpecifiedContact(&currentContactData);
		trxTalkGroupOrPcId = codeplugContactGetPackedId(&currentContactData);
	}
	lastHeardClearLastID();
	menuPrivateCallClear();
}

static void scanStop(bool loadChannel)
{
	int prevTS = dmrMonitorCapturedTS; // Always -1 on Simplex
	bool wasRXingDigital = ((trxGetMode() == RADIO_MODE_DIGITAL) && (slotState != DMR_STATE_IDLE) && (prevTS != -1));

	uiChannelModeStopScanning();
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	uiChannelModeUpdateScreen(0);

	// It loads the channel data when exiting scan mode (as it was partialy readed)
	if (loadChannel)
	{
		uiChannelModeLoadChannelData(false);
	}

	// We were receiving something in Digital (Duplex), but since the TS filtering is OFF, we
	// will double check if selected TS stills match the previous one, when scan was paused.
	if (wasRXingDigital && ((nonVolatileSettings.dmrCcTsFilter & DMR_TS_FILTER_PATTERN) == 0))
	{
		int retries = 120;

		// Wait a bit until the TS is detected
		watchdogRun(false); // Temporary disable the watchdog here, as it could take too much time for it.
		do
		{
			vTaskDelay((10U / portTICK_PERIOD_MS));
		}
		while ((dmrMonitorCapturedTS == -1) && (retries-- > 0));
		watchdogRun(true);

		// Okay, we can now toggle the TS, if required
		if (((dmrMonitorCapturedTS != -1) && (prevTS != -1)) && (prevTS != dmrMonitorCapturedTS))
		{
			trxSetDMRTimeSlot(trxGetDMRTimeSlot(), true);
		}
	}
}

void uiChannelModeStopScanning(void)
{
	s6ScanStopRadio(); // S6 1.3.18: the receiver and the screen back on the selected channel
	uiDataGlobal.Scan.active = false;
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN; // Force screen refresh

#if ! defined(PLATFORM_GD77S) // GD77S handle voice prompts on its own
	// Reload the channel as voice prompts aren't set while scanning

	// We're exiting scan mode, and Roaming is auto-updating, but
	// we don't want to do that right now, as the operator probably
	// stopped scanning for a good reason (Rx || Rx/Tx).
	// Hence we start tracking (location & time) from here.
	if ((nonVolatileSettings.roaming >= ROAMING_5KM) &&
			settingsLocationIsValid() &&
			(CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) == false))
	{
		uiDataGlobal.lastDistanceMillis = ticksGetMillis();
		uiDataGlobal.lastDistanceSortLocationLat = settingsLocationGetLatitude();
		uiDataGlobal.lastDistanceSortLocationLon = settingsLocationGetLongitude();
	}
#endif
}

bool uiChannelModeIsScanning(void)
{
	return uiDataGlobal.Scan.active;
}

void uiChannelModeColdStart(void)
{
	currentChannelData->rxFreq = 0U;	// Force to re-read codeplug data (needed due to "All Channels" translation)
}

// This can also be called from the VFO, on VFO -> New Channel, as currentZone could be uninitialized.
void uiChannelInitializeCurrentZone(void)
{
	// TYT project: a radio which was left on 'All Channels' goes back to its first zone
	if ((codeplugZonesGetCount() > 1) && (nonVolatileSettings.currentZone >= (codeplugZonesGetCount() - 1)))
	{
		settingsSet(nonVolatileSettings.currentZone, 0);
	}

	codeplugZoneGetDataForNumber(nonVolatileSettings.currentZone, &currentZone);
	codeplugUtilConvertBufToString(currentZone.name, currentZoneName, 16);// need to convert to zero terminated string

	if ((nonVolatileSettings.roaming != ROAMING_OFF) &&
			settingsLocationIsValid() &&
			(CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) == false))
	{
		initSortedChannels();
		uiDataGlobal.lastDistanceMillis = ticksGetMillis();
	}
}

static void quicksortChannelByDistance(channelDistance_t *channelDistances, uint16_t first, uint16_t last)
{
	channelDistance_t temp;
	uint16_t i, j, pivot;

	if(first < last)
	{
		pivot = first;
		i = first;
		j = last;

		while (i < j)
		{
			while ((channelDistances[i].distance <= channelDistances[pivot].distance) && (i < last))
			{
				i++;
			}

			while (channelDistances[j].distance > channelDistances[pivot].distance)
			{
				j--;
			}

			if (i < j)
			{
				memcpy(&temp, &channelDistances[i], sizeof(channelDistance_t));
				memcpy(&channelDistances[i], &channelDistances[j], sizeof(channelDistance_t));
				memcpy(&channelDistances[j], &temp, sizeof(channelDistance_t));
			}
		}

		memcpy(&temp, &channelDistances[pivot], sizeof(channelDistance_t));
		memcpy(&channelDistances[pivot], &channelDistances[j], sizeof(channelDistance_t));
		memcpy(&channelDistances[j], &temp, sizeof(channelDistance_t));

		if (j > 0)
		{
			quicksortChannelByDistance(channelDistances, first, (j - 1));
		}

		quicksortChannelByDistance(channelDistances, (j + 1), last);
	}
}

static void initSortedChannels(void)
{
	if (currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone > 0)
	{
		channelDistance_t channelDistances[80];// Temporary storage while sorting a zone
		CodeplugChannel_t channelData;

		for (uint16_t i = 0; i < currentZone.NOT_IN_CODEPLUGDATA_highestIndex; i++)
		{
			channelDistances[i].index = currentZone.channels[i];

			codeplugChannelGetDataForIndex(channelDistances[i].index, &channelData);
			checkChannelLocation(&channelData);

			if ((channelData.NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10 != -1) &&
					(channelData.NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10 < 65535) &&
					codeplugChannelGetFlag(&channelData, CHANNEL_FLAG_USE_LOCATION))
			{
				channelDistances[i].distance = channelData.NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10;
			}
			else
			{
				// Use large positive value for any channel which does not have a location, so that is sorted to be at the end of the list
				// Max real value is the radius of the Earth at the equator 40,075
				// This value is in steps of 0.1km   hence 50,000 * 10 is outside of the actual possible range and is used to indicate a channel with no location
				// the index value is added so that each channel with no location, is sorted correctly to retain its position in the zone, relatative to the other channels with no location

				channelDistances[i].distance = (500000 + i);
			}
		}

		quicksortChannelByDistance(channelDistances, 0U, (uint16_t)(currentZone.NOT_IN_CODEPLUGDATA_highestIndex - 1));

		for (uint16_t i = 0; i < currentZone.NOT_IN_CODEPLUGDATA_highestIndex; i++)
		{
			currentZone.channels[i] = channelDistances[i].index;
		}

		uiDataGlobal.lastDistanceSortLocationLat = settingsLocationGetLatitude();
		uiDataGlobal.lastDistanceSortLocationLon = settingsLocationGetLongitude();
	}
}


#if defined(PLATFORM_GD77S)
bool uiChannelModeTransmitDTMFContactForGD77S(void)
{
	if (GD77SParameters.uiMode == GD77S_UIMODE_DTMF_CONTACTS)
	{
		if (GD77SParameters.dtmfListCount > 0)
		{
			// start dtmf sequence
			if(dtmfSequenceIsKeying() == false)
			{
				CodeplugDTMFContact_t dtmfContact;


				codeplugDTMFContactGetDataForNumber(GD77SParameters.dtmfListSelected + 1, &dtmfContact);
				dtmfSequencePrepare(dtmfContact.code, true);
			}
			else
			{
				dtmfSequenceStop();
				dtmfSequenceTick(false);
				dtmfSequenceReset();
			}
		}

		return true;
	}

	return false;
}

void toggleTimeslotForGD77S(void)
{
	if (trxGetMode() == RADIO_MODE_DIGITAL)
	{
		// Toggle timeslot
		trxSetDMRTimeSlot(1 - trxGetDMRTimeSlot(), true);
		tsSetManualOverride(CHANNEL_CHANNEL, (trxGetDMRTimeSlot() + 1));

		audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
		HRC6000ClearActiveDMRID();
		lastHeardClearLastID();
		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
		uiChannelModeUpdateScreen(0);
	}
}

void uiChannelModeHeartBeatActivityForGD77S(uiEvent_t *ev)
{
	static const uint32_t periods[] = { 6000, 100, 100, 100, 100, 100 };
	static const uint32_t periodsScan[] = { 2000, 50, 2000, 50, 2000, 50 };
	static uint8_t        beatRoll = 0;
	static uint32_t       mTime = 0;

	// <paranoid_mode>
	//   We use real time GPIO readouts, as LED could be turned on/off by another task.
	// </paranoid_mode>
	if ((LedRead(LED_RED) || LedRead(LED_GREEN)) // Any led is ON
			&& (trxTransmissionEnabled || (uiDataGlobal.DTMFContactList.isKeying) || (ev->buttons & BUTTON_PTT) || (audioAmpGetStatus() & (AUDIO_AMP_CHANNEL_RF | AUDIO_AMP_CHANNEL_BEEP | AUDIO_AMP_CHANNEL_PROMPT)) || trxCarrierDetected() || ev->hasEvent)) // we're transmitting, or receiving, or user interaction.
	{
		// Turn off the red LED, if not transmitting
		if (LedRead(LED_RED) // Red is ON
				&& ((uiDataGlobal.DTMFContactList.isKeying == false) && ((trxTransmissionEnabled == false) || ((ev->buttons & BUTTON_PTT) == 0)))) // No TX
		{
			if ((rxPowerSavingIsRxOn() == false) && (ev->hasEvent == false))
			{
				rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);
			}

			LedWrite(LED_RED, 0);
		}

		// Turn off the green LED, if not receiving, or no AF output
		if (LedRead(LED_GREEN)) // Green is ON
		{
			if ((trxTransmissionEnabled || (uiDataGlobal.DTMFContactList.isKeying) || (ev->buttons & BUTTON_PTT))
					|| ((trxGetMode() == RADIO_MODE_DIGITAL) && (slotState != DMR_STATE_IDLE))
					|| (((audioAmpGetStatus() & (AUDIO_AMP_CHANNEL_RF | AUDIO_AMP_CHANNEL_BEEP | AUDIO_AMP_CHANNEL_PROMPT)) != 0) || trxCarrierDetected()))
			{
				if ((ev->buttons & BUTTON_PTT) && (trxTransmissionEnabled == false)) // RX Only or Out of Band
				{
					if ((rxPowerSavingIsRxOn() == false) && (ev->hasEvent == false))
					{
						rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);
					}

					LedWrite(LED_GREEN, 0);
				}
			}
			else
			{
				if ((rxPowerSavingIsRxOn() == false) && (ev->hasEvent == false))
				{
					rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);
				}

				LedWrite(LED_GREEN, 0);
			}
		}

		// Reset pattern sequence
		beatRoll = 0;
		// And update the timer for the next first starting (OFF for 5 seconds) blink sequence.
		mTime = ev->time;
		return;
	}

	if (!rxPowerSavingIsRxOn())
	{
		return;
	}

	// Nothing is happening, blink
	if (((trxTransmissionEnabled == false) && (uiDataGlobal.DTMFContactList.isKeying == false) && ((ev->buttons & BUTTON_PTT) == 0))
			&& ((ev->hasEvent == false) && ((audioAmpGetStatus() & (AUDIO_AMP_CHANNEL_RF | AUDIO_AMP_CHANNEL_BEEP | AUDIO_AMP_CHANNEL_PROMPT)) == 0) && (trxCarrierDetected() == false)))
	{
		// Blink both LEDs to have Orange color
		if ((ev->time - mTime) > (uiDataGlobal.Scan.active ? periodsScan[beatRoll] : periods[beatRoll]))
		{
			if ((nonVolatileSettings.ecoLevel > 0) && (ev->hasEvent == false))
			{
				rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);
			}

			mTime = ev->time;
			beatRoll = (beatRoll + 1) % (uiDataGlobal.Scan.active ? (sizeof(periodsScan) / sizeof(periodsScan[0])) : (sizeof(periods) / sizeof(periods[0])));
			LedWrite(LED_RED, (beatRoll % 2));
			LedWrite(LED_GREEN, (beatRoll % 2));
		}
	}
	else
	{
		// Reset pattern sequence
		beatRoll = 0;
		// And update the timer for the next first starting (OFF for 5 seconds) blink sequence.
		mTime = ev->time;
	}
}

static uint16_t getCurrentChannelInCurrentZoneForGD77S(void)
{
	int16_t chanIdx = codeplugGetLastUsedChannelInCurrentZone();
	return (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) ? chanIdx : (chanIdx + 1));
}

static void checkAndUpdateSelectedChannelForGD77S(uint16_t chanNum, bool forceSpeech)
{
	bool updateDisplay = false;

	if(CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
	{
		GD77SParameters.channelOutOfBounds = false;
		if (codeplugAllChannelsIndexIsInUse(chanNum))
		{
			if (chanNum != codeplugGetLastUsedChannelInCurrentZone())
			{
				codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, chanNum);
				uiChannelModeLoadChannelData(false);
				updateDisplay = true;
			}
		}
		else
		{
			GD77SParameters.channelOutOfBounds = true;
		}
	}
	else
	{
		if ((chanNum - 1) < currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone)
		{
			GD77SParameters.channelOutOfBounds = false;
			if ((chanNum - 1) != codeplugGetLastUsedChannelInCurrentZone())
			{
				codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, (chanNum - 1));
				uiChannelModeLoadChannelData(false);
				updateDisplay = true;
			}
		}
		else
		{
			GD77SParameters.channelOutOfBounds = true;
		}
	}

	// Prevent TXing while an invalid channel is selected
	if (getCurrentChannelInCurrentZoneForGD77S() != chanNum)
	{
		PTTLocked = true;
	}
	else
	{
		if (PTTLocked)
		{
			PTTLocked = false;
			forceSpeech = true;
		}
	}

	if (updateDisplay || forceSpeech)
	{
		// Remove TS override when a new channel is selected, otherwise it will be set until the zone is changed.
		if (updateDisplay && (tsGetManualOverride(CHANNEL_CHANNEL) != 0))
		{
			tsSetManualOverride(CHANNEL_CHANNEL, TS_NO_OVERRIDE);
		}

		if (GD77SParameters.channelOutOfBounds == false)
		{
			char buf[17];

			codeplugUtilConvertBufToString(currentChannelData->name, buf, 16);
		}

		if (!forceSpeech)
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			uiChannelModeUpdateScreen(0);
		}
	}
}

static void buildSpeechChannelDetailsForGD77S()
{
	char buf[17];

	codeplugUtilConvertBufToString(currentChannelData->name, buf, 16);


	if (trxGetMode() == RADIO_MODE_DIGITAL)
	{
	}
	else
	{
		CodeplugCSSTypes_t type = codeplugGetCSSType(currentChannelData->rxTone);

		type = codeplugGetCSSType(currentChannelData->txTone);
	}
}

static void buildSpeechUiModeForGD77S(GD77S_UIMODES_t uiMode)
{
	char buf[17];


	switch (uiMode)
	{
		case GD77S_UIMODE_TG_OR_SQUELCH: // Channel
			codeplugUtilConvertBufToString(currentChannelData->name, buf, 16);

			break;

		case GD77S_UIMODE_SCAN: // Scan
			break;

		case GD77S_UIMODE_TS: // Timeslot
			break;

		case GD77S_UIMODE_CC: // Color code
			break;

		case GD77S_UIMODE_FILTER: // DMR/Analog filter
			break;

		case GD77S_UIMODE_DTMF_CONTACTS:
			if (GD77SParameters.dtmfListCount > 0)
			{
				CodeplugDTMFContact_t dtmfContact;

				codeplugDTMFContactGetDataForNumber(GD77SParameters.dtmfListSelected + 1, &dtmfContact);
				codeplugUtilConvertBufToString(dtmfContact.name, buf, 16);
			}
			break;

		case GD77S_UIMODE_ZONE: // Zone
			break;

		case GD77S_UIMODE_POWER: // Power
			break;

		case GD77S_UIMODE_ECO:
			break;

		case GD77S_UIMODE_MAX:
			break;
	}
}

static void handleEventForGD77S(uiEvent_t *ev)
{
	if (ev->events & ROTARY_EVENT)
	{
		if (dtmfSequenceIsKeying())
		{
			dtmfSequenceStop();
		}

		if (!trxTransmissionEnabled && (ev->rotary > 0))
		{
			if (uiDataGlobal.Scan.active)
			{
				scanStop(false);
			}

			settingsSet(nonVolatileSettings.overrideTG, 0);
			checkAndUpdateSelectedChannelForGD77S(ev->rotary, false);
			HRC6000ClearActiveDMRID();
			lastHeardClearLastID();
		}
	}

	if (handleMonitorMode(ev))
	{
		return;
	}

	if (ev->events & BUTTON_EVENT)
	{
		if (dtmfSequenceIsKeying() && (ev->buttons & (BUTTON_SK1 | BUTTON_SK2 | BUTTON_ORANGE)))
		{
			dtmfSequenceStop();
		}

		if (BUTTONCHECK_SHORTUP(ev, BUTTON_ORANGE) && uiDataGlobal.Scan.active)
		{
			scanStop(false);

			buildSpeechUiModeForGD77S(GD77S_UIMODE_SCAN);
			return;
		}

		if (BUTTONCHECK_LONGDOWN(ev, BUTTON_ORANGE) && (uiDataGlobal.DTMFContactList.isKeying == false))
		{
			return;
		}
		else if (BUTTONCHECK_SHORTUP(ev, BUTTON_ORANGE) && (uiDataGlobal.DTMFContactList.isKeying == false))
		{
			voicePrompt_t vp = NUM_VOICE_PROMPTS;
			const char *vpString = NULL;

			GD77SParameters.uiMode = (GD77S_UIMODES_t) (GD77SParameters.uiMode + 1) % GD77S_UIMODE_MAX;

			//skip over Digital controls if the radio is in Analog mode
			if (trxGetMode() == RADIO_MODE_ANALOG)
			{
				// Analog
				if ((GD77SParameters.uiMode == GD77S_UIMODE_TS) ||
					(GD77SParameters.uiMode == GD77S_UIMODE_CC))
				{
					GD77SParameters.uiMode = GD77S_UIMODE_FILTER;
				}
			}
			else
			{
				// digital
				if (GD77SParameters.uiMode == GD77S_UIMODE_DTMF_CONTACTS)
				{
					GD77SParameters.uiMode = GD77S_UIMODE_ZONE;
				}
			}

			switch (GD77SParameters.uiMode)
			{
				case GD77S_UIMODE_TG_OR_SQUELCH: // Channel Mode
					if (trxGetMode() == RADIO_MODE_DIGITAL)
					{
						vp = PROMPT_CHANNEL_MODE;
					}
					else
					{
						vpString = currentLanguage->squelch;
					}
					break;

				case GD77S_UIMODE_SCAN:
					vp = PROMPT_SCAN_MODE;
					break;

				case GD77S_UIMODE_TS: // Timeslot Mode
					vp = PROMPT_TIMESLOT_MODE;
					break;

				case GD77S_UIMODE_CC: // ColorCode Mode
					vp = PROMPT_COLORCODE_MODE;
					break;

				case GD77S_UIMODE_FILTER: // DMR/Analog Filter
					vp = PROMPT_FILTER_MODE;
					break;

				case GD77S_UIMODE_DTMF_CONTACTS:
					vpString = currentLanguage->dtmf_contact_list;
					break;

				case GD77S_UIMODE_ZONE: // Zone Mode
					vp = PROMPT_ZONE_MODE;
					break;

				case GD77S_UIMODE_POWER: // Power Mode
					vp = PROMPT_POWER_MODE;
					break;

				case GD77S_UIMODE_ECO:
					vp = PROMPT_ECO_MODE;
					break;

				case GD77S_UIMODE_MAX:
					break;
			}

			if ((vp != NUM_VOICE_PROMPTS) || (vpString != NULL))
			{
				buildSpeechUiModeForGD77S(GD77SParameters.uiMode);
			}
		}
		else if (BUTTONCHECK_LONGDOWN(ev, BUTTON_SK1) && (monitorModeData.isEnabled == false) && (uiDataGlobal.DTMFContactList.isKeying == false))
		{
			if (GD77SParameters.channelOutOfBounds == false)
			{
				buildSpeechChannelDetailsForGD77S();
			}
		}
		else if (BUTTONCHECK_SHORTUP(ev, BUTTON_SK1) && (uiDataGlobal.DTMFContactList.isKeying == false))
		{
			switch (GD77SParameters.uiMode)
			{
				case GD77S_UIMODE_TG_OR_SQUELCH:
					if (trxGetMode() == RADIO_MODE_DIGITAL)
					{
						// Next in TGList
						if (nonVolatileSettings.overrideTG == 0)
						{
							settingsIncrement(nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE], 1);
							if (nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE] > (currentRxGroupData.NOT_IN_CODEPLUG_numTGsInGroup - 1))
							{
								settingsSet(nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE], 0);
							}
						}
						settingsSet(nonVolatileSettings.overrideTG, 0);// setting the override TG to 0 indicates the TG is not overridden
						menuPrivateCallClear();
						updateTrxID();
						uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
						uiChannelModeUpdateScreen(0);
					}
					else
					{
						if(currentChannelData->sql == 0)			//If we were using default squelch level
						{
							currentChannelData->sql = nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]];			//start the adjustment from that point.
						}

						if (currentChannelData->sql < CODEPLUG_MAX_VARIABLE_SQUELCH)
						{
							currentChannelData->sql++;
						}

					}
					break;

				case GD77S_UIMODE_SCAN:
					if (uiDataGlobal.Scan.active)
					{
						scanStop(false);
					}
					else
					{
						scanStart(false);
					}

					break;

				case GD77S_UIMODE_TS:
					if (trxGetMode() == RADIO_MODE_DIGITAL)
					{
						toggleTimeslotForGD77S();
					}
					break;

				case GD77S_UIMODE_CC:
					if (trxGetMode() == RADIO_MODE_DIGITAL)
					{
						if (currentChannelData->txColor < 15)
						{
							currentChannelData->txColor++;
							trxSetDMRColourCode(currentChannelData->txColor);
						}

					}
					break;

				case GD77S_UIMODE_FILTER:
					if (trxGetMode() == RADIO_MODE_DIGITAL)
					{
						if (nonVolatileSettings.dmrDestinationFilter < NUM_DMR_DESTINATION_FILTER_LEVELS - 1)
						{
							settingsIncrement(nonVolatileSettings.dmrDestinationFilter, 1);
							HRC6000InitDigitalDmrRx();
							audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
						}
					}
					else
					{
						if (nonVolatileSettings.analogFilterLevel < NUM_ANALOG_FILTER_LEVELS - 1)
						{
							settingsIncrement(nonVolatileSettings.analogFilterLevel, 1);
							trxSetAnalogFilterLevel(nonVolatileSettings.analogFilterLevel);
						}
					}

					buildSpeechUiModeForGD77S(GD77SParameters.uiMode);
					break;

				case GD77S_UIMODE_DTMF_CONTACTS:
					// select next DTMF contact and spell it
					if (GD77SParameters.dtmfListCount > 0)
					{
						GD77SParameters.dtmfListSelected = (GD77SParameters.dtmfListSelected + 1) % GD77SParameters.dtmfListCount;
					}
					buildSpeechUiModeForGD77S(GD77SParameters.uiMode);
					break;

				case GD77S_UIMODE_ZONE: // Zones
					// No "All Channels" on GD77S
					nonVolatileSettings.currentZone = (nonVolatileSettings.currentZone + 1) % (codeplugZonesGetCount() - 1);

					settingsSet(nonVolatileSettings.overrideTG, 0); // remove any TG override
					tsSetManualOverride(CHANNEL_CHANNEL, TS_NO_OVERRIDE);
					currentChannelData->rxFreq = 0U; // Flag to the Channel screen that the channel data is now invalid and needs to be reloaded

					menuSystemPopAllAndDisplaySpecificRootMenu(UI_CHANNEL_MODE, true);
					checkAndUpdateSelectedChannelForGD77S(rotarySwitchGetPosition(), false);
					GD77SParameters.uiMode = GD77S_UIMODE_ZONE;

					break;

				case GD77S_UIMODE_POWER: // Power
					increasePowerLevel(true);// true = Allow 5W++
					break;

				case GD77S_UIMODE_ECO:
					if (nonVolatileSettings.ecoLevel < ECO_LEVEL_MAX)
					{
						settingsIncrement(nonVolatileSettings.ecoLevel, 1);
						rxPowerSavingSetLevel(nonVolatileSettings.ecoLevel);
					}
					buildSpeechUiModeForGD77S(GD77SParameters.uiMode);
					break;

				case GD77S_UIMODE_MAX:
					break;
			}
		}
		else if (BUTTONCHECK_LONGDOWN(ev, BUTTON_SK2) && (monitorModeData.isEnabled == false) && (uiDataGlobal.DTMFContactList.isKeying == false))
		{
			uint32_t tg = (LinkHead->talkGroupOrPcId & 0xFFFFFF);

			// If Blue button is long pressed during reception it sets the Tx TG to the incoming TG
			if (uiDataGlobal.isDisplayingQSOData && BUTTONCHECK_DOWN(ev, BUTTON_SK2) && (trxGetMode() == RADIO_MODE_DIGITAL) &&
					((trxTalkGroupOrPcId != tg) ||
							((dmrMonitorCapturedTS != -1) && (dmrMonitorCapturedTS != trxGetDMRTimeSlot())) ||
							(trxGetDMRColourCode() != currentChannelData->txColor)))
			{
				lastHeardClearLastID();

				// Set TS to overriden TS
				if ((dmrMonitorCapturedTS != -1) && (dmrMonitorCapturedTS != trxGetDMRTimeSlot()))
				{
					trxSetDMRTimeSlot(dmrMonitorCapturedTS, true);
					tsSetManualOverride(CHANNEL_CHANNEL, (dmrMonitorCapturedTS + 1));
				}
				if (trxTalkGroupOrPcId != tg)
				{
					if ((tg >> 24) & PC_CALL_FLAG)
					{
						acceptPrivateCall(tg & 0xffffff, -1);
					}
					else
					{
						trxTalkGroupOrPcId = tg;
						settingsSet(nonVolatileSettings.overrideTG, trxTalkGroupOrPcId);
					}
				}

				currentChannelData->txColor = trxGetDMRColourCode();// Set the CC to the current CC, which may have been determined by the CC finding algorithm in C6000.c

				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				uiChannelModeUpdateScreen(0);

				return;
			}
		}
		else if (BUTTONCHECK_SHORTUP(ev, BUTTON_SK2) && (uiDataGlobal.DTMFContactList.isKeying == false))
		{
			switch (GD77SParameters.uiMode)
			{
				case GD77S_UIMODE_TG_OR_SQUELCH: // Previous in TGList
					if (trxGetMode() == RADIO_MODE_DIGITAL)
					{
						// To Do change TG in on same channel freq
						if (nonVolatileSettings.overrideTG == 0)
						{
							settingsDecrement(nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE], 1);
							if (nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE] < 0)
							{
								settingsSet(nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE], (int16_t) (currentRxGroupData.NOT_IN_CODEPLUG_numTGsInGroup - 1));
							}
						}
						settingsSet(nonVolatileSettings.overrideTG, 0);// setting the override TG to 0 indicates the TG is not overridden
						menuPrivateCallClear();
						updateTrxID();
						uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
						uiChannelModeUpdateScreen(0);
					}
					else
					{
						if(currentChannelData->sql == 0)			//If we were using default squelch level
						{
							currentChannelData->sql = nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]];			//start the adjustment from that point.
						}

						if (currentChannelData->sql > CODEPLUG_MIN_VARIABLE_SQUELCH)
						{
							currentChannelData->sql--;
						}

					}
					break;

				case GD77S_UIMODE_SCAN:
					if (uiDataGlobal.Scan.active)
					{
						// if we are scanning and down key is pressed then enter current channel into nuisance delete array.
						if(uiDataGlobal.Scan.state == SCAN_STATE_PAUSED)
						{
							// There is two channels available in the Zone, just stop scanning
							if (uiDataGlobal.Scan.nuisanceDeleteIndex == (uiDataGlobal.Scan.availableChannelsCount - 2))
							{
								uiDataGlobal.Scan.lastIteration = true;
							}

							uiDataGlobal.Scan.nuisanceDelete[uiDataGlobal.Scan.nuisanceDeleteIndex] = uiDataGlobal.currentSelectedChannelNumber;
							uiDataGlobal.Scan.nuisanceDeleteIndex = (uiDataGlobal.Scan.nuisanceDeleteIndex + 1) % MAX_ZONE_SCAN_NUISANCE_CHANNELS;
							uiDataGlobal.Scan.timer.timeout = SCAN_SKIP_CHANNEL_INTERVAL;	//force scan to continue;
							uiDataGlobal.Scan.state = SCAN_STATE_SCANNING;
							return;
						}

						// Left key reverses the scan direction
						if (uiDataGlobal.Scan.state == SCAN_STATE_SCANNING)
						{
							uiDataGlobal.Scan.direction *= -1;
							return;
						}
					}
					break;

				case GD77S_UIMODE_TS:
					if (trxGetMode() == RADIO_MODE_DIGITAL)
					{
						toggleTimeslotForGD77S();
					}
					break;

				case GD77S_UIMODE_CC:
					if (trxGetMode() == RADIO_MODE_DIGITAL)
					{
						if (currentChannelData->txColor > 0)
						{
							currentChannelData->txColor--;
							trxSetDMRColourCode(currentChannelData->txColor);
						}

					}
					break;

				case GD77S_UIMODE_FILTER:
					if (trxGetMode() == RADIO_MODE_DIGITAL)
					{
						if (nonVolatileSettings.dmrDestinationFilter > DMR_DESTINATION_FILTER_NONE)
						{
							settingsDecrement(nonVolatileSettings.dmrDestinationFilter, 1);
							HRC6000InitDigitalDmrRx();
							audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
						}
					}
					else
					{
						if (nonVolatileSettings.analogFilterLevel > ANALOG_FILTER_NONE)
						{
							settingsDecrement(nonVolatileSettings.analogFilterLevel, 1);
							trxSetAnalogFilterLevel(nonVolatileSettings.analogFilterLevel);
						}
					}

					buildSpeechUiModeForGD77S(GD77SParameters.uiMode);
					break;

				case GD77S_UIMODE_DTMF_CONTACTS:
					// select previous DTMF contact and spell it
					if (GD77SParameters.dtmfListCount > 0)
					{
						GD77SParameters.dtmfListSelected = (GD77SParameters.dtmfListSelected + GD77SParameters.dtmfListCount - 1) % GD77SParameters.dtmfListCount;
					}
					buildSpeechUiModeForGD77S(GD77SParameters.uiMode);
					break;

				case GD77S_UIMODE_ZONE: // Zones
					// No "All Channels" on GD77S
					nonVolatileSettings.currentZone = (nonVolatileSettings.currentZone + (codeplugZonesGetCount() - 1) - 1) % (codeplugZonesGetCount() - 1);

					settingsSet(nonVolatileSettings.overrideTG, 0); // remove any TG override
					tsSetManualOverride(CHANNEL_CHANNEL, TS_NO_OVERRIDE);
					currentChannelData->rxFreq = 0U; // Flag to the Channel screeen that the channel data is now invalid and needs to be reloaded

					menuSystemPopAllAndDisplaySpecificRootMenu(UI_CHANNEL_MODE, true);
					checkAndUpdateSelectedChannelForGD77S(rotarySwitchGetPosition(), false);
					GD77SParameters.uiMode = GD77S_UIMODE_ZONE;

					break;

				case GD77S_UIMODE_POWER: // Power
					decreasePowerLevel();
					break;

				case GD77S_UIMODE_ECO:
					if (nonVolatileSettings.ecoLevel > 0)
					{
						settingsDecrement(nonVolatileSettings.ecoLevel, 1);
						rxPowerSavingSetLevel(nonVolatileSettings.ecoLevel);
					}
					buildSpeechUiModeForGD77S(GD77SParameters.uiMode);
					break;

				case GD77S_UIMODE_MAX:
					break;
			}
		}
	}
}
#endif // PLATFORM_GD77S
