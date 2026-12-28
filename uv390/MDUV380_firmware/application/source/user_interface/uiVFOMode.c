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
#include "hardware/HR-C6000.h"
#if defined(PLATFORM_MD9600) || defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#include "hardware/radioHardwareInterface.h"
#endif
#include "functions/trx.h"
#include "functions/codeplug.h"

#include "functions/rxPowerSaving.h"
#include "functions/spectrum.h"   /* SCANPROF_*: dev-only scan-step profiler, no-ops otherwise */
#include "functions/scanreject.h" /* the fast reject; compiles to nothing in a stock build */
#include "functions/s6_vfo_pair.h" /* S6 1.3.57: TX keeps its gap when RX is retuned */
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiTelemetry.h"
#include "user_interface/uiHomeScreen.h"
#include "utils.h"
#if defined(ENABLE_SPDR)
#include "functions/s6_spdr_channel.h"
#endif

typedef enum
{
	VFO_SELECTED_FREQUENCY_INPUT_RX,
	VFO_SELECTED_FREQUENCY_INPUT_TX
} vfoSelectedFrequencyInput_t;

typedef enum
{
	VFO_SCREEN_OPERATION_NORMAL,
	VFO_SCREEN_OPERATION_SCAN
} vfoScreenOperationMode_t;

// internal prototypes
static void handleEvent(uiEvent_t *ev);
static void vfoButtonsRun(uint8_t function);
static void vfoBackToChannel(void);

// S6 1.3.54: the VFO holds the SPDR type (copied with an SPDR record): its type cannot be changed on the radio
static inline bool s6VfoIsSpdr(void)
{
#if defined(ENABLE_SPDR)
	return ((currentChannelData != NULL) && s6SpdrChannelIs(currentChannelData->NOT_IN_CODEPLUG_flag));
#else
	return false;
#endif
}
static void vfoRedToChannel(void);
static void vfoScanStart(void);
static bool vfoUpDownKeys(uiEvent_t *ev);
static bool vfoTypeDigit(int digit);
static void vfoTypedActs(void);
static bool vfoKnobWithSideButton(uiEvent_t *ev, bool up);
static void vfoSquelchStep(bool up);
#if defined(HAS_TELEMETRY)
static bool telemetryRxIsDisplayable(void);
static bool telemetryRxDraw(void);
#endif
static void handleQuickMenuEvent(uiEvent_t *ev);
static void updateQuickMenuScreen(bool isFirstRun);
static void updateFrequency(int frequency);
static void stepFrequency(int increment);
static void toneScan(void);
static void scanning(void);
static void scanInit(void);
static void updateTrxID(void );
static void vfoTune(void);
static void setCurrentFreqToScanLimits(void);
static void handleUpKey(uiEvent_t *ev);
static void handleDownKey(uiEvent_t *ev);
static void clearNuisance(void);

static vfoSelectedFrequencyInput_t selectedFreq = VFO_SELECTED_FREQUENCY_INPUT_RX;

static const int SCAN_TONE_INTERVAL = 200;//time between each tone for lowest tone. (higher tones take less time.)
static uint8_t scanToneIndex = 0;
static CodeplugCSSTypes_t toneScanType = CSS_TYPE_CTCSS;
static CodeplugCSSTypes_t toneScanCSS = CSS_TYPE_NONE; // Here, CSS_NONE means *ALL* CSS types
static uint16_t prevCSSTone = (CODEPLUG_CSS_TONE_NONE - 1);

static vfoScreenOperationMode_t screenOperationMode[2] = { VFO_SCREEN_OPERATION_NORMAL, VFO_SCREEN_OPERATION_NORMAL };// For VFO A and B

static menuStatus_t menuVFOExitStatus = MENU_STATUS_SUCCESS;
static menuStatus_t menuQuickVFOExitStatus = MENU_STATUS_SUCCESS;

static bool vfoSetupChanged = false; // S6 1.5.2: VFO Setup changed the record; the radio has the old values
static bool quickmenuNewChannelHandled = false; // Quickmenu new channel confirmation window

#if defined(ENABLE_SPECTRUM)
// DEV: sweep the settling interval at runtime instead of reflashing per candidate.
// See spectrum.h. 0 = the stock SCAN_FREQ_CHANGE_SETTLING_INTERVAL.
#define SCAN_SETTLING_INTERVAL_ACTIVE \
	((spectrumScanSettleTicks != 0) ? (int)spectrumScanSettleTicks : SCAN_FREQ_CHANGE_SETTLING_INTERVAL)
#else
#define SCAN_SETTLING_INTERVAL_ACTIVE  SCAN_FREQ_CHANGE_SETTLING_INTERVAL
#endif

#if defined(ENABLE_FAST_SCAN)
// MEASURED on an MD-UV390 (DWT cycle counter, CPS 0xA9): one full VFO screen redraw costs
// ~15.8 ms -- about 3.3 ms drawing into the frame buffer and ~12.5 ms blitting all 40 KB
// of it to the LCD over the FSMC. Doing that once per frequency-scan step is what made a
// scan step cost `dwell + 18 ms` regardless of the dwell (the other ~2.2 ms is
// trxSetFrequency), so at the 6 ms dwell the display was two thirds of the scan.
//
// It is also far more often than anyone can read. During a frequency scan the readout is
// therefore refreshed on a wall clock instead of once per step. 100 ms is 10 fps, which
// still reads as continuous, and cuts the redraw to roughly every twelfth step at 6 ms.
//
// Scan.refreshOnEveryStep (set by scanInit() when the scan range is one step wide) still
// forces a redraw every step: there the frequency is not moving, so the readout is the
// only thing showing that anything is happening at all.
#define VFO_SCAN_DISPLAY_INTERVAL_MS  100
static ticksTimer_t vfoScanDisplayTimer = { 0, 0 };
#endif

static uint8_t previousVFONumber = 0xFF; // Keep track of the currently loaded channel data


// Public interface
menuStatus_t uiVFOMode(uiEvent_t *ev, bool isFirstRun)
{
	static uint32_t m = 0, curm = 0;

	if (isFirstRun)
	{
#if ! defined(PLATFORM_GD77S)
		// We're coming back from the lock screen (hence no channel init is needed, at all).
		bool isLockMenu = (menuSystemGetPreviouslyPushedMenuNumber(true) == UI_LOCK_SCREEN);
		if (isLockMenu || lockscreenIsRearming)
		{
			if (isLockMenu)
			{
				menuSystemGetPreviouslyPushedMenuNumber(false); // Clear the previous lock screen trace
			}

			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			uiVFOModeUpdateScreen(0);

			return MENU_STATUS_SUCCESS;
		}
#endif

		uiDataGlobal.FreqEnter.index = 0;

		uiDataGlobal.isDisplayingQSOData = false;
		if (nonVolatileSettings.initialMenuNumber != UI_VFO_MODE)
		{
			channelGroupEnterVfo(); // S6 1.5.2: a channel's private call ends; the VFO's own group is back
			uiDataGlobal.talkaround = false; // S6 1.5.2: here only: the VFO's Talkaround stays until the VFO is left, also after a transmission
		}
		settingsSet(nonVolatileSettings.initialMenuNumber, (uint8_t) UI_VFO_MODE);
		uiDataGlobal.displayQSOStatePrev = QSO_DISPLAY_IDLE;
		currentChannelData = &settingsVFOChannel[nonVolatileSettings.currentVFONumber];
		// S6 1.3.23: the VFO keeps its own power, in its VFO record (byte 25; 0 reads as the top power)

		uiDataGlobal.currentSelectedChannelNumber = CH_DETAILS_VFO_CHANNEL;// This is not a regular channel. Its the special VFO channel!
		vfoSetupChanged = false;

#if defined(PLATFORM_MD9600)
		// This could happen if a MK22 codeplug containing 220MHz channel(s) has been flashed.
		if ((trxGetBandFromFrequency(currentChannelData->rxFreq) == FREQUENCY_OUT_OF_BAND) || (trxGetBandFromFrequency(currentChannelData->txFreq) == FREQUENCY_OUT_OF_BAND))
		{
			currentChannelData->rxFreq = OUT_OF_BAND_FALLBACK_FREQUENCY;
			currentChannelData->txFreq = OUT_OF_BAND_FALLBACK_FREQUENCY;
		}
#endif

		radioSetTRxDevice(RADIO_DEVICE_PRIMARY);
		vfoTune();

#if defined(PLATFORM_MD2017)
		if (true)
		{
			radioSetTRxDevice(RADIO_DEVICE_SECONDARY);
			CodeplugChannel_t *secondaryChannel = &settingsVFOChannel[1 - nonVolatileSettings.currentVFONumber];
			radioSetFrequency(secondaryChannel->rxFreq, false);
			trxSetModeAndBandwidth(secondaryChannel->chMode, (codeplugChannelGetFlag(secondaryChannel, CHANNEL_FLAG_BW_25K) != 0));
			radioSetTRxDevice(RADIO_DEVICE_PRIMARY);
		}
#endif

		//Need to load the Rx group if specified even if TG is currently overridden as we may need it later when the left or right button is pressed
		if (currentChannelData->rxGroupList != 0)
		{
			if (currentChannelData->rxGroupList != lastLoadedRxGroup)
			{
				if (codeplugRxGroupGetDataForIndex(currentChannelData->rxGroupList, &currentRxGroupData))
				{
					lastLoadedRxGroup = currentChannelData->rxGroupList;
				}
				else
				{
					lastLoadedRxGroup = -1;
				}
			}
		}
		else
		{
			memset(&currentRxGroupData, 0xFF, sizeof(CodeplugRxGroup_t));// If the VFO doesnt have an Rx Group ( TG List) the global var needs to be cleared, otherwise it contains the data from the previous screen e.g. Channel screen
			lastLoadedRxGroup = -1;
		}

		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;

		lastHeardClearLastID();

		menuSystemGetPreviouslyPushedMenuNumber(false); // S6 1.3.24: its value went with the voice prompts, the call stays (it empties that place of the menu stack)

		uiVFOModeLoadChannelData();

		if ((uiDataGlobal.displayQSOState == QSO_DISPLAY_CALLER_DATA) && (trxGetMode() == RADIO_MODE_ANALOG))
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
		}

		freqEnterReset();
		uiVFOModeUpdateScreen(0);
		settingsSetVFODirty();


		if (screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN)
		{
			// Refresh on every step if scan boundaries is equal to one frequency step.
			uiDataGlobal.Scan.refreshOnEveryStep = ((nonVolatileSettings.vfoScanHigh[nonVolatileSettings.currentVFONumber] - nonVolatileSettings.vfoScanLow[nonVolatileSettings.currentVFONumber]) <= VFO_FREQ_STEP_TABLE[(currentChannelData->VFOflag5 >> 4)]);
		}


		menuVFOExitStatus = MENU_STATUS_SUCCESS;
	}
	else
	{
		menuVFOExitStatus = MENU_STATUS_SUCCESS;

#if ! defined(PLATFORM_GD77S)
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

			// We are entering digits, so update the screen as we have a cursor to blink
			if ((uiDataGlobal.FreqEnter.index > 0) && ((ev->time - curm) > 300))
			{
				curm = ev->time;
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN; // Redraw will happen just below
			}


			// is there an incoming DMR signal
			if ((uiDataGlobal.displayQSOState != QSO_DISPLAY_IDLE) || updateLHDisplay)
			{
				if (updateLHDisplay)
				{
					uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				}

				uiVFOModeUpdateScreen(0);
			}
			else
			{
				if ((ev->time - m) > RSSI_UPDATE_COUNTER_RELOAD)
				{
					if (rxPowerSavingIsRxOn())
					{
						bool doRendering = true;
#if defined(HAS_TELEMETRY)
						bool telemetryUpdated = false;
#endif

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
						if (telemetryRxIsDisplayable())
						{
							telemetryUpdated = telemetryRxDraw();
						}
#endif

						// Only render the second row which contains the bar graph, if we're not scanning,
						// as there is no need to redraw the rest of the screen
						if (doRendering)
						{
							if (uiNotificationIsVisible())
							{
								displayRender();
							}
							else
							{
								displayRenderRows(((uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state == SCAN_STATE_PAUSED)) ? 0 : 1), 2);
#if defined(HAS_TELEMETRY)
								if (telemetryUpdated)
								{
									displayRenderRows(TELEMETRY_RX_FIRST_ROW(TELEMETRY_Y_POS_RX_VFO), TELEMETRY_RX_LAST_ROW(TELEMETRY_Y_POS_RX_VFO));
									if (uiDataGlobal.isDisplayingQSOData == false)
									{
										displayRenderRows(TELEMETRY_HISTORY_FIRST_ROW(TELEMETRY_HISTORY_Y_POS_VFO), TELEMETRY_HISTORY_LAST_ROW(TELEMETRY_HISTORY_Y_POS_VFO, TELEMETRY_HISTORY_HEIGHT_VFO));
									}
								}
#endif
							}
						}
					}

					m = ev->time;
				}

			}

			if (uiDataGlobal.Scan.toneActive)
			{
				toneScan();
			}

