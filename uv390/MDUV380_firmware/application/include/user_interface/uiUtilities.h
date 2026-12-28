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
#ifndef _OPENGD77_UIUTILITIES_H_
#define _OPENGD77_UIUTILITIES_H_

#include <math.h>
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "functions/settings.h"

// S6 1.5.2: snprintf() for a line of the screen, where a text that is too long is meant to end at the edge
int snprintfCut(char *buf, size_t size, const char *format, ...) __attribute__((format(printf, 3, 4)));


#define COMPUTE_BUILD_YEAR \
    ( \
        (__DATE__[ 7] - '0') * 1000 + \
        (__DATE__[ 8] - '0') *  100 + \
        (__DATE__[ 9] - '0') *   10 + \
        (__DATE__[10] - '0') \
    )


#define COMPUTE_BUILD_DAY \
    ( \
        ((__DATE__[4] >= '0') ? (__DATE__[4] - '0') * 10 : 0) + \
        (__DATE__[5] - '0') \
    )


#define BUILD_MONTH_IS_JAN (__DATE__[0] == 'J' && __DATE__[1] == 'a' && __DATE__[2] == 'n')
#define BUILD_MONTH_IS_FEB (__DATE__[0] == 'F')
#define BUILD_MONTH_IS_MAR (__DATE__[0] == 'M' && __DATE__[1] == 'a' && __DATE__[2] == 'r')
#define BUILD_MONTH_IS_APR (__DATE__[0] == 'A' && __DATE__[1] == 'p')
#define BUILD_MONTH_IS_MAY (__DATE__[0] == 'M' && __DATE__[1] == 'a' && __DATE__[2] == 'y')
#define BUILD_MONTH_IS_JUN (__DATE__[0] == 'J' && __DATE__[1] == 'u' && __DATE__[2] == 'n')
#define BUILD_MONTH_IS_JUL (__DATE__[0] == 'J' && __DATE__[1] == 'u' && __DATE__[2] == 'l')
#define BUILD_MONTH_IS_AUG (__DATE__[0] == 'A' && __DATE__[1] == 'u')
#define BUILD_MONTH_IS_SEP (__DATE__[0] == 'S')
#define BUILD_MONTH_IS_OCT (__DATE__[0] == 'O')
#define BUILD_MONTH_IS_NOV (__DATE__[0] == 'N')
#define BUILD_MONTH_IS_DEC (__DATE__[0] == 'D')


#define COMPUTE_BUILD_MONTH \
    ( \
        (BUILD_MONTH_IS_JAN) ?  1 : \
        (BUILD_MONTH_IS_FEB) ?  2 : \
        (BUILD_MONTH_IS_MAR) ?  3 : \
        (BUILD_MONTH_IS_APR) ?  4 : \
        (BUILD_MONTH_IS_MAY) ?  5 : \
        (BUILD_MONTH_IS_JUN) ?  6 : \
        (BUILD_MONTH_IS_JUL) ?  7 : \
        (BUILD_MONTH_IS_AUG) ?  8 : \
        (BUILD_MONTH_IS_SEP) ?  9 : \
        (BUILD_MONTH_IS_OCT) ? 10 : \
        (BUILD_MONTH_IS_NOV) ? 11 : \
        (BUILD_MONTH_IS_DEC) ? 12 : \
        /* error default */  99 \
    )

#define COMPUTE_BUILD_HOUR ((__TIME__[0] - '0') * 10 + __TIME__[1] - '0')
#define COMPUTE_BUILD_MIN  ((__TIME__[3] - '0') * 10 + __TIME__[4] - '0')
#define COMPUTE_BUILD_SEC  ((__TIME__[6] - '0') * 10 + __TIME__[7] - '0')


#define BUILD_DATE_IS_BAD (__DATE__[0] == '?')

#define BUILD_YEAR  ((BUILD_DATE_IS_BAD) ? 99 : COMPUTE_BUILD_YEAR)
#define BUILD_MONTH ((BUILD_DATE_IS_BAD) ? 99 : COMPUTE_BUILD_MONTH)
#define BUILD_DAY   ((BUILD_DATE_IS_BAD) ? 99 : COMPUTE_BUILD_DAY)

#define BUILD_TIME_IS_BAD (__TIME__[0] == '?')

#define BUILD_HOUR  ((BUILD_TIME_IS_BAD) ? 99 :  COMPUTE_BUILD_HOUR)
#define BUILD_MIN   ((BUILD_TIME_IS_BAD) ? 99 :  COMPUTE_BUILD_MIN)
#define BUILD_SEC   ((BUILD_TIME_IS_BAD) ? 99 :  COMPUTE_BUILD_SEC)

