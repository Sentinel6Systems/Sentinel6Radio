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
#include "user_interface/uiTelemetry.h"
#include "user_interface/s6BrandPicture.h"
#include "functions/s6_cpinfo.h"

static void updateScreen(bool isFirstRun);
static void handleEvent(uiEvent_t *ev);
static void exitSplashScreen(void);

#if ! defined(PLATFORM_GD77S)
static bool validatePinCodeCallback(void);
static void pincodeAudioAlert(void);
#endif

static uint32_t initialEventTime;

// TYT project: the brand screen, for about 3 seconds at power-on and as "About" in the Menu. The Welcome Text of the
// codeplug follows it at power-on.
// S6 1.3.48 / 1.3.49: the ridge mark, "SENTINEL6" (orange 6) and "SYSTEMS" (a picture,
// s6BrandPicture.h, made from the approved s6-uv390-boot-screen-160x128.png), then the Codeplug Name,
// "Codeplug Rev <n>" and "Firmware <version> <type>" in the small font. Replaces the hexagon symbol.
// S6 1.3.51: the lines are "<Radio Name>  <Radio ID>",
// "<Codeplug Name>  R<rev>" and the firmware line.
#define TYT_BRAND_HOLD_MS    3000U
#define TYT_WELCOME_HOLD_MS  1500U
#if defined(PLATFORM_VARIANT_UV380_PLUS_10W)
#define TYT_BRAND_RADIO_TYPE "10W"
#else
#define TYT_BRAND_RADIO_TYPE "5W"
#endif
static bool tytBrandPhase = false;
#define TYT_BOOT_TONE_DELAY_MS 500U // the boot tone starts this long after the brand screen is shown
static bool tytBootTonePending = false;
static bool tytWelcomePhase = false;

static void tytBrandInk(uint32_t fg, uint32_t bg)
{
	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(fg), displayConvertRGB888ToNative(bg));
}

// The picture: runs of one colour (high nibble length - 1, low nibble colour), left to right, top to bottom; colour 0
// is the black background and is not drawn
static void tytBrandPictureDraw(void)
{
	int16_t x = 0;
	int16_t y = S6_BRAND_PIC_Y0;

	for (uint16_t i = 0; i < S6_BRAND_PIC_RUNS; i++)
	{
		uint8_t run = s6BrandPicRuns[i];
		int16_t len = (int16_t)((run >> 4) + 1);
		uint8_t colour = (run & 0x0F);

		if (colour != 0)
		{
			tytBrandInk(s6BrandPicColours[colour], 0x000000U);
			displayFillRect(x, y, len, 1, false);
		}

		x += len;
		if (x >= DISPLAY_SIZE_X)
		{
			x = 0;
			y++;
		}
	}
}

static void tytBrandScreenDraw(void)
{
	uint8_t block[S6_CPINFO_LEN];
	char line1[S6_CPINFO_LINE_MAX + 1];
	char line2[S6_CPINFO_LINE_MAX + 1];
	char radioName[17];
	char buf[SCREEN_LINE_BUFFER_SIZE + 8];
	bool present;

	tytBrandInk(0x000000U, 0x000000U);
	displayFillRect(0, 0, DISPLAY_SIZE_X, DISPLAY_SIZE_Y, false);

	tytBrandPictureDraw();

	// The three lines: their tops are the layout's text baselines (y 90, 103, 116) less 7, so the baselines match
	memset(block, 0, sizeof(block));
	present = codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_CODEPLUG_INFO, block, S6_CPINFO_LEN);
	codeplugGetRadioName(radioName); // the codeplug's Radio Name, 8 characters
	s6RadioIdLine(radioName, uiDataGlobal.userDMRId, line1); // the DMR ID the radio transmits (codeplug 0x00E8)
	s6CpInfoLine(block, present, line2);

	tytBrandInk(0xF4F7FBU, 0x000000U);
	displayPrintCentered(83, line1, FONT_SIZE_1);
	tytBrandInk(0x9FB2C8U, 0x000000U);
	displayPrintCentered(96, line2, FONT_SIZE_1);
	snprintf(buf, sizeof(buf), "Firmware %s %s", TYT_FIRMWARE_VERSION, TYT_BRAND_RADIO_TYPE);
	displayPrintCentered(109, buf, FONT_SIZE_1);
#if defined(SPDR_C2_TIMING)
	// Sentinel6 TEST-ONLY: every timing image says so at power-on, with its clock and whether it may transmit
