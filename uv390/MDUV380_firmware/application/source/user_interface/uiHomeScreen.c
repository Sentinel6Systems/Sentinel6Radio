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

#include <stdio.h>
#include <string.h>
#include "hardware/HX8353E.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/uiHomeScreen.h"
#include "hardware/radioHardwareInterface.h"
#include "functions/trx.h"
#include "io/LEDs.h"
#include "interfaces/gps.h"
#include "functions/s6_shown.h" // S6 1.3.34: the mode badge
#include "functions/s6_name_lines.h" // S6 1.3.41: a channel name on two lines
#include "functions/s6_shown.h" // S6 1.3.31
#include "io/keyboard.h"
#include "functions/settings.h"
#include "user_interface/uiCustomStrings.h"

#if defined(HAS_TELEMETRY)

#define CHAR_WIDTH               6  // FONT_SIZE_1
#define CHAR_WIDTH_MEDIUM        8  // FONT_SIZE_3
#define CHAR_WIDTH_BIG           16 // FONT_SIZE_4
#define X_MARGIN                 3
#define STATUS_TEXT_Y            3
#define BADGE_X                  2
#define BADGE_Y                  2
#define BADGE_HEIGHT             10
#define BADGE_PADDING            3
#define BATTERY_WIDTH            13
#define BATTERY_HEIGHT           7
#define BATTERY_X                (DISPLAY_SIZE_X - X_MARGIN - BATTERY_WIDTH - 2)
#define BATTERY_Y                3
#define BATTERY_LOW_PERCENTAGE   15
#define BATTERY_MEDIUM_PERCENTAGE 35
#define FREQUENCY_X              4
#if defined(PLATFORM_VARIANT_DM1701)
#define TOT_BAR_Y                89
#define TX_VALUES_Y              101
#else
#define TOT_BAR_Y                94
#define TX_VALUES_Y              106
#endif
#define TOT_BAR_HEIGHT           5
#define TOT_WARNING_SECS         10
// The callsign uses the biggest font, reduced to 3/4 (12x24 pixels): there is no font between 8x16 and 16x32
#define CALLSIGN_CHAR_WIDTH      ((CHAR_WIDTH_BIG * 3) / 4)
#define CALLSIGN_CHAR_HEIGHT     ((FONT_SIZE_4_HEIGHT * 3) / 4)
#define CALLSIGN_MAX_LEN         12 // the last character still needs the room of a full size one to be drawn
#define CALLSIGN_Y               (HOME_Y_POS_FREQUENCY + ((FONT_SIZE_4_HEIGHT - CALLSIGN_CHAR_HEIGHT) / 2))
#define INFO_MAX_LEN             HOME_INFO_MAX_LEN
#define STATUS_CLOCK_LEN          5
#define STATUS_FLAGS_MAX_LEN      6

// Note: displayFillRect() is drawing with the foreground colour when isInverted is false, the other shapes when it's true.
// The texts are only drawing the pixels of the characters: they can be printed over a filled area.

static void printRight(int16_t xRight, int16_t y, const char *text, ucFont_t font, int16_t charWidth)
{
	displayPrintCore((xRight - (strlen(text) * charWidth)), y, text, font, TEXT_ALIGN_LEFT, false);
}

static themeItem_t batteryColour(uint8_t percentage)
{
	return ((percentage <= BATTERY_LOW_PERCENTAGE) ? THEME_ITEM_FG_TX_COUNTER :
			((percentage <= BATTERY_MEDIUM_PERCENTAGE) ? THEME_ITEM_FG_CSS_SQL_VALUES : THEME_ITEM_FG_CHANNEL_CONTACT_INFO));
}

void uiHomeScreenDrawBattery(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t percentage)
{
	int16_t fill = (((w - 4) * ((percentage > 100) ? 100 : percentage)) / 100);

	displayThemeApply(THEME_ITEM_FG_HEADER_TEXT, THEME_ITEM_BG);
	displayDrawRect(x, y, w, h, true);
	displayFillRect((x + w), (y + 2), 2, (h - 4), false); // positive terminal

	if (fill > 0)
	{
		displayThemeApply(batteryColour(percentage), THEME_ITEM_BG);
		displayFillRect((x + 2), (y + 2), fill, (h - 4), false);
	}
}

// ---------------------------------------------------------------------------------------------
// TYT project home screen: a status bar, one card with the channel (or the caller), and a bottom
// strip with the zone and the signal bars. The colours are fixed (dark), not taken from the theme.
// The same layout is drawn on the PC by a preview script: keep both in step.
// ---------------------------------------------------------------------------------------------
// TYT project: two looks. Day: the dark one. Night: reds on black, for eyes adapted to the dark.
#define TYT_IS_NIGHT   (DAYTIME_CURRENT == NIGHT)
#define TYT_BG        (TYT_IS_NIGHT ? 0x000000U : 0x0A0E13U)
#define TYT_CARD      (TYT_IS_NIGHT ? 0x160000U : 0x161D27U)
#define TYT_TEXT      (TYT_IS_NIGHT ? 0xE00000U : 0xF2F5F8U)
#define TYT_DIM       (TYT_IS_NIGHT ? 0x780000U : 0x8492A3U)
#define TYT_BLUE      (TYT_IS_NIGHT ? 0x903000U : 0x3BA7FFU) // clear digital
#define TYT_AMBER     (TYT_IS_NIGHT ? 0xD00000U : 0xFFB020U) // PRIVATE, SKIP, override, cursors (1.3.41: no longer encryption)
#define TYT_RED       (TYT_IS_NIGHT ? 0xFF5000U : 0xFF4D4DU) // transmit, no key
#define TYT_GREEN     (TYT_IS_NIGHT ? 0xC00000U : 0x35D07FU) // signal, battery, FM
#define TYT_VIOLET    (TYT_IS_NIGHT ? 0xB00040U : 0xC040FFU) // SPDR badge and card edge, the one place: 1.3.35 day purple C040FF (RGB565 0xC21F), night B00040 (0xB008)
#define TYT_GREY      (TYT_IS_NIGHT ? 0x400000U : 0x3A4656U) // empty signal bar