#define BUILD_DAY_CH0 ((__DATE__[4] >= '0') ? (__DATE__[4]) : '0')
#define BUILD_DAY_CH1 (__DATE__[ 5])


#if defined(PLATFORM_MD9600)
#define CLICK_DISCRIMINATOR 50U
#endif

typedef struct
{
	uint32_t			entries;
	uint8_t				contactLength;
	uint32_t			slices[ID_SLICES]; // [0] is min availabel ID, [ID_SLICES - 1] is max available ID
	uint32_t			IDsPerSlice;
} dmrIDsCache_t;


#define TS_NO_OVERRIDE  0
void tsSetManualOverride(Channel_t chan, int8_t ts);
void tsSetFromContactOverride(Channel_t chan, CodeplugContact_t *contact);
int8_t tsGetManualOverride(Channel_t chan);
int8_t tsGetManualOverrideFromCurrentChannel(void);
bool tsIsManualOverridden(Channel_t chan);
void tsSetContactHasBeenOverriden(Channel_t chan, bool isOverriden);
bool tsIsContactHasBeenOverridden(Channel_t chan);
bool tsIsContactHasBeenOverriddenFromCurrentChannel(void);

bool isQSODataAvailableForCurrentTalker(void);
//int alignFrequencyToStep(int freq, int step);
char *chomp(char *str);
int32_t getFirstSpacePos(const char *str);
void dmrIDCacheInit(void);
void dmrIDCacheClear(void);
uint32_t dmrIDCacheGetCount(void);
bool dmrIDLookup(uint32_t targetId, dmrIdDataStruct_t *foundRecord);
bool contactIDLookup(uint32_t id, ContactCalltype_t calltype, char *buffer);
bool uiUtilitySpdrCallerName(uint32_t id, char name[MAX_DMR_ID_CONTACT_TEXT_LENGTH], bool *isContact); // S6 1.5.2: contacts and DMR ID database, as for DMR
void uiUtilityPrivateCallerName(uint32_t id, const char *talkerAlias, char *name, size_t nameSize);
void uiUtilityRenderHeader(bool forceBatteryDisplay);
void uiUtilityRenderQSODataAndUpdateScreen(void); // a timer callback: the caller's data on the main screen
void uiUtilityRedrawHeaderOnly(bool forceBatteryDisplay);
LinkItem_t *lastHeardFindInList(uint32_t id);
void lastHeardInitList(void);
void lastHeardSetRssi(const LinkItem_t *item, int dBm);
int lastHeardGetRssi(const LinkItem_t *item); // dBm, 0 if unknown
void lastHeardClearWorkingTAData(void);
bool lastHeardListUpdate(uint8_t *dmrDataBuffer, bool forceOnHotspot);
void lastHeardClearLastID(void);
void uiUtilityDrawRSSIBarGraph(void);
bool uiUtilityDrawTelemetryRx(int16_t y, int16_t historyY, int16_t historyHeight);
bool uiUtilityHomeScreenIsActive(void);
void uiUtilitySpdrCallScreenCheck(void); // S6 1.3.40 (M18)
uint8_t uiUtilityKeyIconNow(bool *receiving); // S6 1.3.42: s6KeyIcon_t, the confirmed key icon now, and if the radio receives (the antenna)
void uiUtilityKeyIconCheck(void);     // S6 1.3.42: redraws the key icon and the antenna alone when one changed
void uiUtilityHomeScreenDraw(int txTimeSecs, bool showCall, const char *zoneText);
void uiUtilityHomeScreenDrawStatusBar(void);
// S6 1.3.25: what the VFO shows in its card, in each of its states (the classic drawing is gone)
typedef struct
{
	uint8_t     state;        // HOME_VFO_NORMAL... (uiHomeScreen.h)
	const char *entryText;    // the digits being typed, in the place of the frequency, or NULL
	int8_t      cursor;       // the next digit to type (an amber bar under it), -1 none
	const char *topRightText; // HOME_VFO_NORMAL: NULL for DIRECT / DUPLEX
	const char *detailText;   // under the frequency; HOME_VFO_NORMAL: NULL for the channel settings
	const char *limitLow;     // HOME_VFO_SCAN_LIMITS: the two rows
	const char *limitHigh;
} uiUtilityVfoView_t;
void uiUtilityHomeScreenDrawVFO(int txTimeSecs, bool showCall, const uiUtilityVfoView_t *view); // S6 1.3.17
void uiUtilityRenderLevelBarRows(void);
void uiUtilityDrawFMMicLevelBarGraph(bool micOn);
void uiUtilityDrawDMRMicLevelBarGraph(void);
void channelGroupLoad(int channel); // S6 1.5.2: whom a programmed channel calls
void channelGroupLeaveVfo(void);
void channelGroupEnterVfo(void);
void channelGroupKept(uint32_t *group, uint16_t *ts);
uint32_t channelGroupHeard(void);
bool channelGroupCallIsOn(int channel);
void setOverrideTGorPC(uint32_t tgOrPc, bool privateCall);