#if defined(S6_CLK_72)
	displayPrintCentered(2, "TEST IMAGE 72MHz", FONT_SIZE_1);
#elif defined(S6_NO_TX)
	displayPrintCentered(2, "TEST IMAGE 144MHz - NO TX", FONT_SIZE_1);
#else
	displayPrintCentered(2, "TEST IMAGE 144MHz", FONT_SIZE_1);
#endif
#endif
#if defined(S6_RNG_DIAG)
	displayPrintCentered(2, "TEST IMAGE RNG - NO TX", FONT_SIZE_1); // S6 1.3.55: the random generator image
#endif
}


#if ! defined(PLATFORM_GD77S)
static bool pinHandled = false;
static int32_t pinCode;
#endif

// TYT project: "About" in the Menu: the brand screen, until a key is pressed
menuStatus_t menuAbout(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun || ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW)))
	{
		menuDataGlobal.numItems = 0;
		tytBrandScreenDraw();
		displayThemeResetToDefault();
		displayRender();
	}
	else if (ev->hasEvent && (KEYCHECK_SHORTUP(ev->keys, KEY_RED) || KEYCHECK_SHORTUP(ev->keys, KEY_GREEN)))
	{
		menuSystemPopPreviousMenu();
	}

	return MENU_STATUS_SUCCESS;
}

// TYT project: the boot tone (the melody of the codeplug, or the standard one). A melody of zero length is silence.
static void tytBootTonePlay(void)
{
	uint8_t melodyBuf[512];

	if (codeplugGetOpenGD77CustomData(CODEPLUG_CUSTOM_DATA_TYPE_BEEP, melodyBuf))
	{
		if ((melodyBuf[0] != 0) || (melodyBuf[1] != 0))
		{
			soundCreateSong(melodyBuf);
			soundSetMelody(melody_generic);
		}
	}
	else
	{
		soundSetMelody(MELODY_POWER_ON);
	}
}

menuStatus_t uiSplashScreen(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
#if ! defined(PLATFORM_GD77S)
		if (pinHandled)
		{
			pinHandled = false;
			keyboardReset();
		}
		else
		{
			int pinLength = codeplugGetPasswordPin(&pinCode);

			if (pinLength != 0)
			{
				snprintf(uiDataGlobal.MessageBox.message, MESSAGEBOX_MESSAGE_LEN_MAX, "%s", currentLanguage->pin_code);
				uiDataGlobal.MessageBox.type = MESSAGEBOX_TYPE_PIN_CODE;
				uiDataGlobal.MessageBox.pinLength = pinLength;
				uiDataGlobal.MessageBox.validatorCallback = validatePinCodeCallback;
				menuSystemPushNewMenu(UI_MESSAGE_BOX);

				(void)addTimerCallback(pincodeAudioAlert, 500, UI_MESSAGE_BOX, false); // Need to delay playing this for a while, because otherwise it may get played before the volume is turned up enough to hear it.
				return MENU_STATUS_SUCCESS;
			}
		}
#endif

		initialEventTime = ev->time;
		tytBrandPhase = true; // TYT project: the brand screen comes first
		tytWelcomePhase = false;

		tytBootTonePending = true; // TYT project: the boot tone starts TYT_BOOT_TONE_DELAY_MS later, see handleEvent()

		updateScreen(isFirstRun);
	}
	else
	{
		handleEvent(ev);
	}

	return MENU_STATUS_SUCCESS;
}

