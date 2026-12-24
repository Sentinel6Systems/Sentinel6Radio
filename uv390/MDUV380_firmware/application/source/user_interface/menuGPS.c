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
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "interfaces/gps.h"
#include "usb/usb_com.h"
#include "functions/s6_geo.h" // S6 1.3.56: Coordinate Format
#include "functions/s6_location.h"  // S6 1.3.56: the Location Info texts and the bearing reference
#include "functions/s6_wmm_store.h" // S6 1.3.56: the magnetic model for the M bearing
#include "functions/s6_loc_motion.h" // S6 1.3.61: "Now" Course and Speed, the latest reading, 0 km/h and "---" when stopped
#include "functions/s6_loc_track.h"  // S6 1.3.60 / 1.3.61: the history Course and Speed, "Last 5 min" ... "Last 30 min"
#include "functions/ticks.h"

#if defined(HAS_GPS)

static void updateScreen(bool isFirstRun, bool forceRedraw);
static void handleEvent(uiEvent_t *ev);

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
#define CURRENT_PAGE_ON_MONOCHOME(p)  if (menuDataGlobal.currentItemIndex == (p))
#else
#define CURRENT_PAGE_ON_MONOCHOME(p)
#endif

#define POLAR_GRAPHICS_X_OFFSET     0

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
#if defined(PLATFORM_RD5R)
#define POLAR_GRAPHICS_Y_OFFSET    31
#define RSSI_X_OFFSET               0
#define RSSI_BARS_Y_POS            60
#define MAIDENHEAD_HDOP_Y_POS      40
#define NUM_BARS                   14
#define DOT_RADIUS                  1
#define MAIDENHEAD_HDOP_MARGIN      0

#define VALUES_FONT_SIZE            FONT_SIZE_3
#define VALUES_FONT_SIZE_SMALL      FONT_SIZE_2
#define UNITS_FONT_SIZE             FONT_SIZE_1
#define UNITS_Y_OFFSET              0
#define VALUES_RD5R_V_GAP           FONT_SIZE_3_HEIGHT
#define VALUES_RD5R_V_OFFSET        4

#define VALUES_FONT_WIDTH           8
#define VALUES_FONT_HEIGHT          8

#define DIRECTION_REGION_V_OFFSET   0
#define DIRECTION_REGION_H_OFFSET   0
#define CARDINALS_REGION_HEIGHT    (FONT_SIZE_2_HEIGHT - 1)

#define DIRECTION_SATS_X_POS       11
#define DIRECTION_SATS_Y_POS       28

#define DIRECTION_CARDINAL_OFFSET   8
#define DIRECTION_COURSE_X_POS     75
#define DIRECTION_COURSE_Y_POS     25

#define DIRECTION_ALT_X_POS        81
#define DIRECTION_ALT_Y_POS        28

#define DIRECTION_HDOP_X_POS       42
#define DIRECTION_HDOP_Y_POS       28

#define DIRECTION_HEADING_X_POS    28
#define DIRECTION_HEADING_Y_POS    31
#define DIRECTION_HEADING_RADIUS   16
#define TOP_ARROW_OFFSET           (DIRECTION_HEADING_RADIUS - 6)
#define BASE_ARROW_OFFSET          (DIRECTION_HEADING_RADIUS >> 1)

#define DIRECTION_FIXTYPE_X_POS    25
#define DIRECTION_FIXTYPE_Y_POS    28

#define DIRECTION_SPEED_X_POS      65
#define DIRECTION_SPEED_Y_POS      40

#define MAX_RADIUS                 15

#define MAX_RSSI_Y_PIXELS          29

#else // PLATFORM_RD5R

#define POLAR_GRAPHICS_Y_OFFSET    40
#define RSSI_X_OFFSET               0
#define RSSI_BARS_Y_POS            54
#define MAIDENHEAD_HDOP_Y_POS      48
#define NUM_BARS                   14
#define DOT_RADIUS                  1
#define MAIDENHEAD_HDOP_MARGIN      0

#define VALUES_FONT_SIZE            FONT_SIZE_3
#define VALUES_FONT_SIZE_SMALL      FONT_SIZE_2
#define UNITS_FONT_SIZE             FONT_SIZE_1
#define UNITS_Y_OFFSET              6
#define VALUES_RD5R_V_GAP           0
#define VALUES_RD5R_V_OFFSET        0

#define VALUES_FONT_WIDTH           8
#define VALUES_FONT_HEIGHT         16

#define DIRECTION_REGION_V_OFFSET   2
#define DIRECTION_REGION_H_OFFSET   5
#define CARDINALS_REGION_HEIGHT    (FONT_SIZE_2_HEIGHT - 1)

#define DIRECTION_SATS_X_POS       11
#define DIRECTION_SATS_Y_POS       34

#define DIRECTION_CARDINAL_OFFSET   8
#define DIRECTION_COURSE_X_POS     75
#define DIRECTION_COURSE_Y_POS     29

#define DIRECTION_ALT_X_POS        81
#define DIRECTION_ALT_Y_POS        34

#define DIRECTION_HDOP_X_POS       42
#define DIRECTION_HDOP_Y_POS       34

#define DIRECTION_HEADING_X_POS    28
#define DIRECTION_HEADING_Y_POS    39
#define DIRECTION_HEADING_RADIUS   24
#define TOP_ARROW_OFFSET           (DIRECTION_HEADING_RADIUS - 7)
#define BASE_ARROW_OFFSET         ((DIRECTION_HEADING_RADIUS >> 1) + 1)

#define DIRECTION_FIXTYPE_X_POS    25
#define DIRECTION_FIXTYPE_Y_POS    36

#define DIRECTION_SPEED_X_POS      65
#define DIRECTION_SPEED_Y_POS      47

#define MAX_RADIUS                 22

#define MAX_RSSI_Y_PIXELS          25

#endif // PLATFORM_RD5R

#else

#define POLAR_GRAPHICS_Y_OFFSET    72
#define RSSI_X_OFFSET               2
#define RSSI_BARS_Y_POS           120
#define MAIDENHEAD_HDOP_Y_POS      32
#define NUM_BARS                   17
#define DOT_RADIUS                  2
#define MAIDENHEAD_HDOP_MARGIN      8

#define VALUES_FONT_SIZE            FONT_SIZE_4
#define VALUES_FONT_SIZE_SMALL      FONT_SIZE_3
#define UNITS_FONT_SIZE             FONT_SIZE_2
#define UNITS_Y_OFFSET             18
#define VALUES_RD5R_V_GAP           0
#define VALUES_RD5R_V_OFFSET        0

#define VALUES_FONT_WIDTH          16
#define VALUES_FONT_HEIGHT         32

#define DIRECTION_REGION_V_OFFSET   6
#define DIRECTION_REGION_H_OFFSET  13
#define CARDINALS_REGION_HEIGHT     FONT_SIZE_3_HEIGHT

#define DIRECTION_SATS_X_POS      122
#define DIRECTION_SATS_Y_POS       30

#define DIRECTION_CARDINAL_OFFSET  10
#define DIRECTION_COURSE_X_POS     56
#define DIRECTION_COURSE_Y_POS     31

#define DIRECTION_ALT_X_POS        12
#define DIRECTION_ALT_Y_POS        71

#define DIRECTION_HDOP_X_POS      111
#define DIRECTION_HDOP_Y_POS       71

#define DIRECTION_HEADING_X_POS    27
#define DIRECTION_HEADING_Y_POS    39
#define DIRECTION_HEADING_RADIUS   25
#define TOP_ARROW_OFFSET           (DIRECTION_HEADING_RADIUS - 8)
#define BASE_ARROW_OFFSET          (DIRECTION_HEADING_RADIUS >> 1)

#define DIRECTION_FIXTYPE_X_POS    25
#define DIRECTION_FIXTYPE_Y_POS    36

#define DIRECTION_SPEED_X_POS      40
#define DIRECTION_SPEED_Y_POS      98

#define MAX_RADIUS                 44

#define MAX_RSSI_Y_PIXELS          59

#endif

typedef enum
{
	PAGE_COORDS = 0,
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
	PAGE_RSSI,
#else
	PAGE_RSSI = 0,
#endif
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
	PAGE_POLAR,
#endif
	PAGE_DIRECTION, // MD9600: Sat/HDOP/Alt, MD-UV380 everything in that page (S6 1.3.17: page 2/2, the sky plot is gone)
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
	PAGE_DIRECTION_2, // Heading/Course
#endif
	PAGES_MAX
} Pages_t;

typedef enum
{
	FIELD_SATS_CLEAR   = (1 << 0),
	FIELD_SATS_ZERO    = (1 << 1),
	FIELD_COURSE_CLEAR = (1 << 2),
	FIELD_COURSE_ZERO  = (1 << 3),
	FIELD_ALT_CLEAR    = (1 << 4),
	FIELD_ALT_ZERO     = (1 << 5),
	FIELD_HDOP_CLEAR   = (1 << 6),
	FIELD_HDOP_ZERO    = (1 << 7),
	FIELD_SPEED_CLEAR  = (1 << 8),
	FIELD_SPEED_ZERO   = (1 << 9),
	FIELD_BACKGROUND   = (1 << 10),
	FIELD_ALL_CLEAR    = (FIELD_SATS_CLEAR | FIELD_COURSE_CLEAR | FIELD_ALT_CLEAR | FIELD_HDOP_CLEAR | FIELD_SPEED_CLEAR),
	FIELD_ALL_ZERO     = (FIELD_SATS_ZERO | FIELD_COURSE_ZERO | FIELD_ALT_ZERO | FIELD_HDOP_ZERO | FIELD_SPEED_ZERO)
} DirectionFieldsFlags_t;

typedef enum
{
	FIXTYPE_NONE  = (1 << 1),
	FIXTYPE_1D    = (1 << 2),
	FIXTYPE_2D    = (1 << 3),
	FIXTYPE_3D    = (1 << 4),
} DirectionFixtype_t;