#define CARD_X        3
#define CARD_Y        17
#define CARD_W        154
#define CARD_H        68
#define CARD_R        5
#define ACCENT_W      4
#define NAME_Y        (CARD_Y + 7)
// S6 1.3.39: the place of the future key icon on the CALL card (DMR and SPDR), top right; empty until the icon phase
// of the roadmap (a key: the call is decoded with the right key; a crossed-out key: it cannot be decoded)
#define CARD_KEY_W    12
#define CARD_KEY_H    10
#define CARD_KEY_X    (CARD_X + CARD_W - 6 - CARD_KEY_W)
#define CARD_KEY_Y    (CARD_Y + 4)
// S6 1.3.42: on the VFO card "Direct" (1.3.58; was "Simplex") / "Duplex" fills that corner: the icon goes to the column's top, under its line
#define VFO_KEY_Y     (CARD_Y + 20)
#define FREQ_Y        (CARD_Y + 46)
#define STRIP_Y       92
// S6 1.3.67: the CALL card holds the caller,
// the ID and the two location lines; the strip under the card stays the zone and the signal bar. The caller's name
// (or the ID of a caller that is not in the contacts) is always in the medium font (one size:
// less code, more consistency); the lines under it are in the small font (8 high). In 1.3.66 the lines were under the card at y 93 and 110: the signal bar (redrawn all the time
// from SIG_Y - 1 down) covered line 2.
#define CALL_NAME_Y   (CARD_Y + 16) // the caller's name, medium; a caller that is not in the contacts: the ID
#define CALL_NAME_H   16
#define CALL_ID_Y     (CARD_Y + 40) // "ID 1234567" under a name
#define CALL_LINE1_Y  (CARD_Y + 49) // the caller's coordinates, or the state text
#define CALL_LINE2_Y  (CARD_Y + 58) // distance and bearing, or "My GPS: No Fix"
#define CALL_LINE_H   8
#define SIG_X         4
#define SIG_Y         113
#define SIG_W         (DISPLAY_SIZE_X - 8)
#define SIG_H         8
#define SIG_DBM_MIN   (-139) // left end of the bar: 12dB under S0, so that the noise of a quiet channel is on it
#define SIG_DBM_MAX   (-55)  // right end (S9+18dB)
#define TYT_TRACK     (TYT_IS_NIGHT ? 0x240000U : 0x232D3AU) // the empty part of the signal bar
#define TYT_MAGENTA   (TYT_IS_NIGHT ? 0xE0187EU : 0xF25CD9U) // S6 1.3.21: the P1 cooldown bar, used nowhere else
#define COOLDOWN_H    2 // S6 1.3.21: the cooldown bar's height, at the card's bottom edge (thin)
// S6 1.3.67: the call lines stay in the card, over its cooldown bar, and clear of the signal bar's area
#if ((CALL_LINE2_Y + CALL_LINE_H) > (CARD_Y + CARD_H - COOLDOWN_H)) || ((CALL_LINE2_Y + CALL_LINE_H) > (SIG_Y - 1)) || \
	((CALL_LINE1_Y + CALL_LINE_H) > CALL_LINE2_Y) || ((CALL_ID_Y + CALL_LINE_H) > CALL_LINE1_Y) || \
	((CALL_NAME_Y + CALL_NAME_H) > CALL_ID_Y) || (CALL_NAME_Y < (CARD_Y + 5 + 8))
#error "the CALL card's lines do not fit in the card"
#endif
#define TYT_NOISE     (TYT_IS_NIGHT ? 0x580000U : 0x55657AU) // the part under the noise floor
#define SIG_NOISE_MARGIN 6       // dB over the lowest level which still count as noise

static void ink(uint32_t fg, uint32_t bg)
{
	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(fg), displayConvertRGB888ToNative(bg));
}

// Filled rectangle with round corners, in the foreground colour
static void fillRound(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r)
{
	for (int16_t yy = 0; yy < h; yy++)
	{
		int16_t dy = ((yy < r) ? (r - yy) : ((yy > (h - 1 - r)) ? (yy - (h - 1 - r)) : 0));
		int16_t inset = 0;

		if (dy > 0)
		{
			// the first column of this line which is inside the corner
			while ((inset < r) && ((((r - inset) * (r - inset)) + (dy * dy)) > ((r * r) + 1)))
			{
				inset++;
			}
		}

		displayFillRect((x + inset), (y + yy), (w - (2 * inset)), 1, false);
	}
}

static uint32_t modeColour(const uiHomeScreenData_t *data)
{
	if (data->isTransmitting)
	{
		return TYT_RED;
	}

	if (data->isDigital && data->isSpdr) // S6 1.3.34: SPDR, whatever the DMR encryption state says
	{
		return TYT_VIOLET;
	}

	// S6 1.3.42: no red edge for a missing key any more (the mode only; the PTT refuses "No Key"). Red: transmitting
	if (data->isDigital) // S6 1.3.41: encrypted or clear, the DMR colour (the amber ENC look is gone)
	{
		return TYT_BLUE;
	}

	return TYT_GREEN;
}

// TYT project: status icons, in the manner of a public-safety portable. Drawn for this project ('#' is a pixel).
static const char *const ICON_ANTENNA[] = { "#######", ".#.#.#.", "..###..", "...#...", "...#...", "...#...", "...#...", "...#...", "...#...", "...#...", "...#...", NULL };
static const char *const ICON_ARROW_DOWN[] = { "..#..", "..#..", "..#..", "..#..", "#.#.#", ".###.", "..#..", NULL };
static const char *const ICON_ARROW_UP[] = { "..#..", ".###.", "#.#.#", "..#..", "..#..", "..#..", "..#..", NULL };
static const char *const ICON_DIRECT[] = { "#...........#", "#...........#", "#.......#...#", "#........#..#", "#.#########.#", "#........#..#", "#.......#...#", "#...........#", "#...........#", NULL };
static const char *const ICON_DUPLEX[] = { "#...........#", "#...........#", "#...#...#...#", "#..#.....#..#", "#.#########.#", "#..#.....#..#", "#...#...#...#", "#...........#", "#...........#", NULL }; // through a repeater: the Direct icon with an arrow each way
// S6 1.3.42 (the key-icon phase): 12 x 10, in CARD_KEY_*.
// The key: confirmed encrypted (TEXT). The crossed-out key: confirmed in the clear, or not confirmed (RED).
static const char *const ICON_KEY[] = { "............", "............", ".###........", "#...#.......", "#...#.......",
		"#...########", "#...########", "#...#...#.##", ".###....#.##", "............", NULL };
static const char *const ICON_KEY_CROSSED[] = { "..........##", ".........##.", ".###....##..", "#...#.##....", "#...###.....",
		"#...##.#####", "#..##.######", "###.#...#.##", "##.#....#.##", "#...........", NULL };
