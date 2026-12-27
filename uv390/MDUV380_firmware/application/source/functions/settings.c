/*
 * Copyright (C) 2019      Kai Ludwig, DG4KLU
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

#include "interfaces/settingsStorage.h"
#include "functions/settings.h"
#include "functions/sound.h"
#include "functions/s6_autosave.h"
#include "functions/s6_batt_saver.h"
#include "io/LEDs.h"
#include "usb/usb_com.h"
#include "functions/trx.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiLocalisation.h"
#if defined(PLATFORM_MDUV380)
#include "hardware/HX8353E.h"
#endif
#include "functions/ticks.h"
#include "functions/rxPowerSaving.h"
#if defined(ENABLE_SPECTRUM)
#include "functions/spectrum.h"   /* spectrumScanAnalogDwellMs (split-dwell experiment) */
#endif
#if defined(HAS_GPS)
#include "interfaces/gps.h"
#endif
#include "user_interface/uiUtilities.h"


#define STORAGE_MAGIC_NUMBER          0x4781 // TYT project: was 0x4780; changed with the defaults below, so that they are applied once // NOTE: never use 0xDEADBEEF, it's reserved value

#if defined(PLATFORM_MDUV380)
// The saved-settings layout. A build flag that adds or removes a member of settingsStruct_t
// changes what a radio reads back from flash without changing STORAGE_MAGIC_NUMBER (seen
// 2026-10-24 when LOG_GPS_DATA became optional: every member after gpsLogMemOffset moved by
// 4 bytes and an upgraded radio came up with scrambled settings). Bump the magic number, which
// resets every user's settings, or keep the member, but never let the size drift silently.
_Static_assert(sizeof(settingsStruct_t) == 0x74, "settingsStruct_t layout changed: saved settings would be misread");
_Static_assert(offsetof(settingsStruct_t, bearingReference) == 82, "S6 1.3.56: Bearing must be settings byte 82");
_Static_assert(offsetof(settingsStruct_t, coordinateFormat) == 83, "S6 1.3.56: Coordinate Format must be settings byte 83");
#endif
// 0x4780: voxTailUnits member change, [1..11] (0.001s AKA no Vox Tail, 0.5 up to 5.0 seconds, 500ms steps)
// 0x477F: new gpsModeAndBaudsIndex and lastTalkerOnScreenTimer members, need to ensure lastTalkerOnScreenTimer equal to zero
// 0x477E: set BIT_UI_USES_DOUBLE_HEIGHT to false, and change extendedInfosOnScreen back to false by default
// 0x477D: set extendedInfosOnScreen to INFO_ON_SCREEN_TS. Enable double height when HAS_COLOURS is defined.
// 0x477C: adds distance sorting uint_8 and removes bitfield which was previously used for the similar functionality
// 0x477B: adds gpsLogMemBlockNum.
// 0x477A: keypadTimer{Long/Repeat} changed from u16 to u8, autolockTimer added.
// 0x4779: APRS beaconing settings added.
// 0x4778: abandon languageIndex, use BIT_SECONDARY_LANGUAGE instead. Struct reorg.
// 0x4777: add night backlight support.
// 0x4776: structure change:
//           - currentChannelIndexInZone and currentChannelIndexInAllZone members are only used on RD5R (moved to the end of the struct)
//           - settings address changed to 0x604B (due to Last Used Channel In Zone feature)
// 0x4775: due to theme addition, it handles and convert theme regarding the display invert bit (then clear that inversion bit).
// 0x4774: Fix incorrect settings storage of Lat Lon
// 0x4764: moves location at the top of the struct, make it upgradable.
// 0x4770: adds apo entry, upgradable.
// 0x4771: settings struct reorg

#if (defined(PLATFORM_RD5R) || defined(PLATFORM_MD9600))
static uint32_t dirtyTime = 0;
#endif

static bool settingsDirty = false;
static bool settingsVFODirty = false;
settingsStruct_t nonVolatileSettings;
CodeplugChannel_t *currentChannelData;
CodeplugChannel_t channelScreenChannelData = { .rxFreq = 0 };
CodeplugContact_t contactListContactData;
CodeplugChannel_t settingsVFOChannel[2];// VFO A and VFO B from the codeplug.
volatile int settingsUsbMode = USB_MODE_CPS;

int16_t *nextKeyBeepMelody = (int16_t *)MELODY_KEY_BEEP;
CodeplugGeneralSettings_t settingsCodeplugGeneralSettings;