static menuStatus_t menuGPSExitCode = MENU_STATUS_SUCCESS;
static uint8_t prevGPSState = 0xff;
static uint32_t updateTick = 0;
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12) // S6 1.3.56: the MD-UV380 draws Location Info itself
static uint16_t prevSatsInView = 0xFFFF;
#endif
static char directions[16][4];

menuStatus_t menuGPS(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		menuDataGlobal.numItems = PAGES_MAX;

		// Prepare directions from cardinals
		char N = currentLanguageGetSymbol(SYMBOLS_NORTH);
		char S = currentLanguageGetSymbol(SYMBOLS_SOUTH);
		char E = currentLanguageGetSymbol(SYMBOLS_EAST);
		char W = currentLanguageGetSymbol(SYMBOLS_WEST);

		sprintf(directions[0], "%c", N);
		sprintf(directions[1], "%c%c%c", N, N, E);
		sprintf(directions[2], "%c%c", N, E);
		sprintf(directions[3], "%c%c%c", E, N, E);
		sprintf(directions[4], "%c", E);
		sprintf(directions[5], "%c%c%c", E, S, E);
		sprintf(directions[6], "%c%c", S, E);
		sprintf(directions[7], "%c%c%c", S, S, E);
		sprintf(directions[8], "%c", S);
		sprintf(directions[9], "%c%c%c", S, S, W);
		sprintf(directions[10], "%c%c", S, W);
		sprintf(directions[11], "%c%c%c", W, S, W);
		sprintf(directions[12], "%c", W);
		sprintf(directions[13], "%c%c%c", W, N, W);
		sprintf(directions[14], "%c%c", N, W);
		sprintf(directions[15], "%c%c%c", N, N, W);

		prevGPSState = 0xff;


		updateScreen(true, false);

		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}
	else
	{
		menuGPSExitCode = MENU_STATUS_SUCCESS;

		if (ev->hasEvent)
		{
			handleEvent(ev);
		}
		else
		{
			updateTick++;
			// Limits updateScreen() calling frequency rate to every second, if a new GPS info is available, GPS_STATUS_TIME_UPDATED excepted.
			// The functions called by updateScreen() are also filtering and limiting the screen redrawing, depending on the displayed page.
			if ((updateTick > 1000) &&
					((gpsData.Status & (GPS_STATUS_FIX_UPDATED | GPS_STATUS_FIXTYPE_UPDATED | GPS_STATUS_POSITION_UPDATED |
							GPS_STATUS_HDOP_UPDATED | GPS_STATUS_COURSE_UPDATED | GPS_STATUS_SPEED_UPDATED | GPS_STATUS_HEIGHT_UPDATED |
							GPS_STATUS_GPS_SATS_UPDATED | GPS_STATUS_BD_SATS_UPDATED))
#if !(defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12))
							// S6 1.3.59 / 1.3.61: page 2 once a second with a fix, so "Now" and the history window follow the readings
							|| ((menuDataGlobal.currentItemIndex != PAGE_COORDS) && (gpsData.Status & GPS_STATUS_HAS_FIX))
#endif
					))
			{
				updateTick = 0;
				updateScreen(false, false);
			}
		}
	}
	return menuGPSExitCode;
}

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12) // S6 1.3.56: the MD-UV380 draws Location Info itself
static int displayBars(gpsSatellitesData_t *satellitesArray, uint16_t satCount, bool numbersInBold, int dispPosition, float spacing, themeItem_t fgColour, themeItem_t bgColour)
{
#if ! defined(HAS_COLOURS)
#if ! defined(PLATFORM_RD5R)
	uint8_t numberFont = (numbersInBold ? FONT_SIZE_1_BOLD : FONT_SIZE_1);
#endif
#else
	uint8_t numberFont = FONT_SIZE_1;
#endif

	for (uint16_t i = 0; i < satCount; i++)
	{
		if (satellitesArray[i].RSSI > 0)
		{
			int xPos = RSSI_X_OFFSET + 2 + dispPosition * spacing;

			if (xPos > (DISPLAY_SIZE_X - spacing + 2))
			{
				break;
			}

			// Scale down (max @ 50dB), clipping higher
			int8_t rssi = SAFE_MIN(MAX_RSSI_Y_PIXELS, ((int8_t)((MAX_RSSI_Y_PIXELS * 0.020) * satellitesArray[i].RSSI)));
#if ! defined(PLATFORM_RD5R)
			char buf[3];
			uint16_t sNumber = (satellitesArray[i].Number % 100); // limits to 2 last digits

			displayThemeApply(THEME_ITEM_FG_GPS_NUMBER, THEME_ITEM_BG);
			sprintf(buf, "%d", (sNumber % 10));
			displayPrintAt(xPos + 1, RSSI_BARS_Y_POS, buf, numberFont);

			sprintf(buf, "%d", (sNumber / 10));
			displayPrintAt(xPos + 1, RSSI_BARS_Y_POS - 8, buf, numberFont);
#endif

			displayThemeApply(fgColour, bgColour);
			displayFillRect(xPos, RSSI_BARS_Y_POS - 12  - 2 - rssi, spacing - 2, rssi, false);
			displayThemeResetToDefault();

			dispPosition++;

			if (dispPosition > (NUM_BARS - 1))
			{
				return dispPosition;
			}
		}
	}

	return dispPosition;
}
#endif

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12) // S6 1.3.60: the MD-UV380's page 2 has no sats count
static uint16_t getTotalNumberOfUsableSats(void)
{
	uint16_t n = 0;

	for (uint16_t i = 0; i < gpsData.SatsInViewGP; i++)
	{
		n += ((gpsData.GPSatellites[i].RSSI > 0) ? 1 : 0);
	}

	for (uint16_t i = 0; i < gpsData.SatsInViewBD; i++)
	{
		n += ((gpsData.BDSatellites[i].RSSI > 0) ? 1 : 0);
	}

	return n;
}
#endif

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12) // S6 1.3.56: the MD-UV380 draws Location Info itself
static void displayDirectionFixType(DirectionFixtype_t type)
{
	uint16_t fgColour, bgColour;

	displayGetForegroundAndBackgroundColours(&fgColour, &bgColour);
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);

	displayFillCircle(DIRECTION_HEADING_X_POS, DIRECTION_HEADING_Y_POS, (DIRECTION_HEADING_RADIUS >> 2) + 1, ((type & FIXTYPE_NONE) != 0));

	if (type & (FIXTYPE_1D | FIXTYPE_2D | FIXTYPE_3D))
	{
		displayDrawCircle(DIRECTION_HEADING_X_POS, DIRECTION_HEADING_Y_POS, (DIRECTION_HEADING_RADIUS >> 2) + 1, true);
	}

	if (type & (FIXTYPE_2D | FIXTYPE_3D))
	{
		displayThemeResetToDefault();
		displayPrintAt(DIRECTION_FIXTYPE_X_POS, DIRECTION_FIXTYPE_Y_POS, ((type & FIXTYPE_2D) ? "2" : "3"), FONT_SIZE_2);
	}

	displaySetForegroundAndBackgroundColours(fgColour, bgColour);
}
#endif

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12) // S6 1.3.56: the MD-UV380 draws Location Info itself
static void displayDirectionInfoBackground(DirectionFieldsFlags_t flags)
{
	//
	// Full background redrawing
	//
	if (flags & FIELD_BACKGROUND)
	{
		// Clear background
		displayFillRect(0, 16, DISPLAY_SIZE_X, (DISPLAY_SIZE_Y - 16), true);

		displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);

		CURRENT_PAGE_ON_MONOCHOME(PAGE_DIRECTION)
		{
			// Sats in view
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
			displayPrintAt(DIRECTION_SATS_X_POS - 3, (DIRECTION_SATS_Y_POS - 7), currentLanguage->satellite_short, FONT_SIZE_1);
			displayDrawFastHLine((DIRECTION_SATS_X_POS - 7), (DIRECTION_SATS_Y_POS - 9), 5, true);
			displayDrawFastVLine((DIRECTION_SATS_X_POS - 7), (DIRECTION_SATS_Y_POS - 8), FONT_SIZE_3_HEIGHT + VALUES_RD5R_V_GAP + 6, true);
			displayDrawFastHLine((DIRECTION_SATS_X_POS - 7), ((DIRECTION_SATS_Y_POS - 8) + FONT_SIZE_3_HEIGHT + VALUES_RD5R_V_GAP + 6), ((2 * 8) + 7), true);
			displayDrawFastVLine(((DIRECTION_SATS_X_POS - 7) + ((2 * 8) + 7)), ((DIRECTION_SATS_Y_POS - 4) + (FONT_SIZE_3_HEIGHT + VALUES_RD5R_V_GAP - 1)), 4, true);
#else
			displayPrintAt(DIRECTION_SATS_X_POS, (DIRECTION_SATS_Y_POS - 3), currentLanguage->satellite_short, FONT_SIZE_2);
			displayDrawFastHLine((DIRECTION_SATS_X_POS - 6), (DIRECTION_SATS_Y_POS - 5), 5, true);
			displayDrawFastVLine((DIRECTION_SATS_X_POS - 6), (DIRECTION_SATS_Y_POS - 4), FONT_SIZE_4_HEIGHT, true);
			displayDrawFastHLine((DIRECTION_SATS_X_POS - 6), ((DIRECTION_SATS_Y_POS - 4) + FONT_SIZE_4_HEIGHT), ((2 * 16) + 7), true);
			displayDrawFastVLine(((DIRECTION_SATS_X_POS - 6) + ((2 * 16) + 7)), ((DIRECTION_SATS_Y_POS - 4) + (FONT_SIZE_4_HEIGHT - 4)), 5, true);
#endif

			// Altitude
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
			displayPrintAt(DIRECTION_ALT_X_POS - 3, (DIRECTION_ALT_Y_POS - 7), currentLanguage->altitude, FONT_SIZE_1);
			displayPrintAt((DIRECTION_ALT_X_POS + (4 * 8) + 2), (DIRECTION_ALT_Y_POS + 6), (TYT_UNITS_METRIC() ? "m" : "ft"), FONT_SIZE_1);
			displayDrawFastHLine((DIRECTION_ALT_X_POS - 7), (DIRECTION_ALT_Y_POS - 9), 5, true);
			displayDrawFastVLine((DIRECTION_ALT_X_POS - 7), (DIRECTION_ALT_Y_POS - 8), FONT_SIZE_3_HEIGHT + VALUES_RD5R_V_GAP + 6, true);
			displayDrawFastHLine((DIRECTION_ALT_X_POS - 7), ((DIRECTION_ALT_Y_POS - 8) + FONT_SIZE_3_HEIGHT + VALUES_RD5R_V_GAP + 6), ((4 * 8) + 7 + 8), true);
			displayDrawFastVLine(((DIRECTION_ALT_X_POS - 7) + ((4 * 8) + 7) + 8), ((DIRECTION_ALT_Y_POS - 4) + (FONT_SIZE_3_HEIGHT + VALUES_RD5R_V_GAP - 1)), 4, true);
#else
			displayPrintAt(DIRECTION_ALT_X_POS, (DIRECTION_ALT_Y_POS - 3), currentLanguage->altitude, FONT_SIZE_2);
			displayPrintAt((DIRECTION_ALT_X_POS + (4 * 16) + 2), (DIRECTION_ALT_Y_POS + 18), (TYT_UNITS_METRIC() ? "m" : "ft"), FONT_SIZE_2);
			displayDrawFastHLine((DIRECTION_ALT_X_POS - 6), (DIRECTION_ALT_Y_POS - 5), 5, true);
			displayDrawFastVLine((DIRECTION_ALT_X_POS - 6), (DIRECTION_ALT_Y_POS - 4), FONT_SIZE_4_HEIGHT, true);
			displayDrawFastHLine((DIRECTION_ALT_X_POS - 6), ((DIRECTION_ALT_Y_POS - 4) + FONT_SIZE_4_HEIGHT), ((4 * 16) + 7 + 10), true);
			displayDrawFastVLine(((DIRECTION_ALT_X_POS - 6) + ((4 * 16) + 7) + 10), ((DIRECTION_ALT_Y_POS - 4) + (FONT_SIZE_4_HEIGHT - 4)), 5, true);
#endif

			// HDOP
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
			displayPrintAt(DIRECTION_HDOP_X_POS - 3, (DIRECTION_HDOP_Y_POS - 7), "HDOP", FONT_SIZE_1);
			displayPrintAt((DIRECTION_HDOP_X_POS + (2 * 8) + 2), (DIRECTION_HDOP_Y_POS + 6), (TYT_UNITS_METRIC() ? "m" : "ft"), FONT_SIZE_1);
			displayDrawFastHLine((DIRECTION_HDOP_X_POS - 7), (DIRECTION_HDOP_Y_POS - 9), 5, true);
			displayDrawFastVLine((DIRECTION_HDOP_X_POS - 7), (DIRECTION_HDOP_Y_POS - 8), FONT_SIZE_3_HEIGHT + VALUES_RD5R_V_GAP + 6, true);
			displayDrawFastHLine((DIRECTION_HDOP_X_POS - 7), ((DIRECTION_HDOP_Y_POS - 8) + FONT_SIZE_3_HEIGHT + VALUES_RD5R_V_GAP + 6), ((2 * 8) + 7 + 8), true);
			displayDrawFastVLine(((DIRECTION_HDOP_X_POS - 7) + ((2 * 8) + 7) + 8), ((DIRECTION_HDOP_Y_POS - 4) + (FONT_SIZE_3_HEIGHT + VALUES_RD5R_V_GAP - 1)), 4, true);
#else
			displayPrintAt(DIRECTION_HDOP_X_POS, (DIRECTION_HDOP_Y_POS - 3), "HDOP", FONT_SIZE_2);
			displayPrintAt((DIRECTION_HDOP_X_POS + (2 * 16) + 2), (DIRECTION_HDOP_Y_POS + 18), (TYT_UNITS_METRIC() ? "m" : "ft"), FONT_SIZE_2);
			displayDrawFastHLine((DIRECTION_HDOP_X_POS - 6), (DIRECTION_HDOP_Y_POS - 5), 5, true);
			displayDrawFastVLine((DIRECTION_HDOP_X_POS - 6), (DIRECTION_HDOP_Y_POS - 4), FONT_SIZE_4_HEIGHT, true);
			displayDrawFastHLine((DIRECTION_HDOP_X_POS - 6), ((DIRECTION_HDOP_Y_POS - 4) + FONT_SIZE_4_HEIGHT), ((2 * 16) + 7 + 10), true);
			displayDrawFastVLine(((DIRECTION_HDOP_X_POS - 6) + ((2 * 16) + 7) + 10), ((DIRECTION_HDOP_Y_POS - 4) + (FONT_SIZE_4_HEIGHT - 4)), 5, true);
#endif

		}

		CURRENT_PAGE_ON_MONOCHOME(PAGE_DIRECTION_2)
		{
			// Course
			char deg[2] = { 176, 0 };
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
			displayPrintAt((DIRECTION_COURSE_X_POS + (3 * 8)), (DIRECTION_COURSE_Y_POS + 1), deg, FONT_SIZE_1);
			displayFillRect(((DIRECTION_COURSE_X_POS + 12) - 12 - 5), (DIRECTION_COURSE_Y_POS - 6), 4, 2, false);
			displayFillRect(((DIRECTION_COURSE_X_POS + 12) + 12 + 1), (DIRECTION_COURSE_Y_POS - 6), 4, 2, false);
			displayDrawFastVLine((DIRECTION_COURSE_X_POS - 7), (((DIRECTION_COURSE_Y_POS - 3) + FONT_SIZE_3_HEIGHT + (VALUES_RD5R_V_GAP >> 1) + 2) - 4), 4, true);
			displayDrawFastHLine((DIRECTION_COURSE_X_POS - 6), ((DIRECTION_COURSE_Y_POS - 3) + FONT_SIZE_3_HEIGHT + (VALUES_RD5R_V_GAP >> 1) + 1), ((3 * 8) + 7 + 7), true);
			displayDrawFastVLine(((DIRECTION_COURSE_X_POS - 1) + ((3 * 8) + 7 + 2)), (DIRECTION_COURSE_Y_POS - 8), (FONT_SIZE_3_HEIGHT + (VALUES_RD5R_V_GAP >> 1) + 7), true);
			displayDrawFastHLine(((DIRECTION_COURSE_X_POS - 1) + ((3 * 8) + 7 + 2) - 4), (DIRECTION_COURSE_Y_POS - 9), 5, true);
#else
			displayPrintAt((DIRECTION_COURSE_X_POS + (3 * 16) + 1), (DIRECTION_COURSE_Y_POS + 5), deg, FONT_SIZE_2);
			displayFillRect(((DIRECTION_COURSE_X_POS + 24) - 12 - 8), (DIRECTION_COURSE_Y_POS - 4), 7, 2, false);
			displayFillRect(((DIRECTION_COURSE_X_POS + 24) + 12 + 1), (DIRECTION_COURSE_Y_POS - 4), 7, 2, false);
			displayDrawFastVLine((DIRECTION_COURSE_X_POS - 2),  (((DIRECTION_COURSE_Y_POS - 5) + FONT_SIZE_4_HEIGHT) - 4), 5, true);
			displayDrawFastHLine((DIRECTION_COURSE_X_POS - 1), ((DIRECTION_COURSE_Y_POS - 5) + FONT_SIZE_4_HEIGHT), ((3 * 16) + 7 + 2), true);
			displayDrawFastVLine(((DIRECTION_COURSE_X_POS - 1) + ((3 * 16) + 7 + 2)), (DIRECTION_COURSE_Y_POS - 5), (FONT_SIZE_4_HEIGHT + 1), true);
			displayDrawFastHLine(((DIRECTION_COURSE_X_POS - 1) + ((3 * 16) + 7 + 2) - 4), (DIRECTION_COURSE_Y_POS - 6), 5, true);
#endif
			// Heading
			{

				for (int16_t i = 0; i < 360; i += 15)
				{
					int16_t x1 = (int16_t)(DIRECTION_HEADING_X_POS + (DIRECTION_HEADING_RADIUS) * cos((double)(i * DEG_TO_RAD)));
					int16_t y1 = (int16_t)(DIRECTION_HEADING_Y_POS + (DIRECTION_HEADING_RADIUS) * sin((double)(i * DEG_TO_RAD)));

					int16_t x2 = (int16_t)(DIRECTION_HEADING_X_POS + (DIRECTION_HEADING_RADIUS - ((i % 45) ? 2 : 4)) * cos((double)(i * DEG_TO_RAD)));
					int16_t y2 = (int16_t)(DIRECTION_HEADING_Y_POS + (DIRECTION_HEADING_RADIUS - ((i % 45) ? 2 : 4)) * sin((double)(i * DEG_TO_RAD)));

					if (i == 270)
					{
						displayThemeApply(THEME_ITEM_FG_GPS_COLOUR, THEME_ITEM_BG);
						displayDrawLine((x1 - 1), y1, (x2 - 1), y2, true);
					}

					displayDrawLine(x1, y1, x2, y2, true);

					if (i == 270)
					{
						displayDrawLine((x1 + 1), y1, (x2 + 1), y2, true);
						displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
					}
				}

				displayDrawCircle(DIRECTION_HEADING_X_POS, DIRECTION_HEADING_Y_POS, DIRECTION_HEADING_RADIUS, true);
				displayDirectionFixType(FIXTYPE_NONE);
			}


			// Speed
			displayPrintAt((DIRECTION_SPEED_X_POS + (3 * VALUES_FONT_WIDTH) + 2), (DIRECTION_SPEED_Y_POS + UNITS_Y_OFFSET), (TYT_UNITS_METRIC() ? "km/h" : "mph"), UNITS_FONT_SIZE);
		}

		displayThemeResetToDefault();
	}

	//
	// Region clearing
	//
	CURRENT_PAGE_ON_MONOCHOME(PAGE_DIRECTION)
	{
		if (flags & (FIELD_SATS_CLEAR | FIELD_SATS_ZERO))
		{
			displayFillRect(DIRECTION_SATS_X_POS, (DIRECTION_SATS_Y_POS + VALUES_RD5R_V_OFFSET + DIRECTION_REGION_V_OFFSET), (2 * VALUES_FONT_WIDTH), (VALUES_FONT_HEIGHT - DIRECTION_REGION_H_OFFSET), true);
		}

		if (flags & (FIELD_ALT_CLEAR | FIELD_ALT_ZERO))
		{
			displayFillRect(DIRECTION_ALT_X_POS, (DIRECTION_ALT_Y_POS + VALUES_RD5R_V_OFFSET + DIRECTION_REGION_V_OFFSET), (4 * VALUES_FONT_WIDTH), (VALUES_FONT_HEIGHT - DIRECTION_REGION_H_OFFSET), true);
		}

		if (flags & (FIELD_HDOP_CLEAR | FIELD_HDOP_ZERO))
		{
			displayFillRect(DIRECTION_HDOP_X_POS, (DIRECTION_HDOP_Y_POS + VALUES_RD5R_V_OFFSET + DIRECTION_REGION_V_OFFSET), (2 * VALUES_FONT_WIDTH), (VALUES_FONT_HEIGHT - DIRECTION_REGION_H_OFFSET), true);
		}
	}

	CURRENT_PAGE_ON_MONOCHOME(PAGE_DIRECTION_2)
	{
		if (flags & (FIELD_COURSE_CLEAR | FIELD_COURSE_ZERO))
		{
			displayFillRect(((DIRECTION_COURSE_X_POS + ((VALUES_FONT_WIDTH * 3) >> 1)) - 12), (DIRECTION_COURSE_Y_POS - DIRECTION_CARDINAL_OFFSET), (3 * 8), CARDINALS_REGION_HEIGHT, true);
			displayFillRect(DIRECTION_COURSE_X_POS, (DIRECTION_COURSE_Y_POS + DIRECTION_REGION_V_OFFSET), (3 * VALUES_FONT_WIDTH), (VALUES_FONT_HEIGHT - DIRECTION_REGION_H_OFFSET), true);
			displayFillCircle(DIRECTION_HEADING_X_POS, DIRECTION_HEADING_Y_POS, (DIRECTION_HEADING_RADIUS - 6), false);
			displayDirectionFixType(FIXTYPE_NONE);
		}

		if (flags & (FIELD_SPEED_CLEAR | FIELD_SPEED_ZERO))
		{
			displayFillRect(DIRECTION_SPEED_X_POS, (DIRECTION_SPEED_Y_POS + DIRECTION_REGION_V_OFFSET), (3 * VALUES_FONT_WIDTH), (VALUES_FONT_HEIGHT - DIRECTION_REGION_H_OFFSET), true);
		}
	}

	//
	// Zeroing values
	//
	CURRENT_PAGE_ON_MONOCHOME(PAGE_DIRECTION)
	{
		if (flags & FIELD_SATS_ZERO)
		{
			displayPrintAt(DIRECTION_SATS_X_POS, DIRECTION_SATS_Y_POS + VALUES_RD5R_V_OFFSET, "--", VALUES_FONT_SIZE);
		}

		if (flags & FIELD_ALT_ZERO)
		{
			displayPrintAt(DIRECTION_ALT_X_POS, DIRECTION_ALT_Y_POS + VALUES_RD5R_V_OFFSET, "----", VALUES_FONT_SIZE);
		}

		if (flags & FIELD_HDOP_ZERO)
		{
			displayPrintAt(DIRECTION_HDOP_X_POS, DIRECTION_HDOP_Y_POS + VALUES_RD5R_V_OFFSET, "--", VALUES_FONT_SIZE);
		}
	}

	CURRENT_PAGE_ON_MONOCHOME(PAGE_DIRECTION_2)
	{
		if (flags & FIELD_COURSE_ZERO)
		{
			displayPrintAt(((DIRECTION_COURSE_X_POS + ((VALUES_FONT_WIDTH * 3) >> 1)) - 12), (DIRECTION_COURSE_Y_POS - DIRECTION_CARDINAL_OFFSET), "---", VALUES_FONT_SIZE_SMALL);
			displayPrintAt(DIRECTION_COURSE_X_POS, DIRECTION_COURSE_Y_POS, "---", VALUES_FONT_SIZE);
		}

		if (flags & FIELD_SPEED_ZERO)
		{
			displayPrintAt(DIRECTION_SPEED_X_POS, DIRECTION_SPEED_Y_POS, "---", VALUES_FONT_SIZE);
		}
	}
}
#endif

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12) // S6 1.3.56: the MD-UV380 draws Location Info itself
static void displayDirectionCourseZeroing(void)
{
	DirectionFixtype_t ft = FIXTYPE_1D;

	if (gpsData.Status & (GPS_STATUS_2D_FIX | GPS_STATUS_3D_FIX))
	{
		ft &= ~FIXTYPE_1D;
		ft |= ((gpsData.Status & GPS_STATUS_2D_FIX) ? FIXTYPE_2D : FIXTYPE_3D);
	}

	displayDirectionInfoBackground(FIELD_COURSE_ZERO);
	displayDirectionFixType(ft);
}
#endif

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12) // S6 1.3.56: the MD-UV380 draws Location Info itself
static bool displayDirectionInfo(bool isFirstRun, bool forceRedraw)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];

	if (gpsData.Status & GPS_STATUS_HAS_FIX)
	{
		uint16_t inViewAndUsableSats = getTotalNumberOfUsableSats();

		if (isFirstRun || forceRedraw || (prevSatsInView != inViewAndUsableSats) ||
				(gpsData.Status & (GPS_STATUS_FIX_UPDATED | GPS_STATUS_COURSE_UPDATED |
						GPS_STATUS_SPEED_UPDATED | GPS_STATUS_HDOP_UPDATED | GPS_STATUS_FIXTYPE_UPDATED | GPS_STATUS_HEIGHT_UPDATED)))
		{
			// Draw the background
			if (isFirstRun || forceRedraw)
			{
				displayDirectionInfoBackground(FIELD_BACKGROUND);
			}

			// Update, only clear screen regions
			if (((isFirstRun || forceRedraw) == false) &&
					((gpsData.Status & (GPS_STATUS_FIX_UPDATED | GPS_STATUS_COURSE_UPDATED |
							GPS_STATUS_SPEED_UPDATED | GPS_STATUS_HDOP_UPDATED | GPS_STATUS_FIXTYPE_UPDATED | GPS_STATUS_HEIGHT_UPDATED))))
			{
				DirectionFieldsFlags_t f = 0;

				if (gpsData.Status & GPS_STATUS_COURSE_UPDATED)
				{
					f |= FIELD_COURSE_CLEAR;
				}

				if (gpsData.Status & GPS_STATUS_SPEED_UPDATED)
				{
					f |= FIELD_SPEED_CLEAR;
				}

				if (gpsData.Status & GPS_STATUS_HDOP_UPDATED)
				{
					f |= FIELD_HDOP_CLEAR;
				}

				if (gpsData.Status & GPS_STATUS_HEIGHT_UPDATED)
				{
					f |= FIELD_ALT_CLEAR;
				}

				displayDirectionInfoBackground(f);
			}

			if (isFirstRun || forceRedraw || (prevSatsInView != inViewAndUsableSats))
			{
				CURRENT_PAGE_ON_MONOCHOME(PAGE_DIRECTION)
				{
					displayDirectionInfoBackground(FIELD_SATS_CLEAR);
					snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%2u", inViewAndUsableSats);
					displayPrintAt(DIRECTION_SATS_X_POS, DIRECTION_SATS_Y_POS + VALUES_RD5R_V_OFFSET, buffer, VALUES_FONT_SIZE);
				}
			}

			CURRENT_PAGE_ON_MONOCHOME(PAGE_DIRECTION_2)
			{
				if (isFirstRun || forceRedraw || (gpsData.Status & (GPS_STATUS_FIX_UPDATED | GPS_STATUS_FIXTYPE_UPDATED | GPS_STATUS_COURSE_UPDATED)))
				{
					DirectionFixtype_t ft = FIXTYPE_1D;

					if (gpsData.Status & (GPS_STATUS_2D_FIX | GPS_STATUS_3D_FIX))
					{
						ft &= ~FIXTYPE_1D;
						ft |= ((gpsData.Status & GPS_STATUS_2D_FIX) ? FIXTYPE_2D : FIXTYPE_3D);
					}

					displayDirectionFixType(ft);
				}

				if (isFirstRun || forceRedraw || (gpsData.Status & GPS_STATUS_COURSE_UPDATED))
				{
					int dir = (int)(((gpsData.CourseInHundredthDeg * 1E-2) + 11.25f) / 22.5f);

					if (gpsData.SpeedInHundredthKn > GPS_SPEED_THRESHOLD_MIN)
					{
						int16_t x1, x2, x3, y1, y2, y3;

						snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s", directions[dir % 16]);
						displayPrintAt(((DIRECTION_COURSE_X_POS + ((VALUES_FONT_WIDTH * 3) >> 1)) - ((strlen(buffer) * 8) >> 1)), (DIRECTION_COURSE_Y_POS - DIRECTION_CARDINAL_OFFSET), buffer, VALUES_FONT_SIZE_SMALL);

						snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%03u", (uint16_t)(gpsData.CourseInHundredthDeg * 1E-2));
						displayPrintAt(DIRECTION_COURSE_X_POS, DIRECTION_COURSE_Y_POS, buffer, VALUES_FONT_SIZE);

						displayThemeApply(THEME_ITEM_FG_GPS_COLOUR, THEME_ITEM_BG);

						// Needle
						float needle = ((gpsData.CourseInHundredthDeg * 1E-2) - 90.0);

						if (needle > 360.0)
						{
							needle -= 360.0;
						}

						needle *= DEG_TO_RAD;

						x1 = (int16_t)(DIRECTION_HEADING_X_POS + 1 + TOP_ARROW_OFFSET * cos(needle));
						y1 = (int16_t)(DIRECTION_HEADING_Y_POS + 1 + TOP_ARROW_OFFSET * sin(needle));

						x2 = (int16_t)(DIRECTION_HEADING_X_POS + 1 + BASE_ARROW_OFFSET * cos(needle + (30 * DEG_TO_RAD)));
						y2 = (int16_t)(DIRECTION_HEADING_Y_POS + 1 + BASE_ARROW_OFFSET * sin(needle + (30 * DEG_TO_RAD)));

						x3 = (int16_t)(DIRECTION_HEADING_X_POS + 1 + BASE_ARROW_OFFSET * cos(needle - (30 * DEG_TO_RAD)));
						y3 = (int16_t)(DIRECTION_HEADING_Y_POS + 1 + BASE_ARROW_OFFSET * sin(needle - (30 * DEG_TO_RAD)));

						displayFillTriangle(x1, y1, x2, y2, x3, y3, true);
						displayThemeResetToDefault();
					}
					else
					{
						displayDirectionCourseZeroing();
					}
				}

				if (isFirstRun || forceRedraw || (gpsData.Status & GPS_STATUS_SPEED_UPDATED))
				{
					uint16_t speed = (uint16_t)((gpsData.SpeedInHundredthKn * 1E-2) * (TYT_UNITS_METRIC() ? KMPH_PER_KNOT : 1.15078)); // TYT project: km/h or mph

					// Speed < 1km/h and Course is not not updated => display zero course
					if ((speed == 0) && ((isFirstRun || forceRedraw) == false) && ((gpsData.Status & GPS_STATUS_COURSE_UPDATED) == 0))
					{
						displayDirectionCourseZeroing();
					}

					snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%03u", speed);
					displayPrintAt(DIRECTION_SPEED_X_POS, DIRECTION_SPEED_Y_POS, buffer, VALUES_FONT_SIZE);
				}
			}

			CURRENT_PAGE_ON_MONOCHOME(PAGE_DIRECTION)
			{
				if (isFirstRun || forceRedraw || (gpsData.Status & GPS_STATUS_HDOP_UPDATED))
				{
					if (gpsData.AccuracyInCm < 100)
					{
						snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s", (TYT_UNITS_METRIC() ? "<1" : "<3"));
					}
					else
					{
						snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%2u", SAFE_MIN((TYT_UNITS_METRIC() ? (gpsData.AccuracyInCm / 100) : ((gpsData.AccuracyInCm * 328U) / 10000U)), 99));
					}

					displayPrintAt(DIRECTION_HDOP_X_POS, DIRECTION_HDOP_Y_POS + VALUES_RD5R_V_OFFSET, buffer, VALUES_FONT_SIZE);
				}
			}

			if (isFirstRun || forceRedraw || (gpsData.Status & GPS_STATUS_HEIGHT_UPDATED))
			{
				CURRENT_PAGE_ON_MONOCHOME(PAGE_DIRECTION)
				{
					int altitude = (TYT_UNITS_METRIC() ? (int)gpsData.HeightInM : (int)((gpsData.HeightInM * 3281) / 1000)); // meters or feet

					if ((altitude > 9999) || (altitude < -999)) // TYT project: five characters (feet), in the small font
					{
						altitude = ((altitude > 99999) ? 99999 : ((altitude < -9999) ? -9999 : altitude));
						snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%5d", altitude);
						displayFillRect(DIRECTION_ALT_X_POS, (DIRECTION_ALT_Y_POS + VALUES_RD5R_V_OFFSET), (4 * VALUES_FONT_WIDTH), (FONT_SIZE_4_HEIGHT - 5), true);
						displayPrintAt(DIRECTION_ALT_X_POS, (DIRECTION_ALT_Y_POS + VALUES_RD5R_V_OFFSET + 6), buffer, VALUES_FONT_SIZE_SMALL);
					}
					else
					{
						snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%4d", altitude);
						displayPrintAt(DIRECTION_ALT_X_POS, DIRECTION_ALT_Y_POS + VALUES_RD5R_V_OFFSET, buffer, VALUES_FONT_SIZE);
					}
				}
			}

			return true;
		}
	}
	else
	{
		//                               |--> fix got lost
		if (isFirstRun || forceRedraw || (gpsData.Status & GPS_STATUS_FIX_UPDATED))
		{
			displayDirectionInfoBackground((FIELD_BACKGROUND | FIELD_ALL_ZERO));
			return true;
		}
	}

	return false;
}
#endif

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12) // S6 1.3.56: the MD-UV380 draws Location Info itself
static bool displayRSSI(bool isFirstRun, bool forceRedraw)
{
	float spacing = 9.0;
	int dispPosition = 0;

	if (isFirstRun || forceRedraw || (gpsData.Status & (GPS_STATUS_GPS_SATS_UPDATED | GPS_STATUS_BD_SATS_UPDATED)))
	{
		// Update, only clear screen regions
		if (((isFirstRun || forceRedraw) == false) && (gpsData.Status & (GPS_STATUS_GPS_SATS_UPDATED | GPS_STATUS_BD_SATS_UPDATED)))
		{
			// Bars.
			displayFillRect(0, (RSSI_BARS_Y_POS - 12 - 2 - MAX_RSSI_Y_PIXELS), DISPLAY_SIZE_X, MAX_RSSI_Y_PIXELS, true);
#if ! defined(PLATFORM_RD5R)
			// Numbers
			displayFillRect(0, (RSSI_BARS_Y_POS - 8), DISPLAY_SIZE_X, (8 * 2), true);
#endif
		}

		if (isFirstRun || forceRedraw)
		{
			for(int i = 0; i < NUM_BARS; i++)
			{
				int xPos = 2 + (i * spacing);

				displayFillRect(RSSI_X_OFFSET + xPos, RSSI_BARS_Y_POS - 12 - 2, spacing - 2, 2, false);
			}
		}

		if ((gpsData.SatsInViewGP + gpsData.SatsInViewBD) > 0)
		{
			dispPosition = displayBars(gpsData.GPSatellites, gpsData.SatsInViewGP, false, dispPosition, spacing, THEME_ITEM_FG_GPS_COLOUR, THEME_ITEM_BG);
			displayBars(gpsData.BDSatellites, gpsData.SatsInViewBD, true, dispPosition, spacing, THEME_ITEM_FG_BD_COLOUR, THEME_ITEM_BG);
		}

		return true;
	}

	return false;
}
#endif

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12) // S6 1.3.17: no sky plot on the MD-UV380
static void displaySatellitesPolar(gpsSatellitesData_t *satellitesArray, bool circle)
{
	float az, elFactor, s, c;
	int x, y;

	for (int i = 0; ((i < GPS_STORAGE_MAX) && (satellitesArray[i].Number != 0)); i++)
	{
		if (satellitesArray[i].RSSI > 0)
		{
			az = (M_PI * satellitesArray[i].Az) / 180.0;

			if (satellitesArray[i].El <= 0)
			{
				elFactor = 0;// put in the middle of the screen if there is no real elevation data
			}
			else
			{
				elFactor = (1 - (fabs(satellitesArray[i].El) / 90)) * MAX_RADIUS;
			}

			s = sin(az);
			c = cos(az);
			x = POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2) + (s * elFactor);
			y = POLAR_GRAPHICS_Y_OFFSET - (c * elFactor);
#if ! defined(HAS_COLOURS)
			if (circle)
			{
				displayFillCircle(x, y, (DOT_RADIUS + 1), false);
				displayDrawCircle(x, y, (DOT_RADIUS + 1), true);
			}
			else
#endif
			{
				displayFillCircle(x, y, (DOT_RADIUS + 1), true);
			}
		}
	}
}