// S6 1.3.18: icon B of the approved design, 11 x 12
static const char *const ICON_SCAN[] = { "#########..", "#########..", ".......##..", "......##...", ".....##....", "....##.....", "...##...#..", "..##....##.", ".##########", ".##########", "........##.", "........#..", NULL };
static const char *const ICON_SCAN_DOT[] = { "###", "###", "###", NULL }; // the priority dot, right of the icon, bottom aligned
static const char *const ICON_MONITOR[] = { ".....#..", "....##..", "...###.#", "######..", "######.#", "######.#", "######..", "...###.#", "....##..", ".....#..", NULL };
static const char *const ICON_GPS[] = { ".##........", "####.......", "####.......", ".###.#.....", "....###....", "...#####...", "....###....", ".....#.###.", ".......####", ".......####", "........##.", NULL };
static const char *const ICON_LOCK[] = { "..###..", ".#...#.", ".#...#.", ".#...#.", "#######", "#######", "###.###", "###.###", "#######", "#######", NULL }; // keypad locked

// Draws an icon with the current foreground colour, returns the x position after it.
static int16_t drawIcon(int16_t x, int16_t y, const char *const *rows)
{
	int16_t width = 0;

	for (int16_t r = 0; rows[r] != NULL; r++)
	{
		const char *p = rows[r];
		int16_t c = 0;

		while (p[c] != 0)
		{
			if (p[c] == '#')
			{
				int16_t start = c;

				while (p[c] == '#')
				{
					c++;
				}

				displayFillRect((x + start), (y + r), (c - start), 1, false);
			}
			else
			{
				c++;
			}
		}

		if (c > width)
		{
			width = c;
		}
	}

	return (x + width);
}

static void drawStatusBar(const uiHomeScreenData_t *data)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	bool receiving = ((data->isTransmitting == false) && (data->receiverElsewhere == false) && (data->isReceivingCall ||
			data->spdrReceiving || ((data->isDigital == false) && (currentRadioDevice->analogSignalReceived != 0))));
	uint8_t batteryPercentage = ((data->batteryPercentage > 100) ? 100 : data->batteryPercentage);
	int16_t batteryX = (DISPLAY_SIZE_X - 3 - 7);
	int16_t batteryFill;
	int16_t x = 2, xRight;

	ink(TYT_BG, TYT_BG);
	displayFillRect(0, 0, DISPLAY_SIZE_X, HOME_STATUS_BAR_HEIGHT, false);

	// --- Right side first, to know the room which is left: battery, percentage. S6 1.3.23: the power is on the card ---
	ink(((batteryPercentage <= 10) ? TYT_RED : TYT_TEXT), TYT_BG);
	displayFillRect((batteryX + 2), 1, 3, 1, false);
	displayFillRect(batteryX, 2, 7, 11, false);
	ink(TYT_BG, TYT_BG);
	displayFillRect((batteryX + 1), 3, 5, 9, false);
	batteryFill = ((9 * batteryPercentage) / 100);
	if (batteryFill < 1)
	{
		batteryFill = 1;
	}
	ink(((batteryPercentage <= BATTERY_LOW_PERCENTAGE) ? TYT_RED : ((batteryPercentage <= BATTERY_MEDIUM_PERCENTAGE) ? TYT_AMBER : TYT_GREEN)), TYT_BG);
	displayFillRect((batteryX + 1), (3 + 9 - batteryFill), 5, batteryFill, false);

	snprintf(buffer, sizeof(buffer), "%u%%", batteryPercentage);
	ink(TYT_TEXT, TYT_BG);
	xRight = (batteryX - 3);
	printRight(xRight, STATUS_TEXT_Y, buffer, FONT_SIZE_1, CHAR_WIDTH);
	xRight -= ((strlen(buffer) * CHAR_WIDTH) + 5);

	// --- Left side ---
	// Antenna: grey when idle, green with a down arrow while receiving, red with an up arrow while transmitting
	ink((data->isTransmitting ? TYT_RED : (receiving ? TYT_GREEN : TYT_DIM)), TYT_BG);
	x = drawIcon(x, 1, ICON_ANTENNA);
	if (data->isTransmitting)
	{
		drawIcon((x + 1), 2, ICON_ARROW_UP);
	}
	else if (receiving)
	{
		drawIcon((x + 1), 4, ICON_ARROW_DOWN);
	}
	x += 8;

	// S6 1.3.23: the mode badge, after the antenna: DMR (blue; 1.3.41: clear or encrypted; 1.3.42: no KEY?), formerly KEY? (red, the
	// channel's or the call's key is not in the radio), FM (green). The same while transmitting: the antenna shows it.
	// S6 1.3.29: always, for the channel the card shows, also while the scan looks (1.3.26 hid it)
	{
		// S6 1.3.34: SPDR (violet) on an SPDR channel, idle and while sending (s6ModeBadge, test_shown)
		const uint32_t BADGE_INK[] = { TYT_GREEN, TYT_BLUE, TYT_VIOLET }; // by s6Badge_t (1.3.41: no ENC; 1.3.42: no KEY?)
		s6Badge_t badge = s6ModeBadge(data->isDigital, data->isSpdr, data->encState);
		const char *label = s6ModeBadgeText(badge);
		int16_t width = (int16_t)((strlen(label) * CHAR_WIDTH) + 8);

		ink(BADGE_INK[badge], TYT_BG);
		fillRound(x, 1, width, 12, 3);
		ink(TYT_BG, TYT_BG);
		displayPrintCore((x + 4), STATUS_TEXT_Y, label, FONT_SIZE_1_BOLD, TEXT_ALIGN_LEFT, false);
		x += (width + 4);
	}

	// Direct: radio to radio, the channel does not go through a repeater (same frequency both ways)
	if (data->rxFrequency == data->txFrequency)
	{
		ink(TYT_DIM, TYT_BG);
		x = (drawIcon(x, 2, ICON_DIRECT) + 4);
	}
	else // Duplex: the channel goes through a repeater (transmits on another frequency than it receives on)
	{
		ink(TYT_DIM, TYT_BG);
		x = (drawIcon(x, 2, ICON_DUPLEX) + 4);
	}

	if (data->isScanning)
	{
		ink(TYT_TEXT, TYT_BG);
		x = (drawIcon(x, 1, ICON_SCAN) + 1);

		// Priority call: blinking dot for P1 (the dot's place stays free when it is off)
		if (data->scanPriorityDot != 0)
		{
			ink(TYT_BLUE, TYT_BG);
			drawIcon(x, 10, ICON_SCAN_DOT);
		}
		x += (3 + 4);
	}

	if (monitorModeData.isEnabled)
	{
		ink(TYT_TEXT, TYT_BG);
		x = (drawIcon(x, 2, ICON_MONITOR) + 4);
	}

	// Lock: the keypad is locked (Keypad Lock, Auto Lock)
	if (keypadLocked && ((x + 7) <= xRight))
	{
		ink(TYT_TEXT, TYT_BG);
		x = (drawIcon(x, 2, ICON_LOCK) + 4);
	}

	// GPS: green with a fix, grey while the receiver is searching, nothing when it is off
	if ((SETTINGS_GPS_MODE_GET(nonVolatileSettings) > GPS_MODE_OFF) && ((x + 11) <= xRight))
	{
		ink(((gpsData.Status & GPS_STATUS_HAS_FIX) ? TYT_GREEN : TYT_NOISE), TYT_BG);
		x = (drawIcon(x, 1, ICON_GPS) + 4);
	}

	// The talkgroup is only shown when it is not the one of the channel (manual override)
	if (data->tgOverridden && (data->isTransmitting == false) && (data->contactText != NULL) && (data->contactText[0] != 0))
	{
		int maxLen = (((xRight - x) - 8) / CHAR_WIDTH);

		if (maxLen > 8)
		{
			maxLen = 8;
		}

		if (maxLen >= 2)
		{
			snprintf(buffer, (maxLen + 1), "%s", data->contactText);
			ink(TYT_AMBER, TYT_BG);
			fillRound(x, 1, (int16_t)((strlen(buffer) * CHAR_WIDTH) + 8), 12, 3);
			ink(TYT_BG, TYT_BG);
			displayPrintCore((x + 4), STATUS_TEXT_Y, buffer, FONT_SIZE_1_BOLD, TEXT_ALIGN_LEFT, false);
			x += ((strlen(buffer) * CHAR_WIDTH) + 8 + 4);
		}
	}

	// The status letters (R: reverse repeater, T: talkaround...), in the room which is left
	if ((data->statusFlags != NULL) && (data->statusFlags[0] != 0) && (xRight >= (x + CHAR_WIDTH)))
	{
		int maxLen = ((xRight - x) / CHAR_WIDTH);

		if (maxLen > STATUS_FLAGS_MAX_LEN)
		{
			maxLen = STATUS_FLAGS_MAX_LEN;
		}

		snprintf(buffer, (maxLen + 1), "%s", data->statusFlags);
		ink(TYT_AMBER, TYT_BG);
		displayPrintCore(x, STATUS_TEXT_Y, buffer, FONT_SIZE_1_BOLD, TEXT_ALIGN_LEFT, false);
	}
}