monitorModeSettingsStruct_t monitorModeData = { .isEnabled = false, .qsoInfoUpdated = true, .dmrIsValid = false };

#if !defined(PLATFORM_GD77S)
static void settingsVFOSanityCheck(CodeplugChannel_t *vfo, Channel_t VFONumber);
#endif

static bool settingsWrite(const settingsStruct_t *image, bool includeVFOs)
{
	bool vfosWritten = true;

	if (spiFlashInitHasFailed) // Never save the settings if the flash initialization failed
	{
		return false;
	}

	if (includeVFOs)
	{
		vfosWritten = codeplugSetVFO_ChannelData(&settingsVFOChannel[CHANNEL_VFO_A], CHANNEL_VFO_A);
		vfosWritten &= codeplugSetVFO_ChannelData(&settingsVFOChannel[CHANNEL_VFO_B], CHANNEL_VFO_B);

		settingsVFODirty = false;
	}

#if defined(PLATFORM_GD77S)
	nonVolatileSettings.audioPromptMode = AUDIO_PROMPT_MODE_VOICE_LEVEL_3;
#endif

	bool ret = true;
	settingsStruct_t stored;

	// S6 1.5.1: the flash is not written with what it holds
	if ((settingsStorageRead((uint8_t *)&stored, sizeof(stored)) == false) || (memcmp(&stored, image, sizeof(stored)) != 0))
	{
		ret = settingsStorageWrite((uint8_t *)image, sizeof(settingsStruct_t));
	}

	if (ret)
	{
		settingsDirty = false;
	}

	return (ret && vfosWritten);
}

bool settingsSaveSettings(bool includeVFOs)
{
	return settingsWrite(&nonVolatileSettings, includeVFOs);
}