static bool displayPolar(bool isFirstRun, bool forceRedraw)
{
	if (isFirstRun || forceRedraw || (gpsData.Status & (GPS_STATUS_GPS_SATS_UPDATED | GPS_STATUS_BD_SATS_UPDATED)))
	{
		displayThemeApply(THEME_ITEM_FG_POLAR_DRAWING, THEME_ITEM_BG);

		// Update, only clear screen region
		if (((isFirstRun || forceRedraw) == false) && (gpsData.Status & (GPS_STATUS_GPS_SATS_UPDATED | GPS_STATUS_BD_SATS_UPDATED)))
		{
			displayFillCircle(POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2), POLAR_GRAPHICS_Y_OFFSET, MAX_RADIUS, false);
		}

		displayDrawCircle(POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2), POLAR_GRAPHICS_Y_OFFSET, MAX_RADIUS, true);
		displayDrawCircle(POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2), POLAR_GRAPHICS_Y_OFFSET, (MAX_RADIUS / 3 ) * 2, true);
		displayDrawCircle(POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2), POLAR_GRAPHICS_Y_OFFSET, (MAX_RADIUS / 3 ), true);

#if defined(PLATFORM_RD5R)
		displayDrawFastVLine(POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2),
				(POLAR_GRAPHICS_Y_OFFSET) - MAX_RADIUS, MAX_RADIUS * 2, true);
		displayDrawFastHLine((POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2)) - MAX_RADIUS,
				(POLAR_GRAPHICS_Y_OFFSET), MAX_RADIUS * 2, true);