#if ! (defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017))
			if (uiDataGlobal.Scan.active)
			{
				scanning();
			}
#endif
		}
		else
		{
			if (ev->hasEvent)
			{
				// S6 1.3.26: "the red button always allows the user to back out of VFO and to channel mode":
				// from every state (a scan, a tone scan, digits being typed), at once (its press, not its
				// release: the scans stop on a key's press). With a side button held Red keeps its other jobs.
				if ((ev->events & KEY_EVENT) && (ev->keys.key == KEY_RED) && ((ev->keys.event & KEY_MOD_LONG) == 0) &&
						(BUTTONCHECK_DOWN(ev, BUTTON_SK1) == 0) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) &&
						(uiDataGlobal.Scan.active || uiDataGlobal.Scan.toneActive || (uiDataGlobal.FreqEnter.index != 0) ||
								(screenOperationMode[nonVolatileSettings.currentVFONumber] != VFO_SCREEN_OPERATION_NORMAL) ||
								(selectedFreq != VFO_SELECTED_FREQUENCY_INPUT_RX)))
				{
					vfoRedToChannel();
					keyboardReset();
					return MENU_STATUS_SUCCESS;
				}

				// Scanning barrier
				if (uiDataGlobal.Scan.toneActive)
				{
					// Left key (alone) reverse tone scan direction
					if ((ev->events & KEY_EVENT) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0))
					{
						if (
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380)
								(ev->keys.key == KEY_FRONT_DOWN)
#else
								(ev->keys.key == KEY_LEFT)
#endif
						)
						{
							uiDataGlobal.Scan.direction *= -1;
							keyboardReset();
							return MENU_STATUS_SUCCESS;
						}
					}

#if defined(PLATFORM_RD5R) // virtual ORANGE button will be implemented later, this CPP will be removed then.
					if ((ev->keys.key != 0) && (ev->keys.event & KEY_MOD_UP))
#else
					// PTT key is already handled in main().
					if (((ev->events & BUTTON_EVENT) && BUTTONCHECK_SHORTUP(ev, BUTTON_ORANGE)) ||
							((ev->keys.key != 0) && (ev->keys.event & KEY_MOD_UP)))
#endif
					{
						uiVFOModeStopScanning();
					}

					return MENU_STATUS_SUCCESS;
				}

				handleEvent(ev);
			}
		}

#if defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
		if (uiDataGlobal.Scan.active)
		{
			SCANPROF_START(tScan);
			scanning();
			SCANPROF_END(SCANPROF_SCANNING, tScan);
		}
#endif
	}
	return menuVFOExitStatus;
}

#if defined(HAS_TELEMETRY)
// The frequencies input is using the areas of the Rx technical data
static bool telemetryRxIsDisplayable(void)
{
	return (uiDataGlobal.FreqEnter.index == 0);
}

// The caller's data could use the line of the signal strength history graph
static bool telemetryRxDraw(void)
{
	return uiUtilityDrawTelemetryRx(TELEMETRY_Y_POS_RX_VFO, (uiDataGlobal.isDisplayingQSOData ? -1 : TELEMETRY_HISTORY_Y_POS_VFO), TELEMETRY_HISTORY_HEIGHT_VFO);
}
#endif

// S6 1.3.17: the VFO is drawn in the main screen's frame. S6 1.3.25: in all of its states (scan, scan limits, tone
// scan, typing a TX frequency).
void uiVFOModeUpdateScreen(int txTimeSecs)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];

	// Only render the header, then wait for the next run
	// Otherwise the screen could remain blank if TG and PC are == 0
	// since uiDataGlobal.displayQSOState won't be set to QSO_DISPLAY_IDLE
	if ((trxGetMode() == RADIO_MODE_DIGITAL) && (HRC6000GetReceivedTgOrPcId() == 0) &&
			((uiDataGlobal.displayQSOState == QSO_DISPLAY_CALLER_DATA) || (uiDataGlobal.displayQSOState == QSO_DISPLAY_CALLER_DATA_UPDATE)))
	{
		uiUtilityRedrawHeaderOnly(false);
		return;
	}

	// We're currently entering scan freq limits, and it shouldn't be overridden by QSO data
	if (((screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN) && (uiDataGlobal.FreqEnter.index != 0))
			&& ((uiDataGlobal.displayQSOState == QSO_DISPLAY_CALLER_DATA) || (uiDataGlobal.displayQSOState == QSO_DISPLAY_CALLER_DATA_UPDATE)))
	{
		// We will not restore the previous QSO Data as a new caller just arose.
		uiDataGlobal.displayQSOStatePrev = QSO_DISPLAY_DEFAULT_SCREEN;
		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	}

	// S6 1.3.25: every state of the VFO in the main screen's frame (the classic drawing is gone).
	{
		uiUtilityVfoView_t view = { .state = HOME_VFO_NORMAL, .entryText = NULL, .cursor = -1, .topRightText = NULL,
				.detailText = NULL, .limitLow = NULL, .limitHigh = NULL };
		char low[12];
		char high[12];
		char detail[40];
		const char *d = uiDataGlobal.FreqEnter.digits;

		if (screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN)
		{
			if (uiDataGlobal.FreqEnter.index != 0)
			{
				// The scan limits being typed: digits 0..5 LOW, 6..11 HIGH
				snprintf(low, sizeof(low), "%c%c%c.%c%c%c", d[0], d[1], d[2], d[3], d[4], d[5]);
				snprintf(high, sizeof(high), "%c%c%c.%c%c%c", d[6], d[7], d[8], d[9], d[10], d[11]);
				view.state = HOME_VFO_SCAN_LIMITS;
				view.limitLow = low;
				view.limitHigh = high;
				view.cursor = ((uiDataGlobal.FreqEnter.index < FREQ_ENTER_DIGITS_MAX) ? (int8_t)uiDataGlobal.FreqEnter.index : -1);
			}
			else
			{
				// The scan between its limits: the arrow between them is the direction
				uint32_t lo = nonVolatileSettings.vfoScanLow[nonVolatileSettings.currentVFONumber];
				uint32_t hi = nonVolatileSettings.vfoScanHigh[nonVolatileSettings.currentVFONumber];

				snprintf(detail, sizeof(detail), "%u.%03u %c %u.%03u", (unsigned int)(lo / 100000U), (unsigned int)((lo % 100000U) / 100U),
						((uiDataGlobal.Scan.direction > 0) ? '>' : '<'), (unsigned int)(hi / 100000U), (unsigned int)((hi % 100000U) / 100U));
				view.state = HOME_VFO_SCAN;
				view.topRightText = ((uiDataGlobal.Scan.direction > 0) ? "UP" : "DOWN");
				view.detailText = detail;
			}
		}
		else if (uiDataGlobal.Scan.toneActive)
		{
			if (toneScanType == CSS_TYPE_CTCSS)
			{
				snprintf(detail, sizeof(detail), "trying %d.%d Hz", (currentChannelData->rxTone / 10), (currentChannelData->rxTone % 10));
				view.topRightText = "CTCSS";
			}
			else if (toneScanType & CSS_TYPE_DCS)
			{
				dcsPrintf(detail, sizeof(detail), "trying ", currentChannelData->rxTone);
				view.topRightText = "DCS";
			}
			else
			{
				snprintf(detail, sizeof(detail), "%s", "TONE ERROR");
			}
			view.state = HOME_VFO_TONE_SCAN;
			view.detailText = detail;
		}
		else if (uiDataGlobal.FreqEnter.index != 0)
		{
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%c%c%c.%c%c%c%c%c", d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
			view.entryText = buffer;

			if (selectedFreq == VFO_SELECTED_FREQUENCY_INPUT_TX)
			{
				uint32_t rx = currentChannelData->rxFreq;

				snprintf(detail, sizeof(detail), "RX %u.%04u", (unsigned int)(rx / 100000U), (unsigned int)((rx % 100000U) / 10U));
				view.state = HOME_VFO_TX_ENTRY;
				view.detailText = detail;
				view.cursor = ((uiDataGlobal.FreqEnter.index < 8) ? (int8_t)uiDataGlobal.FreqEnter.index : -1);
			}
		}

		switch(uiDataGlobal.displayQSOState)
		{
			case QSO_DISPLAY_DEFAULT_SCREEN:
				lastHeardClearLastID();
				uiDataGlobal.displayQSOStatePrev = QSO_DISPLAY_DEFAULT_SCREEN;
				uiDataGlobal.isDisplayingQSOData = false;
				uiDataGlobal.receivedPcId = 0x00;

				if (ticksTimerIsEnabled(&uiDataGlobal.DMRLastTalkerOnScreen.timer))
				{
					ticksTimerReset(&uiDataGlobal.DMRLastTalkerOnScreen.timer);
					uiDataGlobal.DMRLastTalkerOnScreen.visible = false;
				}

				uiUtilityHomeScreenDrawVFO(txTimeSecs, false, &view);
				displayRender();
				break;

			case QSO_DISPLAY_CALLER_DATA:
			case QSO_DISPLAY_CALLER_DATA_UPDATE:
				uiDataGlobal.displayQSOStatePrev = QSO_DISPLAY_CALLER_DATA;
				uiDataGlobal.isDisplayingQSOData = true;
				uiUtilityHomeScreenDrawVFO(txTimeSecs, true, &view);
				displayRender();
				break;

			case QSO_DISPLAY_IDLE:
				break;
		}
	}

	uiDataGlobal.displayQSOState = QSO_DISPLAY_IDLE;
}

bool uiVFOModeIsTXFocused(void)
{
	return (selectedFreq == VFO_SELECTED_FREQUENCY_INPUT_TX);
}


void uiVFOModeStopScanning(void)
{
#if defined(ENABLE_FAST_SCAN) || defined(ENABLE_SPECTRUM)
	/* Put the RSSI filter back.
	 *
	 * Unconditional on purpose: this is the single exit of the scan, and the conditions that
	 * chose the value on the way in (analog, reject enabled) can all have
	 * changed while scanning. Testing them again here would be a second chance to get the
	 * bracket wrong, and the failure it protects against is silent -- a non-stock
	 * rssi_ct_u left behind does not break reception, it just makes the S-meter twitchier
	 * than the user set it to, which is exactly the kind of thing nobody traces back.
	 * The write costs nothing when the value is already stock: radioWriteReg2byte() drops
	 * it on the register cache. */
	radioSetRssiCountDefault();
#endif

	if (uiDataGlobal.Scan.toneActive)
	{
		if (prevCSSTone != (CODEPLUG_CSS_TONE_NONE - 1))
		{
			currentChannelData->rxTone = prevCSSTone;
			prevCSSTone = (CODEPLUG_CSS_TONE_NONE - 1);
		}

		trxSetRxCSS(RADIO_DEVICE_PRIMARY, currentChannelData->rxTone);
		uiDataGlobal.Scan.toneActive = false;
		trxSetAnalogFilterLevel(nonVolatileSettings.analogFilterLevel);// Restore the filter setting after the tone scan
	}

	uiDataGlobal.Scan.active = false;
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;

	uiVFOModeUpdateScreen(0); // Needs to redraw the screen now

}

// S6 1.3.57: a frequency the radio can tune (its hardware range; no other check, the firmware is unlocked)
static bool vfoCanTune(uint32_t freq)
{
	return ((freq != 0U) && (trxGetBandFromFrequency(freq) != FREQUENCY_OUT_OF_BAND));
}

// The radio on the VFO's frequencies, Talkaround with them
static void vfoTune(void)
{
	trxSetFrequency(currentChannelData->rxFreq, (uiDataGlobal.talkaround ? currentChannelData->rxFreq : currentChannelData->txFreq),
			(((currentChannelData->chMode == RADIO_MODE_DIGITAL) && codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_FORCE_DMO)) ? DMR_MODE_DMO : DMR_MODE_AUTO));
}

// S6 1.5.2: VFO Setup changes the record only; the radio takes it when the VFO's screen is back, or at a PTT before that
void uiVFOModeSetupChanged(void)
{
	vfoSetupChanged = true;
}

void uiVFOModeApplySetup(void)
{
	if (vfoSetupChanged && (menuSystemGetRootMenuNumber() == UI_VFO_MODE))
	{
		vfoSetupChanged = false;
		vfoTune();
		uiVFOModeLoadChannelData();
	}
}