bool settingsLoadSettings(void)
{
	if (!settingsStorageRead((uint8_t *)&nonVolatileSettings, sizeof(settingsStruct_t)))
	{
		nonVolatileSettings.magicNumber = 0U;// flag settings could not be loaded
	}

	if (nonVolatileSettings.magicNumber != STORAGE_MAGIC_NUMBER)
	{
		settingsRestoreDefaultSettings();
		settingsLoadSettings();
		return true;
	}

	// Force Hotspot mode to off for existing RD-5R users.

	codeplugGetVFO_ChannelData(&settingsVFOChannel[CHANNEL_VFO_A], CHANNEL_VFO_A);
	codeplugGetVFO_ChannelData(&settingsVFOChannel[CHANNEL_VFO_B], CHANNEL_VFO_B);

#if !defined(PLATFORM_GD77S)
	settingsVFOSanityCheck(&settingsVFOChannel[CHANNEL_VFO_A], CHANNEL_VFO_A);
	settingsVFOSanityCheck(&settingsVFOChannel[CHANNEL_VFO_B], CHANNEL_VFO_B);
#endif

	/* 2020.10.27  vk3kyy. This should not be necessary as the rest of the firmware e.g. on the VFO screen and in the contact lookup handles when Rx Group and / or Contact is set to none
	settingsInitVFOChannel(0);// clean up any problems with VFO data
	settingsInitVFOChannel(1);
	*/

	trxDMRID = uiDataGlobal.userDMRId = codeplugGetUserDMRID();
	CodeplugDeviceInfo_t tmpDeviceInfoBuffer;// S6 1.3.24: the CPS band limits in it are not used any more (no band limits)
	if (codeplugGetDeviceInfo(&tmpDeviceInfoBuffer))
	{
		if (nonVolatileSettings.timezone == 0)
		{
			nonVolatileSettings.timezone = SETTINGS_TIMEZONE_UTC;
		}

	}
	//codeplugGetGeneralSettings(&settingsCodeplugGeneralSettings);

	// TYT project: settings that have no menu entry any more are put to their fixed value at every start
	if (nonVolatileSettings.roaming != ROAMING_OFF)
	{
		nonVolatileSettings.roaming = ROAMING_OFF;
		settingsSetDirty();
	}
	if (settingsIsOptionBitSet(BIT_DISPLAY_CHANNEL_DISTANCE))
	{
		settingsSetOptionBit(BIT_DISPLAY_CHANNEL_DISTANCE, false);
		settingsSetDirty();
	}
	// S6 1.3.47: audioPromptMode (settings byte 99, the Prompt setting) is no longer read; the stored byte is left as it is
	if (nonVolatileSettings.txPowerLevel > (MAX_POWER_SETTING_NUM - 1)) // no +W- step
	{
		nonVolatileSettings.txPowerLevel = (MAX_POWER_SETTING_NUM - 1);
		settingsSetDirty();
	}

	currentLanguage = &languages[0]; // S6 1.3.24: English is the only language (the other languages and the user slot are gone)

	settingsDirty = false;

	soundBeepVolumeDivider = nonVolatileSettings.beepVolumeDivider;

	trxSetAnalogFilterLevel(nonVolatileSettings.analogFilterLevel);

	codeplugInitChannelsPerZone();// Initialise the codeplug channels per zone

	settingsVFODirty = false;

	// S6 1.3.9: settings that left the menu have a fixed value, whatever was saved:
	// satellite screen Manual. Batt Saver has four steps (Off, Low, Med, High = 0, 1, 2, 4).
	// S6 1.5.2: only Auto, Buttons and None; anything else is Auto
	if ((nonVolatileSettings.backlightMode != BACKLIGHT_MODE_BUTTONS) && (nonVolatileSettings.backlightMode != BACKLIGHT_MODE_NONE) &&
			(nonVolatileSettings.backlightMode != BACKLIGHT_MODE_AUTO))
	{
		settingsSet(nonVolatileSettings.backlightMode, (uint8_t)BACKLIGHT_MODE_AUTO);
	}
	if (settingsIsOptionBitSet(BIT_SATELLITE_MANUAL_AUTO))
	{
		settingsSetOptionBit(BIT_SATELLITE_MANUAL_AUTO, false);
	}
	// S6 1.3.11: "DMR Filter" left the quick menus; the byte is fixed at RX Group List (the CPS writes 3 too)
	if (nonVolatileSettings.dmrDestinationFilter != DMR_DESTINATION_FILTER_RXG)
	{
		settingsSet(nonVolatileSettings.dmrDestinationFilter, (uint8_t)DMR_DESTINATION_FILTER_RXG);
	}
	if (nonVolatileSettings.ecoLevel != s6SaverStored(nonVolatileSettings.ecoLevel)) // S6 1.5.2: Batt Saver Off / On
	{
		settingsSet(nonVolatileSettings.ecoLevel, s6SaverStored(nonVolatileSettings.ecoLevel));
	}

	if (nonVolatileSettings.currentVFONumber != CHANNEL_VFO_A)
	{
		settingsSet(nonVolatileSettings.currentVFONumber, CHANNEL_VFO_A); // S6 1.5.2: there is one VFO, the first of the two records
	}

	rxPowerSavingSetLevel(nonVolatileSettings.ecoLevel);

	// Scan On Boot is enabled, but latest mode was VFO, switch back to Channel Mode.
	// S6 1.3.19: gone. The bit is the zone scan's On/Off kept across a power cycle; in VFO mode the scan waits.
	if (false && settingsIsOptionBitSet(BIT_SCAN_ON_BOOT_ENABLED) && (nonVolatileSettings.initialMenuNumber != UI_CHANNEL_MODE))
	{
		settingsSet(nonVolatileSettings.initialMenuNumber, UI_CHANNEL_MODE);
	}

	if (settingsIsOptionBitSet(BIT_DISPLAY_MODE_SET))
	{
		uiDataGlobal.daytimeOverridden = (settingsIsOptionBitSet(BIT_DISPLAY_MODE_NIGHT) ? NIGHT : DAY);
	}

	// If the menu structure if changed the enum for the screens is changed which can result the initial screen being something other than the CHANNEL or VFO screen
	// TYT project: the radio always starts on the channel screen, also when it was switched off in the VFO
	if (nonVolatileSettings.initialMenuNumber != UI_CHANNEL_MODE)
	{
		nonVolatileSettings.initialMenuNumber = UI_CHANNEL_MODE; // TYT project
	}

#if defined(HAS_GPS)
	if (SETTINGS_GPS_MODE_GET(nonVolatileSettings) >= NUM_GPS_MODES)
	{
		nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_MODE_SET(nonVolatileSettings, GPS_NOT_DETECTED);
#if defined(STM32F405xx)
		gpsStartBaudRateAutodetection();
#endif
	}

#if defined(STM32F405xx)
	if ((SETTINGS_GPS_BAUDRATE_GET(nonVolatileSettings) == 0U) || (SETTINGS_GPS_BAUDRATE_GET(nonVolatileSettings) > GPS_BAUDRATES_ARRAY_MAX))
	{
		gpsStartBaudRateAutodetection();
	}
	else
	{
		gpsStopBaudRateAutodetection();
		gpsSetBaudRateByIndex((SETTINGS_GPS_BAUDRATE_GET(nonVolatileSettings) - 1));
	}
#endif
#endif

	return false;
}