#else
		displayDrawFastVLine(POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2),
				(POLAR_GRAPHICS_Y_OFFSET) - (MAX_RADIUS + 4), (MAX_RADIUS + 4) * 2, true);
		displayDrawFastHLine((POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2)) - (MAX_RADIUS + 4),
				(POLAR_GRAPHICS_Y_OFFSET), (MAX_RADIUS + 4) * 2, true);
#endif

		if ((gpsData.SatsInViewGP + gpsData.SatsInViewBD) > 0)
		{
			displayThemeApply(THEME_ITEM_FG_GPS_COLOUR, THEME_ITEM_BG);
			displaySatellitesPolar(gpsData.GPSatellites, false);
			displayThemeApply(THEME_ITEM_FG_BD_COLOUR, THEME_ITEM_BG);
			displaySatellitesPolar(gpsData.BDSatellites, true);
		}

		displayThemeResetToDefault();

		return true;
	}

	return false;
}

#endif

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12) // S6 1.3.56: the MD-UV380 draws Location Info itself
static bool displayCoords(bool isFirstRun, bool forceRedraw)
{
	char buffer[LOCATION_TEXT_BUFFER_SIZE]; // larger screen is available on MD-UV380 and friends

	if (gpsData.Status & GPS_STATUS_HAS_FIX)
	{
		if (isFirstRun || forceRedraw || (gpsData.Status & (GPS_STATUS_FIX_UPDATED | GPS_STATUS_POSITION_UPDATED | GPS_STATUS_HDOP_UPDATED | GPS_STATUS_HEIGHT_UPDATED)))
		{
			const uint16_t coords_Y_positions[] = {
#if defined(PLATFORM_RD5R)
					16U, 26U
#else
					16U, 32U
#endif
			};
			char maidenheadBuf[7];
			char *p;

			// Update, only clear screen regions
			if (((isFirstRun || forceRedraw) == false) && (gpsData.Status & (GPS_STATUS_FIX_UPDATED | GPS_STATUS_POSITION_UPDATED | GPS_STATUS_HDOP_UPDATED | GPS_STATUS_HEIGHT_UPDATED)))
			{
				displayFillRect(0, (int16_t)coords_Y_positions[0], DISPLAY_SIZE_X, FONT_SIZE_3_HEIGHT, true);
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
				displayFillRect(0, (int16_t)coords_Y_positions[1], DISPLAY_SIZE_X, FONT_SIZE_3_HEIGHT, true);
#endif
				displayFillRect(0, MAIDENHEAD_HDOP_Y_POS, DISPLAY_SIZE_X, FONT_SIZE_3_HEIGHT, true);
			}

			buildLocationAndMaidenheadStrings(buffer, maidenheadBuf, true);

			p = strchr(buffer, ' ');

			*p = 0; // split locations Lat/Lon parts

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
			// Lat: Centered
			displayPrintAt(((DISPLAY_SIZE_X - (8 * 8)) >> 1), coords_Y_positions[0], buffer, FONT_SIZE_3);

			// Lon: Centered
			displayPrintAt(((DISPLAY_SIZE_X - (9 * 8)) >> 1), coords_Y_positions[1], (p + 1), FONT_SIZE_3);
#else
			// Lat: Left
			displayPrintAt(5, 16, buffer, FONT_SIZE_3);

			// Lon: Right
			displayPrintAt((DISPLAY_SIZE_X - ((9 * 8) + 5)), coords_Y_positions[0], (p + 1), FONT_SIZE_3);
#endif

			displayPrintAt(MAIDENHEAD_HDOP_MARGIN, MAIDENHEAD_HDOP_Y_POS, maidenheadBuf, FONT_SIZE_3);

			if (gpsData.AccuracyInCm < 100)
			{
				snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s", (TYT_UNITS_METRIC() ? "+/-<1m" : "+/-<3ft")); // TYT project: units switch
			}
			else
			{
				snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, (TYT_UNITS_METRIC() ? "+/-%dm" : "+/-%dft"), (TYT_UNITS_METRIC() ? (int)(gpsData.AccuracyInCm / 100) : (int)((gpsData.AccuracyInCm * 328U) / 10000U)));
			}

			displayPrintAt((DISPLAY_SIZE_X - ((strlen(buffer) * 8) + MAIDENHEAD_HDOP_MARGIN)), MAIDENHEAD_HDOP_Y_POS, buffer, FONT_SIZE_3);

			return true;
		}
	}

	return false;
}
#endif

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12) // S6 1.3.56: the MD-UV380 draws Location Info itself
static bool displayGPSData(bool isFirstRun, bool forceRedraw)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	bool res = false;

	if (SETTINGS_GPS_MODE_GET(nonVolatileSettings) > GPS_MODE_OFF)
	{
		switch(menuDataGlobal.currentItemIndex)
		{
			case PAGE_COORDS: // with PAGE_RSSI on MD-UV380
				res = displayCoords(isFirstRun, forceRedraw);
#if !(defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12))
				res |= displayRSSI(isFirstRun, forceRedraw);
#endif
				break;

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
			case PAGE_RSSI:
				res = displayRSSI(isFirstRun, forceRedraw);
				break;
#endif

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
			case PAGE_POLAR:
				res = displayPolar(isFirstRun, forceRedraw);
				break;
#endif

			case PAGE_DIRECTION:
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
			case PAGE_DIRECTION_2:
#endif
				res = displayDirectionInfo(isFirstRun, forceRedraw);
				break;

			case PAGES_MAX:
				break;
		}

		// The fix beeps
		if (gpsData.Status & GPS_STATUS_HAS_FIX)
		{
			uint16_t inViewAndUsableSats = getTotalNumberOfUsableSats();

			if ((isFirstRun == false) &&
					((prevSatsInView != inViewAndUsableSats) || (gpsData.Status & (GPS_STATUS_FIX_UPDATED | GPS_STATUS_POSITION_UPDATED | GPS_STATUS_HEIGHT_UPDATED))))
			{
				prevSatsInView = inViewAndUsableSats;

				if (gpsData.Status & GPS_STATUS_FIX_UPDATED)
				{
					soundSetMelody(MELODY_ACK_BEEP);
				}

			}
		}
		else
		{
			//                               |--> fix got lost
			if (isFirstRun || forceRedraw || (gpsData.Status & GPS_STATUS_FIX_UPDATED))
			{
				prevSatsInView = 0xFFFF;

#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
				if (menuDataGlobal.currentItemIndex < PAGE_RSSI)   // Do not display anything on RSSI, Polar and Direction* screens
#else
				if (menuDataGlobal.currentItemIndex < PAGE_DIRECTION)  // Do not display anything on the Direction screen
#endif
				{
					// Update, only clear screen regions
					if (((isFirstRun || forceRedraw) == false) && (gpsData.Status & (GPS_STATUS_FIX_UPDATED)))
					{
						displayFillRect(0, 16, DISPLAY_SIZE_X, FONT_SIZE_3_HEIGHT, true);
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
						displayFillRect(0, 32, DISPLAY_SIZE_X, FONT_SIZE_3_HEIGHT, true);
#endif
						displayFillRect(0, MAIDENHEAD_HDOP_Y_POS, DISPLAY_SIZE_X, FONT_SIZE_3_HEIGHT, true);
					}

					snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s", currentLanguage->gps_acquiring);
					displayPrintCentered(16, buffer, FONT_SIZE_3);
				}

				if (!isFirstRun)
				{
					if (gpsData.Status & GPS_STATUS_FIX_UPDATED)
					{
						soundSetMelody(MELODY_NACK_BEEP);
					}
				}


				res = true;
			}

		}
	}
	else
	{
		if (isFirstRun || forceRedraw || (prevGPSState != SETTINGS_GPS_MODE_GET(nonVolatileSettings)))
		{
			if ((isFirstRun || forceRedraw) == false) // only clear if the GPS power status has changed
			{
				displayFillRect(0, (((DISPLAY_SIZE_Y - FONT_SIZE_3_HEIGHT) >> 1) + (FONT_SIZE_3_HEIGHT >> 1)), DISPLAY_SIZE_X, FONT_SIZE_3_HEIGHT, true);
			}

			if (SETTINGS_GPS_MODE_GET(nonVolatileSettings) == GPS_MODE_OFF)
			{
				snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s %s", currentLanguage->gps, currentLanguage->off);
				displayThemeApply(THEME_ITEM_FG_WARNING_NOTIFICATION, THEME_ITEM_BG);
				displayPrintCentered(((DISPLAY_SIZE_Y - FONT_SIZE_3_HEIGHT) >> 1) + (FONT_SIZE_3_HEIGHT >> 1), buffer, FONT_SIZE_3);
				displayThemeResetToDefault();

			}
			else
			{
				snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s %s", currentLanguage->no, currentLanguage->gps);
				displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG);
				displayPrintCentered(((DISPLAY_SIZE_Y - FONT_SIZE_3_HEIGHT) >> 1) + (FONT_SIZE_3_HEIGHT >> 1), buffer, FONT_SIZE_3);
				displayThemeResetToDefault();

			}

			res = true;
		}
	}

	// First run

	return res;
}
#endif