static void updateFrequency(int frequency)
{
	if (selectedFreq == VFO_SELECTED_FREQUENCY_INPUT_TX)
	{
		if (trxGetBandFromFrequency(frequency) != FREQUENCY_OUT_OF_BAND)
		{
			currentChannelData->txFreq = frequency;
			vfoTune();
			keyToneInstead(MELODY_ACK_BEEP);
		}
	}
	else
	{
		if (trxGetBandFromFrequency(frequency) != FREQUENCY_OUT_OF_BAND)
		{
			uint32_t tx;
			// S6 1.3.57: TX keeps its gap from RX; a TX the radio cannot tune becomes RX, with the error beep
			bool kept = s6VfoPairTx(currentChannelData->rxFreq, currentChannelData->txFreq, (uint32_t)frequency, vfoCanTune, &tx);

			currentChannelData->rxFreq = frequency;
			currentChannelData->txFreq = tx;
			vfoTune();
			keyToneInstead(kept ? MELODY_ACK_BEEP : MELODY_ERROR_BEEP);
		}
		else
		{
			keyToneInstead(MELODY_ERROR_BEEP);
		}
	}

	if (vfoPrivateCallIsOn() == false) // S6 1.5.2: an accepted call stays, and with it no second box
	{
		menuPrivateCallClear();
	}
	settingsSetVFODirty();
}

void uiVFOModeLoadChannelData(void)
{
	// S6 1.3.26: RX Only is not a VFO setting: a flag left there (by the old "Channel to VFO") is cleared
	if ((currentChannelData == &settingsVFOChannel[nonVolatileSettings.currentVFONumber]) &&
			(codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_RX_ONLY) != 0))
	{
		codeplugChannelSetFlag(currentChannelData, CHANNEL_FLAG_RX_ONLY, 0);
		settingsSetVFODirty();
	}

	trxSetModeAndBandwidth(currentChannelData->chMode, (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K) != 0));

	if (currentChannelData->chMode == RADIO_MODE_ANALOG)
	{

		if (!uiDataGlobal.Scan.toneActive)
		{
			trxSetRxCSS(RADIO_DEVICE_PRIMARY, currentChannelData->rxTone);
		}

		if (uiDataGlobal.Scan.active == false)
		{
			uiDataGlobal.Scan.state = SCAN_STATE_SCANNING;
		}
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
						(((nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN) == 0)
								&& ((HRC6000CCIsHeld() == false) || (previousVFONumber != nonVolatileSettings.currentVFONumber)))))
		{
			trxSetDMRColourCode(currentChannelData->txColor);
			HRC6000ClearColorCodeSynchronisation();
		}

		if (nonVolatileSettings.overrideTG == 0)
		{
			uiVFOLoadContact(&currentContactData);

			trxTalkGroupOrPcId = codeplugContactGetPackedId(&currentContactData);
			trxUpdateTsForCurrentChannelWithSpecifiedContact(&currentContactData);
		}
		else
		{
			int manTS = tsGetManualOverrideFromCurrentChannel();

			trxTalkGroupOrPcId = nonVolatileSettings.overrideTG;
			trxSetDMRTimeSlot((manTS ? (manTS - 1) : codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_TIMESLOT_TWO)), true);
		}
	}

	if (uiDataGlobal.Scan.active == false)
	{
	}

	previousVFONumber = nonVolatileSettings.currentVFONumber;
}

// S6 1.5.2 (spec 4.5): whom a digital VFO calls: the Contact chosen in it, and All Call when none is chosen (or its place
// is empty). Never a group of the RX Group List: that one only decides what is heard.
void uiVFOLoadContact(CodeplugContact_t *contact)
{
	if ((codeplugContactGetDataForIndex(currentChannelData->contact, contact) == false) || ((uint8_t)contact->name[0] == 0xFFU) || (contact->name[0] == 0) ||
			(contact->tgNumber == 0) || (contact->tgNumber > ALL_CALL_VALUE))
	{
		contact->tgNumber = ALL_CALL_VALUE;
		contact->callType = CONTACT_CALLTYPE_ALL;
		contact->reserve1 = 0xFF; // the VFO's own time slot
		contact->NOT_IN_CODEPLUGDATA_indexNumber = -1;
		codeplugUtilConvertStringToBuf((char *)currentLanguage->all_call, contact->name, 16);
	}
}

static void toggleAnalogBandwidth(void)
{
	uint8_t bw25k = codeplugChannelSetFlag(currentChannelData, CHANNEL_FLAG_BW_25K, !(codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K)));

	nextKeyBeepMelody = (int16_t *)(bw25k ? MELODY_KEY_BEEP_FIRST_ITEM : MELODY_BEEP_LOW_SHORT); // S6 1.5.2: spec 5, Switched on / off

	trxSetModeAndBandwidth(RADIO_MODE_ANALOG, (bw25k != 0));
}

static void handleEvent(uiEvent_t *ev)
{

	if (uiDataGlobal.Scan.active && (ev->events & KEY_EVENT))
	{
		if (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0)
		{
			// Right key sets the current frequency as a 'nuisance' frequency.
			if((uiDataGlobal.Scan.state == SCAN_STATE_PAUSED) &&
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380)
					(ev->keys.key == KEY_STAR)
#else
					(ev->keys.key == KEY_RIGHT)
#endif
			)
			{
				uiDataGlobal.Scan.nuisanceDelete[uiDataGlobal.Scan.nuisanceDeleteIndex] = currentChannelData->rxFreq;
				uiDataGlobal.Scan.nuisanceDeleteIndex = (uiDataGlobal.Scan.nuisanceDeleteIndex + 1) % MAX_ZONE_SCAN_NUISANCE_CHANNELS;
				uiDataGlobal.Scan.timer.timeout = SCAN_SKIP_CHANNEL_INTERVAL;//force scan to continue;
				uiDataGlobal.Scan.state = SCAN_STATE_SCANNING;
				keyboardReset();
				return;
			}

			// Left key reverses the scan direction
			if (
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380)
					(ev->keys.key == KEY_FRONT_DOWN)
#else
					(ev->keys.key == KEY_LEFT)
#endif
			)
			{
				uiDataGlobal.Scan.direction *= -1;
				keyboardReset();
				return;
			}
		}

		// Stop the scan on any key except UP/ROTARY_INC without SK2 (allows scan to be manually continued)
		// or SK2 on its own (allows Backlight to be triggered)
		if (
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				(((
						(ev->keys.key == KEY_FRONT_UP)
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
						|| (ev->keys.key == KEY_ROTARY_INCREMENT)
#endif
					) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) &&
						(screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN)) == false)
#else // NOT STM32 PLATFORMS, a.k.a MK22 HTs, and MD9600
				(((ev->keys.key == KEY_UP) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) &&
						(screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN)) == false)
#endif
		)
		{
			uiVFOModeStopScanning();
			keyboardReset();
			return;
		}
	}

	if (ev->events & FUNCTION_EVENT)
	{
		if (ev->function == FUNC_START_SCANNING)
		{
			vfoScanStart();
			return;
		}
		else if (ev->function == FUNC_REDRAW)
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			uiVFOModeUpdateScreen(0);
			return;
		}
	}

	if (handleMonitorMode(ev))
	{
		return;
	}

	// S6 1.3.26: the side buttons run the same functions as on the channel screen (Scan: the VFO's scan)
	if (tytButtonsHandleSideButtons(ev, vfoButtonsRun))
	{
		return;
	}

	if (ev->events & KEY_EVENT)
	{
		int keyval = 99;
		bool keyTaken = true; // false: no function took this key
		static bool downDeleted = false; // S6 1.5.2: Down deleted a digit: this press does nothing more

		if (KEYCHECK_PRESS(ev->keys, KEY_DECREASE) && ((ev->keys.event & KEY_MOD_LONG) == 0))
		{
			downDeleted = false;
		}
		if (downDeleted && (ev->keys.key == KEY_DECREASE) && ((ev->keys.event & KEY_MOD_UP) || (uiDataGlobal.FreqEnter.index == 0)))
		{
			return;
		}

		if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
		{
			if (BUTTONCHECK_DOWN(ev, BUTTON_SK1) || BUTTONCHECK_DOWN(ev, BUTTON_SK2))
			{
				keyPressDoesNothing(ev); // S6 1.5.2: neither has a function with Green
				return;
			}
			else
			{
				if (uiDataGlobal.FreqEnter.index == 0)
				{
					menuMainOpenOnVfoSetup(); // S6 1.3.26: Menu on the VFO screen opens VFO Setup
					menuSystemPushNewMenu(MENU_MAIN_MENU);
					return;
				}
			}
		}

		if (uiDataGlobal.FreqEnter.index == 0)
		{
#if defined(PLATFORM_MD9600)
			if (KEYCHECK_LONGDOWN(ev->keys, KEY_GREEN))
			{
				if (uiDataGlobal.Scan.active)
				{
					uiVFOModeStopScanning();
				}

				// S6 1.3.42: the Quick Menu is gone (refused since 1.3.17)

				// Trick to beep (AudioAssist), since ORANGE button doesn't produce any beep event
				ev->keys.event |= KEY_MOD_UP;
				ev->keys.key = 127;
				menuVFOExitStatus |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
				// End Trick
				return;
			}
			else
#endif
			// S6 1.3.26: Up / Down as on the channel screen (Short Press: the frequency step, the VFO's job in
			// the place of the zone; Long Press: squelch as the codeplug sets it)
			if ((uiDataGlobal.Scan.active == false) && vfoUpDownKeys(ev))
			{
				return;
			}

			// S6 1.3.26: the knob with a side button held, as on the channel screen (TX Power, Talkgroup; Zone: no zones)
			if ((KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_INCREMENT) || KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_DECREMENT)) &&
					vfoKnobWithSideButton(ev, (ev->keys.key == KEY_ROTARY_INCREMENT)))
			{
				return;
			}

			// S6 1.3.26: * and # Long Press run their codeplug function, as on the channel screen; left Unassigned: the error
			// beep.
			if ((KEYCHECK_LONGDOWN(ev->keys, KEY_STAR) && (KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_STAR) == false)) ||
					(KEYCHECK_LONGDOWN(ev->keys, KEY_HASH) && (KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_HASH) == false)))
			{
				uint8_t function = tytButtonsGet((ev->keys.key == KEY_STAR) ? TYT_BTN_STAR_LONG : TYT_BTN_HASH_LONG);

				if (function != TYT_FN_UNASSIGNED)
				{
					vfoButtonsRun(function);
				}
				else
				{
					tytButtonsPressDoesNothing(true);
				}
				return;
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_HASH))
			{
				if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
				{
					menuSystemPushNewMenu(MENU_CONTACT_QUICKLIST);
				}
				else
				{
					menuVFOExitStatus |= MENU_STATUS_ERROR; // S6 1.3.24: # alone opened the keypad entry of a TG or ID, which is gone
				}
				return;
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_STAR))
			{
				if (BUTTONCHECK_DOWN(ev, BUTTON_SK2) && s6VfoIsSpdr())
				{
					menuVFOExitStatus |= MENU_STATUS_ERROR; // S6 1.3.54: a VFO with the SPDR type stays SPDR
				}
				else if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
				{
					if (trxGetMode() == RADIO_MODE_ANALOG)
					{
						currentChannelData->chMode = RADIO_MODE_DIGITAL;
						uiVFOModeLoadChannelData();
						updateTrxID();

						menuVFOExitStatus |= MENU_STATUS_FORCE_FIRST;
					}
					else
					{
						currentChannelData->chMode = RADIO_MODE_ANALOG;
						trxSetModeAndBandwidth(currentChannelData->chMode, (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K) != 0));
					}

					uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				}
				else
				{
					if (trxGetMode() == RADIO_MODE_DIGITAL)
					{
						// Toggle TimeSlot
						trxSetDMRTimeSlot(1 - trxGetDMRTimeSlot(), true);
						tsSetManualOverride(((Channel_t)nonVolatileSettings.currentVFONumber), (trxGetDMRTimeSlot() + 1));

						if ((nonVolatileSettings.overrideTG == 0) && (currentContactData.reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00)
						{
							tsSetContactHasBeenOverriden(((Channel_t)nonVolatileSettings.currentVFONumber), true);
						}

						audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
						lastHeardClearLastID();
						uiDataGlobal.displayQSOState = uiDataGlobal.displayQSOStatePrev;
						uiVFOModeUpdateScreen(0);

						if (trxGetDMRTimeSlot() == 0)
						{
							menuVFOExitStatus |= MENU_STATUS_FORCE_FIRST;
						}
					}
					else
					{
						toggleAnalogBandwidth();
						uiDataGlobal.displayQSOState = uiDataGlobal.displayQSOStatePrev;
						headerRowIsDirty = true;
						uiVFOModeUpdateScreen(0);
					}
				}
			}
			else if (
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
					KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_DECREMENT)