// Prints one character of the biggest font at 3/4 of its size.
// It is drawn at full size in the screen buffer, then reduced in place (3 pixels out of 4, the 4th one being merged with the
// previous one to keep the thin strokes), which needs a free area of 16x32 pixels at (x, y).
static void printReducedChar(int16_t x, int16_t y, char c)
{
	uint16_t fgColour, bgColour;
	uint16_t *origin = (displayGetScreenBuffer() + (y * DISPLAY_SIZE_X) + x);
	char text[2] = { c, 0 };

	if ((x < 0) || ((x + CHAR_WIDTH_BIG) > DISPLAY_SIZE_X) || (y < 0) || ((y + FONT_SIZE_4_HEIGHT) > DISPLAY_SIZE_Y))
	{
		return;
	}

	displayGetForegroundAndBackgroundColours(&fgColour, &bgColour);

	displayFillRect(x, y, CHAR_WIDTH_BIG, FONT_SIZE_4_HEIGHT, true);
	displayPrintCore(x, y, text, FONT_SIZE_4, TEXT_ALIGN_LEFT, false);

	// The source pixels are always after the destination ones: nothing is overwritten before being read
	for (int16_t dy = 0; dy < CALLSIGN_CHAR_HEIGHT; dy++)
	{
		int16_t sy = ((dy * 4) / 3);
		int16_t sy2 = (((dy % 3) == 2) ? (sy + 1) : sy);

		for (int16_t dx = 0; dx < CALLSIGN_CHAR_WIDTH; dx++)
		{
			int16_t sx = ((dx * 4) / 3);
			int16_t sx2 = (((dx % 3) == 2) ? (sx + 1) : sx);
			bool isSet = ((origin[(sy * DISPLAY_SIZE_X) + sx] == fgColour) || (origin[(sy * DISPLAY_SIZE_X) + sx2] == fgColour) ||
					(origin[(sy2 * DISPLAY_SIZE_X) + sx] == fgColour) || (origin[(sy2 * DISPLAY_SIZE_X) + sx2] == fgColour));

			origin[(dy * DISPLAY_SIZE_X) + dx] = (isSet ? fgColour : bgColour);
		}
	}

	// Remains of the full size character
	displayFillRect((x + CALLSIGN_CHAR_WIDTH), y, (CHAR_WIDTH_BIG - CALLSIGN_CHAR_WIDTH), FONT_SIZE_4_HEIGHT, true);
	displayFillRect(x, (y + CALLSIGN_CHAR_HEIGHT), CALLSIGN_CHAR_WIDTH, (FONT_SIZE_4_HEIGHT - CALLSIGN_CHAR_HEIGHT), true);
}

static int16_t signalX(int16_t dBm)
{
	int32_t x = (((int32_t)(dBm - SIG_DBM_MIN) * SIG_W) / (SIG_DBM_MAX - SIG_DBM_MIN));

	return (int16_t)((x < 0) ? 0 : ((x > SIG_W) ? SIG_W : x));
}

// The signal bar of the bottom strip: a linear bar from S0 to S9+18dB, with a tick at every other S unit.
// The noise floor of the channel is measured while nothing is received (it follows the lowest level at once,
// and rises slowly): the bar is grey up to it, and green for what is above it.
// Also called by the periodic meter update, see uiUtilityDrawTelemetryRx().
void uiHomeScreenDrawSignal(int16_t rssidBm)
{
	// The noise floor is the average level of the channel while nothing is received (kept in 1/16 dB).
	// It follows that level quickly downwards and slowly upwards, and is held during a reception or a transmission.
	// (It used to be the lowest reading ever seen: one low reading, as there are after power on and when the receiver
	// comes back after a transmission, left everything over it shown as a signal for a long time.)
	static int32_t noiseFloorX16 = (-118 * 16);
	static uint32_t lastFrequency = 0;
	bool receiving = (currentRadioDevice->analogSignalReceived || currentRadioDevice->digitalSignalReceived || LedRead(LED_GREEN));
	bool valid = ((rssidBm > (SIG_DBM_MIN + 2)) && (trxTransmissionEnabled == false)); // readings under the scale are not measures
	int16_t noiseFloor;
	int16_t xNoise, xSignal;

	if (trxTransmissionEnabled == false)
	{
		if (trxGetFrequency() != lastFrequency)
		{
			lastFrequency = trxGetFrequency();

			if (valid && (receiving == false))
			{
				noiseFloorX16 = (rssidBm * 16); // another channel: start from what is heard on it
			}
		}
		else if (valid && (receiving == false))
		{
			int32_t delta = ((rssidBm * 16) - noiseFloorX16);

			noiseFloorX16 += ((delta < 0) ? (delta / 2) : (delta / 8));
		}
	}

	noiseFloor = (int16_t)(noiseFloorX16 / 16);

	xNoise = signalX(noiseFloor + SIG_NOISE_MARGIN); // the noise moves by a few dB: only what is clearly over it is shown as a signal
	xSignal = signalX(rssidBm);

	ink(TYT_BG, TYT_BG);
	displayFillRect(0, (SIG_Y - 1), DISPLAY_SIZE_X, (SIG_H + 6), false);

	ink(TYT_TRACK, TYT_BG);
	fillRound(SIG_X, SIG_Y, SIG_W, SIG_H, 2);

	if (xSignal > (xNoise + 2))
	{
		ink(TYT_GREEN, TYT_BG);
		fillRound(SIG_X, SIG_Y, xSignal, SIG_H, 2);
	}

	if (xNoise > 3)
	{
		ink(TYT_NOISE, TYT_BG);
		fillRound(SIG_X, SIG_Y, xNoise, SIG_H, 2);

		if (xSignal > (xNoise + 2))
		{
			displayFillRect((SIG_X + xNoise - 2), SIG_Y, 2, SIG_H, false); // a straight edge where the signal starts
		}
	}

	// Ticks: S1, S3, S5, S7, and a longer one at S9
	ink(TYT_DIM, TYT_BG);

	for (int16_t dBm = -121; dBm <= -73; dBm += 12)
	{
		displayFillRect((SIG_X + signalX(dBm)), (SIG_Y + SIG_H + 2), 1, ((dBm == -73) ? 3 : 2), false);
	}

	displayThemeResetToDefault();
}