#if !(defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12))
// ---------------------------------------------------------------------------------------------
// S6 1.3.56: Location Info
// drawn as the other S6 screens: the menu header, the card (3, 17, 154 x 68, corners 5, a 4 px left edge: green with
// a fix, amber without), the strip from y 92. The whole page is drawn again
// on each GPS update (at most once a second).
// ---------------------------------------------------------------------------------------------
#define LOC_NIGHT    (DAYTIME_CURRENT == NIGHT)
#define LOC_BG       (LOC_NIGHT ? 0x000000U : 0x0A0E13U)
#define LOC_CARD     (LOC_NIGHT ? 0x160000U : 0x161D27U)
#define LOC_TEXT     (LOC_NIGHT ? 0xE00000U : 0xF2F5F8U)
#define LOC_DIM      (LOC_NIGHT ? 0x780000U : 0x8492A3U)
#define LOC_GREEN    (LOC_NIGHT ? 0xC00000U : 0x35D07FU)
#define LOC_AMBER    (LOC_NIGHT ? 0xD00000U : 0xFFB020U)
#define LOC_RED      (LOC_NIGHT ? 0xFF5000U : 0xFF4D4DU)
#define LOC_TRACK    (LOC_NIGHT ? 0x240000U : 0x232D3AU)
#define LOC_CX       3
#define LOC_CY       17
#define LOC_CW       154
#define LOC_CH       68
#define LOC_CR       5
#define LOC_STRIP_Y  92
#define LOC_BARS     8
#define LOC_BAR_W    16
#define LOC_BAR_H    21
#define LOC_BAR_STEP 19