#if defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
					|| KEYCHECK_SHORTUP(ev->keys, KEY_FRONT_DOWN)
#endif
#else
					KEYCHECK_SHORTUP(ev->keys, KEY_DOWN) || KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_DOWN)
#endif
			)
			{
				handleDownKey(ev);
				return;
			}
			else if (
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
					KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_INCREMENT)
#if defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
					|| KEYCHECK_SHORTUP(ev->keys, KEY_FRONT_UP)
#endif
#else
					KEYCHECK_SHORTUP(ev->keys, KEY_UP) || KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_UP)
#endif
			)
			{
				handleUpKey(ev);
				return;
			}
			// S6 1.3.26: Up held no longer starts the scan (a side button set to Scan, or Menu > Radio > Scan, does; Up / Down
			// held is the squelch, vfoUpDownKeys())
			else if (KEYCHECK_LONGDOWN(ev->keys, KEY_RED) && (KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_RED) == false))
			{
				// S6 1.5.2: there is one VFO: Red held alone does what a short press does (heldKeyActsAsShort())
				if (BUTTONCHECK_DOWN(ev, BUTTON_SK1))
				{
					uiChannelModeOrVFOModeThemeDaytimeChange(false, false);
				}
				return;
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
			{
				if (BUTTONCHECK_DOWN(ev, BUTTON_SK1))
				{
					uiChannelModeOrVFOModeThemeDaytimeChange(true, false);
					return;
				}
				if (BUTTONCHECK_DOWN(ev, BUTTON_SK2) && vfoPrivateCallIsOn())
				{
					vfoPrivateCallEnd(); // S6 1.5.2: back to the VFO's own Contact, or to the group chosen by hand before it
					updateTrxID();
					uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;// Force redraw
					menuPrivateCallClear();
					uiVFOModeUpdateScreen(0);
					return;// The event has been handled
				}

#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801A) || defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				if ((trxGetMode() == RADIO_MODE_DIGITAL) && (audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF))
				{
					HRC6000ClearActiveDMRID();
				}
				menuVFOExitStatus |= MENU_STATUS_FORCE_FIRST;// Audible signal that the Channel screen has been selected
				menuSystemSetCurrentMenu(UI_CHANNEL_MODE);
#endif
				return;
			}
#if defined(PLATFORM_DM1801) || defined(PLATFORM_RD5R)
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_VFO_MR))
			{
				if ((trxGetMode() == RADIO_MODE_DIGITAL) && (audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF))
				{
					HRC6000ClearActiveDMRID();
				}
				menuVFOExitStatus |= MENU_STATUS_FORCE_FIRST;// Audible signal that the Channel screen has been selected
				menuSystemSetCurrentMenu(UI_CHANNEL_MODE);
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
					menuVFOExitStatus |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
					// End Trick
				}

				return;
			}
#endif
			else if (KEYCHECK_LONGDOWN(ev->keys, KEY_INCREASE) && BUTTONCHECK_DOWN(ev, BUTTON_SK2)) // set as KEY_RIGHT on some platforms + SK2
			{
				// Long press allows the 5W+ power setting to be selected immediately
				if (increasePowerLevel(true))
				{
					headerRowIsDirty = true;
				}
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_INCREASE)) // set as KEY_RIGHT on some platforms
			{
				if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
				{
					if (increasePowerLevel(false))
					{
						headerRowIsDirty = true;
					}
				}
				else if (uiDataGlobal.Scan.active)
				{
					handleUpKey(ev);      //Up key while scan paused continues the scan
				}
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_DECREASE) || (KEYCHECK_LONGDOWN(ev->keys, KEY_DECREASE) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))) // S6 1.5.2: a held key steps once too, as Up
			{
				if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
				{
					if (decreasePowerLevel())
					{
						headerRowIsDirty = true;
					}

					if (trxGetPowerLevel() == 0)
					{
						menuVFOExitStatus |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
					}
				}
			}
			else if (KEYCHECK_LONGDOWN(ev->keys, KEY_0) && (KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_0) == false))
			{
				tytButtonsPressDoesNothing(true); // S6 1.5.2: the error beep
				return;
			}
			else
			{
				keyTaken = false;
			}
		}
		else // (uiDataGlobal.FreqEnter.index == 0)
		{
			if (KEYCHECK_PRESS(ev->keys, KEY_DECREASE)) // set as KEY_LEFT on some platforms
			{
				downDeleted = true;
				uiDataGlobal.FreqEnter.index--;
				uiDataGlobal.FreqEnter.digits[uiDataGlobal.FreqEnter.index] = '-';
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
			{
				freqEnterReset(); // S6 1.5.2: with the Key tone: Red clears
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
			{
				if (screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_NORMAL)
				{
					int newFrequency = freqEnterRead(0, 8, false);

					if (trxGetBandFromFrequency(newFrequency) != FREQUENCY_OUT_OF_BAND)
					{
						updateFrequency(newFrequency);
						HRC6000ClearColorCodeSynchronisation();
						freqEnterReset();
					}
					else
					{
						keyToneInstead(MELODY_ERROR_BEEP);
					}

					uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				}
				else if (screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN)
				{
					// Complete frequencies with zeros

					// Low
					if (uiDataGlobal.FreqEnter.index > 0 && uiDataGlobal.FreqEnter.index < 6)
					{
						memset(uiDataGlobal.FreqEnter.digits + uiDataGlobal.FreqEnter.index, '0', (6 - uiDataGlobal.FreqEnter.index) - 1);
						uiDataGlobal.FreqEnter.index = 5;
						keyval = 0;
					} // High
					else if (uiDataGlobal.FreqEnter.index > 6 && uiDataGlobal.FreqEnter.index < 12)
					{
						memset(uiDataGlobal.FreqEnter.digits + uiDataGlobal.FreqEnter.index, '0', (6 - (uiDataGlobal.FreqEnter.index - 6)) - 1);
						uiDataGlobal.FreqEnter.index = 11;
						keyval = 0;
					}
					else
					{
						keyToneInstead(MELODY_ERROR_BEEP); // six digits: the second frequency is still to come
					}
				}
			}
			else
			{
				keyTaken = false;
			}
		}

		// S6 1.5.2 (spec 5.1 no. 8a): a digit shows when it goes down; the last one acts when it is let go, with the tone that
		// says what happened. A digit that is not taken (0 as the first one, or with a side button held) does nothing
		static bool digitTaken = false;
		bool isDigit = ((ev->keys.key >= '0') && (ev->keys.key <= '9'));

		if (keyval != 99) // Green completed a scan limit: its last digit
		{
			(void)vfoTypeDigit(keyval);
			vfoTypedActs();
		}
		else if (KEYCHECK_PRESS_NUMBER(ev->keys))
		{
			digitTaken = ((BUTTONCHECK_DOWN(ev, BUTTON_SK1) == 0) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) && vfoTypeDigit(ev->keys.key - '0'));
		}
		else if (isDigit && digitTaken)
		{
			if (ev->keys.event & KEY_MOD_UP)
			{
				digitTaken = false;
				vfoTypedActs();
			}
		}
		else if (keyTaken == false)
		{
			keyPressDoesNothing(ev); // an empty Quick Key too
		}
	}
}

// One more digit of the typed frequency (or of the scan's limits). False: not taken
static bool vfoTypeDigit(int digit)
{
	bool limits = (screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN);

	// Not first '0' digit in frequencies: we don't support < 100 MHz
	if ((uiDataGlobal.FreqEnter.index >= (limits ? FREQ_ENTER_DIGITS_MAX : 8)) ||
			((digit == 0) && ((uiDataGlobal.FreqEnter.index == 0) || (limits && (uiDataGlobal.FreqEnter.index == 6)))))
	{
		return false;
	}

	uiDataGlobal.FreqEnter.digits[uiDataGlobal.FreqEnter.index] = (char) digit + '0';
	uiDataGlobal.FreqEnter.index++;
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	return true;
}

// The last digit was wrong: it goes, with the error tone
static void vfoTypedRefused(void)
{
	uiDataGlobal.FreqEnter.index--;
	uiDataGlobal.FreqEnter.digits[uiDataGlobal.FreqEnter.index] = '-';
	keyToneInstead(MELODY_ERROR_BEEP);
}

// The typed value is complete: it is taken (or refused)
static void vfoTypedActs(void)
{
	if (screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_NORMAL)
	{
		if (uiDataGlobal.FreqEnter.index == 8)
		{
			int newFreq = freqEnterRead(0, 8, false);

			if (trxGetBandFromFrequency(newFreq) != FREQUENCY_OUT_OF_BAND)
			{
				updateFrequency(newFreq); // with its tone: a TX the radio cannot tune gives the error
				HRC6000ClearColorCodeSynchronisation();
				freqEnterReset();
			}
			else
			{
				vfoTypedRefused();
			}
		}
	}
	else if (screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN)
	{
		// Check low boundary
		if (uiDataGlobal.FreqEnter.index == 6)
		{
			if (trxGetBandFromFrequency(freqEnterRead(0, 6, false) * 100) == FREQUENCY_OUT_OF_BAND)
			{
				vfoTypedRefused();
			}
		}
		else if (uiDataGlobal.FreqEnter.index == FREQ_ENTER_DIGITS_MAX)
		{
			int fStep = VFO_FREQ_STEP_TABLE[(currentChannelData->VFOflag5 >> 4)];
			int fLower = freqEnterRead(0, 6, false) * 100;
			int fUpper = freqEnterRead(6, 12, false) * 100;

			// Reorg min/max
			if (fLower > fUpper)
			{
				SAFE_SWAP(fLower, fUpper);
			}

			// At least on step diff
			if ((fUpper - fLower) < fStep)
			{
				fUpper = fLower + fStep;
			}

			// Refresh on every step if scan boundaries is equal to one frequency step.
			uiDataGlobal.Scan.refreshOnEveryStep = ((fUpper - fLower) <= fStep);

			if ((trxGetBandFromFrequency(fLower) != FREQUENCY_OUT_OF_BAND) && (trxGetBandFromFrequency(fUpper) != FREQUENCY_OUT_OF_BAND))
			{
				settingsSet(nonVolatileSettings.vfoScanLow[nonVolatileSettings.currentVFONumber], (uint32_t) fLower);
				settingsSet(nonVolatileSettings.vfoScanHigh[nonVolatileSettings.currentVFONumber], (uint32_t) fUpper);

				freqEnterReset();
				keyToneInstead(MELODY_ACK_BEEP);
			}
			else
			{
				vfoTypedRefused();
			}
		}
	}

	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
}

static void handleUpKey(uiEvent_t *ev)
{
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		// Don't permit to switch from RX/TX while scanning
		if (screenOperationMode[nonVolatileSettings.currentVFONumber] != VFO_SCREEN_OPERATION_SCAN)
		{
			selectedFreq = VFO_SELECTED_FREQUENCY_INPUT_RX;
		}
	}
	else
	{
		if (uiDataGlobal.Scan.active)
		{
			SCANPROF_START(tStep);
			stepFrequency(VFO_FREQ_STEP_TABLE[(currentChannelData->VFOflag5 >> 4)] * uiDataGlobal.Scan.direction);
			SCANPROF_END(SCANPROF_STEPFREQ, tStep);

			uiDataGlobal.Scan.timer.timeout = 500;
			uiDataGlobal.Scan.state = SCAN_STATE_SCANNING;

#if defined(ENABLE_FAST_SCAN)
			if (uiDataGlobal.Scan.refreshOnEveryStep || ticksTimerHasExpired(&vfoScanDisplayTimer))
			{
				ticksTimerStart(&vfoScanDisplayTimer, VFO_SCAN_DISPLAY_INTERVAL_MS);
#endif
				SCANPROF_START(tDraw);
				uiVFOModeUpdateScreen(0);
				SCANPROF_END(SCANPROF_UPDSCREEN, tDraw);
#if defined(ENABLE_FAST_SCAN)
			}
			else
			{
				// handleUpKey() set this on entry and uiVFOModeUpdateScreen() is what
				// normally clears it. Left set, the next uiVFOModeTick() would perform
				// exactly the redraw that was just skipped, and nothing would be saved.
				uiDataGlobal.displayQSOState = QSO_DISPLAY_IDLE;
			}
#endif
		}
		else
		{
			stepFrequency(VFO_FREQ_STEP_TABLE[(currentChannelData->VFOflag5 >> 4)]);
			uiVFOModeUpdateScreen(0);
		}

	}

	settingsSetVFODirty();
}

