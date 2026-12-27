/*
 * S6 1.3.62: the Last Heard screen (spec 6.8).
 * Main menu line 1.
 *
 * List: newest first, the name on the left, the age on the right ("12 s", "5 min", "3 h", "2 d"; empty when the age is
 * unknown); the last row "Clear List"; empty: "List empty". Up / Down move, Green opens, Red goes back.
 * Card (Green on a caller): "LAST HEARD", the name, "ID n", "Heard 5 min ago" (or "Heard: time unknown"), "On <channel>",
 * the caller's position in the Coordinate Format, the distance and bearing worked out live ("12.4 km  47°T NE"); each of
 * these two is "---" when it is not known (spec 11.5). Up / Down: the next / previous caller; Red: back to the list.
 * Clear List: "Clear List?" / "Hold Green" (Green held 2 s erases the list and its flash), Red cancels.
 * The screen is redrawn once a second, so the ages and the distance stay current.
 */
#include <string.h>
#include <stdio.h>
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "functions/s6_lastheard_radio.h"
#include "functions/s6_geo.h"
#include "functions/settings.h"
#include "functions/ticks.h"
#include "io/keyboard.h"

#define S6_LH_CLEAR_HOLD_MS  2000U
#define S6_LH_LINE_CHARS     16      // a menu line holds 16 characters of the medium font

typedef enum { LH_LIST = 0, LH_CARD, LH_CLEAR } lhMode_t;

static lhMode_t lhMode;
static int lhCard;              // the caller shown on the card (list index)
static uint32_t lhRedrawAt;
static bool lhHolding;
static bool lhArmed; // Green has been up since "Clear List?" opened
static uint32_t lhHoldStart;

static uint32_t lhRtcNow(void)
{
	return (uint32_t)uiDataGlobal.dateTimeSecs;
}

static void lhList(void)
{
	char row[SCREEN_LINE_BUFFER_SIZE];
	uint32_t now = ticksGetMillis();
	int n = s6LastHeard.count;

	menuDataGlobal.numItems = ((n > 0) ? (n + 1) : 1);
	if (menuDataGlobal.currentItemIndex >= menuDataGlobal.numItems)
	{
		menuDataGlobal.currentItemIndex = menuDataGlobal.numItems - 1;
	}
	displayClearBuf();
	menuDisplayTitle("Last Heard");
	for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
	{
		int mNum = menuGetMenuOffset(menuDataGlobal.numItems, i);

		if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
		{
			continue;
		}
		else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
		{
			break;
		}
		if (n == 0)
		{
			menuDisplayEntry(i, mNum, "List empty", 0, THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_COLOUR_NONE, THEME_ITEM_BG);
		}
		else if (mNum == n)
		{
			menuDisplayEntry(i, mNum, "Clear List", 0, THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_COLOUR_NONE, THEME_ITEM_BG);
		}
		else
		{
			char age[12] = "";
			uint32_t secs;
			int ageLen, nameMax;

			if (s6LhAge(&s6LastHeard, mNum, now, lhRtcNow(), &secs))
			{
				s6LhAgeText(secs, age, sizeof(age));
			}
			ageLen = (int)strlen(age);
			nameMax = (ageLen > 0) ? (S6_LH_LINE_CHARS - ageLen - 1) : S6_LH_LINE_CHARS;
			snprintf(row, sizeof(row), "%-*.*s%s%s", nameMax, nameMax, s6LastHeard.e[mNum].name, ((ageLen > 0) ? " " : ""), age);
			menuDisplayEntry(i, mNum, row, ((ageLen > 0) ? (nameMax + 1) : 0), THEME_ITEM_FG_MENU_ITEM,
					((ageLen > 0) ? THEME_ITEM_FG_OPTIONS_VALUE : THEME_ITEM_COLOUR_NONE), THEME_ITEM_BG);
		}
	}
	displayRender();
}

static void lhCardDraw(void)
{
	char t[S6_GEO_LINE_SIZE];
	const s6LhEntry_t *e;
	uint32_t secs;

	if ((lhCard < 0) || (lhCard >= s6LastHeard.count))
	{
		lhMode = LH_LIST;
		lhList();
		return;
	}
	e = &s6LastHeard.e[lhCard];
	displayClearBuf();
	menuDisplayTitle("LAST HEARD");
	displayThemeApply(THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_BG);
	displayPrintCentered(18, e->name, FONT_SIZE_3);
	snprintf(t, sizeof(t), "ID %u", (unsigned)e->id);
	displayPrintCentered(36, t, FONT_SIZE_3);
	if (s6LhAge(&s6LastHeard, lhCard, ticksGetMillis(), lhRtcNow(), &secs))
	{
		char age[12];

		s6LhAgeText(secs, age, sizeof(age));
		snprintf(t, sizeof(t), "Heard %s ago", age);
	}
	else
	{
		snprintf(t, sizeof(t), "Heard: time unknown");
	}
	displayPrintCentered(56, t, FONT_SIZE_1);
	if (e->chan[0] != 0)
	{
		snprintf(t, sizeof(t), "On %s", e->chan);
		displayPrintCentered(67, t, FONT_SIZE_1);
	}
	{
		bool hasPos = ((e->flags & S6_LH_F_POS) != 0);
		double lat = (double)e->lat / 10000000.0, lon = (double)e->lon / 10000000.0;
		char strip[S6_GEO_STRIP_SIZE];

		if (hasPos)
		{
			s6GeoFormatLine(s6CoordFormatFromByte(nonVolatileSettings.coordinateFormat), lat, lon, t);
		}
		displayPrintCentered(86, (hasPos ? t : "---"), FONT_SIZE_1_BOLD);
		displayPrintCentered(100, (s6LhRadioStrip(hasPos, lat, lon, strip) ? strip : "---"), FONT_SIZE_1_BOLD);
	}
	displayThemeResetToDefault();
	displayRender();
}