static const char *const S6_FORMAT_NAMES[4] = { "Decimal Degrees", "MGRS", "UTM", "DMS" };

static void locInk(uint32_t fg, uint32_t bg)
{
	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(fg), displayConvertRGB888ToNative(bg));
}

static void locBox(int16_t x, int16_t y, int16_t w, int16_t h, uint32_t colour)
{
	locInk(colour, colour);
	displayFillRect(x, y, w, h, false);
}

// S6 1.3.60: a card at any height (page 2 has two)
static void locCardAt(int16_t cy, int16_t ch, uint32_t edge)
{
	locInk(LOC_CARD, LOC_BG);
	for (int16_t yy = 0; yy < ch; yy++) // round corners as on the home screen's card
	{
		int16_t dy = ((yy < LOC_CR) ? (LOC_CR - yy) : ((yy > (ch - 1 - LOC_CR)) ? (yy - (ch - 1 - LOC_CR)) : 0));
		int16_t inset = 0;
		while ((dy > 0) && (((LOC_CR - inset) * (LOC_CR - inset)) + (dy * dy) > ((LOC_CR * LOC_CR) + 1)))
		{
			inset++;
		}
		displayFillRect(LOC_CX + inset, cy + yy, LOC_CW - (2 * inset), 1, false);
	}
	locBox(LOC_CX, cy + 2, 4, ch - 4, edge);
}