#if 0
void settingsInitVFOChannel(int vfoNumber)
{
	// temporary hack in case the code plug has no RxGroup selected
	// The TG needs to come from the RxGroupList
	if (settingsVFOChannel[vfoNumber].rxGroupList == 0)
	{
		settingsVFOChannel[vfoNumber].rxGroupList = 1;
	}

	if (settingsVFOChannel[vfoNumber].contact == 0)
	{
		settingsVFOChannel[vfoNumber].contact = 1;
	}
}
#endif

// returns true on default settings, false if upgraded.
bool settingsRestoreDefaultSettings(void)
{
	nonVolatileSettings.location.lat = SETTINGS_UNITIALISED_LOCATION_LAT;// Value that are out of range, so that it can be detected in the Satellite menu;
	nonVolatileSettings.location.lon = 0;
	nonVolatileSettings.timezone = SETTINGS_TIMEZONE_UTC;

	nonVolatileSettings.magicNumber = STORAGE_MAGIC_NUMBER;

	nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE] = 0;
	nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_VFO_A_MODE] = 0;
	nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_VFO_B_MODE] = 0;
	nonVolatileSettings.currentZone = 0;
	nonVolatileSettings.backlightMode =
#if defined(PLATFORM_GD77S)
			BACKLIGHT_MODE_NONE;
#else
			BACKLIGHT_MODE_AUTO;
#endif
	nonVolatileSettings.backLightTimeout = 0U;//0 = never timeout. 1 - 255 time in seconds
	nonVolatileSettings.displayContrast =
#if defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A)
			0x0e; // 14
#elif defined (PLATFORM_RD5R)
			0x06;
#else
			0x12; // 18
#endif
	nonVolatileSettings.initialMenuNumber =
#if defined(PLATFORM_GD77S)
			UI_CHANNEL_MODE;
#else
			UI_CHANNEL_MODE; // TYT project: start on the channels, not on the VFO
#endif
	nonVolatileSettings.displayBacklightPercentage[DAY] = 100;// 100% brightness
	nonVolatileSettings.displayBacklightPercentage[NIGHT] = 100;
	nonVolatileSettings.displayBacklightPercentageOff = 0;// 0% brightness
	nonVolatileSettings.bearingReference = 0U; // S6 1.3.56: T, true north (T, G or M, CPS only)
	nonVolatileSettings.coordinateFormat = 0U; // S6 1.3.56: Decimal Degrees (CPS only, default DD)
	nonVolatileSettings.txPowerLevel =
#if defined(PLATFORM_GD77S)
			3U; // 750mW
#else
			4U; // 1 W   3:750  2:500  1:250
#endif

	nonVolatileSettings.userPower = 4100U;// Max DAC value is 4095. 4100 is a hack to make the numbers more palatable.

	memset(&nonVolatileSettings.bitfieldOptions, 0, (sizeof(uint32_t) * SETTINGS_BITS_NUMBER_OF_BANKS));
#if !defined(PLATFORM_GD77S)
#if defined(PLATFORM_MD9600)
	settingsSetOptionBit(BIT_BATTERY_VOLTAGE_IN_HEADER, true);
#endif
	settingsSetOptionBit(BIT_SETTINGS_UPDATED, true);// we need to keep track if the user has been notified about settings update.