static void handleDownKey(uiEvent_t *ev)
{
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		// Don't permit to switch from RX/TX while scanning
		// S6 1.3.17: no TX line to select any more: the TX frequency follows the RX one and keeps its gap
		// (1.3.57: RX and TX are set on their own in VFO Setup; selectedFreq stays VFO_SELECTED_FREQUENCY_INPUT_RX)
	}
	else
	{
		stepFrequency(VFO_FREQ_STEP_TABLE[(currentChannelData->VFOflag5 >> 4)] * -1);

		uiVFOModeUpdateScreen(0);
		settingsSetVFODirty();
	}
}

static void stepFrequency(int increment)
{
	int newTxFreq;
	int newRxFreq;

	if (selectedFreq == VFO_SELECTED_FREQUENCY_INPUT_TX)
	{
		newTxFreq  = currentChannelData->txFreq + increment;
		newRxFreq  = currentChannelData->rxFreq; // Needed later for the band limited checking
	}
	else
	{
		// VFO_SELECTED_FREQUENCY_INPUT_RX
		newRxFreq  = currentChannelData->rxFreq + increment;
		newTxFreq  = currentChannelData->txFreq + increment; // set again below, once RX is known (S6 1.3.57)
	}

	// Out of frequency in the current band, update freq to the next or prev band.
	if (trxGetBandFromFrequency(newRxFreq) == FREQUENCY_OUT_OF_BAND)
	{
		int band = trxGetNextOrPrevBandFromFrequency(newRxFreq, (increment > 0));

		if (band != -1)
		{
			newRxFreq = ((increment > 0) ? RADIO_HARDWARE_FREQUENCY_BANDS[band].minFreq : RADIO_HARDWARE_FREQUENCY_BANDS[band].maxFreq);
		}
		else
		{
			keyToneInstead(MELODY_ERROR_BEEP);
			return;
		}
	}

	if (trxGetBandFromFrequency(newRxFreq) != FREQUENCY_OUT_OF_BAND)
	{
		// S6 1.3.57 (retuning on the VFO screen keeps the RX-TX gap; equal stays equal): TX moves with RX,
		// also across a band's end; a TX the radio cannot tune becomes RX, with the error beep
		if (selectedFreq != VFO_SELECTED_FREQUENCY_INPUT_TX)
		{
			uint32_t tx;

			if (s6VfoPairTx(currentChannelData->rxFreq, currentChannelData->txFreq, (uint32_t)newRxFreq, vfoCanTune, &tx) == false)
			{
				keyToneInstead(MELODY_ERROR_BEEP);
			}
			newTxFreq = (int)tx;
		}
		currentChannelData->txFreq = newTxFreq;
		currentChannelData->rxFreq = newRxFreq;

		{
			SCANPROF_START(tTrx);
			vfoTune();
			SCANPROF_END(SCANPROF_TRXSETFREQ, tTrx);
		}

		HRC6000ClearColorCodeSynchronisation();

	}
	else
	{
		keyToneInstead(MELODY_ERROR_BEEP);
	}
}

// ---------------------------------------- Quick Menu functions -------------------------------------------------------------------
menuStatus_t uiVFOModeQuickMenu(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		if (quickmenuNewChannelHandled)
		{
			quickmenuNewChannelHandled = false;
			menuSystemPopAllAndDisplayRootMenu();
			return MENU_STATUS_SUCCESS;
		}

		uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel = nonVolatileSettings.dmrCcTsFilter;
		uiDataGlobal.QuickMenu.tmpAnalogFilterLevel = nonVolatileSettings.analogFilterLevel;
		uiDataGlobal.QuickMenu.tmpTxRxLockMode = settingsIsOptionBitSet(BIT_TX_RX_FREQ_LOCK);
		uiDataGlobal.QuickMenu.tmpToneScanCSS = toneScanCSS;
		uiDataGlobal.QuickMenu.tmpAudioMute = audioAmpIsMuted();
		
		menuDataGlobal.numItems = S6_VFO_QM_SHOWN; // S6 1.3.11

		menuDataGlobal.menuOptionsSetQuickkey = 0;
		menuDataGlobal.menuOptionsTimeout = 0;
		menuDataGlobal.newOptionSelected = true;


		updateQuickMenuScreen(true);
		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}
	else
	{
		menuQuickVFOExitStatus = MENU_STATUS_SUCCESS;

		if (ev->hasEvent || (menuDataGlobal.menuOptionsTimeout > 0))
		{
			handleQuickMenuEvent(ev);
		}
	}
	return menuQuickVFOExitStatus;
}