static void locCard(uint32_t edge)
{
	locCardAt(LOC_CY, LOC_CH, edge);
}

// Text in a font at x (left), or centred in the card (x < 0), or right-aligned ending at -x - 1000 (x <= -1000)
static void locText(int16_t x, int16_t y, const char *t, ucFont_t font, uint32_t fg, uint32_t bg)
{
	int16_t w = (int16_t)strlen(t) * ((font == FONT_SIZE_3) ? 8 : 6);
	if (x <= -1000)
	{
		x = (int16_t)(-x - 1000) - w;
	}
	else if (x < 0)
	{
		x = (int16_t)(LOC_CX + 4 + ((LOC_CW - 4 - w) / 2));
	}
	locInk(fg, bg);
	displayPrintAt((uint16_t)x, (uint16_t)y, t, font);
}

static uint16_t locSatsInView(void)
{
	return (uint16_t)(gpsData.SatsInViewGP + gpsData.SatsInViewBD);
}

// The 8 strongest satellites: a bar each, green when heard with a fix, grey otherwise; the number under it
static void locSatStrip(bool fix)
{
	const gpsSatellitesData_t *best[LOC_BARS] = { NULL };
	const gpsSatellitesData_t *lists[2] = { gpsData.GPSatellites, gpsData.BDSatellites };
	uint16_t counts[2] = { gpsData.SatsInViewGP, gpsData.SatsInViewBD };

	for (int l = 0; l < 2; l++)
	{
		for (uint16_t i = 0; (i < counts[l]) && (i < GPS_STORAGE_MAX); i++)
		{
			const gpsSatellitesData_t *sat = &lists[l][i];
			for (int k = 0; k < LOC_BARS; k++)
			{
				if ((best[k] == NULL) || (sat->RSSI > best[k]->RSSI))
				{
					for (int j = LOC_BARS - 1; j > k; j--)
					{
						best[j] = best[j - 1];
					}
					best[k] = sat;
					break;
				}
			}
		}
	}
	for (int k = 0; k < LOC_BARS; k++)
	{
		int16_t x = (int16_t)(4 + (k * LOC_BAR_STEP));
		locBox(x, LOC_STRIP_Y + 2, LOC_BAR_W, LOC_BAR_H, LOC_TRACK);
		if (best[k] != NULL)
		{
			int h = ((best[k]->RSSI > 0) ? ((best[k]->RSSI * LOC_BAR_H) / 45) : 0);
			char n[6];
			h = ((h > LOC_BAR_H) ? LOC_BAR_H : h);
			if (h > 0)
			{
				locBox(x, (int16_t)(LOC_STRIP_Y + 2 + LOC_BAR_H - h), LOC_BAR_W, (int16_t)h, (fix ? LOC_GREEN : LOC_DIM));
			}
			snprintf(n, sizeof(n), "%2u", (unsigned)(best[k]->Number % 1000U));
			locText((int16_t)(x + ((LOC_BAR_W - ((int16_t)strlen(n) * 6)) / 2)), LOC_STRIP_Y + 26, n, FONT_SIZE_1, LOC_DIM, LOC_BG);
		}
	}
}

static void s6LocationPage1(bool fix)
{
	s6CoordFormat_t fmt = s6CoordFormatFromByte(nonVolatileSettings.coordinateFormat);
	char a[S6_GEO_PART_SIZE], b[S6_GEO_PART_SIZE], t[S6_LOC_TEXT_SIZE];

	locCard(fix ? LOC_GREEN : LOC_AMBER);
	if (fix)
	{
		s6CoordFormat_t used = s6GeoFormat(fmt, gpsData.LatitudeHiRes, gpsData.LongitudeHiRes, a, b);
		char maidenhead[16]; // coordsToMaidenhead may write 14 characters; 6 are shown

		locText(LOC_CX + 8, LOC_CY + 4, S6_FORMAT_NAMES[used], FONT_SIZE_1, LOC_DIM, LOC_CARD);
		locText(-1000 - (LOC_CX + LOC_CW - 6), LOC_CY + 4, s6LocFixText(true, ((gpsData.Status & GPS_STATUS_3D_FIX) != 0)), FONT_SIZE_1_BOLD, LOC_GREEN, LOC_CARD);
		locText(-1, LOC_CY + 15, a, FONT_SIZE_3, LOC_TEXT, LOC_CARD);
		locText(-1, LOC_CY + 32, b, FONT_SIZE_3, LOC_TEXT, LOC_CARD);
		memset(maidenhead, 0, sizeof(maidenhead));
		coordsToMaidenhead((uint8_t *)maidenhead, gpsData.LatitudeHiRes, gpsData.LongitudeHiRes); // (latitude, longitude)
		maidenhead[6] = 0;
		locText(LOC_CX + 8, LOC_CY + 56, maidenhead, FONT_SIZE_1, LOC_TEXT, LOC_CARD);
		s6LocAccuracyText(gpsData.AccuracyInCm, TYT_UNITS_METRIC(), t);
		locText(-1000 - (LOC_CX + LOC_CW - 6), LOC_CY + 56, t, FONT_SIZE_1, LOC_DIM, LOC_CARD);
	}
	else
	{
		locText(LOC_CX + 8, LOC_CY + 4, S6_FORMAT_NAMES[fmt], FONT_SIZE_1, LOC_DIM, LOC_CARD);
		locText(-1000 - (LOC_CX + LOC_CW - 6), LOC_CY + 4, s6LocFixText(false, false), FONT_SIZE_1_BOLD, LOC_AMBER, LOC_CARD);
		locText(-1, LOC_CY + 24, s6LocFixText(false, false), FONT_SIZE_3, LOC_AMBER, LOC_CARD);
		s6LocSatsText(locSatsInView(), true, t);
		locText(-1, LOC_CY + 46, t, FONT_SIZE_1, LOC_DIM, LOC_CARD);
	}
	locSatStrip(fix);
}

// S6 1.3.60,
// 1.3.61 ("1-4 yes"): the top card holds two sets of Course and Speed, "Now" (left; the latest reading; stopped:
// "0 km/h" and Course "---") and the history (right; "Last 5 min" ... "Last 30 min", the window growing with the time
// travelled); nothing grey; the second card Altitude and Accuracy.
// No fix / sats line on this page (page 1 has it); the cards' left edge still shows the fix (green / amber).
//
#define LOC_P2_COL2   (LOC_CX + 84)
#define LOC_P2_C2Y    89
#define LOC_P2_C2H    36

static void s6LocCourseShown(uint16_t cdeg, char out[S6_LOC_TEXT_SIZE])
{
	int shown;
	char letter = s6BearingShown(s6BearingRefFromByte(nonVolatileSettings.bearingReference), s6WmmStoreModel(),
			((gpsData.Status & GPS_STATUS_HAS_TIME) != 0), gpsData.Time, gpsData.LatitudeHiRes, gpsData.LongitudeHiRes,
			(int)((cdeg + 50U) / 100U), &shown);
	s6LocCourseText(shown, letter, out);
}