uint16_t cssGetToneFromIndex(uint8_t index, CodeplugCSSTypes_t type);
uint8_t cssGetToneIndex(uint16_t tone, CodeplugCSSTypes_t type);
void cssIncrement(uint16_t *tone, uint8_t *index, uint8_t step, CodeplugCSSTypes_t *type, bool loop, bool stayInCSSType);
void cssDecrement(uint16_t *tone, uint8_t *index, uint8_t step, CodeplugCSSTypes_t *type, bool loop, bool stayInCSSType);

size_t dcsPrintf(char *dest, size_t maxLen, char *prefix, uint16_t tone);

void freqEnterReset(void);
int freqEnterRead(int startDigit, int endDigit, bool simpleDigits);

int getBatteryPercentage(void);
void batteryShownPercentTick(uint32_t nowMs, bool transmitting); // S6 1.3.43: moves the shown battery percent
void getBatteryVoltage(int *volts, int *mvolts);
bool s6PowerStep(bool up); // S6 1.3.23: one step of the power of the channel in use (or the VFO)
bool decreasePowerLevel(void);
bool increasePowerLevel(bool allowFullPower);



extern const uint32_t VOICE_PROMPTS_FLASH_HEADER_ADDRESS; // S6 1.3.24: now the second part of the DMR ID database
void uiUtilityBuildTgOrPCDisplayName(char *nameBuf, int bufferLen);
void acceptPrivateCall(uint32_t id, int timeslot);
void monitorModeEnd(void); // S6 1.5.1
void monitorModeCheck(void); // S6 1.5.2
bool handleMonitorMode(uiEvent_t *ev);

// TYT project: programmable buttons. A table of 10 bytes in the codeplug, written by the CPS (the Up/Down rows: S6 1.3.19).
#define TYT_BUTTONS_ADDR 0x7560
// S6 1.5.1: ms from "transmission up" to the talk permit pips, the same in every mode (functions/s6_talk_permit.h)
uint16_t tytTalkPermitToneDelayMs(void);
enum
{
	TYT_BTN_SB1_SHORT = 0, // Side Button 1, Short Press
	TYT_BTN_SB1_LONG,      // Side Button 1, Long Press
	TYT_BTN_SB2_SHORT,     // Side Button 2, Short Press
	TYT_BTN_SB2_LONG,      // Side Button 2, Long Press
	TYT_BTN_SB1_KNOB,      // Side Button 1 held, channel knob
	TYT_BTN_SB2_KNOB,      // Side Button 2 held, channel knob
	TYT_BTN_STAR_LONG,     // * key, Long Press
	TYT_BTN_HASH_LONG,     // # key, Long Press
	TYT_BTN_UPDOWN_SHORT,  // front Up and Down keys, Short Press (0x7568)
	TYT_BTN_UPDOWN_LONG,   // front Up and Down keys, Long Press, repeating while held (0x7569)
	TYT_BTN_NUM
};