static bool validateNewChannel(void)
{
	quickmenuNewChannelHandled = true;

	if (uiDataGlobal.MessageBox.keyPressed == KEY_GREEN)
	{
		int16_t newChannelIndex;

		//look for empty channel
		for (newChannelIndex = CODEPLUG_CHANNELS_MIN; newChannelIndex <= CODEPLUG_CHANNELS_MAX; newChannelIndex++)
		{
			if (!codeplugAllChannelsIndexIsInUse(newChannelIndex))
			{
				break;
			}
		}

		if (newChannelIndex <= CODEPLUG_CONTACTS_MAX)
		{
			int currentTS = trxGetDMRTimeSlot();
			char nameBuf[SCREEN_LINE_BUFFER_SIZE];
			CodeplugChannel_t tempChannel = channelScreenChannelData;

			memcpy(&tempChannel.rxFreq, &settingsVFOChannel[nonVolatileSettings.currentVFONumber].rxFreq, CODEPLUG_CHANNEL_DATA_STRUCT_SIZE - 16);// Don't copy the name of the vfo, which are in the first 16 bytes
#if defined(ENABLE_SPDR)
			// SPDR: the type goes with the record bytes it was copied with (byte 24, kept in RAM as a flag)
			tempChannel.NOT_IN_CODEPLUG_flag = (uint8_t)((tempChannel.NOT_IN_CODEPLUG_flag & ~S6_SPDR_RAM_FLAG) |
					(settingsVFOChannel[nonVolatileSettings.currentVFONumber].NOT_IN_CODEPLUG_flag & S6_SPDR_RAM_FLAG));
#endif
			tempChannel.rxTone = currentChannelData->rxTone;
			tempChannel.txTone = currentChannelData->txTone;

			// Codeplug string aren't NULL terminated.
			snprintfCut(nameBuf, SCREEN_LINE_BUFFER_SIZE, "%s %d", currentLanguage->new_channel, newChannelIndex);
			memset(&tempChannel.name, 0xFF, sizeof(tempChannel.name));
			memcpy(&tempChannel.name, nameBuf, strlen(nameBuf));

			// change the TS on the new channel to whatever the radio is currently set to.
			codeplugChannelSetFlag(&tempChannel, CHANNEL_FLAG_TIMESLOT_TWO, ((currentTS != 0) ? 1 : 0));

			if (codeplugChannelSaveDataForIndex(newChannelIndex, &tempChannel))
			{
				codeplugAllChannelsIndexSetUsed(newChannelIndex); //Set channel index as valid
			}

			// Check if currentZone is initialized
			if (currentZone.NOT_IN_CODEPLUGDATA_indexNumber == 0xDEADBEEF)
			{
				uiChannelInitializeCurrentZone();
			}

			// check if its real zone and or the virtual zone "All Channels" whose index is -1
			if (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
			{
				// All Channels virtual zone
				settingsSet(nonVolatileSettings.currentZone, (int16_t) (codeplugZonesGetCount() - 1));//set zone to all channels and channel index to free channel found

				// Change to the index of the new channel
				codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, newChannelIndex);

				currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone++;
			}
			else
			{
				if (codeplugZoneAddChannelToZoneAndSave(newChannelIndex, &currentZone))
				{
					codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, (currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone - 1));
				}
				else
				{
					// channelScreenChannelData wasn't modified, only a new channel has been added, and it's available in AllZone.
					nextKeyBeepMelody = (int16_t *)MELODY_NACK_BEEP;
					return true;
				}
			}

			// Channel saving succeeded, now we're sure that channel could
			// be used in the channel screen.
			memcpy(&channelScreenChannelData, &tempChannel, sizeof(tempChannel));
			uiDataGlobal.currentSelectedChannelNumber = newChannelIndex;

			channelScreenChannelData.rxFreq = 0; // NOT SURE IF THIS IS NECESSARY... Flag to the Channel screen that the channel data is now invalid and needs to be reloaded
			tsSetManualOverride(((Channel_t) CHANNEL_CHANNEL), (currentTS + 1)); //copy current TS

			// Just override TG/PC blindly, if not already set
			if (nonVolatileSettings.overrideTG == 0)
			{
				settingsSet(nonVolatileSettings.overrideTG, trxTalkGroupOrPcId);
			}

			menuSystemPopAllAndDisplaySpecificRootMenu(UI_CHANNEL_MODE, true);
			nextKeyBeepMelody = (int16_t *)MELODY_ACK_BEEP;
			quickmenuNewChannelHandled = false; // Need to do this, as uiVFOModeQuickMenu() won't be re-entered on the next menu iteration
			return true;
		}

		nextKeyBeepMelody = (int16_t *)MELODY_NACK_BEEP;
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
			mNum = menuGetMenuOffset(S6_VFO_QM_SHOWN, i); // S6 1.3.11: list position here
			if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
			{
				continue;
			}
			else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
			{
				break;
			}
			int mPos = mNum; // S6 1.3.11: position on screen; mNum is the entry number from here on
			mNum = S6_VFO_QM_ID(mPos);

			buf[0] = 0;
			rightSideVar[0] = 0;
			rightSideConst = NULL;
			leftSide = NULL;

			switch(mNum)
			{
				case VFO_SCREEN_QUICK_MENU_TX_SWAP_RX:
					strcpy(rightSideVar, "Tx <--> Rx");
					break;
				case VFO_SCREEN_QUICK_MENU_BOTH_TO_RX:
					strcpy(rightSideVar, "Rx --> Tx");
					break;
				case VFO_SCREEN_QUICK_MENU_BOTH_TO_TX:
					strcpy(rightSideVar, "Tx --> Rx");
					break;
				case VFO_SCREEN_QUICK_MENU_FILTER_FM:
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
				case VFO_SCREEN_QUICK_MENU_FILTER_DMR:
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
				case VFO_SCREEN_QUICK_MENU_DMR_CC_SCAN:
					leftSide = currentLanguage->dmr_cc_scan;
					rightSideConst = (uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_CC_FILTER_PATTERN) ? currentLanguage->on : currentLanguage->off; // TYT project: "CC Filter", was "CC Scan" with the opposite sense
					break;
				case VFO_SCREEN_QUICK_MENU_FILTER_DMR_TS:
					leftSide = currentLanguage->dmr_ts_filter;
					rightSideConst = (uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_TS_FILTER_PATTERN) ? currentLanguage->on : currentLanguage->off;
					break;
				case VFO_SCREEN_QUICK_MENU_VFO_TO_NEW:
					rightSideConst = currentLanguage->vfoToNewChannel;
					break;
				case VFO_SCREEN_QUICK_MENU_TONE_SCAN:
					leftSide = currentLanguage->tone_scan;
					if(trxGetMode() == RADIO_MODE_ANALOG)
					{
						const char *scanCSS[] = { currentLanguage->all, "CTCSS", "DCS", "iDCS" };
						uint8_t offset = 0;

						if (uiDataGlobal.QuickMenu.tmpToneScanCSS == CSS_TYPE_NONE)
						{
							offset = 0;
						}
						else if (uiDataGlobal.QuickMenu.tmpToneScanCSS == CSS_TYPE_CTCSS)
						{
							offset = 1;
						}
						else if (uiDataGlobal.QuickMenu.tmpToneScanCSS == CSS_TYPE_DCS)
						{
							offset = 2;
						}
						else if (uiDataGlobal.QuickMenu.tmpToneScanCSS == (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED))
						{
							offset = 3;
						}

						snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%s", scanCSS[offset]);

						if (uiDataGlobal.QuickMenu.tmpToneScanCSS == CSS_TYPE_NONE)
						{
							rightSideConst = currentLanguage->all;
						}
					}
					else
					{
						rightSideConst = currentLanguage->n_a;
					}
					break;
				case VFO_SCREEN_QUICK_MENU_FREQ_BIND_MODE:
					leftSide = currentLanguage->vfo_freq_bind_mode;
					rightSideConst = (!uiDataGlobal.QuickMenu.tmpTxRxLockMode) ? currentLanguage->on : currentLanguage->off;
					break;
				case VFO_SCREEN_QUICK_MENU_AUDIO_MUTE:
					leftSide = currentLanguage->mute;
					rightSideConst = (uiDataGlobal.QuickMenu.tmpAudioMute ? currentLanguage->yes : currentLanguage->no);
					break;
				default:
					strcpy(buf, "");
					break;
			}

			if (leftSide != NULL)
			{
				snprintfCut(buf, SCREEN_LINE_BUFFER_SIZE, "%s:%s", leftSide, (rightSideVar[0] ? rightSideVar : rightSideConst));
			}
			else
			{
				snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%s", ((rightSideVar[0] != 0) ? rightSideVar : rightSideConst));
			}

			if (i == 0)
			{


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
					case VFO_SCREEN_QUICK_MENU_FILTER_FM:
#if 0 // S6 1.3.14: "DMR Filter" is gone (1.3.11), its code is not built
					case VFO_SCREEN_QUICK_MENU_FILTER_DMR:
#endif
					case VFO_SCREEN_QUICK_MENU_DMR_CC_SCAN:
					case VFO_SCREEN_QUICK_MENU_FILTER_DMR_TS:
					case VFO_SCREEN_QUICK_MENU_TONE_SCAN:
					case VFO_SCREEN_QUICK_MENU_FREQ_BIND_MODE:
					case VFO_SCREEN_QUICK_MENU_AUDIO_MUTE:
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
		else if ((QUICKKEY_TYPE(ev->function) == QUICKKEY_MENU) && (QUICKKEY_ENTRYID(ev->function) < NUM_VFO_SCREEN_QUICK_MENU_ITEMS))
		{
			// S6 1.3.11: a QuickKey holds the entry number. One set on "DMR Filter" now only opens the menu.
			int qkPos = S6_VFO_QM_POS(QUICKKEY_ENTRYID(ev->function));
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

	if ((ev->events & (KEY_EVENT | BUTTON_EVENT)) && (menuDataGlobal.menuOptionsSetQuickkey == 0) && (menuDataGlobal.menuOptionsTimeout == 0))
	{
		if (KEYCHECK_PRESS(ev->keys, KEY_DOWN) && (menuDataGlobal.numItems != 0))
		{
			isDirty = true;
			menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, S6_VFO_QM_SHOWN);
			menuDataGlobal.newOptionSelected = true;
			menuQuickVFOExitStatus |= MENU_STATUS_LIST_TYPE;
		}
		else if (KEYCHECK_PRESS(ev->keys, KEY_UP))
		{
			isDirty = true;
			menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, S6_VFO_QM_SHOWN);
			menuDataGlobal.newOptionSelected = true;
			menuQuickVFOExitStatus |= MENU_STATUS_LIST_TYPE;
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
		{

			quickKeyApply: // branching here when to quickkey was used.

			toneScanCSS = uiDataGlobal.QuickMenu.tmpToneScanCSS;

			switch(S6_VFO_QM_ID(menuDataGlobal.currentItemIndex)) // S6 1.3.11: entry number
			{
				case VFO_SCREEN_QUICK_MENU_TX_SWAP_RX:
				{
					int tmpFreq = currentChannelData->txFreq;
					currentChannelData->txFreq = currentChannelData->rxFreq;
					currentChannelData->rxFreq = tmpFreq;
					vfoTune();
				}
				break;

				case VFO_SCREEN_QUICK_MENU_BOTH_TO_RX:
					currentChannelData->txFreq = currentChannelData->rxFreq;
					vfoTune();
					break;

				case VFO_SCREEN_QUICK_MENU_BOTH_TO_TX:
					currentChannelData->rxFreq = currentChannelData->txFreq;
					vfoTune();
					break;

				case VFO_SCREEN_QUICK_MENU_VFO_TO_NEW:
					if (quickmenuNewChannelHandled == false)
					{
						snprintf(uiDataGlobal.MessageBox.message, MESSAGEBOX_MESSAGE_LEN_MAX, "%s\n%s", currentLanguage->new_channel, currentLanguage->please_confirm);
						uiDataGlobal.MessageBox.type = MESSAGEBOX_TYPE_INFO;
						uiDataGlobal.MessageBox.decoration = MESSAGEBOX_DECORATION_FRAME;
						uiDataGlobal.MessageBox.buttons = MESSAGEBOX_BUTTONS_YESNO;
						uiDataGlobal.MessageBox.validatorCallback = validateNewChannel;
						menuSystemPushNewMenu(UI_MESSAGE_BOX);

					}
					return;
					break;

				case VFO_SCREEN_QUICK_MENU_TONE_SCAN:
					if (trxGetMode() == RADIO_MODE_ANALOG)
					{
						trxSetAnalogFilterLevel(ANALOG_FILTER_CSS);
						bool cssTypesDiffer = false;
						CodeplugCSSTypes_t currentCSSType = codeplugGetCSSType(currentChannelData->rxTone);

						// Check if the current CSS differs from the one set to scan.
						if (((currentCSSType & CSS_TYPE_NONE) == 0) && ((toneScanCSS & CSS_TYPE_NONE) == 0) && (toneScanCSS != currentCSSType))
						{
							cssTypesDiffer = true;
						}

						//                                          CTCSS or DCS         no CSS
						toneScanType = (((toneScanCSS & CSS_TYPE_NONE) == 0) ? toneScanCSS : currentCSSType);
						prevCSSTone = currentChannelData->rxTone;

						if ((currentCSSType == CSS_TYPE_NONE) || cssTypesDiffer)
						{
							// CSS type are different, start from index 0
							scanToneIndex = 0;
							if (toneScanType == CSS_TYPE_NONE)
							{
								toneScanType = CSS_TYPE_CTCSS;
							}
							currentChannelData->rxTone = cssGetToneFromIndex(scanToneIndex, toneScanType);
						}
						else
						{
							// Get the tone index in the current type array.
							scanToneIndex = cssGetToneIndex(currentChannelData->rxTone, toneScanType);

							// Set the tone to the next one
							cssIncrement(&currentChannelData->rxTone, &scanToneIndex, 1, &toneScanType, true, (toneScanCSS != CSS_TYPE_NONE));
						}

						audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
						trxRxAndTxOff(true);
						trxSetRxCSS(RADIO_DEVICE_PRIMARY, currentChannelData->rxTone);
						trxRxOn(true);

						uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
						uiDataGlobal.Scan.toneActive = true;
						uiDataGlobal.Scan.refreshOnEveryStep = false;
						uiDataGlobal.Scan.timer.timeout = ((toneScanType == CSS_TYPE_CTCSS) ? (SCAN_TONE_INTERVAL - (scanToneIndex * 2)) : SCAN_TONE_INTERVAL);
						uiDataGlobal.Scan.direction = 1;
					}
					break;

				default:
					// VFO_SCREEN_QUICK_MENU_FILTER_FM
					if (nonVolatileSettings.analogFilterLevel != uiDataGlobal.QuickMenu.tmpAnalogFilterLevel)
					{
						settingsSet(nonVolatileSettings.analogFilterLevel, uiDataGlobal.QuickMenu.tmpAnalogFilterLevel);
						trxSetAnalogFilterLevel(nonVolatileSettings.analogFilterLevel);
					}

#if 0 // S6 1.3.14: "DMR Filter" is gone (1.3.11), its code is not built
					// VFO_SCREEN_QUICK_MENU_FILTER_DMR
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

					// VFO_SCREEN_QUICK_MENU_DMR_CC_FILTER
					// VFO_SCREEN_QUICK_MENU_FILTER_DMR_TS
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

					// VFO_SCREEN_QUICK_MENU_FREQ_BIND_MODE
					if (settingsIsOptionBitSet(BIT_TX_RX_FREQ_LOCK) != uiDataGlobal.QuickMenu.tmpTxRxLockMode)
					{
						settingsSetOptionBit(BIT_TX_RX_FREQ_LOCK, uiDataGlobal.QuickMenu.tmpTxRxLockMode);
					}

					// VFO_SCREEN_QUICK_MENU_MUTE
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
			uiVFOModeStopScanning();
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

			switch(S6_VFO_QM_ID(menuDataGlobal.currentItemIndex)) // S6 1.3.11: entry number
			{
				case VFO_SCREEN_QUICK_MENU_FILTER_FM:
					if (uiDataGlobal.QuickMenu.tmpAnalogFilterLevel < NUM_ANALOG_FILTER_LEVELS - 1)
					{
						uiDataGlobal.QuickMenu.tmpAnalogFilterLevel++;
					}
					break;
#if 0 // S6 1.3.14: "DMR Filter" is gone (1.3.11), its code is not built
				case VFO_SCREEN_QUICK_MENU_FILTER_DMR:
					if (uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel < NUM_DMR_DESTINATION_FILTER_LEVELS - 1)
					{
						uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel++;
					}
					break;
#endif
				case VFO_SCREEN_QUICK_MENU_DMR_CC_SCAN:
					if (!(uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_CC_FILTER_PATTERN))
					{
						uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel |= DMR_CC_FILTER_PATTERN;
					}
					break;
				case VFO_SCREEN_QUICK_MENU_FILTER_DMR_TS:
					if (!(uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_TS_FILTER_PATTERN))
					{
						uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel |= DMR_TS_FILTER_PATTERN;
					}
					break;
				case VFO_SCREEN_QUICK_MENU_TONE_SCAN:
					if (trxGetMode() == RADIO_MODE_ANALOG)
					{
						if (uiDataGlobal.QuickMenu.tmpToneScanCSS == CSS_TYPE_NONE)
						{
							uiDataGlobal.QuickMenu.tmpToneScanCSS = CSS_TYPE_CTCSS;
						}
						else if (uiDataGlobal.QuickMenu.tmpToneScanCSS == CSS_TYPE_CTCSS)
						{
							uiDataGlobal.QuickMenu.tmpToneScanCSS = CSS_TYPE_DCS;
						}
						else if (uiDataGlobal.QuickMenu.tmpToneScanCSS == CSS_TYPE_DCS)
						{
							uiDataGlobal.QuickMenu.tmpToneScanCSS = (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED);
						}
					}
					break;
				case VFO_SCREEN_QUICK_MENU_FREQ_BIND_MODE:
					uiDataGlobal.QuickMenu.tmpTxRxLockMode = false;
					break;
				case VFO_SCREEN_QUICK_MENU_AUDIO_MUTE:
					uiDataGlobal.QuickMenu.tmpAudioMute = false;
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

			switch(S6_VFO_QM_ID(menuDataGlobal.currentItemIndex)) // S6 1.3.11: entry number
			{
				case VFO_SCREEN_QUICK_MENU_FILTER_FM:
					if (uiDataGlobal.QuickMenu.tmpAnalogFilterLevel > ANALOG_FILTER_NONE)
					{
						uiDataGlobal.QuickMenu.tmpAnalogFilterLevel--;
					}
					break;
#if 0 // S6 1.3.14: "DMR Filter" is gone (1.3.11), its code is not built
				case VFO_SCREEN_QUICK_MENU_FILTER_DMR:
					if (uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel > DMR_DESTINATION_FILTER_NONE)
					{
						uiDataGlobal.QuickMenu.tmpDmrDestinationFilterLevel--;
					}
					break;
#endif
				case VFO_SCREEN_QUICK_MENU_DMR_CC_SCAN:
					if ((uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_CC_FILTER_PATTERN))
					{
						uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel &= ~DMR_CC_FILTER_PATTERN;
					}
					break;
				case VFO_SCREEN_QUICK_MENU_FILTER_DMR_TS:
					if (uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel & DMR_TS_FILTER_PATTERN)
					{
						uiDataGlobal.QuickMenu.tmpDmrCcTsFilterLevel &= ~DMR_TS_FILTER_PATTERN;
					}
					break;
				case VFO_SCREEN_QUICK_MENU_TONE_SCAN:
					if (trxGetMode() == RADIO_MODE_ANALOG)
					{
						if (uiDataGlobal.QuickMenu.tmpToneScanCSS == CSS_TYPE_CTCSS)
						{
							uiDataGlobal.QuickMenu.tmpToneScanCSS = CSS_TYPE_NONE;
						}
						else if (uiDataGlobal.QuickMenu.tmpToneScanCSS == CSS_TYPE_DCS)
						{
							uiDataGlobal.QuickMenu.tmpToneScanCSS = CSS_TYPE_CTCSS;
						}
						else if (uiDataGlobal.QuickMenu.tmpToneScanCSS == (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED))
						{
							uiDataGlobal.QuickMenu.tmpToneScanCSS = CSS_TYPE_DCS;
						}
					}
					break;
				case VFO_SCREEN_QUICK_MENU_FREQ_BIND_MODE:
					uiDataGlobal.QuickMenu.tmpTxRxLockMode = true;
					break;
				case VFO_SCREEN_QUICK_MENU_AUDIO_MUTE:
					uiDataGlobal.QuickMenu.tmpAudioMute = true;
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
		menuDataGlobal.currentItemIndex = S6_VFO_QM_ID(s6QmPos);
		uiQuickKeysStore(ev, &menuQuickVFOExitStatus);
		menuDataGlobal.currentItemIndex = s6QmPos;
	}
		isDirty = true;
	}

	if (isDirty)
	{
		updateQuickMenuScreen(false);
	}
}

bool uiVFOModeIsScanning(void)
{
	return (uiDataGlobal.Scan.toneActive || uiDataGlobal.Scan.active);
}


// S6 1.3.19: back to channel mode, as the Back key of this screen does
static void vfoBackToChannel(void)
{
	if (uiDataGlobal.Scan.active)
	{
		uiVFOModeStopScanning();
	}

	if ((trxGetMode() == RADIO_MODE_DIGITAL) && (audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF))
	{
		HRC6000ClearActiveDMRID();
	}
	menuVFOExitStatus |= MENU_STATUS_FORCE_FIRST; // Audible signal that the Channel screen has been selected
	menuSystemSetCurrentMenu(UI_CHANNEL_MODE);
}

// S6 1.3.26: Red on the VFO screen, from any of its states: everything stops, to channel mode
static void vfoRedToChannel(void)
{
	if (uiDataGlobal.Scan.active || uiDataGlobal.Scan.toneActive)
	{
		uiVFOModeStopScanning();
	}
	screenOperationMode[nonVolatileSettings.currentVFONumber] = VFO_SCREEN_OPERATION_NORMAL;
	selectedFreq = VFO_SELECTED_FREQUENCY_INPUT_RX;
	freqEnterReset();
	vfoBackToChannel();
}

// S6 1.3.26: the VFO's scan between its limits (it was started with Up held twice)
static void vfoScanStart(void)
{
	freqEnterReset();
	selectedFreq = VFO_SELECTED_FREQUENCY_INPUT_RX;
	scanInit(); // the SCAN state, the limits (the RX frequency .. +1 MHz when none are set), the step time
	setCurrentFreqToScanLimits();
	uiDataGlobal.Scan.active = true;
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	keyboardReset();
}

bool uiVFOModeScanIsOn(void)
{
	return (uiDataGlobal.Scan.active && (screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN));
}

// S6 1.5.2: a private call is accepted: the VFO's scan ends on the frequency where the call was heard (it stands
// still while the accept box shows), so PTT answers there
void uiVFOModeCallAccepted(void)
{
	if (screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN)
	{
		menuMainScanForget();
		uiVFOModeStopScanning();
		screenOperationMode[nonVolatileSettings.currentVFONumber] = VFO_SCREEN_OPERATION_NORMAL;
	}
}

// S6 1.3.26: Scan On / Off on the VFO screen, as on the channel screen (a side button, * or # Long Press,
// Menu > Radio > Scan). Off: back to the VFO's normal screen.
void uiVFOModeScanSet(bool on)
{
	if (on == uiVFOModeScanIsOn())
	{
		return;
	}

	if (uiDataGlobal.Scan.active || uiDataGlobal.Scan.toneActive)
	{
		uiVFOModeStopScanning(); // a tone scan stops first
	}

	if (on)
	{
		vfoScanStart();
	}
	else
	{
		screenOperationMode[nonVolatileSettings.currentVFONumber] = VFO_SCREEN_OPERATION_NORMAL;
		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	}
	uiVFOModeUpdateScreen(0);
}

// S6 1.3.26: a Short or Long Press function on the VFO screen (the side buttons, * and # Long Press)
static void vfoButtonsRun(uint8_t function)
{
	switch (function)
	{
		case TYT_FN_SCAN:
			uiVFOModeScanSet(uiDataGlobal.Scan.active == false);
			break;

		case TYT_FN_VFO_CHANNEL: // S6 1.3.19: back to channel mode (1.3.26: from every state)
			vfoRedToChannel();
			break;

		default:
			if (tytButtonsRunShared(function) == false)
			{
				tytFunctionDoesNothing();
			}
			break;
	}
}

// S6 1.3.26: the front Up and Down keys, as on the channel screen. True when used.
static bool vfoUpDownKeys(uiEvent_t *ev)
{
	int key = ev->keys.key;
	bool up = (key == KEY_FRONT_UP);

	if (((key != KEY_FRONT_UP) && (key != KEY_FRONT_DOWN)) || BUTTONCHECK_DOWN(ev, BUTTON_SK2)) // SK2: TX power
	{
		return false;
	}

	if (KEYCHECK_LONGDOWN(ev->keys, key) || KEYCHECK_LONGDOWN_REPEAT(ev->keys, key))
	{
		if (tytButtonsGet(TYT_BTN_UPDOWN_LONG) == TYT_UPDOWN_LONG_SQUELCH)
		{
			vfoSquelchStep(up);
		}
		else if (KEYCHECK_LONGDOWN_REPEAT(ev->keys, key) == false)
		{
			tytButtonsPressDoesNothing(true);
		}
		return true;
	}

	if (KEYCHECK_SHORTUP(ev->keys, key))
	{
		if (up)
		{
			handleUpKey(ev);
		}
		else
		{
			handleDownKey(ev);
		}
		return true;
	}

	return false;
}

// S6 1.3.26: one squelch step of the VFO (FM; DMR has no squelch level), as channelSquelchStep() does for a channel
static void vfoSquelchStep(bool up)
{
	if (currentChannelData->chMode != RADIO_MODE_ANALOG)
	{
		if (keyBeepSilentRelease == false) // once for a held key
		{
			tytButtonsPressDoesNothing(true); // a press that does nothing here (1.3.21)
		}
		return;
	}

	if (currentChannelData->sql == 0) // the default squelch: the adjustment starts from it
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

	settingsSetVFODirty();
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	uiNotificationShow(NOTIFICATION_TYPE_SQUELCH, NOTIFICATION_ID_SQUELCH, 1000, NULL, false);
	uiVFOModeUpdateScreen(0);
}

// S6 1.3.26: the knob with a side button held, as on the channel screen. False: no knob function on the button held
// (the knob steps the frequency as usual).
static bool vfoKnobWithSideButton(uiEvent_t *ev, bool up)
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
		case TYT_KNOB_TX_POWER:
			if (up)
			{
				(void)increasePowerLevel(false);
			}
			else
			{
				(void)decreasePowerLevel();
			}
			return true;

		case TYT_KNOB_ZONE: // the VFO has no zones
			nextKeyBeepMelody = (int16_t *)MELODY_ERROR_BEEP;
			return true;

		default:
			return false;
	}
}

bool uiVFOModeFrequencyScanningIsActiveAndEnabled(uint32_t *lowFreq, uint32_t *highFreq)
{
	bool ret = ((menuSystemGetCurrentMenuNumber() == UI_VFO_MODE) && (screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN));

	if (ret && lowFreq && highFreq)
	{
		*lowFreq = nonVolatileSettings.vfoScanLow[nonVolatileSettings.currentVFONumber];
		*highFreq = nonVolatileSettings.vfoScanHigh[nonVolatileSettings.currentVFONumber];
	}

	return ret;
}

static void toneScan(void)
{
	if (audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF)
	{
		currentChannelData->txTone = currentChannelData->rxTone;
		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
		uiVFOModeUpdateScreen(0);
		prevCSSTone = (CODEPLUG_CSS_TONE_NONE - 1);
		uiDataGlobal.Scan.toneActive = false;
		return;
	}

	if (uiDataGlobal.Scan.timer.timeout > 0)
	{
		uiDataGlobal.Scan.timer.timeout--;
	}
	else
	{
		if (uiDataGlobal.Scan.direction == 1)
		{
			cssIncrement(&currentChannelData->rxTone, &scanToneIndex, 1, &toneScanType, true, (toneScanCSS != CSS_TYPE_NONE));
		}
		else
		{
			cssDecrement(&currentChannelData->rxTone, &scanToneIndex, 1, &toneScanType, true, (toneScanCSS != CSS_TYPE_NONE));
		}
		trxRxAndTxOff(true);
		trxSetRxCSS(RADIO_DEVICE_PRIMARY, currentChannelData->rxTone);
		uiDataGlobal.Scan.timer.timeout = ((toneScanType == CSS_TYPE_CTCSS) ? (SCAN_TONE_INTERVAL - (scanToneIndex * 2)) : SCAN_TONE_INTERVAL);
		trxRxOn(true);
		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
		uiVFOModeUpdateScreen(0);
	}
}

static void updateTrxID(void)
{
	if (nonVolatileSettings.overrideTG != 0)
	{
		trxTalkGroupOrPcId = nonVolatileSettings.overrideTG;
	}
	else
	{
		uiVFOLoadContact(&currentContactData);
		trxTalkGroupOrPcId = codeplugContactGetPackedId(&currentContactData);

		tsSetContactHasBeenOverriden(((Channel_t)nonVolatileSettings.currentVFONumber), false);

		trxUpdateTsForCurrentChannelWithSpecifiedContact(&currentContactData);
	}
	lastHeardClearLastID();
	menuPrivateCallClear();
}

static void setCurrentFreqToScanLimits(void)
{
	if((currentChannelData->rxFreq < nonVolatileSettings.vfoScanLow[nonVolatileSettings.currentVFONumber]) ||
			(currentChannelData->rxFreq > nonVolatileSettings.vfoScanHigh[nonVolatileSettings.currentVFONumber]))    //if we are not already inside the Low and High Limit freqs then move to the low limit.
	{
		int offset = currentChannelData->txFreq - currentChannelData->rxFreq;

		currentChannelData->rxFreq = nonVolatileSettings.vfoScanLow[nonVolatileSettings.currentVFONumber];
		currentChannelData->txFreq = currentChannelData->rxFreq + offset;
		vfoTune();
	}
}

static void scanInit(void)
{

	uiDataGlobal.Scan.stepTimeMilliseconds = settingsGetScanStepTimeMilliseconds();

	// In DIGITAL mode, we need at least 120ms to see the HR-C6000 to start the TS ISR.
	if (trxGetMode() == RADIO_MODE_DIGITAL)
	{
		int dwellTime;
		if(uiDataGlobal.Scan.stepTimeMilliseconds > 150)				// if >150ms use DMR Slow mode
		{
			dwellTime = ((currentRadioDevice->trxDMRModeRx == DMR_MODE_DMO) ? SCAN_DMR_SIMPLEX_SLOW_MIN_DWELL_TIME : SCAN_DMR_DUPLEX_SLOW_MIN_DWELL_TIME);
		}
		else
		{
			dwellTime = ((currentRadioDevice->trxDMRModeRx == DMR_MODE_DMO) ? SCAN_DMR_SIMPLEX_FAST_MIN_DWELL_TIME : SCAN_DMR_DUPLEX_FAST_MIN_DWELL_TIME);
		}

		uiDataGlobal.Scan.dwellTime = ((uiDataGlobal.Scan.stepTimeMilliseconds < dwellTime) ? dwellTime : uiDataGlobal.Scan.stepTimeMilliseconds);
	}
	else
	{
		uiDataGlobal.Scan.dwellTime = uiDataGlobal.Scan.stepTimeMilliseconds;

#if defined(ENABLE_FAST_SCAN) || defined(ENABLE_SPECTRUM)
		/* Sharpen the RSSI filter for the fast reject's early sample -- see
		 * SCAN_REJECT_RSSI_COUNT. Restored by uiVFOModeStopScanning().
		 *
		 * Conditions match the reject's own exactly, so the chip is only ever left in a
		 * non-stock state when the thing that needs it is actually running: analog only
		 * (this branch), and not when the reject is switched off. Dual Watch is already
		 * gone (S6 1.3.24). */
		if (scanRejectTicks != 0)
		{
			radioSetRssiCount(SCAN_REJECT_RSSI_COUNT);
		}
#endif
	}
	uiDataGlobal.Scan.scanType = SCAN_TYPE_NORMAL_STEP;

	screenOperationMode[nonVolatileSettings.currentVFONumber] = VFO_SCREEN_OPERATION_SCAN;
	uiDataGlobal.Scan.direction = 1;

	// If scan limits have not been defined. Set them to the current Rx freq .. +1MHz
	if ((nonVolatileSettings.vfoScanLow[nonVolatileSettings.currentVFONumber] == 0) || (nonVolatileSettings.vfoScanHigh[nonVolatileSettings.currentVFONumber] == 0))
	{
		int limitDown = currentChannelData->rxFreq;
		int limitUp = currentChannelData->rxFreq + 100000;

		// If the limitUp in not valid, set it to the next band's minFreq
		if (trxGetBandFromFrequency(limitUp) == FREQUENCY_OUT_OF_BAND)
		{
			int band = trxGetNextOrPrevBandFromFrequency(limitUp, true);

			if (band != -1)
			{
				limitUp = RADIO_HARDWARE_FREQUENCY_BANDS[band].minFreq;
			}
		}

		settingsSet(nonVolatileSettings.vfoScanLow[nonVolatileSettings.currentVFONumber], SAFE_MIN(limitUp, limitDown));
		settingsSet(nonVolatileSettings.vfoScanHigh[nonVolatileSettings.currentVFONumber], SAFE_MAX(limitUp, limitDown));
	}

	// Refresh on every step if scan boundaries is equal to one frequency step.
	uiDataGlobal.Scan.refreshOnEveryStep = ((nonVolatileSettings.vfoScanHigh[nonVolatileSettings.currentVFONumber] - nonVolatileSettings.vfoScanLow[nonVolatileSettings.currentVFONumber]) <= VFO_FREQ_STEP_TABLE[(currentChannelData->VFOflag5 >> 4)]);

	clearNuisance();

	selectedFreq = VFO_SELECTED_FREQUENCY_INPUT_RX;

	uiDataGlobal.Scan.timer.timeout = 500;
	uiDataGlobal.Scan.state = SCAN_STATE_SCANNING;

	nextKeyBeepMelody = (int16_t *)MELODY_ACK_BEEP;// Indicate via beep that something different had happened

	menuSystemPopAllAndDisplaySpecificRootMenu(UI_VFO_MODE, true);
}

static void scanning(void)
{
#if defined(ENABLE_FAST_SCAN) || defined(ENABLE_SPECTRUM)
	static bool rejectDone = false;
#endif

	if (!rxPowerSavingIsRxOn())
	{
		uiDataGlobal.Scan.dwellTime = 10000;
		uiDataGlobal.Scan.timer.timeout = 0;
		return;
	}

#if defined(ENABLE_FAST_SCAN) || defined(ENABLE_SPECTRUM)
	/* The fast reject (see scanreject.h). RSSI is readable ~2.5 ms after a retune while
	 * `trxRxNoise < squelch` needs ~10-15 ms, and the expensive thing a scanner does is
	 * prove a step EMPTY. So spend one 140 us RSSI read early: if the level has not
	 * lifted at all, end the step now; otherwise let the dwell run and leave the decision
	 * to the stock rule, untouched.
	 *
	 * Analog only -- a digital step has to sit through a DMR timeslot to catch a burst,
	 * so there is nothing to save there and the RSSI of a TDMA carrier in the wrong slot
	 * would reject a channel that is genuinely busy.
	 *
	 * Once per step: rejectDone is cleared at the step boundary below. Testing on `<=`
	 * rather than `==` so a skipped main-loop tick cannot make the test miss its slot and
	 * silently disable the feature for that step. */
	if ((scanRejectTicks != 0) && (rejectDone == false) &&
			(uiDataGlobal.Scan.state == SCAN_STATE_SCANNING) &&
			(trxGetMode() == RADIO_MODE_ANALOG) &&
			(uiDataGlobal.Scan.timer.timeout <=
					(uiDataGlobal.Scan.dwellTime - (int)scanRejectTicks)))
	{
		rejectDone = true;
		trxReadRSSIAndNoise(true);

		if (scanRejectStep(currentRadioDevice->trxRxSignal))
		{
			/* Fall straight through to the step boundary below, this same tick. */
			uiDataGlobal.Scan.timer.timeout = 0;
		}
	}
#endif

	//After initial settling time
	if((uiDataGlobal.Scan.state == SCAN_STATE_SCANNING) && (uiDataGlobal.Scan.timer.timeout > SCAN_SKIP_CHANNEL_INTERVAL) && (uiDataGlobal.Scan.timer.timeout < (uiDataGlobal.Scan.dwellTime - SCAN_SETTLING_INTERVAL_ACTIVE)))
	{
		// Test for presence of RF Carrier.

		if (trxGetMode() == RADIO_MODE_DIGITAL)
		{
			if(uiDataGlobal.Scan.stepTimeMilliseconds > 150)				// if >150ms use DMR Slow mode
			{
				//DMR Slow MOde
				if (((nonVolatileSettings.dmrCcTsFilter & DMR_TS_FILTER_PATTERN)
						&&
						((slotState != DMR_STATE_IDLE) && ((dmrMonitorCapturedTS != -1) &&
								(((currentRadioDevice->trxDMRModeRx == DMR_MODE_DMO) && (dmrMonitorCapturedTS == trxGetDMRTimeSlot())) ||
										(currentRadioDevice->trxDMRModeRx == DMR_MODE_RMO)))))
						||
						// As soon as the HRC6000 get sync, timeCode != -1 or TS ISR is running
						HRC6000HasGotSync())
				{


#if defined(PLATFORM_MD9600)
					uiDataGlobal.Scan.clickDiscriminator = CLICK_DISCRIMINATOR;
#endif
					uiDataGlobal.Scan.state = SCAN_STATE_SHORT_PAUSED;
					uiDataGlobal.Scan.timer.timeout = ((TIMESLOT_DURATION * 12) + TIMESLOT_DURATION) * 4; // (1 superframe + 1 TS) * 4 = TS Sync + incoming audio
				}
			}
			else
			{
				//DMR Fast Mode
				if(trxCarrierDetected(RADIO_DEVICE_PRIMARY))
				{

					if ((nonVolatileSettings.dmrCcTsFilter & DMR_TS_FILTER_PATTERN) == 0)
					{
						uiDataGlobal.Scan.timer.timeout = SCAN_SHORT_PAUSE_TIME * 2;	//needs longer delay if in DMR mode and TS Filter is off to allow full detection of signal
					}
					else
					{
						uiDataGlobal.Scan.timer.timeout = SCAN_SHORT_PAUSE_TIME;	//start short delay to allow full detection of signal
					}

					uiDataGlobal.Scan.state = SCAN_STATE_SHORT_PAUSED; //state 1 = pause and test for valid signal that produces audio
#if defined(PLATFORM_MD9600)
					uiDataGlobal.Scan.clickDiscriminator = CLICK_DISCRIMINATOR;
#endif
				}
			}
		}
		else
		{
			if(trxCarrierDetected(RADIO_DEVICE_PRIMARY))
			{
				//FM  Mode

				if (nonVolatileSettings.scanModePause == SCAN_MODE_STOP)
				{
					uiVFOModeStopScanning();
					// Just update the header (to prevent hidden mode)
					displayClearRows(0, 2, false);
					uiUtilityRenderHeader(false);
					displayRenderRows(0, 2);
					return;
				}
				else
				{
					uiDataGlobal.Scan.timer.timeout = SCAN_SHORT_PAUSE_TIME; //start short delay to allow full detection of signal
					uiDataGlobal.Scan.state = SCAN_STATE_SHORT_PAUSED; //state 1 = pause and test for valid signal that produces audio
#if defined(PLATFORM_MD9600)
					uiDataGlobal.Scan.clickDiscriminator = CLICK_DISCRIMINATOR;
#endif
				}
			}
		}
	}

	// Only do this once if scan mode is PAUSE do it every time if scan mode is HOLD
	if(((uiDataGlobal.Scan.state == SCAN_STATE_PAUSED) && (nonVolatileSettings.scanModePause == SCAN_MODE_HOLD)) || (uiDataGlobal.Scan.state == SCAN_STATE_SHORT_PAUSED))
	{
#if defined(PLATFORM_MD9600)
		if (uiDataGlobal.Scan.clickDiscriminator > 0)
		{
			uiDataGlobal.Scan.clickDiscriminator--;
		}
		else
		{
#endif
			if (audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF)
			{
				if (nonVolatileSettings.scanModePause == SCAN_MODE_STOP)
				{
					uiVFOModeStopScanning();
					// Just update the header (to prevent hidden mode)
					displayClearRows(0, 2, false);
					uiUtilityRenderHeader(false);
					displayRenderRows(0, 2);
					return;
				}
				else
				{
					uiDataGlobal.Scan.timer.timeout = nonVolatileSettings.scanDelay * 1000;
					uiDataGlobal.Scan.state = SCAN_STATE_PAUSED;
				}

			}
#if defined(PLATFORM_MD9600)
		}
#endif
	}

	if(uiDataGlobal.Scan.timer.timeout > 0)
	{
		uiDataGlobal.Scan.timer.timeout--;
	}
	else
	{
		/* Step boundary. STEP_PERIOD is the interval between successive boundaries --
		 * i.e. the thing that measures dwell + 18 ms -- and STEP_TOTAL is the work done
		 * inside the boundary itself. Whatever STEP_PERIOD has that STEP_TOTAL does not
		 * is being spent in the dwell loop, not here. */
		SCANPROF_PERIOD(SCANPROF_STEP_PERIOD);
		SCANPROF_START(tStepTotal);

#if defined(ENABLE_FAST_SCAN) || defined(ENABLE_SPECTRUM)
		/* A new step begins here, so the fast reject gets one test again. Counted here
		 * rather than at the reject point, so the total includes the steps that were
		 * never eligible -- otherwise the reject fraction is measured against its own
		 * denominator and always looks better than it is. */
		rejectDone = false;
		scanRejectCountStep();
#endif

		// Frequency scanning mode
		{
			uiEvent_t tmpEvent = { .buttons = 0, .keys = NO_KEYCODE, .rotary = 0, .function = 0, .events = NO_EVENT, .hasEvent = 0, .time = 0 };
			int fStep = VFO_FREQ_STEP_TABLE[(currentChannelData->VFOflag5 >> 4)];

			if (uiDataGlobal.Scan.direction == 1)
			{
				if(currentChannelData->rxFreq + fStep <= nonVolatileSettings.vfoScanHigh[nonVolatileSettings.currentVFONumber])
				{
					SCANPROF_START(tUp);
					handleUpKey(&tmpEvent);
					SCANPROF_END(SCANPROF_HANDLEUP, tUp);
				}
				else
				{
					int offset = currentChannelData->txFreq - currentChannelData->rxFreq;

					currentChannelData->rxFreq = nonVolatileSettings.vfoScanLow[nonVolatileSettings.currentVFONumber];
					currentChannelData->txFreq = currentChannelData->rxFreq + offset;
					vfoTune();
					HRC6000ClearColorCodeSynchronisation();
				}
			}
			else
			{
				if(currentChannelData->rxFreq + fStep >= nonVolatileSettings.vfoScanLow[nonVolatileSettings.currentVFONumber])
				{
					SCANPROF_START(tUp);
					handleUpKey(&tmpEvent);
					SCANPROF_END(SCANPROF_HANDLEUP, tUp);
				}
				else
				{
					int offset = currentChannelData->txFreq - currentChannelData->rxFreq;
					currentChannelData->rxFreq = nonVolatileSettings.vfoScanHigh[nonVolatileSettings.currentVFONumber];
					currentChannelData->txFreq = currentChannelData->rxFreq+offset;
					vfoTune();
					HRC6000ClearColorCodeSynchronisation();
				}
			}

			if (uiDataGlobal.Scan.refreshOnEveryStep)
			{
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			}
		}

		uiDataGlobal.Scan.timer.timeout = uiDataGlobal.Scan.dwellTime;
		uiDataGlobal.Scan.state = SCAN_STATE_SCANNING; // Settling and test for carrier presence.

		if (screenOperationMode[nonVolatileSettings.currentVFONumber] == VFO_SCREEN_OPERATION_SCAN)
		{
			//check all nuisance delete entries and skip channel if there is a match
			for(int i = 0; i < MAX_ZONE_SCAN_NUISANCE_CHANNELS; i++)
			{
				if (uiDataGlobal.Scan.nuisanceDelete[i] == -1)
				{
					break;
				}
				else
				{
					if(uiDataGlobal.Scan.nuisanceDelete[i] == currentChannelData->rxFreq)
					{
						uiDataGlobal.Scan.timer.timeout = SCAN_SKIP_CHANNEL_INTERVAL;
						break;
					}
				}
			}
		}

		SCANPROF_END(SCANPROF_STEP_TOTAL, tStepTotal);
	}
}

static void clearNuisance(void)
{
	//clear all nuisance delete channels at start of scanning
	for(int i = 0; i < MAX_ZONE_SCAN_NUISANCE_CHANNELS; i++)
	{
		uiDataGlobal.Scan.nuisanceDelete[i] = -1;
	}
	uiDataGlobal.Scan.nuisanceDeleteIndex = 0;
}
