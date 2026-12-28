/*
 * Copyright (C) 2026 TA2TWC
 *
 * Based on the OpenGD77 firmware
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

#ifndef _OPENGD77_UIHOMESCREEN_H_
#define _OPENGD77_UIHOMESCREEN_H_

#include <stdint.h>
#include <stdbool.h>
#include "user_interface/uiTelemetry.h"

/*
 * Redesigned main screen (Channel mode), for the 160x128 colour displays.
 *
 * This module only draws, from the data it is given: it reads nothing from the radio (see uiUtilityHomeScreenDraw()).
 */

// Layout (y positions)
#define HOME_STATUS_BAR_HEIGHT          14 // the area cleared when the header has to be redrawn (see applicationMain.c)
#if defined(PLATFORM_VARIANT_DM1701) // 120 rows: the lines are closer, the history is thinner
#define HOME_Y_POS_NAME                 13
#define HOME_Y_POS_FREQUENCY            28
#define HOME_Y_POS_INFO                 61
#define HOME_Y_POS_CONTACT              70
#define HOME_Y_POS_TELEMETRY            87
#define HOME_Y_POS_HISTORY              113
#define HOME_HISTORY_HEIGHT             7
#define HOME_Y_POS_MIC_BAR              95 // while transmitting
#else
#define HOME_Y_POS_NAME                 14
#define HOME_Y_POS_FREQUENCY            30
#define HOME_Y_POS_INFO                 63
#define HOME_Y_POS_CONTACT              73
#define HOME_Y_POS_TELEMETRY            91
#define HOME_Y_POS_HISTORY              117
#define HOME_HISTORY_HEIGHT             11
#define HOME_Y_POS_MIC_BAR              100 // while transmitting
#endif
#define HOME_MIC_BAR_HEIGHT             4
#define HOME_ZONE_MAX_LEN               16 // the whole name of a zone
#define HOME_INFO_MAX_LEN               26

// S6 1.3.25: the VFO's states, all in the main screen's frame
#define HOME_VFO_NORMAL       0 // "VFO", or the digits of an RX frequency being typed
#define HOME_VFO_SCAN         1 // "SCAN" (green): between the limits, UP / DOWN top right
#define HOME_VFO_SCAN_LIMITS  2 // "SCAN LIMITS": the LOW and HIGH rows being typed
#define HOME_VFO_TONE_SCAN    3 // "TONE SCAN": "trying 88.5 Hz" in amber
#define HOME_VFO_TX_ENTRY     4 // "TX FREQUENCY" (amber): the typed digits, "RX 146.5200" under them

