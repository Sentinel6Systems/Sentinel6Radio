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
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiUtilities.h"

enum LOCK_STATE { LOCK_NONE = 0x00, LOCK_KEYPAD = 0x01, LOCK_PTT = 0x02, LOCK_BOTH = 0x03 };

static void updateScreen(bool update);
static void handleEvent(uiEvent_t *ev);

static bool lockDisplayed = false;
static const uint32_t TIMEOUT_MS = 1000; // TYT project: "Unlocked" (was 500)
static const uint32_t TIMEOUT_LOCKED_MS = 4000; // TYT project: the locked message with how to unlock: long enough to read
static int lockState = LOCK_NONE;
bool lockscreenIsRearming = false;

// TYT project: unlocking with the key that has the Keypad Lock function (* or #) is a hold of its own:
// the key is held for TYT_UNLOCK_HOLD_MS while a bar fills on the locked message. A release before the end cancels.
#define TYT_UNLOCK_HOLD_MS  4000U
#define TYT_UNLOCK_BAR_X    20
#define TYT_UNLOCK_BAR_Y    112
#define TYT_UNLOCK_BAR_W    (DISPLAY_SIZE_X - (2 * TYT_UNLOCK_BAR_X))
#define TYT_UNLOCK_BAR_H    8
static uint32_t tytUnlockHoldStart = 0;      // 0: no hold in progress
static int16_t tytUnlockBarShown = -1;       // filled width on the screen, -1: no bar
static bool tytUnlockNeedsRelease = false;   // the press that locked is still down: it does not start an unlock
static bool tytUnlockLockedByPress = false;  // set by the press that locks, used up by the lock message it brings up

void uiLockScreenRequireRelease(void)
{
	tytUnlockLockedByPress = true;
	tytUnlockHoldStart = 0;
	tytUnlockBarShown = -1;
}

static void tytUnlockBarDraw(int16_t fill)
{
	if (fill == tytUnlockBarShown)
	{
		return;
	}

	displayThemeApply(THEME_ITEM_FG_WARNING_NOTIFICATION, THEME_ITEM_BG_NOTIFICATION);
	displayFillRect(TYT_UNLOCK_BAR_X, TYT_UNLOCK_BAR_Y, TYT_UNLOCK_BAR_W, TYT_UNLOCK_BAR_H, true); // clear

	if (fill >= 0)
	{
		displayDrawRect(TYT_UNLOCK_BAR_X, TYT_UNLOCK_BAR_Y, TYT_UNLOCK_BAR_W, TYT_UNLOCK_BAR_H, false);
		displayFillRect((TYT_UNLOCK_BAR_X + 2), (TYT_UNLOCK_BAR_Y + 2), fill, (TYT_UNLOCK_BAR_H - 4), false);
	}

	displayThemeResetToDefault();
	displayRender();
	tytUnlockBarShown = fill;
}

// Called on every tick of the locked message. True when the keypad was unlocked.
static bool tytUnlockHoldTick(uint32_t now, uint32_t *messageTimer)
{
	uint32_t unlockKey = ((tytButtonsGet(TYT_BTN_STAR_LONG) == TYT_FN_KEYPAD_LOCK) ? KEY_STAR :
			((tytButtonsGet(TYT_BTN_HASH_LONG) == TYT_FN_KEYPAD_LOCK) ? KEY_HASH : 0U));
	uint32_t key;

	if ((keypadLocked == false) || (unlockKey == 0U))
	{
		tytUnlockHoldStart = 0;
		return false;
	}

	key = keyboardRead();

	if (tytUnlockNeedsRelease)
	{
		if (key == unlockKey)
		{
			return false;
		}
		tytUnlockNeedsRelease = false;
	}

	if ((key == unlockKey) && ((buttonsRead() & (BUTTON_SK1 | BUTTON_SK2 | BUTTON_PTT)) == 0))
	{
		uint32_t elapsed;

		if (tytUnlockHoldStart == 0)
		{
			tytUnlockHoldStart = ((now == 0) ? 1 : now);
		}

		elapsed = (now - tytUnlockHoldStart);
		*messageTimer = now; // the message stays while the key is held

		if (elapsed >= TYT_UNLOCK_HOLD_MS)
		{
			tytUnlockHoldStart = 0;
			tytUnlockBarShown = -1;
			uiLockScreenUnlock();
			return true;
		}

		tytUnlockBarDraw((int16_t)((elapsed * (TYT_UNLOCK_BAR_W - 4)) / TYT_UNLOCK_HOLD_MS));
	}
	else if (tytUnlockHoldStart != 0)
	{
		tytUnlockHoldStart = 0;
		tytUnlockBarDraw(-1); // released too early: the bar goes
	}

	return false;
}