#endif

	nonVolatileSettings.overrideTG = 0U;// 0 = No override
	nonVolatileSettings.txTimeoutBeepX5Secs = 2U;
	nonVolatileSettings.beepVolumeDivider = 4U; //-6dB: Beeps are way too loud using the same setting as the official firmware
	nonVolatileSettings.micGainDMR = SETTINGS_DMR_MIC_ZERO; // Normal value
	nonVolatileSettings.micGainFM = SETTINGS_FM_MIC_ZERO; // Normal Value
	nonVolatileSettings.tsManualOverride = 0U; // No manual TS override using the Star key
	nonVolatileSettings.currentVFONumber = CHANNEL_VFO_A;
	nonVolatileSettings.dmrDestinationFilter = DMR_DESTINATION_FILTER_RXG; // S6 1.3.11: fixed, the RX Group List is always the filter
	nonVolatileSettings.dmrCcTsFilter = DMR_CCTS_FILTER_CC_TS;

	nonVolatileSettings.dmrCaptureTimeout = 10U;// Default to holding 10 seconds after a call ends
	nonVolatileSettings.analogFilterLevel = ANALOG_FILTER_CSS;
	trxSetAnalogFilterLevel(nonVolatileSettings.analogFilterLevel);
	nonVolatileSettings.scanDelay = 5U;// 5 seconds
	nonVolatileSettings.scanStepTime = 0;// 30ms
	nonVolatileSettings.scanModePause = SCAN_MODE_HOLD;
	nonVolatileSettings.squelchDefaults[RADIO_BAND_VHF]		= 10U;// 1 - 21 = 0 - 100% , same as from the CPS variable squelch
#if !(defined(PLATFORM_MD9600) || defined(PLATFORM_MD380))
	nonVolatileSettings.squelchDefaults[RADIO_BAND_220MHz]	= 10U;// 1 - 21 = 0 - 100% , same as from the CPS variable squelch
#endif
	nonVolatileSettings.squelchDefaults[RADIO_BAND_UHF]		= 10U;// 1 - 21 = 0 - 100% , same as from the CPS variable squelch
	nonVolatileSettings.dmrPosOff = 0; // S6 1.3.5: "DMR Pos" On (the byte was hotspotType; Hotspot is removed)
	nonVolatileSettings.privateCalls = ALLOW_PRIVATE_CALLS_OFF; // S6 1.5.2: Off is the standard (spec 3.7)

    // Set all these value to zero to force the operator to set their own limits.
	nonVolatileSettings.vfoScanLow[CHANNEL_VFO_A] = 0U;
	nonVolatileSettings.vfoScanLow[CHANNEL_VFO_B] = 0U;
	nonVolatileSettings.vfoScanHigh[CHANNEL_VFO_A] = 0U;
	nonVolatileSettings.vfoScanHigh[CHANNEL_VFO_B] = 0U;

	nonVolatileSettings.contactDisplayPriority = CONTACT_DISPLAY_PRIO_CC_DB_TA;
	nonVolatileSettings.splitContact = SPLIT_CONTACT_ON_TWO_LINES;
	nonVolatileSettings.beepOptions = BEEP_TX_STOP | BEEP_TX_START;
	// VOX related
	nonVolatileSettings.voxThreshold = 20U;
	nonVolatileSettings.voxTailUnits = (1U + 4U); // 2 seconds tail

#if defined(PLATFORM_GD77S)
	nonVolatileSettings.audioPromptMode = AUDIO_PROMPT_MODE_VOICE_LEVEL_3;
#else
	nonVolatileSettings.audioPromptMode = AUDIO_PROMPT_MODE_BEEP; // TYT project: no voice levels
#endif

	nonVolatileSettings.temperatureCalibration = 0;
	nonVolatileSettings.batteryCalibration = (0x05) + (0x07 << 4);// Time is in upper 4 bits battery calibration in upper 4 bits

	nonVolatileSettings.ecoLevel = 1;
	nonVolatileSettings.dmrRxAGC = 0;// disabled
	nonVolatileSettings.apo = 0;

	nonVolatileSettings.vfoSweepSettings = 0x6756U; // the VFO sweep is gone (S6 1.5.2); its place keeps its value

	nonVolatileSettings.keypadTimerLong = 5U;
	nonVolatileSettings.keypadTimerRepeat = 3U;
	nonVolatileSettings.autolockTimer = 0U;
	nonVolatileSettings.roaming = ROAMING_OFF;

#if defined(HAS_GPS)
	nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_MODE_SET(nonVolatileSettings, GPS_NOT_DETECTED);
#if defined(STM32F405xx)
	nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_BAUDRATE_SET(nonVolatileSettings, 0U);
	gpsStartBaudRateAutodetection();
#endif

#if defined(LOG_GPS_DATA)
	nonVolatileSettings.gpsLogMemOffset = 0U;
#endif
#endif

	nonVolatileSettings.lastTalkerOnScreenTimer = 0U;

#if defined(PLATFORM_RD5R)
	nonVolatileSettings.currentChannelIndexInZone = 0;
	nonVolatileSettings.currentChannelIndexInAllZone = 1;
#else // These two has to be used on any platform but RD5R and MD-9600
	nonVolatileSettings.dualWatchOptions = 0;
	nonVolatileSettings.dualScreenSlot = 0;