static void updateScreen(bool isFirstRun)
{
	char line1[(SCREEN_LINE_BUFFER_SIZE * 2) + 1];
	char line2[SCREEN_LINE_BUFFER_SIZE];
	uint8_t bootScreenType;
	bool customDataHasImage = false;

	codeplugGetBootScreenData(line1, line2, &bootScreenType);

	if (tytBrandPhase) // TYT project: the brand screen, before the Welcome Text
	{
		tytBrandScreenDraw();
		displayThemeResetToDefault();

		if (isFirstRun)
		{
			strcat(line1, line2);
			HRC6000SetTalkerAlias(line1);
		}

		displayRender();
		return;
	}

	displayThemeApply(THEME_ITEM_FG_SPLASHSCREEN, THEME_ITEM_BG_SPLASHSCREEN);

	if (bootScreenType == 0)
	{
#if defined (PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
		uint8_t *dataBuf = (uint8_t *)displayGetScreenBuffer();

		displayClearBuf();

		customDataHasImage = codeplugGetOpenGD77CustomData(CODEPLUG_CUSTOM_DATA_TYPE_IMAGE, dataBuf);
		if (customDataHasImage)
		{
			displayConvertGD77ImageData(dataBuf);
		}
#else
		customDataHasImage = codeplugGetOpenGD77CustomData(CODEPLUG_CUSTOM_DATA_TYPE_IMAGE, (uint8_t *)displayGetScreenBuffer());
#endif
	}

	if (!customDataHasImage)
	{
		displayClearBuf();

		// TYT project: only the two lines of boot text of the codeplug (set with the CPS), no firmware name
		displayPrintCentered(((DISPLAY_SIZE_Y / 2) - 22), line1, FONT_SIZE_3);
		displayPrintCentered(((DISPLAY_SIZE_Y / 2) + 6), line2, FONT_SIZE_3);
	}

	displayThemeResetToDefault();

	if (isFirstRun)
	{
		// Set Talker alias now, concatenate the two lines.
		strcat(line1, line2);
		HRC6000SetTalkerAlias(line1);
	}

	displayRender();
}

static void handleEvent(uiEvent_t *ev)
{
	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		updateScreen(false);
		return;
	}

	// TYT project: the boot tone, a moment after the brand screen
	if (tytBootTonePending && ((ev->time - initialEventTime) >= TYT_BOOT_TONE_DELAY_MS))
	{
		tytBootTonePending = false;
		tytBootTonePlay();
	}

	// TYT project: without a key or a button, the brand screen stays for its time, then the Welcome Text (if there is one) for its time
	if (ev->events == NO_EVENT)
	{
		if (tytBrandPhase)
		{
			char line1[(SCREEN_LINE_BUFFER_SIZE * 2) + 1];
			char line2[SCREEN_LINE_BUFFER_SIZE];
			uint8_t bootScreenType;
			bool hasText = false;

			if ((ev->time - initialEventTime) < TYT_BRAND_HOLD_MS)
			{
				return;
			}

			tytBrandPhase = false;
			codeplugGetBootScreenData(line1, line2, &bootScreenType);
			strcat(line1, line2);
			for (char *c = line1; *c != 0; c++)
			{
				if (*c != ' ')
				{
					hasText = true;
					break;
				}
			}

			if (hasText)
			{
				tytWelcomePhase = true;
				initialEventTime = ev->time;
				updateScreen(false);
				return;
			}
		}
		else if (tytWelcomePhase && ((ev->time - initialEventTime) < TYT_WELCOME_HOLD_MS))
		{
			return;
		}
	}


	// S6 1.3.47: no Prompt setting; as Prompt = Beep was (the tune plays, any key or button ends it)
	if ((melody_play == NULL) || (ev->events != NO_EVENT))
	{
#if ! defined(PLATFORM_MD9600)
		uint8_t filteredSK1Button = (ev->buttons & ~(BUTTON_SK1_SHORT_UP | BUTTON_SK1_LONG_DOWN | BUTTON_SK1_EXTRA_LONG_DOWN));

		// If Safe Pwr-On is enabled, ignore SK1 button events
		if ((melody_play != NULL) &&
				((ev->events == BUTTON_EVENT) && settingsIsOptionBitSet(BIT_SAFE_POWER_ON) &&
						(filteredSK1Button == BUTTON_SK1 || filteredSK1Button == 0)))
		{
			return;
		}
#endif
		// Any button or key event, stop the melody then leave
		if (melody_play != NULL)
		{
			soundStopMelody();
		}

		exitSplashScreen();
	}
}

static void exitSplashScreen(void)
{
	tytBootTonePending = false;
	menuSystemSetCurrentMenu(nonVolatileSettings.initialMenuNumber);
}

#if ! defined(PLATFORM_GD77S)
static bool validatePinCodeCallback(void)
{
	if (uiDataGlobal.MessageBox.keyPressed == KEY_GREEN)
	{
		if (freqEnterRead(0, uiDataGlobal.MessageBox.pinLength, false) == pinCode)
		{
			pinHandled = true;
			return true;
		}
	}
	else if (uiDataGlobal.MessageBox.keyPressed == KEY_RED)
	{
		freqEnterReset();
	}

	return false;
}

static void pincodeAudioAlert(void)
{
	soundSetMelody(MELODY_ACK_BEEP);
}

#endif