// The Mic level of the transmit strip: a grey track, filled in green. barWidth is 0..DISPLAY_SIZE_X.
void uiHomeScreenDrawMicBar(int barWidth)
{
	const int16_t trackWidth = (DISPLAY_SIZE_X - 8);
	int16_t fill = (int16_t)((barWidth * trackWidth) / DISPLAY_SIZE_X);

	fill = ((fill < 0) ? 0 : ((fill > trackWidth) ? trackWidth : fill));

	ink(TYT_BG, TYT_BG);
	displayFillRect(0, HOME_Y_POS_MIC_BAR, DISPLAY_SIZE_X, HOME_MIC_BAR_HEIGHT, false);
	ink(TYT_GREY, TYT_BG);
	fillRound(4, HOME_Y_POS_MIC_BAR, trackWidth, HOME_MIC_BAR_HEIGHT, 1);

	if (fill > 1)
	{
		ink(TYT_GREEN, TYT_BG);
		fillRound(4, HOME_Y_POS_MIC_BAR, fill, HOME_MIC_BAR_HEIGHT, 1);
	}

	displayThemeResetToDefault();
}

void uiHomeScreenDrawStatusBar(const uiHomeScreenData_t *data)
{
	drawStatusBar(data);
	displayThemeResetToDefault();
}

// S6 1.3.21: the P1 cooldown bar along the card's bottom edge, 2 px, magenta. Its left
// end stays at the card's left edge, its right end moves left as the hold after a P1 call runs out (S6 1.3.23: full during the P1 call).
static int16_t cooldownDrawn = -1; // the length drawn (-1: none)

static int16_t cooldownLength(int16_t permille)
{
	const int32_t full = (CARD_W - ACCENT_W);

	if (permille < 0)
	{
		return -1;
	}

	return (int16_t)(((full * ((permille > 1000) ? 1000 : permille)) + 500) / 1000);
}

static void drawCooldown(int16_t length)
{
	const int16_t x0 = (CARD_X + ACCENT_W);

	for (int16_t yy = (CARD_H - COOLDOWN_H); yy < CARD_H; yy++)
	{
		// The first and last columns inside the card's rounded corner on this line (the rule of fillRound())
		int16_t dy = ((yy > (CARD_H - 1 - CARD_R)) ? (yy - (CARD_H - 1 - CARD_R)) : 0);
		int16_t inset = 0;

		while ((dy > 0) && (inset < CARD_R) && ((((CARD_R - inset) * (CARD_R - inset)) + (dy * dy)) > ((CARD_R * CARD_R) + 1)))
		{
			inset++;
		}

		int16_t right = (CARD_X + CARD_W - 1 - inset);
		int16_t start = ((x0 > (CARD_X + inset)) ? x0 : (CARD_X + inset));

		if (right < start)
		{
			continue;
		}

		ink(((length < 0) ? TYT_CARD : TYT_TRACK), TYT_BG);
		displayFillRect(start, (CARD_Y + yy), (right - start + 1), 1, false);

		if (length > 0)
		{
			int16_t end = (x0 + length - 1);

			end = ((end > right) ? right : end);
			if (end >= start)
			{
				ink(TYT_MAGENTA, TYT_BG);
				displayFillRect(start, (CARD_Y + yy), (end - start + 1), 1, false);
			}
		}
	}
}

bool uiHomeScreenUpdateCooldown(int16_t permille)
{
	int16_t length = cooldownLength(permille);

	if (length == cooldownDrawn)
	{
		return false;
	}

	cooldownDrawn = length;
	drawCooldown(length);
	displayThemeResetToDefault();
	displayRenderRows(((CARD_Y + CARD_H - COOLDOWN_H) / 8), (((CARD_Y + CARD_H - 1) / 8) + 1));

	return true;
}

void uiHomeScreenDrawSweepStrip(int16_t centreY, const char *centreText, const char *rightText)
{
	ink(TYT_TEXT, TYT_BG);
	displayPrintCore(0, centreY, centreText, FONT_SIZE_3, TEXT_ALIGN_CENTER, false);
	ink(TYT_GREEN, TYT_BG);
	displayPrintCore(4, (DISPLAY_SIZE_Y - 12), "SWEEP", FONT_SIZE_1_BOLD, TEXT_ALIGN_LEFT, false);
	ink(TYT_DIM, TYT_BG);
	printRight((DISPLAY_SIZE_X - 4), (DISPLAY_SIZE_Y - 12), rightText, FONT_SIZE_1, CHAR_WIDTH);
	displayThemeResetToDefault();
}