#endif

	currentChannelData = &settingsVFOChannel[nonVolatileSettings.currentVFONumber];// Set the current channel data to point to the VFO data since the default screen will be the VFO

	//readDone: // Used when upgrading

	settingsDirty = true;

	settingsSaveSettings(false);

	return true;
}

// --- Helpers ---
void settingsSetBOOL(bool *s, bool v)
{
	*s = v;
	settingsSetDirty();
}

void settingsSetINT8(int8_t *s, int8_t v)
{
	*s = v;
	settingsSetDirty();
}

void settingsSetUINT8(uint8_t *s, uint8_t v)
{
	*s = v;
	settingsSetDirty();
}

void settingsSetINT16(int16_t *s, int16_t v)
{
	*s = v;
	settingsSetDirty();
}

void settingsSetUINT16(uint16_t *s, uint16_t v)
{
	*s = v;
	settingsSetDirty();
}

void settingsSetINT32(int32_t *s, int32_t v)
{
	*s = v;
	settingsSetDirty();
}

void settingsSetUINT32(uint32_t *s, uint32_t v)
{
	*s = v;
	settingsSetDirty();
}

void settingsIncINT8(int8_t *s, int8_t v)
{
	*s = *s + v;
	settingsSetDirty();
}

void settingsIncUINT8(uint8_t *s, uint8_t v)
{
	*s = *s + v;
	settingsSetDirty();
}

void settingsIncINT16(int16_t *s, int16_t v)
{
	*s = *s + v;
	settingsSetDirty();
}

void settingsIncUINT16(uint16_t *s, uint16_t v)
{
	*s = *s + v;
	settingsSetDirty();
}

void settingsIncINT32(int32_t *s, int32_t v)
{
	*s = *s + v;
	settingsSetDirty();
}

void settingsIncUINT32(uint32_t *s, uint32_t v)
{
	*s = *s + v;
	settingsSetDirty();
}

void settingsDecINT8(int8_t *s, int8_t v)
{
	*s = *s - v;
	settingsSetDirty();
}

void settingsDecUINT8(uint8_t *s, uint8_t v)
{
	*s = *s - v;
	settingsSetDirty();
}

void settingsDecINT16(int16_t *s, int16_t v)
{
	*s = *s - v;
	settingsSetDirty();
}

void settingsDecUINT16(uint16_t *s, uint16_t v)
{
	*s = *s - v;
	settingsSetDirty();
}

void settingsDecINT32(int32_t *s, int32_t v)
{
	*s = *s - v;
	settingsSetDirty();
}

void settingsDecUINT32(uint32_t *s, uint32_t v)
{
	*s = *s - v;
	settingsSetDirty();
}
// --- End of Helpers ---

void settingsSetOptionBit(bitfieldOptions_t bit, bool set)
{
	uint32_t value = SETTINGS_BITS_ARRAY_VALUE(bit);

	if (set)
	{
		nonVolatileSettings.bitfieldOptions[SETTINGS_BITS_ARRAY_BANK(bit)] |= value;
	}
	else
	{
		nonVolatileSettings.bitfieldOptions[SETTINGS_BITS_ARRAY_BANK(bit)] &= ~value;
	}
	settingsSetDirty();
}

bool settingsIsOptionBitSetFromSettings(settingsStruct_t *sets, bitfieldOptions_t bit)
{
	return ((sets->bitfieldOptions[SETTINGS_BITS_ARRAY_BANK(bit)] & SETTINGS_BITS_ARRAY_VALUE(bit)) == SETTINGS_BITS_ARRAY_VALUE(bit));
}

bool settingsIsOptionBitSet(bitfieldOptions_t bit)
{
#if defined(S6_NO_TX)
	// Sentinel6 TEST-ONLY (S6_NO_TX): TX inhibit is always on (in RAM only: the stored setting is untouched), so PTT, VOX and every transmit path refuse
	// with the radio's usual "TX inhibit" warning (radioSetTx and radioFastTx also refuse).
	if (bit == BIT_TX_INHIBIT)
	{
		return true;
	}
#endif
	return (settingsIsOptionBitSetFromSettings(&nonVolatileSettings, bit));
}

void settingsSetDirty(void)
{
	settingsDirty = true;

#if defined(PLATFORM_RD5R)
	dirtyTime = ticksGetMillis();
#endif
}