static void s6LocationPage2(bool fix)
{
	char v[6][S6_LOC_TEXT_SIZE]; // Now course, Now speed, history course, history speed, Altitude, Accuracy
	char history[20];             // "Last 5 min" ... "Last 30 min"
	const char *sets[2] = { "Now", history };
	static const char *const labels[2] = { "Altitude", "Accuracy" };
	uint8_t windowMin = 0U;
	// S6 1.3.61: "Now" is the latest reading; stopped (under 1 km/h, until above 2 km/h): "0 km/h" and Course "---"
	s6LocShow_t motion = S6_LOC_SHOW_NONE;
	uint16_t mHkn = 0U, mCdeg = 0U;
	bool mHasCourse = false;
	uint32_t edge = (fix ? LOC_GREEN : LOC_AMBER);

	for (int i = 0; i < 6; i++)
	{
		snprintf(v[i], S6_LOC_TEXT_SIZE, "---");
	}
	if (fix)
	{
		motion = s6LocMotionShown(&s6LocMotion, ticksGetMillis(), &mHkn, &mCdeg, &mHasCourse);
		if ((motion == S6_LOC_SHOW_LIVE) && mHasCourse)
		{
			s6LocCourseShown(mCdeg, v[0]);
		}
		if (motion != S6_LOC_SHOW_NONE)
		{
			s6LocSpeedText(mHkn, TYT_UNITS_METRIC(), v[1]);
		}
		// S6 1.3.60 / 1.3.61: the history: from the oldest position in the window to here; "---" for the first 5 minutes,
		// then the window 5, 10 ... 30 minutes; under 50 m apart the Course "---" and the Speed still shown
		{
			uint16_t tCdeg = 0U, tHkn = 0U;
			s6LocTrackShow_t track = s6LocTrackShown(&s6LocTrack, ticksGetMillis(), gpsData.LatitudeHiRes, gpsData.LongitudeHiRes, &tCdeg, &tHkn, &windowMin);
			if (track == S6_LOC_TRACK_BOTH)
			{
				s6LocCourseShown(tCdeg, v[2]);
			}
			if (track != S6_LOC_TRACK_NONE)
			{
				s6LocSpeedText(tHkn, TYT_UNITS_METRIC(), v[3]);
			}
		}
		if (gpsData.Status & GPS_STATUS_HAS_HEIGHT)
		{
			s6LocAltitudeText(gpsData.HeightInM, TYT_UNITS_METRIC(), v[4]);
		}
		if (gpsData.Status & GPS_STATUS_HAS_HDOP)
		{
			s6LocAccuracyText(gpsData.AccuracyInCm, TYT_UNITS_METRIC(), v[5]);
		}
	}
	else
	{
		s6LocMotionReset(&s6LocMotion); // no fix: every value "---" at once (the history stays)
		windowMin = s6LocTrackWindowMin(&s6LocTrack, ticksGetMillis());
	}
	snprintf(history, sizeof(history), "Last %u min", (unsigned)((windowMin == 0U) ? 5U : windowMin));
	locCard(edge);
	locBox(LOC_CX + 80, LOC_CY + 4, 1, LOC_CH - 8, LOC_TRACK);
	for (int k = 0; k < 2; k++)
	{
		int16_t x = (int16_t)((k == 0) ? (LOC_CX + 8) : LOC_P2_COL2);
		locText(x, LOC_CY + 3, sets[k], FONT_SIZE_1_BOLD, LOC_TEXT, LOC_CARD);
		locText(x, LOC_CY + 13, "Course", FONT_SIZE_1, LOC_DIM, LOC_CARD);
		locText(x, LOC_CY + 22, v[(k * 2)], FONT_SIZE_3, LOC_TEXT, LOC_CARD);
		locText(x, LOC_CY + 40, "Speed", FONT_SIZE_1, LOC_DIM, LOC_CARD);
		locText(x, LOC_CY + 49, v[(k * 2) + 1], FONT_SIZE_3, LOC_TEXT, LOC_CARD);
	}
	locCardAt(LOC_P2_C2Y, LOC_P2_C2H, edge);
	for (int k = 0; k < 2; k++)
	{
		int16_t x = (int16_t)((k == 0) ? (LOC_CX + 8) : LOC_P2_COL2);
		locText(x, LOC_P2_C2Y + 3, labels[k], FONT_SIZE_1, LOC_DIM, LOC_CARD);
		locText(x, LOC_P2_C2Y + 13, v[4 + k], FONT_SIZE_3, LOC_TEXT, LOC_CARD);
	}
}

static void s6LocationDraw(bool isFirstRun)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	uint8_t mode = SETTINGS_GPS_MODE_GET(nonVolatileSettings);
	bool fix = ((gpsData.Status & GPS_STATUS_HAS_FIX) != 0);

	displayClearBuf();
	locBox(0, 0, DISPLAY_SIZE_X, DISPLAY_SIZE_Y, LOC_BG);
	displayThemeResetToDefault();
	menuDisplayTitle("Location Info");
	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d/%d", (int)(menuDataGlobal.currentItemIndex + 1), (int)PAGES_MAX);
	displayThemeApply(THEME_ITEM_FG_MENU_NAME, THEME_ITEM_BG);
	displayPrintCore(0, 3, buffer, FONT_SIZE_1, TEXT_ALIGN_RIGHT, false);

	if (mode > GPS_MODE_OFF)
	{
		if (menuDataGlobal.currentItemIndex == PAGE_COORDS)
		{
			s6LocationPage1(fix);
		}
		else
		{
			s6LocationPage2(fix);
		}
		// The fix beeps, as before: found, lost
		if ((isFirstRun == false) && (gpsData.Status & GPS_STATUS_FIX_UPDATED))
		{
			soundSetMelody(fix ? MELODY_ACK_BEEP : MELODY_NACK_BEEP);
		}
	}
	else
	{
		locCard(LOC_AMBER);
		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s %s", ((mode == GPS_MODE_OFF) ? currentLanguage->gps : currentLanguage->no),
				((mode == GPS_MODE_OFF) ? currentLanguage->off : currentLanguage->gps));
		locText(-1, LOC_CY + 26, buffer, FONT_SIZE_3, ((mode == GPS_MODE_OFF) ? LOC_AMBER : LOC_RED), LOC_CARD);
	}
	displayThemeResetToDefault();
}
#endif

static void updateScreen(bool isFirstRun, bool forceRedraw)
{
	bool res;

#if !(defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12))
	(void)res;
	(void)forceRedraw;
	s6LocationDraw(isFirstRun);
	displayRender();
#else
	if (isFirstRun || forceRedraw)
	{
		char buffer[SCREEN_LINE_BUFFER_SIZE];

		displayClearBuf();
		menuDisplayTitle(currentLanguage->gps);

		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d/%d", (menuDataGlobal.currentItemIndex + 1), PAGES_MAX);
		displayThemeApply(THEME_ITEM_FG_MENU_NAME, THEME_ITEM_BG);
		displayPrintCore(0, 3, buffer, FONT_SIZE_1, TEXT_ALIGN_RIGHT, false);
		displayThemeResetToDefault();
	}

	res = displayGPSData(isFirstRun, forceRedraw);

	if (isFirstRun || forceRedraw || res)
	{
		displayRender();
	}
#endif

	// GPS power mode (Off/On/NMEA) has changed, display update is now done, store the new state.
	if (prevGPSState != SETTINGS_GPS_MODE_GET(nonVolatileSettings))
	{
		prevGPSState = SETTINGS_GPS_MODE_GET(nonVolatileSettings);
	}

	// Clear all the *_UPDATED flags.
	gpsData.Status &= ~(GPS_STATUS_FIX_UPDATED | GPS_STATUS_FIXTYPE_UPDATED | GPS_STATUS_POSITION_UPDATED |
			GPS_STATUS_HDOP_UPDATED | GPS_STATUS_COURSE_UPDATED | GPS_STATUS_SPEED_UPDATED | GPS_STATUS_HEIGHT_UPDATED |
			GPS_STATUS_GPS_SATS_UPDATED | GPS_STATUS_BD_SATS_UPDATED);
}

static void handleEvent(uiEvent_t *ev)
{
	bool isDirty = false;


	if (ev->events & FUNCTION_EVENT)
	{
		if (ev->function == FUNC_REDRAW)
		{
			isDirty = true;
			goto eventHanderExit;
		}
		else if (QUICKKEY_TYPE(ev->function) == QUICKKEY_MENU)
		{
			menuDataGlobal.currentItemIndex = QUICKKEY_ENTRYID(ev->function);
			isDirty = true;
			goto eventHanderExit;
		}
	}

	if (KEYCHECK_SHORTUP(ev->keys, KEY_UP) || KEYCHECK_SHORTUP(ev->keys, KEY_LEFT)) // S6 1.3.17: Left / Right change the page too
	{
		if (menuDataGlobal.currentItemIndex > PAGE_COORDS)
		{
			menuDataGlobal.currentItemIndex--;
			isDirty = true;
		}
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_DOWN) || KEYCHECK_SHORTUP(ev->keys, KEY_RIGHT)) // S6 1.3.17: Left / Right change the page too
	{
		if (menuDataGlobal.currentItemIndex < (PAGES_MAX - 1))
		{
			menuDataGlobal.currentItemIndex++;
			isDirty = true;
		}
	}
	else if ((KEYCHECK_SHORTUP(ev->keys, KEY_GREEN) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))
#if defined(PLATFORM_MD9600) || defined(CPU_MK22FN512VLL12)
			// Let the operator to set the GPS power status to GPS_MODE_ON only, on longpress GREEN (A/B mic button also).
			|| (KEYCHECK_LONGDOWN(ev->keys, KEY_GREEN) && (SETTINGS_GPS_MODE_GET(nonVolatileSettings) > GPS_NOT_DETECTED) && (SETTINGS_GPS_MODE_GET(nonVolatileSettings) < GPS_MODE_ON))
#endif
	)
	{
		gpsSetEnabled(true);
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		gpsSetEnabled(false);
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		menuSystemPopPreviousMenu();
	}
	else if (KEYCHECK_SHORTUP_NUMBER(ev->keys) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2)))
	{
		saveQuickkeyMenuIndex(ev->keys.key, menuSystemGetCurrentMenuNumber(), menuDataGlobal.currentItemIndex, 0);
	}

	eventHanderExit:

	if (isDirty)
	{
		updateScreen(false, true);
	}
}
#endif