// S6 1.3.26: the card's right column, 4 characters of the small bold font wide, for the
// channel's options. It fills from the bottom up, as the top bar fills from the left: the power on the frequency line,
// SKIP above it. The name and the frequency are left aligned in the room left of it.
#define COLUMN_W      ((4 * CHAR_WIDTH) + 6)
#define COLUMN_X      (CARD_X + CARD_W - COLUMN_W)
#define LEFT_X        (CARD_X + ACCENT_W + 6)
#define LEFT_ROOM     (COLUMN_X - 4 - LEFT_X)
#define COLUMN_STEP   14
// S6 1.3.41: a 14-16 character channel name on two medium lines (16 px each), above the frequency line
#define NAME_LINE1_Y  (NAME_Y + 1)
#define NAME_LINE2_Y  (NAME_Y + 18)
#if ((NAME_LINE2_Y + 16) > FREQ_Y) || ((LEFT_X + (13 * CHAR_WIDTH_MEDIUM)) > (COLUMN_X - 4))
#error "the two name lines do not fit above the frequency, left of the column"
#endif

// The column's line, from topY down to the card's bottom margin
static void drawColumnLine(int16_t topY)
{
	ink(TYT_TRACK, TYT_CARD);
	displayFillRect(COLUMN_X, topY, 1, ((CARD_Y + CARD_H - 6) - topY), false);
}

// Item index (0: the bottom one) of the column, centred in it
static void drawColumnItem(int index, const char *text, uint32_t colour)
{
	int16_t width = (int16_t)(strlen(text) * CHAR_WIDTH);
	int16_t x = ((COLUMN_X + 1) + ((((CARD_X + CARD_W - 2) - (COLUMN_X + 1)) - width) / 2));

	ink(colour, TYT_CARD);
	displayPrintCore(x, ((FREQ_Y + 7) - (index * COLUMN_STEP)), text, FONT_SIZE_1_BOLD, TEXT_ALIGN_LEFT, false);
}