void settingsSetVFODirty(void)
{
	settingsVFODirty = true;

#if defined(PLATFORM_RD5R)
	dirtyTime = ticksGetMillis();
#endif
}

// S6 1.5.1: what is kept, with what is only for now put back: as powerOffFinalStage() does at the switch-off
static void settingsImage(settingsStruct_t *image)
{
	memcpy(image, &nonVolatileSettings, sizeof(*image));
	channelGroupKept(&image->overrideTG, &image->tsManualOverride); // S6 1.5.2
}

// S6 1.5.1: never while a value that is only for now cannot be told from the kept one, nor over what the CPS writes
static bool settingsAutoSaveAllowed(void)
{
	int menu = menuSystemGetCurrentMenuNumber();

	return ((menu != UI_CPS) && (menu != UI_POWER_OFF) && (menu != UI_TX_SCREEN) && (menu != UI_SPLASH_SCREEN) &&
			(monitorModeData.isEnabled == false) && (usbComHoldsSettings() == false) && (spiFlashInitHasFailed == false) &&
			((menuSystemGetRootMenuNumber() != UI_VFO_MODE) || ((uiDataGlobal.Scan.active == false) && (uiDataGlobal.Scan.toneActive == false))));
}

// Every pass of the main loop. S6 1.5.1: a change is saved soon after it (functions/s6_autosave.h).
void settingsSaveIfNeeded(void)
{
	static s6AutoSave_t autoSave;
	uint32_t now = ticksGetMillis();
	settingsStruct_t image, summed;
	uint32_t sum = 2166136261U;

	if ((s6AutoSaveLookDue(&autoSave, now) == false) || (settingsAutoSaveAllowed() == false))
	{
		return;
	}

	settingsImage(&image);
	memcpy(&summed, &image, sizeof(summed));
	memset(&summed.location, 0, sizeof(summed.location)); // the GPS moves it all the time: saved along with the rest only
	summed.gpsLogMemOffset = 0U;
	sum = s6AutoSaveSum(sum, &summed, sizeof(summed));
	sum = s6AutoSaveSum(sum, settingsVFOChannel, sizeof(settingsVFOChannel));
	sum = s6AutoSaveSum(sum, lastUsedChannelInZoneData, CODEPLUG_ALL_ZONES_MAX + 1);

	if (s6AutoSaveLook(&autoSave, now, sum, ((trxTransmissionEnabled == false) && (trxIsTransmitting == false) &&
			(ledsGreenShouldBeOn() == false) && (melody_play == NULL))))
	{
		bool ok = settingsWrite(&image, true);

		ok = codeplugSaveLastUsedChannelInZone() && ok;
		s6AutoSaveDone(&autoSave, ticksGetMillis(), ok);
	}
}

int settingsGetScanStepTimeMilliseconds(void)
{
#if defined(ENABLE_SPECTRUM)
	// DEV experiment: the scan step time is floored at TIMESLOT_DURATION (30 ms) because
	// a DIGITAL step has to sit through a DMR timeslot to catch a burst. An ANALOG step
	// has no such constraint -- measured on this radio, a latching retune needs ~2.6 ms
	// before a carrier is detectable and ~4.7 ms before the level is accurate.
	//
	// Overriding here rather than at the call sites is deliberate: every scan path (VFO
	// and channel mode, and the scan tick that recomputes the dwell on every step) derives
	// its dwell from this one function, so patching the individual sites left the tick
	// free to put the 30 ms back. The digital paths compare this value against their own
	// DMR minimums and take the larger, so they are unaffected by a smaller value here.
	if ((spectrumScanAnalogDwellMs != 0) && (trxGetMode() != RADIO_MODE_DIGITAL))
	{
		return spectrumScanAnalogDwellMs;
	}
#endif
#if defined(ENABLE_FAST_SCAN)
	if (nonVolatileSettings.scanStepTime > SCAN_STEP_TIME_SLOWEST_INDEX)
	{
		uint8_t fastIndex = (uint8_t)(nonVolatileSettings.scanStepTime - (SCAN_STEP_TIME_SLOWEST_INDEX + 1));

		// The stored byte comes from flash and from CHIRP: a value above 19 (older or foreign
		// image, bad write) would index past SCAN_STEP_FAST_MS. Treat it as the 30 ms default,
		// the same value settingsGetAdjacentScanStepTime() snaps an unknown entry to.
		if (fastIndex >= SCAN_STEP_TIME_NUM_FAST)
		{
			return TIMESLOT_DURATION;
		}
		return SCAN_STEP_FAST_MS[fastIndex];
	}
#endif
	return TIMESLOT_DURATION + (nonVolatileSettings.scanStepTime * TIMESLOT_DURATION);
}

