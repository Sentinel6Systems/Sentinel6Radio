/*
 * menuAESKeys.c: the "Wipe Radio?" screen (Sentinel6 1.3.15).
 *
 * This file was the on-radio AES key menu. The radio no longer edits, clears, picks or lists
 * keys: they are set with the CPS only, and the radio uses them. What is left here is the wipe
 * screen. Its small state lives in CCM (.aes_ccmram), which is not zeroed at boot, so all of it
 * is initialised on isFirstRun before use.
 */

#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiUtilities.h"
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "crypto/dmr_aes.h"
#include "crypto/dmr_aes_hook.h"
#include <string.h>

#include "functions/s6_wipe.h"
#include "functions/ticks.h"
#include "io/keyboard.h"

// S6 1.3.15: this menu is the "Wipe Radio?" screen only. The list of the 12 key slots is gone: the
// radio shows nothing about keys, and never edited them since 1.3.5 (keys come from the CPS).
// It is opened from the Menu's "Wipe Radio" (S6 1.3.42: the one menu, "the Menu").
// The menu number (MENU_AES_KEYS) and this file's name are kept, so a QuickKey on the line still works.
#define WIPE_HOLD_MS  5000U

// Persistent across tick calls. In CCM (NOT auto-zeroed at boot) -> fully
// initialised on isFirstRun before anything reads it.
static struct
{
	bool     holding;     // Green is down
	bool     failed;      // S6 1.5.1: "Wipe Failed" is on the screen
	uint32_t holdStart;   // tick at which it went down
	int8_t   shownSecs;   // countdown value on the screen (0 = "Hold Green", -1 = not drawn)
	bool armed;          // Green has been up since the screen opened
} s_aes DMR_AES_CCM;

static void holdScreen(int secsLeft);
static void holdTick(uiEvent_t *ev);

menuStatus_t menuAESKeys(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		s_aes.holding = false;
		s_aes.failed = false;
		s_aes.holdStart = 0;
		s_aes.shownSecs = -1;
		s_aes.armed = false;

		menuDataGlobal.currentItemIndex = 0;
		menuDataGlobal.numItems = 1;

		// Opened on Green's release, so Green is up when the screen shows
		holdScreen(0);
		return MENU_STATUS_SUCCESS;
	}

	holdTick(ev); // runs every tick: the countdown does not wait for a key event
	return MENU_STATUS_SUCCESS;
}

// S6 1.3.8: one screen. Holding Green counts 5 to 1 and wipes. Letting go starts again from 5,
// Red leaves. secsLeft 0 = not holding.
static void holdScreen(int secsLeft)
{
	char buf[24];

	uint16_t fg, bg;

	displayClearBuf();
	// S6 1.3.29: the title in Wipe Radio's own colour (spec 2.3: RED), as its line in Radio Setup
	displayGetForegroundAndBackgroundColours(&fg, &bg);
	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(menuWipeColour()), bg);
	displayPrintCentered(16, "Wipe Radio?", FONT_SIZE_3);
	displaySetForegroundAndBackgroundColours(fg, bg);
	displayPrintCentered(44, "Erases all data", FONT_SIZE_3);
	displayPrintCentered(68, "Use CPS to Reload", FONT_SIZE_3);
	if (secsLeft > 0)
	{
		snprintf(buf, sizeof buf, "Hold Green: %d", secsLeft);
	}
	else
	{
		snprintf(buf, sizeof buf, "%s", "Hold Green"); // S6 1.3.49: no "5 sec", as the lock screen
	}
	displayPrintCentered(100, buf, FONT_SIZE_3);
	displayRender();
	s_aes.shownSecs = (int8_t)secsLeft;
}

static void holdTick(uiEvent_t *ev)
{
	if (s_aes.failed)
	{
		if (ev->hasEvent && (ev->events & KEY_EVENT) && (KEYCHECK_SHORTUP(ev->keys, KEY_RED) || KEYCHECK_SHORTUP(ev->keys, KEY_GREEN)))
		{
			s_aes.failed = false;
			menuSystemPopPreviousMenu();
		}
		else if (ev->hasEvent)
		{
			keyPressDoesNothing(ev); // S6 1.5.2
		}
		return;
	}

	bool greenDown = (keyboardRead() == KEY_GREEN); // Green alone; any other key with it does not count

	if (ev->hasEvent && (ev->events & KEY_EVENT) && KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		s_aes.holding = false; // cancelled: back to the menu it was opened from
		menuSystemPopPreviousMenu();
		return;
	}
	if (ev->hasEvent && (ev->keys.key != KEY_GREEN))
	{
		keyPressDoesNothing(ev); // S6 1.5.2
	}

	if (greenDown == false)
	{
		// Let go before the end: nothing is wiped, the countdown starts again from 5.
		s_aes.holding = false;
		s_aes.armed = true;
		if (s_aes.shownSecs != 0)
		{
			holdScreen(0);
		}
		return;
	}

	if (s_aes.armed == false)
	{
		return; // S6 1.5.2: Green still held from opening this screen: it must be let go first
	}

	if (s_aes.holding == false)
	{
		s_aes.holding = true;
		s_aes.holdStart = ticksGetMillis();
	}

	uint32_t held = (ticksGetMillis() - s_aes.holdStart);

	if (held >= WIPE_HOLD_MS)
	{
		displayClearBuf();
		displayPrintCentered(48, "Wiping", FONT_SIZE_3);
		displayRender();
		s6WipeRequest(); // writes the mark and restarts the radio; the wipe runs at power-on

		// Only reached if the mark could not be written: nothing was wiped. "Wipe Failed" stays until Red or Green is pressed
		s_aes.holding = false;
		s_aes.failed = true;
		displayClearBuf();
		displayPrintCentered(48, "Wipe Failed", FONT_SIZE_3);
		displayRender();
		soundSetMelodyAlways(MELODY_ERROR_BEEP);
		keyboardReset();
		return;
	}

	int secsLeft = (int)((WIPE_HOLD_MS - held + 999U) / 1000U);
	if (secsLeft != s_aes.shownSecs)
	{
		holdScreen(secsLeft);
	}
}