// Name (or the VFO's frequency) left aligned, in the biggest size which fits left of the column. The current colours
// are used. Returns the width of a character drawn (to place the VFO's cursor), its y in *drawnY.
static int16_t drawBigNameLeft(int16_t y, const char *name, int16_t *drawnY)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	int16_t len;

	snprintf(buffer, sizeof(buffer), "%s", name);
	len = (int16_t)strlen(buffer);

	while ((len > 0) && (buffer[len - 1] == ' '))
	{
		buffer[--len] = 0;
	}

	if ((len * CHAR_WIDTH_BIG) <= LEFT_ROOM)
	{
		displayPrintCore(LEFT_X, y, buffer, FONT_SIZE_4, TEXT_ALIGN_LEFT, false);
		*drawnY = y;
		return CHAR_WIDTH_BIG;
	}

	if ((len * CALLSIGN_CHAR_WIDTH) <= LEFT_ROOM)
	{
		for (int16_t i = 0; i < len; i++)
		{
			if (buffer[i] != ' ')
			{
				printReducedChar((LEFT_X + (i * CALLSIGN_CHAR_WIDTH)), (y + 4), buffer[i]);
			}
		}
		*drawnY = (y + 4);
		return CALLSIGN_CHAR_WIDTH;
	}

	// S6 1.3.41: never cut. 10-13 characters one medium line; 14-16
	// two medium lines (s6NameLines: at the last space that fits, else at 13), at NAME_LINE1_Y and NAME_LINE2_Y, both
	// above the frequency line (FREQ_Y). The VFO's frequency (9 characters at most) never gets here with two lines.
	{
		char line1[SCREEN_LINE_BUFFER_SIZE];
		char line2[SCREEN_LINE_BUFFER_SIZE];

		if (s6NameLines(buffer, line1, line2, sizeof(line1)) == 2)
		{
			displayPrintCore(LEFT_X, NAME_LINE1_Y, line1, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
			displayPrintCore(LEFT_X, NAME_LINE2_Y, line2, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
			*drawnY = NAME_LINE1_Y;
			return CHAR_WIDTH_MEDIUM;
		}
		displayPrintCore(LEFT_X, (y + 8), line1, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
	}
	*drawnY = (y + 8);
	return CHAR_WIDTH_MEDIUM;
}

// The power of the channel (or the VFO), the bottom item of the column
static void drawColumnPower(const uiHomeScreenData_t *data)
{
	char buffer[16];

	// S6 1.3.34: the level's name in full, 4 characters at most (1.3.26 .. 1.3.33 cut the watt text to "%.2s%.2s":
	// 250 mW read "25mW"; check_card_power.py)
	snprintf(buffer, sizeof(buffer), "%s%s", ((data->telemetry.powerLevel != NULL) ? data->telemetry.powerLevel : ""),
			((data->telemetry.powerUnit != NULL) ? data->telemetry.powerUnit : ""));
	drawColumnItem(0, buffer, TYT_DIM);
}

// S6 1.3.42: the key icon's place on the card drawn last, and what it shows
static int16_t keyIconY = CARD_KEY_Y;
static bool keyIconPlaced = false;
static uint8_t keyIconShown = 0;

static void drawKeyIcon(uint8_t keyIcon)
{
	ink(TYT_CARD, TYT_CARD);
	displayFillRect(CARD_KEY_X, keyIconY, CARD_KEY_W, CARD_KEY_H, false);
	if (keyIcon == S6_KEY_ICON_KEY)
	{
		ink(TYT_TEXT, TYT_CARD);
		drawIcon(CARD_KEY_X, keyIconY, ICON_KEY);
	}
	else if (keyIcon == S6_KEY_ICON_CROSSED)
	{
		ink(TYT_RED, TYT_CARD);
		drawIcon(CARD_KEY_X, keyIconY, ICON_KEY_CROSSED);
	}
	keyIconShown = keyIcon;
}

bool uiHomeScreenRedrawKeyIcon(uint8_t keyIcon)
{
	if (keyIconPlaced == false)
	{
		return false;
	}
	drawKeyIcon(keyIcon);
	displayRenderRows((keyIconY / 8), ((keyIconY + CARD_KEY_H + 7) / 8));
	return true;
}

uint8_t uiHomeScreenDrawnKeyIcon(void)
{
	return keyIconShown;
}

void uiHomeScreenDraw(const uiHomeScreenData_t *data)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];

	ink(TYT_BG, TYT_BG);
	displayFillRect(0, 0, DISPLAY_SIZE_X, DISPLAY_SIZE_Y, false);

	drawStatusBar(data);

	// The card, with an edge in the colour of the mode on its left (S6 1.3.25: green while the VFO scans)
	ink((((data->isTransmitting == false) && data->isVFO &&
			((data->vfoState == HOME_VFO_SCAN) || (data->vfoState == HOME_VFO_SCAN_LIMITS) || (data->vfoState == HOME_VFO_TONE_SCAN))) ?
					TYT_GREEN : modeColour(data)), TYT_BG);
	fillRound(CARD_X, CARD_Y, CARD_W, CARD_H, CARD_R);
	ink(TYT_CARD, TYT_BG);
	fillRound((CARD_X + ACCENT_W), CARD_Y, (CARD_W - ACCENT_W), CARD_H, CARD_R);
	displayFillRect((CARD_X + ACCENT_W), CARD_Y, CARD_R, CARD_H, false);

	cooldownDrawn = cooldownLength(data->scanCooldownPermille);
	drawCooldown(cooldownDrawn);

	if (data->isReceivingCall && (data->isTransmitting == false))
	{
		// The caller takes the place of the channel
		ink(TYT_GREEN, TYT_CARD);
		displayPrintCore((CARD_X + ACCENT_W + 6), (CARD_Y + 5), "CALL", FONT_SIZE_1_BOLD, TEXT_ALIGN_LEFT, false);

		if (data->callIsPrivate)
		{
			ink(TYT_AMBER, TYT_CARD);
			printRight((CARD_KEY_X - 4), (CARD_Y + 5), "PRIVATE", FONT_SIZE_1_BOLD, CHAR_WIDTH); // left of the key place
		}

		const char *who = ((data->callerCallsign != NULL) ? data->callerCallsign : "");
		bool idOnly = ((strncmp(who, "ID:", 3) == 0) || (who[0] == 0)); // not in the contacts: the firmware gives "ID:1234567"

		ink(TYT_TEXT, TYT_CARD);

		if (idOnly)
		{
			snprintf(buffer, sizeof(buffer), "%u", (unsigned int)data->callerId);
			displayPrintCore(0, CALL_NAME_Y, buffer, FONT_SIZE_3, TEXT_ALIGN_CENTER, false);
		}
		else
		{
			// S6 1.3.67: one size. The spaces at the end are not drawn, so that the name is centred
			snprintf(buffer, sizeof(buffer), "%s", who);
			for (size_t len = strlen(buffer); (len > 0) && (buffer[len - 1] == ' '); len--)
			{
				buffer[len - 1] = 0;
			}
			displayPrintCore(0, CALL_NAME_Y, buffer, FONT_SIZE_3, TEXT_ALIGN_CENTER, false);

			snprintf(buffer, sizeof(buffer), "ID %u", (unsigned int)data->callerId);
			ink(TYT_DIM, TYT_CARD);
			displayPrintCore(0, CALL_ID_Y, buffer, FONT_SIZE_1_BOLD, TEXT_ALIGN_CENTER, false);
		}

		// S6 1.3.67: the caller's coordinates (or the state text), then the distance and bearing, in the card.
		// A call without a position (DMR): both empty.
		ink(TYT_TEXT, TYT_CARD);
		if (data->callLine1Text != NULL)
		{
			displayPrintCore(0, CALL_LINE1_Y, data->callLine1Text, FONT_SIZE_1_BOLD, TEXT_ALIGN_CENTER, false);
		}
		if (data->callLine2Text != NULL)
		{
			displayPrintCore(0, CALL_LINE2_Y, data->callLine2Text, FONT_SIZE_1_BOLD, TEXT_ALIGN_CENTER, false);
		}
	}
	else if (data->isVFO)
	{
		// S6 1.3.17, the VFO: "VFO" and Simplex / Duplex on the top line, the frequency large, the settings under it.
		// S6 1.3.25: its scan, scan limits, tone scan and TX frequency entry too (the classic drawing is gone).
		static const char *const VFO_LABELS[] = { "VFO", "SCAN", "SCAN LIMITS", "TONE SCAN", "TX FREQUENCY" };
		uint8_t state = ((data->vfoState <= HOME_VFO_TX_ENTRY) ? data->vfoState : HOME_VFO_NORMAL);
		uint32_t frequency = (data->isTransmitting ? data->txFrequency : data->rxFrequency);
		uint32_t modeInk = (data->isTransmitting ? TYT_RED :
				((state == HOME_VFO_NORMAL) ? modeColour(data) : ((state == HOME_VFO_TX_ENTRY) ? TYT_AMBER : TYT_GREEN)));

		ink(modeInk, TYT_CARD);
		displayPrintCore((CARD_X + ACCENT_W + 6), (CARD_Y + 4), VFO_LABELS[state], FONT_SIZE_1_BOLD, TEXT_ALIGN_LEFT, false);

		if (data->vfoDuplexText != NULL)
		{
			ink(TYT_DIM, TYT_CARD);
			printRight((CARD_X + CARD_W - 6), (CARD_Y + 4), data->vfoDuplexText, FONT_SIZE_1, CHAR_WIDTH);
		}

		if (state == HOME_VFO_SCAN_LIMITS)
		{
			// Two rows, LOW and HIGH (digits 0..5 and 6..11 of the entry), the amber bar under the next digit
			const int16_t labelX = (CARD_X + ACCENT_W + 8);
			const int16_t valueX = (CARD_X + ACCENT_W + 40);
			const char *rows[2] = { data->vfoLimitLow, data->vfoLimitHigh };
			const char *const labels[2] = { "LOW", "HIGH" };

			for (int r = 0; r < 2; r++)
			{
				int16_t rowY = (NAME_Y + 10 + (r * 22));

				ink(TYT_DIM, TYT_CARD);
				displayPrintCore(labelX, (rowY + 4), labels[r], FONT_SIZE_1_BOLD, TEXT_ALIGN_LEFT, false);
				ink(TYT_TEXT, TYT_CARD);
				displayPrintCore(valueX, rowY, ((rows[r] != NULL) ? rows[r] : ""), FONT_SIZE_3, TEXT_ALIGN_LEFT, false);

				if ((data->vfoCursor >= (r * 6)) && (data->vfoCursor < ((r + 1) * 6)))
				{
					int16_t pos = (data->vfoCursor - (r * 6));

					pos += ((pos > 2) ? 1 : 0); // the dot
					ink(TYT_AMBER, TYT_CARD);
					displayFillRect((valueX + (pos * CHAR_WIDTH_MEDIUM) + 1), (rowY + 16), (CHAR_WIDTH_MEDIUM - 2), 2, false);
				}
			}
			buffer[0] = 0;
		}
		else if (data->vfoEntryText != NULL)
		{
			snprintf(buffer, sizeof(buffer), "%s", data->vfoEntryText);
		}
		else if ((frequency % 10U) != 0U) // a 6.25 kHz step needs the fifth decimal
		{
			snprintf(buffer, sizeof(buffer), "%u.%05u", (unsigned int)(frequency / 100000U), (unsigned int)(frequency % 100000U));
		}
		else
		{
			snprintf(buffer, sizeof(buffer), "%u.%04u", (unsigned int)(frequency / 100000U), (unsigned int)((frequency % 100000U) / 10U));
		}

		if (state != HOME_VFO_SCAN_LIMITS)
		{
			int16_t drawnY;
			int16_t charW;

			ink((data->isTransmitting ? TYT_RED : TYT_TEXT), TYT_CARD);
			charW = drawBigNameLeft((NAME_Y + 3), buffer, &drawnY); // S6 1.3.26: left aligned, the column on the right

			// S6 1.3.25: the amber bar under the next digit to type (1.3.26: in the size the digits were drawn in)
			if ((data->vfoEntryText != NULL) && (data->vfoCursor >= 0))
			{
				int16_t len = (int16_t)strlen(buffer);
				int16_t pos = (data->vfoCursor + ((data->vfoCursor > 2) ? 1 : 0)); // the dot
				int16_t charH = ((charW == CHAR_WIDTH_BIG) ? FONT_SIZE_4_HEIGHT : ((charW == CALLSIGN_CHAR_WIDTH) ? CALLSIGN_CHAR_HEIGHT : 16));

				if (pos < len)
				{
					ink(TYT_AMBER, TYT_CARD);
					displayFillRect((LEFT_X + (pos * charW) + 1), (drawnY + charH), (charW - 2), 2, false);
				}
			}
		}

		// S6 1.3.26: left aligned; the small font when the medium one does not fit left of the column
		if (data->vfoDetailText != NULL)
		{
			ink(((state == HOME_VFO_TONE_SCAN) ? TYT_AMBER : TYT_DIM), TYT_CARD);
			if (((int16_t)strlen(data->vfoDetailText) * CHAR_WIDTH_MEDIUM) <= LEFT_ROOM)
			{
				displayPrintCore(LEFT_X, (FREQ_Y + 1), data->vfoDetailText, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
			}
			else
			{
				char detail[(LEFT_ROOM / CHAR_WIDTH) + 1];

				snprintf(detail, sizeof(detail), "%s", data->vfoDetailText);
				displayPrintCore(LEFT_X, (FREQ_Y + 6), detail, FONT_SIZE_1_BOLD, TEXT_ALIGN_LEFT, false);
			}
		}

		// The column, under the top line (which keeps the card's width): the VFO's power
		drawColumnLine(CARD_Y + 16);
		drawColumnPower(data);
	}
	else
	{
		uint32_t frequency = (data->isTransmitting ? data->txFrequency : data->rxFrequency);
		int16_t x;

		int16_t drawnY;

		// S6 1.3.26: the name left aligned, the channel's options in the column on the right
		ink(TYT_TEXT, TYT_CARD);
		drawBigNameLeft(NAME_Y, ((data->channelName != NULL) ? data->channelName : ""), &drawnY);

		snprintf(buffer, sizeof(buffer), "%u.%04u", (unsigned int)(frequency / 100000U), (unsigned int)((frequency % 100000U) / 10U));
		x = LEFT_X;
		ink((data->isTransmitting ? TYT_RED : TYT_DIM), TYT_CARD);
		displayPrintCore(x, FREQ_Y, buffer, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
		ink(TYT_DIM, TYT_CARD);
		displayPrintCore((x + (int16_t)(strlen(buffer) * CHAR_WIDTH_MEDIUM) + 3), (FREQ_Y + 7), "MHz", FONT_SIZE_1, TEXT_ALIGN_LEFT, false);

		drawColumnLine(CARD_Y + 6);
		drawColumnPower(data);
		if (data->scanSkipped)
		{
			drawColumnItem(1, "SKIP", TYT_AMBER);
		}
	}

	// S6 1.3.42: the key icon, top right of the card (the VFO card: under the column line)
	keyIconY = (((data->isReceivingCall && (data->isTransmitting == false)) || (data->isVFO == false)) ? CARD_KEY_Y : VFO_KEY_Y);
	keyIconPlaced = true;
	drawKeyIcon(data->keyIcon);

	// Bottom strip
	if (data->isTransmitting)
	{
		// The Mic level bar is drawn at HOME_Y_POS_MIC_BAR by the periodic update
		if (data->totTotalSecs > 0)
		{
			uint16_t remaining = ((data->txTimeSecs > data->totTotalSecs) ? data->totTotalSecs : data->txTimeSecs);
			int16_t width = (int16_t)(((int32_t)remaining * (DISPLAY_SIZE_X - 8)) / data->totTotalSecs);

			ink(TYT_GREY, TYT_BG);
			displayFillRect(4, (STRIP_Y + 1), (DISPLAY_SIZE_X - 8), 2, false);

			if (width > 0)
			{
				ink(((remaining <= TOT_WARNING_SECS) ? TYT_RED : TYT_AMBER), TYT_BG);
				displayFillRect(4, (STRIP_Y + 1), width, 2, false);
			}
		}

		snprintf(buffer, sizeof(buffer), "%u:%02u", (data->txTimeSecs / 60U), (data->txTimeSecs % 60U));
		ink(TYT_TEXT, TYT_BG);
		displayPrintCore(4, 108, buffer, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);

		uiHomeScreenDrawMicBar(0);
	}
	else
	{
		// Zone "Test 2/2": the name, then the position of the channel in it. S6 1.3.67: during a call too (the
		// location lines are in the card), so that the signal bar is drawn in its place by every full drawing
		const char *zone = ((data->zoneText != NULL) ? data->zoneText : "");
		const char *position = strrchr(zone, ' ');
		size_t nameLen = ((position != NULL) ? (size_t)(position - zone) : strlen(zone));

		if (nameLen > HOME_ZONE_MAX_LEN)
		{
			nameLen = HOME_ZONE_MAX_LEN;
		}

		snprintf(buffer, (nameLen + 1), "%s", zone);
		ink(TYT_TEXT, TYT_BG);

		if (nameLen <= 12)
		{
			displayPrintCore(4, (STRIP_Y + 2), buffer, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
		}
		else
		{
			displayPrintCore(4, (STRIP_Y + 7), buffer, FONT_SIZE_1_BOLD, TEXT_ALIGN_LEFT, false); // a long name, in the small font
		}

		if (data->stripRightText != NULL) // S6 1.3.17: the VFO's step
		{
			ink(TYT_DIM, TYT_BG);
			printRight((DISPLAY_SIZE_X - 4), (STRIP_Y + 7), data->stripRightText, FONT_SIZE_1, CHAR_WIDTH);
		}
		else if (position != NULL)
		{
			snprintf(buffer, sizeof(buffer), "CH %s", (position + 1));
			ink(TYT_DIM, TYT_BG);
			printRight((DISPLAY_SIZE_X - 4), (STRIP_Y + 7), buffer, FONT_SIZE_1, CHAR_WIDTH);
		}

		uiHomeScreenDrawSignal(s6ShownSignalDbm(data->receiverElsewhere, data->telemetry.rssidBm)); // S6 1.3.31
	}

	displayThemeResetToDefault();
}

#endif // HAS_TELEMETRY