#if defined(ENABLE_FAST_SCAN)
/* Sub-30 ms analog scan steps, in the order the stored indices 16..19 encode them.
 *
 * 6 ms is the floor ON PURPOSE and must not be lowered. Measured on this radio against a
 * level-controlled carrier, the detection threshold degrades gently down to 4 ms (1 dB at
 * 6 ms, 2 dB at 4 ms) and then falls off a CLIFF: at 3 ms and below the scanner never
 * stops at ANY signal level, however strong. The scanner samples RSSI 1 ms after the
 * retune and stops on `trxRxNoise < squelch`; below ~4 ms the noise reading has not
 * recovered from the receiver restart, so that comparison can never be satisfied. 4 ms
 * works but sits one millisecond from total failure, which is no margin for temperature,
 * band or unit-to-unit spread -- hence 6 ms as the fastest offered value.
 *
 * Digital scanning is unaffected whatever is chosen here: every digital path takes
 * max(this value, its own DMR timeslot minimum), so a fast step silently becomes the DMR
 * minimum on a digital channel. */
const uint16_t SCAN_STEP_FAST_MS[SCAN_STEP_TIME_NUM_FAST] = { 20, 15, 10, 6 };

/* Menu/CHIRP navigation order, fastest first, then the original 0..15 (30..480 ms).
 * Stored values 0..15 keep their original meaning so existing codeplugs, saved settings
 * and CHIRP images are unaffected; only 16..19 are new. Navigating by this table rather
 * than by the raw stored value is what makes the menu read monotonically
 * 6, 10, 15, 20, 30, 60 ... 480 ms instead of jumping from 480 back to 20. */
static const uint8_t SCAN_STEP_ORDER[] =
{
	19, 18, 17, 16,                                     // 6, 10, 15, 20 ms
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 // 30 .. 480 ms
};

/* Step to the next/previous scan step time in display order. `slower` follows the
 * existing menu convention that the increment key lengthens the dwell. Returns the value
 * unchanged at either end. */
uint8_t settingsGetAdjacentScanStepTime(uint8_t current, bool slower)
{
	for (uint8_t i = 0; i < ARRAY_SIZE(SCAN_STEP_ORDER); i++)
	{
		if (SCAN_STEP_ORDER[i] == current)
		{
			if (slower && ((i + 1) < ARRAY_SIZE(SCAN_STEP_ORDER)))
			{
				return SCAN_STEP_ORDER[i + 1];
			}
			if ((slower == false) && (i > 0))
			{
				return SCAN_STEP_ORDER[i - 1];
			}
			return current;
		}
	}
	return 0;   // stored value out of range (older firmware / bad image): snap to 30 ms
}
#endif

#if !defined(PLATFORM_GD77S)
static void settingsVFOSanityCheck(CodeplugChannel_t *vfo, Channel_t vfoNumber)
{
	if ((trxGetBandFromFrequency(vfo->txFreq) == FREQUENCY_OUT_OF_BAND) || (trxGetBandFromFrequency(vfo->rxFreq) == FREQUENCY_OUT_OF_BAND))
	{
		vfo->chMode = RADIO_MODE_ANALOG;
		vfo->txFreq = vfo->rxFreq = DEFAULT_USER_FREQUENCY_BANDS[RADIO_BAND_VHF].minFreq;
		vfo->txTone = vfo->rxTone = CODEPLUG_CSS_TONE_NONE;
		vfo->sql = 10U;
		vfo->encrypt = 0U; // S6 1.5.1: a new VFO, not a damaged one: a blank record reads as "No Key"
		vfo->VFOflag5 &= 0x0F; // set freq step to 2.5kHz

		codeplugSetVFO_ChannelData(vfo, vfoNumber);
	}
}
#endif

bool settingsLocationIsValid(void)
{
	return (nonVolatileSettings.location.lat != SETTINGS_UNITIALISED_LOCATION_LAT);
}

double settingsLocationGetLatitude(void)
{
	return latLonFixed32ToDouble(nonVolatileSettings.location.lat);
}

double settingsLocationGetLongitude(void)
{
	return 	latLonFixed32ToDouble(nonVolatileSettings.location.lon);
}