// S6 1.5.2 (spec 4.4): the one lock key of this radio, and what the lock message says
#define S6_LOCK_KEY         KEY_STAR
#define S6_LOCK_KEY_BUTTON  TYT_BTN_STAR_LONG
#define S6_LOCK_KEY_TEXT    "Hold *"
enum // functions of a press
{
	TYT_FN_UNASSIGNED = 0,
	TYT_FN_MONITOR,        // only as the Long Press of a side button: active while the button is held
	TYT_FN_SCAN,
	TYT_FN_TALKAROUND,
	TYT_FN_KEYPAD_LOCK,
	TYT_FN_DISPLAY_MODE,
	TYT_FN_VOX,
	TYT_FN_GPS,
	TYT_FN_VFO_CHANNEL,    // S6 1.3.19: VFO/Channel Mode, from the channel screen to VFO and back (side buttons, * and # Long Press)
	TYT_FN_BACKLIGHT,      // S6 1.5.2: a dark screen on, a lit one off, in every Backlight Mode
	TYT_FN_NUM
};
enum // functions of the knob with a side button held
{
	TYT_KNOB_UNASSIGNED = 0, // the knob changes the channel
	TYT_KNOB_ZONE,
	TYT_KNOB_TX_POWER,
	TYT_KNOB_NUM,
	TYT_KNOB_STORED_TALKGROUP = 3 // gone in 1.5.2: no knob changes a group; a codeplug with it: Unassigned
};
enum // functions of the front Up and Down keys, Short Press (S6 1.3.19)
{
	TYT_UPDOWN_UNASSIGNED = 0,
	TYT_UPDOWN_ZONE,         // Zone Up/Down
	TYT_UPDOWN_SHORT_NUM     // S6 1.5.2: 2 (Talkgroup / Squelch) is gone; a codeplug with it: the standard, Zone Up/Down
};
enum // functions of the front Up and Down keys, Long Press (S6 1.3.19)
{
	TYT_UPDOWN_LONG_UNASSIGNED = 0,
	TYT_UPDOWN_LONG_SQUELCH, // Squelch Up/Down, one step at a time while the key is held (FM)
	TYT_UPDOWN_LONG_NUM
};
void tytButtonsLoad(void);
void tytChannelPowerSave(void);
uint8_t tytButtonsGet(int slot);
// S6 1.3.26: the side buttons' presses, on the channel screen and on the VFO screen (run: the screen's runner; NULL:
// the channel screen's)
bool tytButtonsHandleSideButtons(uiEvent_t *ev, void (*run)(uint8_t function));
// S6 1.3.26: the functions which work the same on both screens (Talkaround, Keypad Lock, Display Mode, GPS)
void tytFunctionDoesNothing(void);
bool tytButtonsRunShared(uint8_t function);
// S6 1.3.26: a press set to Unassigned: the error beep, and for a key (isKey) no beep when it is released
void tytButtonsPressDoesNothing(bool isKey);
bool vfoPrivateCallIsOn(void);
void vfoPrivateCallEnd(void);
extern bool keyBeepSilentRelease;
void keyToneInstead(const int16_t *melody);
void keyPressDoesNothing(uiEvent_t *ev);
void menuKeyDoesNothing(uiEvent_t *ev);

// QuickKeys
void saveQuickkeyMenuIndex(char key, uint8_t menuId, uint8_t entryId, uint8_t function);
void saveQuickkeyMenuLongValue(char key, uint8_t menuId, uint16_t entryiI);
void saveQuickkeyContactIndex(char key, uint16_t contactId);

void cssIncrement2(uint16_t *tone, uint8_t *index, CodeplugCSSTypes_t *type, bool loop, bool stayInCSSType);
void cssIncrement(uint16_t *tone, uint8_t *index, uint8_t step, CodeplugCSSTypes_t *type, bool loop, bool stayInCSSType);
uint16_t cssGetTone(uint8_t index, CodeplugCSSTypes_t type);

bool uiQuickKeysShowChoices(char *buf, const int bufferLen, const char *menuTitle);
bool uiQuickKeysIsStoring(uiEvent_t *ev);
void uiQuickKeysStore(uiEvent_t *ev, menuStatus_t *status);


void resetOriginalSettingsData(void);
void showErrorMessage(const char *message);
const char *getPowerLevel(uint8_t level);
const char *getPowerLevelUnit(uint8_t level);

uint8_t *coordsToMaidenhead(uint8_t *maidenheadBuffer, double longitude, double latitude);
void buildLocationAndMaidenheadStrings(char *locationBufferOrNull, char *maidenheadBufferOrNull, bool locIsValid);
double latLonFixed32ToDouble(uint32_t fixedVal);
uint32_t latLonDoubleToFixed32(double value);

double latLonFixed24ToDouble(uint32_t fixedVal);
uint32_t latLonDoubleToFixed24(double value);

double distanceToLocation(double latitude, double longitude);
double distanceBetweenTwoCoords(double lat1, double lon1, double lat2, double lon2, bool inKm);
double courseTo(double lat1, double lon1, double lat2, double lon2);

void uiSetUTCDateTimeInSecs(time_t_custom UTCdateTimeInSecs);

#ifdef USE_RTC
uint8_t getDayOfTheWeek(uint8_t day, uint8_t month, uint8_t year);
time_t getEpochTime(RTC_TimeTypeDef *rtcTime, RTC_DateTypeDef *rtcDate);
#endif

struct tm *gmtime_r_Custom(const time_t_custom *__restrict tim_p, struct tm *__restrict res);
time_t_custom mktime_custom(const struct tm * tb);

#if defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
time_t_custom getRtcTime_custom(void);
void setRtc_custom(time_t_custom tc);
#endif


#if ! defined(PLATFORM_GD77S)
void uiChannelModeOrVFOModeThemeDaytimeChange(bool toggle, bool isChannelMode);
#else
#define uiChannelModeOrVFOModeThemeDaytimeChange(x, y) do { } while(0)
#endif
bool txInhibitCheckAndWarn(bool held);

#if defined(STM32F405xx) && ! defined(PLATFORM_MD9600)
uint32_t cpuGetSignature(void);
uint32_t cpuGetRevision(void);
uint32_t cpuGetPackage(void);
int32_t cpuGetFlashSize(void);
#endif

#endif