menuStatus_t menuLockScreen(uiEvent_t *ev, bool isFirstRun)
{
	static uint32_t m = 0;

	if (isFirstRun)
	{
		m = ticksGetMillis();
		tytUnlockHoldStart = 0;
		tytUnlockBarShown = -1;
		// Only the message that the locking press brought up waits for a release. Any later message comes from a new press
		// (the keyboard is reset when the message closes), also after an Auto Lock.
		tytUnlockNeedsRelease = tytUnlockLockedByPress;
		tytUnlockLockedByPress = false;

		updateScreen(lockDisplayed);
	}
	else
	{
		if (tytUnlockHoldTick(ev->time, &m)) // TYT project: the 4 second unlock hold
		{
			return MENU_STATUS_SUCCESS;
		}

		if ((lockDisplayed) && (tytUnlockHoldStart == 0) &&
				((ev->time - m) > ((keypadLocked || PTTLocked) ? TIMEOUT_LOCKED_MS : TIMEOUT_MS)))
		{
			lockDisplayed = false;
			keyboardReset();
			menuSystemPopPreviousMenu();
			return MENU_STATUS_SUCCESS;
		}

		if (ev->hasEvent)
		{
			m = ticksGetMillis(); // reset timer on each key button/event.

			handleEvent(ev);
		}
	}
	return MENU_STATUS_SUCCESS;
}

static void redrawScreen(bool update, bool state)
{

	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG_NOTIFICATION);

	if (update)
	{
		// Clear inner rect only
		displayFillRoundRect(5, 3, 118 + DISPLAY_H_EXTRA_PIXELS, DISPLAY_SIZE_Y - 8, 5, false);
	}
	else
	{
		// Clear whole screen
		displayClearBuf();
		displayDrawRoundRectWithDropShadow(4, 4, 120 + DISPLAY_H_EXTRA_PIXELS, DISPLAY_SIZE_Y - 6, 5, true);
	}

	displayThemeApply((state ? THEME_ITEM_FG_ERROR_NOTIFICATION : THEME_ITEM_FG_WARNING_NOTIFICATION), THEME_ITEM_BG_NOTIFICATION);

	if (state)
	{
		int bufferLen = strlen(currentLanguage->keypad) + 3 + strlen(currentLanguage->ptt) + 1;
		char buf[bufferLen];

		memset(buf, 0, bufferLen);

		if (keypadLocked)
		{
			strcat(buf, currentLanguage->keypad);
		}

		if (PTTLocked)
		{
			if (keypadLocked)
			{
				strcat(buf, " & ");
			}

			strcat(buf, currentLanguage->ptt);
		}
		buf[bufferLen - 1] = 0;

#if defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
		displayPrintCentered(16, buf, FONT_SIZE_3);
		displayPrintCentered(32, currentLanguage->locked, FONT_SIZE_3);
		// TYT project: the press that unlocks, by the button table; larger text
		displayPrintCentered(DISPLAY_SIZE_Y - 56, ((tytButtonsGet(TYT_BTN_STAR_LONG) == TYT_FN_KEYPAD_LOCK) ? "Hold *" :
				((tytButtonsGet(TYT_BTN_HASH_LONG) == TYT_FN_KEYPAD_LOCK) ? "Hold #" : "Side Button 2+*")), FONT_SIZE_3); // S6 1.3.47: "Hold * to unlock"; the bar shows how long
		displayPrintCentered(DISPLAY_SIZE_Y - 36, currentLanguage->to_unlock, FONT_SIZE_3);
#else
		displayPrintCentered(6, buf, FONT_SIZE_3);

  #if defined(PLATFORM_RD5R)
		displayPrintCentered(14, currentLanguage->locked, FONT_SIZE_3);
		displayPrintCentered(24, currentLanguage->press_sk2_plus_star, FONT_SIZE_1);
		displayPrintCentered(32, currentLanguage->to_unlock, FONT_SIZE_1);
  #else
		displayPrintCentered(22, currentLanguage->locked, FONT_SIZE_3);
		displayPrintCentered(40, currentLanguage->press_sk2_plus_star, FONT_SIZE_1);
		displayPrintCentered(48, currentLanguage->to_unlock, FONT_SIZE_1);
  #endif
#endif





	}
	else
	{
		displayPrintCentered((DISPLAY_SIZE_Y - FONT_SIZE_3_HEIGHT) / 2, currentLanguage->unlocked, FONT_SIZE_3);

	}

	displayThemeResetToDefault();
	displayRender();
	lockDisplayed = true;
}