typedef struct
{
	bool               isDigital;
	bool               isTransmitting;
	bool               isScanning;
	bool               receiverElsewhere; // S6 1.3.29: the scan's receiver is on another channel than the one shown
	uint8_t            scanPriorityDot;  // S6 1.3.18 zone scan: 0 none, 2 lit phase of the blinking dot (a call on P1; S6 1.3.23: P2 is gone)
	int16_t            scanCooldownPermille; // S6 1.3.21: the P1 cooldown bar, 0..1000 of the hold left (1.3.23: 1000 during a P1 call); -1 none
	bool               tgOverridden;     // DMR: the talkgroup is not the one of the channel (manual override)
	uint8_t            encState;         // DMR: 0 clear, 1 encrypted, 2 received call encrypted without a key
	bool               keyMissing;       // S6 1.5.1: the channel shown names a key that is not in the radio: "No Key"
	bool               receiving;        // S6 1.5.2: the radio receives: the green antenna, from the same reading as keyIcon
	uint8_t            keyIcon;          // S6 1.3.42: s6KeyIcon_t, the confirmed key / crossed-out key / nothing
	bool               isSpdr;           // S6 1.3.34: the channel shown is an SPDR channel (violet badge and edge)
	bool               spdrBoth;         // S6 1.5.2: its SPDR Rate is 3200: the badge "SPDR+"
	bool               spdrCallBoth;     // S6 1.5.2: the SPDR call heard now is at 3200
	bool               spdrReceiving;    // S6 1.3.36: an SPDR call is playing on the channel shown (the green down arrow)
	uint8_t            timeSlot;         // 1 or 2 (DMR)
	uint8_t            colourCode;       // DMR
	bool               bandwidthIs25kHz; // FM
	bool               scanSkipped;      // S6 1.3.26: the scan leaves the shown channel out (SKIP in the card's column)
	const char        *channelName;
	const char        *zoneText;         // zone name and channel number
	const char        *contactText;      // TG / PC name (DMR), or CSS tone (FM)
	const char        *sideText;         // small text on the right of the contact line, could be NULL
	const char        *statusFlags;      // some letters for the status bar (R: reverse repeater, T: talkaround...), could be NULL
	uint32_t           rxFrequency;      // in 10Hz units
	uint32_t           txFrequency;
	uint8_t            batteryPercentage;
	uint16_t           txTimeSecs;       // while transmitting
	uint16_t           totTotalSecs;     // 0: no timeout
	uiTelemetryData_t  telemetry;

	// S6 1.3.17: the VFO uses the same frame
	bool               isVFO;
	const char        *vfoDuplexText;    // "DIRECT" (1.3.58; was "SIMPLEX") or "DUPLEX -5.000", top right of the card
	const char        *vfoDetailText;    // under the frequency: "CTCSS 100.0  25k", "CC1  TS2  TG 91"
	const char        *vfoEntryText;     // the digits being typed, in the place of the frequency, could be NULL
	uint8_t            vfoState;         // S6 1.3.25: HOME_VFO_NORMAL... (the classic drawing is gone)
	int8_t             vfoCursor;        // S6 1.3.25: the next digit to type (an amber bar under it), -1 none
	const char        *vfoLimitLow;      // S6 1.3.25, HOME_VFO_SCAN_LIMITS: the LOW and HIGH rows
	const char        *vfoLimitHigh;
	const char        *stripRightText;   // right of the bottom strip ("STEP 12.5k"), could be NULL

	// A DMR call is received: the caller replaces the channel name and the frequency
	bool               isReceivingCall;
	bool               callIsPrivate;
	bool               callMatchesTxSettings; // false when replying wouldn't be done on the TG, TS and CC of the caller
	const char        *callTalkgroupText;     // "TG 286", or the "Private call" text of the current language
	const char        *callerCallsign;
	const char        *callerText;            // name, location... could be NULL
	uint32_t           callerId;
	// S6 1.3.67: the two location lines in the CALL card (1.3.66: under it), in the small bold font; each could be NULL
	const char        *callLine1Text;         // the caller's coordinates, or "Location Pending", "Caller: No Fix", "No Location"
	const char        *callLine2Text;         // "12.4 km  47°T NE" or "---  ---"
} uiHomeScreenData_t;

// Draws the whole screen in the screen buffer
void uiHomeScreenDraw(const uiHomeScreenData_t *data);
// S6 1.3.42: the key icon alone, in the place the last drawing of the card gave it. S6 1.5.2: and the antenna with it; nothing if both are as drawn
void uiHomeScreenRedrawKeyIcon(uint8_t keyIcon, bool transmitting, bool receiving);
void uiHomeScreenDrawIcon(int16_t x, int16_t y, const char *const *rows); // S6 1.5.2
// S6 1.3.21: redraws and shows the P1 cooldown bar alone, if its length changed (-1: none). True if it did.
bool uiHomeScreenUpdateCooldown(int16_t permille);
// Only redraws the status bar (mode, TS/CC, clock, power, battery)
void uiHomeScreenDrawStatusBar(const uiHomeScreenData_t *data);
// Only redraws the signal bars of the bottom strip
void uiHomeScreenDrawSignal(int16_t rssidBm);
// Only redraws the Mic level bar of the transmit strip (barWidth: 0..DISPLAY_SIZE_X)
void uiHomeScreenDrawMicBar(int barWidth);


void uiHomeScreenDrawBattery(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t percentage);

#endif // _OPENGD77_UIHOMESCREEN_H_