static void lhClearDraw(void)
{
	displayClearBuf();
	menuDisplayTitle("Last Heard");
	displayThemeApply(THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_BG);
	displayPrintCentered(44, "Clear List?", FONT_SIZE_3);
	displayPrintCentered(80, "Hold Green", FONT_SIZE_3);
	displayThemeResetToDefault();
	displayRender();
}

static void lhDraw(void)
{
	lhRedrawAt = ticksGetMillis();
	switch (lhMode)
	{
		case LH_CARD:
			lhCardDraw();
			break;
		case LH_CLEAR:
			lhClearDraw();
			break;
		default:
			lhList();
			break;
	}
}

static void lhClearTick(uiEvent_t *ev)
{
	if (ev->hasEvent && (ev->events & KEY_EVENT) && KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		lhHolding = false;
		lhMode = LH_LIST;
		lhDraw();
		return;
	}
	if (ev->hasEvent && (ev->keys.key != KEY_GREEN))
	{
		keyPressDoesNothing(ev); // S6 1.5.2
	}
	if (keyboardRead() != KEY_GREEN)
	{
		lhHolding = false; // let go before the end: nothing is erased
		lhArmed = true;
		return;
	}
	if (lhArmed == false)
	{
		return; // S6 1.5.2: Green still held from opening it: it must be let go first
	}
	if (lhHolding == false)
	{
		lhHolding = true;
		lhHoldStart = ticksGetMillis();
	}
	if ((uint32_t)(ticksGetMillis() - lhHoldStart) >= S6_LH_CLEAR_HOLD_MS)
	{
		lhHolding = false;
		s6LhRadioClear();
		menuDataGlobal.currentItemIndex = 0;
		lhMode = LH_LIST;
		lhDraw();
	}
}

menuStatus_t menuLastHeard(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		lhMode = LH_LIST;
		lhCard = 0;
		lhHolding = false;
		menuDataGlobal.currentItemIndex = 0;
		lhDraw();
		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}

	if (lhMode == LH_CLEAR)
	{
		lhClearTick(ev); // every pass: the hold does not wait for a key event
		return MENU_STATUS_SUCCESS;
	}

	if (ev->hasEvent && (ev->events & KEY_EVENT))
	{
		if (lhMode == LH_CARD)
		{
			if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
			{
				lhMode = LH_LIST;
			}
			else if (KEYCHECK_PRESS(ev->keys, KEY_DOWN) && (s6LastHeard.count > 0))
			{
				lhCard = (((lhCard + 1) < s6LastHeard.count) ? (lhCard + 1) : lhCard); // S6 1.5.2 (C2b): stops at both ends
				menuDataGlobal.currentItemIndex = lhCard;
			}
			else if (KEYCHECK_PRESS(ev->keys, KEY_UP) && (s6LastHeard.count > 0))
			{
				lhCard = ((lhCard > 0) ? (lhCard - 1) : 0);
				menuDataGlobal.currentItemIndex = lhCard;
			}
			else
			{
				menuKeyDoesNothing(ev); // S6 1.5.2
			}
			lhDraw();
			return MENU_STATUS_SUCCESS;
		}

		if (KEYCHECK_PRESS(ev->keys, KEY_DOWN))
		{
			menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, menuDataGlobal.numItems);
			lhDraw();
			return MENU_STATUS_LIST_TYPE;
		}
		else if (KEYCHECK_PRESS(ev->keys, KEY_UP))
		{
			menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, menuDataGlobal.numItems);
			lhDraw();
			return MENU_STATUS_LIST_TYPE;
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
		{
			if (s6LastHeard.count == 0)
			{
				return MENU_STATUS_ERROR; // "List empty": nothing to open
			}
			if (menuDataGlobal.currentItemIndex >= s6LastHeard.count)
			{
				lhMode = LH_CLEAR; // opened on Green's release: the hold starts with the next press
				lhHolding = false;
				lhArmed = false;
			}
			else
			{
				lhMode = LH_CARD;
				lhCard = menuDataGlobal.currentItemIndex;
			}
			lhDraw();
			return MENU_STATUS_SUCCESS;
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
		{
			menuSystemPopPreviousMenu();
			return MENU_STATUS_SUCCESS;
		}
		menuKeyDoesNothing(ev); // S6 1.5.2
	}

	if ((uint32_t)(ticksGetMillis() - lhRedrawAt) >= 1000U) // the ages and the distance, once a second
	{
		lhDraw();
	}
	return MENU_STATUS_SUCCESS;
}