static void updateScreen(bool updateOnly)
{
	bool keypadChanged = false;
	bool PTTChanged = false;

	if (keypadLocked)
	{
		if ((lockState & LOCK_KEYPAD) == 0)
		{
			keypadChanged = true;
			lockState |= LOCK_KEYPAD;
		}
	}
	else
	{
		if ((lockState & LOCK_KEYPAD))
		{
			keypadChanged = true;
			lockState &= ~LOCK_KEYPAD;
		}
	}

	if (PTTLocked)
	{
		if ((lockState & LOCK_PTT) == 0)
		{
			PTTChanged = true;
			lockState |= LOCK_PTT;
		}
	}
	else
	{
		if ((lockState & LOCK_PTT))
		{
			PTTChanged = true;
			lockState &= ~LOCK_PTT;
		}
	}

	if (updateOnly)
	{
		if (keypadChanged || PTTChanged)
		{
			redrawScreen(updateOnly, ((lockState & LOCK_KEYPAD) || (lockState & LOCK_PTT)));
		}
		else
		{
			if (lockDisplayed == false)
			{
				redrawScreen(updateOnly, false);
			}
		}
	}
	else
	{
		// Draw everything
		redrawScreen(false, keypadLocked || PTTLocked);
	}
}

static void handleEvent(uiEvent_t *ev)
{

	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		updateScreen(false);
		return;
	}

	if (KEYCHECK_DOWN(ev->keys, KEY_STAR) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		uiLockScreenUnlock();
	}
}

// S6 1.3.46: the channel knob is free while locked (BIT_KNOB_FREE_WHEN_LOCKED) and turned while the lock message is up:
// close the message so the turn goes to the home screen (not during an unlock hold)
void uiLockScreenDismissForKnob(void)
{
	if ((menuSystemGetCurrentMenuNumber() == UI_LOCK_SCREEN) && (tytUnlockHoldStart == 0))
	{
		lockDisplayed = false;
		menuSystemPopPreviousMenu();
	}
}

// TYT project: unlock the keypad and the PTT and show it (also used by the programmable buttons)
void uiLockScreenUnlock(void)
{

	keypadLocked = false;
	PTTLocked = false;
	lockDisplayed = false;
#if ! defined(PLATFORM_GD77S)
	ticksTimerStart(&autolockTimer, (nonVolatileSettings.autolockTimer * 30000U));
#endif
	lockscreenIsRearming = true;
	menuSystemPopAllAndDisplayRootMenu();
	lockscreenIsRearming = false;
	menuSystemPushNewMenu(UI_LOCK_SCREEN);
}

void menuLockScreenPop(void)
{
	lockDisplayed = false;

	if (menuSystemGetCurrentMenuNumber() == UI_LOCK_SCREEN)
	{
		menuSystemPopPreviousMenu();
	}
}
