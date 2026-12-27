/*
 * Copyright (C) 2021-2025 Roger Clark, VK3KYY / G4KYF
 *                         Colin Durbridge, G4EML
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

#include <hardware/HX8353E.h>
#if defined(SPDR_C2_TIMING)
#include "dmr_codec/spdr_c2_timing.h"
#endif
#include <stdbool.h>
#include <memory.h>
#include <malloc.h>
#include <stdio.h>

#include "functions/s6_wipe.h"
#include "functions/s6_lastheard_radio.h" // S6 1.3.62
#include "interfaces/adc.h"
#include "crypto/dmr_aes_hook.h"
#include "interfaces/batteryRAM.h"
#include "hardware/SPI_Flash.h"
#include "interfaces/adc.h"
#include "hardware/radioHardwareInterface.h"

#include "io/buttons.h"
#include "usb/usb_com.h"
#include "usb_device.h"
#include "functions/s6_ptt.h" // S6 1.3.21
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "functions/ticks.h"
#include "interfaces/batteryAndPowerManagement.h"
#include "interfaces/gps.h"
#include "interfaces/settingsStorage.h"
#include "interfaces/adc.h"
#include "functions/rxPowerSaving.h"
/* Unconditional: the header compiles to nothing without ENABLE_SPECTRUM apart from the
 * no-op SCANPROF_* macros, which the main loop uses whether or not the flag is set. */
#include "functions/spectrum.h"   /* spectrumTick(), SCANPROF_* profiler macros */
#include "functions/s6_talker_beep.h"
#include "functions/s6_spdr_rng.h"
#include "functions/s6_wmm_store.h" // S6 1.3.56: the magnetic model

#if defined(USING_EXTERNAL_DEBUGGER)
#include "SeggerRTT/RTT/SEGGER_RTT.h"
#endif

#define VOLUME_UPDATE_TIMEOUT      5U


volatile bool mainIsRunning = true;
static bool updateMessageOnScreen = false;
int8_t lastVolume = 0;
static bool volumeIsStillChanging = false;
static int8_t lastDisplayedVolume = 62;
bool isSuspended = false;
char globalFailureMessage[SCREEN_LINE_BUFFER_SIZE] = { 0 };
bool spiFlashInitHasFailed = false;

#if ! defined(PLATFORM_GD77S)
ticksTimer_t autolockTimer;
#endif


#if (__NVIC_PRIO_BITS != 3)
#error Files need to be manually after regernation using the STM32Cube configuration tool to support the non-genuine CPU

/*
 * To support the Non-genuine CPU in newer radios, the following changes must be made
 *
 * stm32f405xx.h line 49 needs to be changed to
 * #define __NVIC_PRIO_BITS          3U       // VK3KYY changed this to 3 to fix problem with clone CPU. Genuine STM32F4XX uses 4 Bits for the Priority Levels
 *
 * FreeRTOS
 *
 * FreeRTOSConfig.h
 *
 * line 132
 *
 *  #define configPRIO_BITS         3
 *
 *  port.c
 *
 *  line 346
 *
 * 	configASSERT( ( portMAX_PRIGROUP_BITS - ulMaxPRIGROUPValue ) >= configPRIO_BITS );
 *
 * Also     HAL_NVIC_SetPriority(PendSV_IRQn, 15, 0);  has to be changed to HAL_NVIC_SetPriority(PendSV_IRQn, 7, 0); in stm32f4xx_hal_msp.h
 *
 */

#endif

#if false
static void hexDump(uint8_t *ptr, int len)
{
	char buf[8];
	char msg[128];

	msg[0] = 0;
	for (int i = 0; i < len; i++)
	{
		if ((i != 0) && (i%16 == 0))
		{
			strcat(msg,"\n");
			CDC_Transmit_FS((uint8_t *)msg,strlen(msg));
			msg[0] = 0;
		}
		else
		{
			sprintf(buf,"%02x ",*ptr);
			strcat(msg,buf);
		}
		ptr++;
		osDelay(1);
	}
}
#endif


static void keyBeepHandler(uiEvent_t *ev, bool ptttoggleddown)
{
	if (settingsIsOptionBitSet(BIT_KEY_BEEP_OFF))
	{
		keyBeepSilentRelease = false;
		nextKeyBeepMelody = (int16_t *)MELODY_KEY_BEEP;
		return; // Phantom: key beep disabled
	}
	bool isScanning = (uiVFOModeIsScanning() || uiChannelModeIsScanning());

	// Do not send any beep while scanning, otherwise enabling the AMP will be handled as a valid signal detection.
	// S6 1.3.26: after a press which did nothing (its error beep is playing), no other beep until the key is released
	if (keyBeepSilentRelease)
	{
		if (((ev->keys.event & KEY_MOD_UP) == KEY_MOD_UP) || (ev->keys.key == 0))
		{
			keyBeepSilentRelease = false;
		}
		nextKeyBeepMelody = (int16_t *)MELODY_KEY_BEEP;
		return;
	}

	if (((ev->keys.event & (KEY_MOD_LONG | KEY_MOD_PRESS)) == (KEY_MOD_LONG | KEY_MOD_PRESS)) ||
			((ev->keys.event & KEY_MOD_UP) == KEY_MOD_UP))
	{

		if ((ptttoggleddown == false) && (isScanning == false))
		{
			soundSetMelody(nextKeyBeepMelody); // S6 1.3.47: no Prompt setting; always as Prompt = Beep was
			nextKeyBeepMelody = (int16_t *)MELODY_KEY_BEEP;// set back to the default beep
		}
		else
		{ 	// Reset the beep sound if we are scanning, otherwise the AudioAssist
			// beep will be played instead of the normal one.

			if (isScanning)
			{
				if (melody_play != NULL)
				{
					soundStopMelody();
				}
			}
			else
			{
				soundSetMelody(MELODY_KEY_BEEP);
			}
		}
	}
	else
	{
		if ((ev->keys.event & (KEY_MOD_LONG | KEY_MOD_DOWN)) == (KEY_MOD_LONG | KEY_MOD_DOWN))
		{
			if ((ptttoggleddown == false) && (isScanning == false))
			{
				if (nextKeyBeepMelody != MELODY_KEY_BEEP)
				{
					soundSetMelody(nextKeyBeepMelody);
					nextKeyBeepMelody = (int16_t *)MELODY_KEY_BEEP;
				}
				else
				{
					soundSetMelody(MELODY_KEY_LONG_BEEP);
				}
			}
		}
	}
}

static bool rxBeepsMustPlayMelody(uint8_t rxBitOption)
{
	return ((nonVolatileSettings.beepOptions & rxBitOption) && (settingsUsbMode != USB_MODE_HOTSPOT) &&
			((uiDataGlobal.Scan.active == false) || (uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state == SCAN_STATE_PAUSED))));
}

// S6 1.5.1: the End-of-TX tone and the timeout tone sound when the receiver is on again: a receive beep waits for their end
static bool rxBeepsMustWait(void)
{
	return ((melody_play == (volatile int16_t *)MELODY_DMR_TX_STOP_BEEP) || (melody_play == (volatile int16_t *)MELODY_TX_TIMEOUT_BEEP));
}

static void rxBeepsCarrierEndCallback(void)
{
	if (rxBeepsMustWait())
	{
		(void)addTimerCallback(rxBeepsCarrierEndCallback, 100, MENU_ANY, false);
		return;
	}
	soundSetMelody(MELODY_RX_BEEP_END_BEEP);
}

// S6 1.5.1: the lock screen never covers the TX screen, which handles PTT being let go
static void lockScreenShow(void)
{
	int menu = menuSystemGetCurrentMenuNumber();

	if ((menu != UI_LOCK_SCREEN) && (menu != UI_TX_SCREEN))
	{
		menuSystemPushNewMenu(UI_LOCK_SCREEN);
	}
}

// S6 1.5.1: a PTT press that the main loop refuses, or that only stopped a scan, is used up: held on, it sends nothing when
// another button changes; and PTT Latch does not keep it
static void pttPressDone(bool refused)
{
	s6PttSpend(&s6PttRekey);
	PTTToggledDown = false;
	if (refused)
	{
		s6PttDenyRefused(&s6PttDeny, ticksGetMillis());
	}
}

// S6 1.5.2 (spec 4.5): where PTT is silent on purpose: the brand screen, the PIN screen (a box over it) and power-off
static bool pttIsSilentHere(void)
{
	return ((menuSystemGetRootMenuNumber() == UI_SPLASH_SCREEN) || (menuSystemGetCurrentMenuNumber() == UI_SPLASH_SCREEN) ||
			(menuSystemGetCurrentMenuNumber() == UI_POWER_OFF));
}

// S6 1.5.2 (spec 4.3): the keys with a short function and no long one. The digits, * and # alone, Up and Down have their own
static bool heldKeyActsAsShort(const keyboardCode_t *keys, uint32_t buttons)
{
	int menu = menuSystemGetCurrentMenuNumber();
	bool sk1 = ((buttons & BUTTON_SK1) != 0);
	bool sk2 = ((buttons & BUTTON_SK2) != 0);

	if ((keys->event != (KEY_MOD_LONG | KEY_MOD_DOWN)) || (menu == UI_TX_SCREEN) || (menu == UI_LOCK_SCREEN) || (menu == UI_SPLASH_SCREEN))
	{
		return false;
	}

	switch (keys->key)
	{
		case KEY_GREEN:
			return true;
		case KEY_RED: // held: closes the menu; with Side Button 1 back to Day
			return ((menu == UI_MESSAGE_BOX) || (((menu == UI_CHANNEL_MODE) || (menu == UI_VFO_MODE)) && (sk1 == false)));
		case KEY_STAR:
		case KEY_HASH:
			return ((menu == UI_VFO_MODE) && sk2 && (sk1 == false)); // Analog / Digital, the quick list
		default: // Side Button 2 + digit held clears the Quick Key
			return false;
	}
}

// S6 1.5.2 (spec 4.3): this event belongs to a press that runs Backlight, or that may still become one. Such a press lights
// the screen in no other way
static bool lightPressIsOfBacklightButton(const keyboardCode_t *keys, int key_event, uint32_t buttons, int button_event)
{
	static bool last = false;

	if (menuSystemGetCurrentMenuNumber() == UI_POWER_OFF)
	{
		last = false;
	}
	else if ((key_event == EVENT_KEY_CHANGE) && (keys->key != 0))
	{
		if (((keys->key == KEY_STAR) || (keys->key == KEY_HASH)) && ((buttons & (BUTTON_SK1 | BUTTON_SK2)) == 0))
		{
			bool isLong = (tytButtonsGet((keys->key == KEY_STAR) ? TYT_BTN_STAR_LONG : TYT_BTN_HASH_LONG) == TYT_FN_BACKLIGHT);

			last = (isLong && ((keys->event & (KEY_MOD_UP | KEY_MOD_LONG)) != KEY_MOD_UP)); // let go early: another function
		}
		else
		{
			last = false;
		}
	}
	else if (button_event == EVENT_BUTTON_CHANGE)
	{
		if (((buttons & (BUTTON_SK1 | BUTTON_SK2)) == (BUTTON_SK1 | BUTTON_SK2)) ||
				((buttons & BUTTON_PTT) && ((buttons & (BUTTON_SK1 | BUTTON_SK2 | BUTTON_SK1_SHORT_UP | BUTTON_SK2_SHORT_UP)) == 0))) // PTT itself
		{
			last = false;
		}
		else if ((buttons & (BUTTON_SK1_SHORT_UP | BUTTON_SK2_SHORT_UP)) != 0)
		{
			last = (tytButtonsGet((buttons & BUTTON_SK1_SHORT_UP) ? TYT_BTN_SB1_SHORT : TYT_BTN_SB2_SHORT) == TYT_FN_BACKLIGHT);
		}
		else if ((buttons & (BUTTON_SK1 | BUTTON_SK2)) != 0)
		{
			bool isLong = (tytButtonsGet((buttons & BUTTON_SK1) ? TYT_BTN_SB1_LONG : TYT_BTN_SB2_LONG) == TYT_FN_BACKLIGHT);
			bool isShort = (tytButtonsGet((buttons & BUTTON_SK1) ? TYT_BTN_SB1_SHORT : TYT_BTN_SB2_SHORT) == TYT_FN_BACKLIGHT);
			bool held = ((buttons & (BUTTON_SK1_LONG_DOWN | BUTTON_SK2_LONG_DOWN | BUTTON_SK1_EXTRA_LONG_DOWN | BUTTON_SK2_EXTRA_LONG_DOWN)) != 0);

			last = (isLong || (isShort && (held == false)));
		}
		// else: let go after a long press: as that press was
	}

	return last;
}

// S6 1.5.2 (spec 4.3): this event is the press that runs Backlight: on every screen, with the
// keypad locked and while sending. Called once a loop. A side button counts when it is pressed alone; with a knob function on
// it, its Long Press runs at the release (as tytButtonsHandleSideButtons())
static bool backlightButtonActs(const keyboardCode_t *keys, int key_event, uint32_t buttons)
{
	static bool wasDown[2] = { false, false };
	static bool used[2] = { false, false };
	static bool longSeen[2] = { false, false };
	static bool pttWasDown = false;
	bool pttPressed = (((buttons & BUTTON_PTT) != 0) && (pttWasDown == false));
	bool both = ((buttons & (BUTTON_SK1 | BUTTON_SK2)) == (BUTTON_SK1 | BUTTON_SK2));
	bool acts = false;

	pttWasDown = ((buttons & BUTTON_PTT) != 0);

	for (int b = 0; b < 2; b++)
	{
		bool down = ((buttons & ((b == 0) ? BUTTON_SK1 : BUTTON_SK2)) != 0);
		bool isShort = (tytButtonsGet((b == 0) ? TYT_BTN_SB1_SHORT : TYT_BTN_SB2_SHORT) == TYT_FN_BACKLIGHT);
		bool isLong = (tytButtonsGet((b == 0) ? TYT_BTN_SB1_LONG : TYT_BTN_SB2_LONG) == TYT_FN_BACKLIGHT);
		bool hasKnob = (tytButtonsGet((b == 0) ? TYT_BTN_SB1_KNOB : TYT_BTN_SB2_KNOB) != TYT_KNOB_UNASSIGNED);

		if (down && (wasDown[b] == false))
		{
			used[b] = false;
			longSeen[b] = false;
		}

		if (down && ((keys->key != 0) || both || (pttPressed && wasDown[b])))
		{
			used[b] = true;
		}

		if ((buttons & ((b == 0) ? BUTTON_SK1_SHORT_UP : BUTTON_SK2_SHORT_UP)) != 0)
		{
			acts = (acts || (isShort && (used[b] == false) && (longSeen[b] == false)));
			used[b] = true;
		}
		else if (down && (longSeen[b] == false) && ((buttons & ((b == 0) ? BUTTON_SK1_LONG_DOWN : BUTTON_SK2_LONG_DOWN)) != 0))
		{
			longSeen[b] = true;
			acts = (acts || (isLong && (hasKnob == false) && (used[b] == false)));
		}
		else if ((down == false) && wasDown[b])
		{
			acts = (acts || (isLong && hasKnob && longSeen[b] && (used[b] == false)));
		}

		wasDown[b] = down;
	}

	if ((key_event == EVENT_KEY_CHANGE) && (keys->event == (KEY_MOD_LONG | KEY_MOD_DOWN)) && ((keys->key == KEY_STAR) || (keys->key == KEY_HASH)) &&
			((buttons & (BUTTON_SK1 | BUTTON_SK2)) == 0) && (tytButtonsGet((keys->key == KEY_STAR) ? TYT_BTN_STAR_LONG : TYT_BTN_HASH_LONG) == TYT_FN_BACKLIGHT))
	{
		acts = true;
	}

	return (acts && (menuSystemGetCurrentMenuNumber() != UI_POWER_OFF));
}

// While FM is sent Side Button 2 is the 1750 Hz tone, not Backlight
static uint32_t buttonsForBacklight(uint32_t buttons)
{
	return ((trxTransmissionEnabled && (trxGetMode() == RADIO_MODE_ANALOG)) ? (buttons & ~(BUTTON_SK2 | BUTTON_SK2_SHORT_UP | BUTTON_SK2_LONG_DOWN | BUTTON_SK2_EXTRA_LONG_DOWN)) : buttons);
}

static bool txInhibitShown = false; // "TX Inhibit" is up for the PTT press still held

static bool rxBeepsHandler(void)
{
	static bool talkerBegan = false;
	s6TalkerBeep_t talker = S6_TALKER_NONE;

	if (rxBeepsMustWait())
	{
		return false;
	}

	if ((uiDataGlobal.rxBeepState & RX_BEEP_CARRIER_HAS_STARTED_EXEC) == 0) // the carrier's beep comes first
	{
		talker = s6TalkerBeepNow(&talkerBegan, ((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_STARTED_EXEC) != 0),
				((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_ENDED_EXEC) != 0), ((uiDataGlobal.rxBeepState & RX_BEEP_CARRIER_HAS_ENDED) != 0),
				((trxGetMode() != RADIO_MODE_DIGITAL) || HRC6000CallIsHeard()));
	}

	if (uiDataGlobal.rxBeepState & RX_BEEP_CARRIER_HAS_STARTED_EXEC)
	{
		// Don't clear the RF start beep when scanning, it has to be played, so wait the scan has paused.
		if ((uiDataGlobal.Scan.active &&
				((uiDataGlobal.Scan.state == SCAN_STATE_SCANNING) || (uiDataGlobal.Scan.state == SCAN_STATE_SHORT_PAUSED))) == false)
		{
			uiDataGlobal.rxBeepState &= ~RX_BEEP_CARRIER_HAS_STARTED_EXEC;
		}

		if (rxBeepsMustPlayMelody(BEEP_RX_CARRIER))
		{
			// Cancel queued rx end beep, if any. In this case, there is no
			// need to play another start beep, as the previous one has already
			// been heard.
			if (cancelTimerCallback(rxBeepsCarrierEndCallback, MENU_ANY) == false)
			{
				soundSetMelody(MELODY_RX_BEEP_BEGIN_BEEP);
			}

			return true;
		}
	}
	else if (talker == S6_TALKER_WAIT)
	{
		// S6 1.5.1: a call that is not heard (yet): no beep. An end from the talker before is over.
		if ((uiDataGlobal.rxBeepState & (RX_BEEP_TALKER_HAS_ENDED | RX_BEEP_TALKER_HAS_ENDED_EXEC)) == RX_BEEP_TALKER_HAS_ENDED)
		{
			uiDataGlobal.rxBeepState &= ~RX_BEEP_TALKER_HAS_ENDED;
		}
	}
	else if (talker == S6_TALKER_BEGIN)
	{
		uiDataGlobal.rxBeepState &= ~(RX_BEEP_TALKER_HAS_STARTED_EXEC | RX_BEEP_TALKER_HAS_ENDED | RX_BEEP_TALKER_HAS_ENDED_EXEC);

		if ((nonVolatileSettings.beepOptions & BEEP_RX_TALKER_BEGIN) && rxBeepsMustPlayMelody(BEEP_RX_TALKER))
		{
			soundSetMelody(MELODY_RX_BEEP_CALLER_BEGIN_BEEP);

			return true;
		}
	}
	else if ((talker == S6_TALKER_END) || (talker == S6_TALKER_DROP))
	{
		// FM: Replace Carrier beeps with Talker beeps if Caller beep option is selected.
		if ((trxGetMode() == RADIO_MODE_ANALOG) && ((nonVolatileSettings.beepOptions & BEEP_RX_CARRIER) == 0) && (nonVolatileSettings.beepOptions & BEEP_RX_TALKER))
		{
			uiDataGlobal.rxBeepState = RX_BEEP_UNSET;
		}
		else
		{
			uiDataGlobal.rxBeepState &= ~(RX_BEEP_TALKER_HAS_ENDED_EXEC | RX_BEEP_TALKER_HAS_STARTED | RX_BEEP_TALKER_HAS_STARTED_EXEC | RX_BEEP_TALKER_IDENTIFIED);
		}

		if ((talker == S6_TALKER_END) && rxBeepsMustPlayMelody(BEEP_RX_TALKER))
		{
			soundSetMelody(MELODY_RX_BEEP_CALLER_END_BEEP);

			return true;
		}
	}
	else if (uiDataGlobal.rxBeepState & RX_BEEP_CARRIER_HAS_ENDED)
	{
		uiDataGlobal.rxBeepState = RX_BEEP_UNSET;

		if (rxBeepsMustPlayMelody(BEEP_RX_CARRIER))
		{
			// Delays end beep tone by 100ms, as it could played immediately after CALLER_END_BEEP on some conditions
			(void)addTimerCallback(rxBeepsCarrierEndCallback, 150, MENU_ANY, false);

			return true;
		}
	}

	return false;
}

static bool validateUpdateCallback(void)
{
	if (uiDataGlobal.MessageBox.keyPressed == KEY_GREEN)
	{
		updateMessageOnScreen = false;
		settingsSetOptionBit(BIT_SETTINGS_UPDATED, false);
		return true;
	}

	return false;
}

static void settingsUpdateAudioAlert(void)
{
	soundSetMelody(MELODY_ACK_BEEP);
}

static void updateVolumeGain(int menuScreen)
{
	HRC6000SetDmrRxGain(lastVolume);

#if defined(HAS_SOFT_VOLUME)
	displayLightTrigger(false); // S6 1.5.2 (spec 2.9): the volume knob lights the screen, with or without the bar

	if ((settingsIsOptionBitSet(BIT_VISUAL_VOLUME_HIDDEN) == false) &&
			(menuScreen != UI_SPLASH_SCREEN) && (menuScreen != UI_MESSAGE_BOX) && (menuScreen != UI_POWER_OFF))
	{
		lastDisplayedVolume = lastVolume;

		uiNotificationShow(NOTIFICATION_TYPE_VOLUME, NOTIFICATION_ID_VOLUME, 1000, NULL, true);
	}
#endif
}

void applicationMainTask(void)
{
	keyboardCode_t keys;
	int key_event = EVENT_KEY_NONE;
	//  int keyFunction = 0;
	uint32_t buttons = 0;
	int button_event = EVENT_BUTTON_NONE;
	uint32_t rotary = 0;
	int rotary_event = EVENT_ROTARY_NONE;
	int function_event = 0;
	bool keyOrButtonChanged = false;
	int16_t *quickkeyPushedMenuMelody = NULL;
	int keyFunction;
	bool wasRestoringDefaultsettings = false;
	bool hasSignal = false;
	bool pttNewPress = false;
	uiEvent_t ev = { .buttons = 0, .keys = NO_KEYCODE, .rotary = 0, .function = 0, .events = NO_EVENT, .hasEvent = false, .time = ticksGetMillis() };
	ticksTimer_t volumeControlTimer = { 0, 0 };
	bool powerOnToneSounded = false; // S6 1.5.2

	HAL_GPIO_WritePin(PWR_SW_GPIO_Port, PWR_SW_Pin, GPIO_PIN_SET);// keep the power on
	//batteryRAM_Init(); // Unused, save power

	adcStartDMA();

	//osDelay(500);
	//USB_DEBUG_printf("FW started\n");

#if defined(PLATFORM_RT84_DM1701)
	/* DM-1701
	 * 		displayLCD_Type:
	 * 			- 0: "Normal" mode
	 * 			- 1: 180° rotation
	 * 			- 2: Vertically flipped
	 * 			- 3: "Normal" mode (BGR)
	 */
	displayLCD_Type = SPI_Flash_readSingleSecurityRegister(0x301D);
	displayLCD_Type &= 0x03;

	if (displayLCD_Type == 2) // Normal 3 + RGB
	{
		displayLCD_Type = (3 | DIPLAYLCD_TYPE_RGB);
	}
#elif defined(PLATFORM_MDUV380)
	/* MD-UV380
	 * 		displayLCD_Type
	 * 			- 0: 180° rotation
	 * 			- 1: "Normal" mode
	 * 			- 2: Horizontally flipped
	 * 			- 3: 180° rotation
	 */
	displayLCD_Type = SPI_Flash_readSingleSecurityRegister(0x301D);
	displayLCD_Type &= 0x03;
	displayLCD_Type |= DIPLAYLCD_TYPE_RGB;

	/* MD-UV390 Plus 10W: byte at 0x301C == 0xF4
	 */
	//bool IsMDUV390_Plus_10W = (SPI_Flash_readSingleSecurityRegister(0x301C) == 0xF4);
#else // MD-2017 (ATM unknown)
	displayLCD_Type = (3 | DIPLAYLCD_TYPE_RGB);
#endif

	spiFlashInitHasFailed = !SPI_Flash_init();
	if (spiFlashInitHasFailed)
	{
		if (spiFlashInitHasFailed)
		{
			nonVolatileSettings.batteryCalibration = (0x05) + (0x07 << 4); // needed to get a correct default voltage reading
		}

		displayInit(settingsIsOptionBitSet(BIT_INVERSE_VIDEO), false);
		gpioInitDisplay();

		// Theme has't been read, init to default values
		themeInitToDefaultValues(DAY, false);

		// Since the settings weren't read from the Flash, set backlight percentage
		nonVolatileSettings.displayBacklightPercentage[DAY] = 100;
		displayEnableBacklight(true, -1);
		gpioSetDisplayBacklightIntensityPercentage(100);

		menuDataGlobal.controlData.stack[0] = MENU_EMPTY;
		menuDataGlobal.currentItemIndex = 0;

		snprintf(globalFailureMessage, SCREEN_LINE_BUFFER_SIZE, "%s", "FLASH MEM ERROR");
		showErrorMessage(globalFailureMessage);

		die(true, false, false, false);
	}


#if defined(USING_EXTERNAL_DEBUGGER)
	SEGGER_RTT_ConfigUpBuffer(0, NULL, NULL, 0, SEGGER_RTT_MODE_NO_BLOCK_TRIM);
	SEGGER_RTT_printf(0,"Segger RTT initialised\n");
#endif

	// S6 1.3.5 "Wipe Radio": before any setting, codeplug or key is read. Does not come back
	// when a wipe was asked for or the radio is locked (NO CODEPLUG).
	s6WipeBootCheck();
	s6LhRadioInit(); // S6 1.3.62: Last Heard read back from its flash ring (after the Wipe check, which may erase it)

	buttonsInit();
	keyboardInit();

	buttonsCheckButtonsEvent(&buttons, &button_event, false);

	wasRestoringDefaultsettings = settingsLoadSettings(); // S6 1.5.2 (spec 4.6): no key at switch-on resets or erases anything

	displayInit(settingsIsOptionBitSet(BIT_INVERSE_VIDEO), true);
	gpioInitDisplay();

	radioPowerOn();

	uiDataGlobal.dmrDisabled = !codecIsAvailable();  // Check if DMR codec is available

	radioInit();

	calibrationInit();

	HRC6000Init();

	dmrAesInit(); // AES state lives in .ccmram which the startup does not init; zero it

#if defined(ENABLE_SPDR)
	s6SpdrRngInit(); // 1.3.55 (R55b): the hardware random generator started, its first word put aside
#endif

	if (spiFlashInitHasFailed == false)
	{
		s6WmmStoreLoad(); // 1.3.56: the magnetic model from its two SPI flash sectors, checked (none: bearings in T)
	}

	radioPostinit();

	HAL_ADC_Start_IT(&hadc1);

	HRC6000InitTask();

	batteryUpdate(); // S6 1.3.17: no Radio Infos screen, so no battery history to start

	soundInitBeepTask();

	lastHeardInitList();
	codeplugInitCaches();
	dmrIDCacheInit();

	// Need to take care if the user has already been fully notified about the settings update
	wasRestoringDefaultsettings = settingsIsOptionBitSet(BIT_SETTINGS_UPDATED);

	menuSystemInit(getRtcTime_custom());

#if defined(HAS_GPS)
	gpsInit();

#if defined(LOG_GPS_DATA)
	if (((buttons & BUTTON_SK1) == BUTTON_SK1) && (keyboardRead() == KEY_5))
	{
		uiNotificationShow(NOTIFICATION_TYPE_MESSAGE, NOTIFICATION_ID_MESSAGE, 1500, "NMEA Clearing", true);
		gpsLoggingClear();
		settingsSet(nonVolatileSettings.gpsLogMemOffset, 0U);
	}
#endif

	if (SETTINGS_GPS_MODE_GET(nonVolatileSettings) != GPS_MODE_OFF)
	{
		gpsOn();
#if defined(LOG_GPS_DATA)
		gpsLoggingStart();
#endif
	}

#endif

	ticksTimerStart(&apoTimer, ((nonVolatileSettings.apo * 30) * 60000U));
	ticksTimerStart(&autolockTimer, (nonVolatileSettings.autolockTimer * 30000U));

	displayLightTrigger(true); // Auto and Buttons: lit at switch-on, for the Light Time

	dmrAesLoadKeys();   // eager thread-context key load at boot: the HR-C6000 RX/TX ISRs must
	                    // never trigger the (blocking, mutex-less) SPI-flash key load themselves.


	/* Infinite loop */
	for(;;)
	{
		uint32_t startTime = ticksGetMillis();
		bool syntheticEvent = false; // used to not trigger the backlight on faked key/button events

		/* LOOP_PERIOD is the real iteration rate; LOOP_BODY is the same thing minus the
		 * pad below. The scan dwell counts iterations, not milliseconds, so if the body
		 * ever exceeds 1 ms the dwell silently stretches -- these two say whether it does. */
		SCANPROF_PERIOD(SCANPROF_LOOP_PERIOD);
		SCANPROF_START(tLoopBody);

		mainIsRunning = true;
		keyOrButtonChanged = false;

		tick_com_request();
		handleTimerCallbacks();
		batteryUpdate();

		keyboardCheckKeyEvent(&keys, &key_event); // Read keyboard state and event

		buttonsCheckButtonsEvent(&buttons, &button_event, (keys.key != 0)); // Read button state and event

#if defined(ENABLE_KEY_INJECTION)
		// DEV: replay a USB-injected key (CPS 0x96) as if physically pressed, but only
		// when no real key is active, so the remote keypad never fights the real one.
		if ((key_event == EVENT_KEY_NONE) && (keys.key == 0))
		{
			uint8_t injEvent;
			char injKey;
			uint32_t injButtons;
			if (usbKeyInjectTick(&injEvent, &injKey, &injButtons))
			{
				keys.event = injEvent;
				keys.key = injKey;
				key_event = EVENT_KEY_CHANGE;
				buttons |= injButtons;   // SK2 reported as held with this key only (flags bit2)
			}
		}
#endif

#if defined(ENABLE_SPECTRUM)
		// DEV: a sweep session parks the radio off its channel, so close it if the host
		// that opened it has stopped asking for sweeps.
		spectrumTick();
#endif

		{
			static bool pttWasDown = false;
			bool pttDown = ((buttons & BUTTON_PTT) != 0);

			pttNewPress = (pttDown && (pttWasDown == false));
			pttWasDown = pttDown;

			// S6 1.3.21: PTT pressed again while a DMR transmission was ending, and still held now that it has ended:
			// a new press (it goes through every check below)
			// S6 1.5.1: with PTT Latch a short press made meanwhile counts too (the latch holds it)
			if (s6PttRekeyTake(&s6PttRekey, (pttDown || PTTToggledDown)))
			{
				button_event = EVENT_BUTTON_CHANGE;
				if (pttDown)
				{
					PTTToggledDown = false; // the latch code below takes this press as a new one
					pttNewPress = true;
				}
			}

			// S6 1.3.21: a refused PTT: the channel busy tone while PTT is held (after a voice prompt or a melody under way)
			if ((melody_play == NULL) || s6PttDenyIsSounding(&s6PttDeny))
			{
				switch (s6PttDenyTick(&s6PttDeny, ticksGetMillis(), pttDown, (melody_play == NULL)))
				{
					case S6_PTT_TONE_START:
						soundSetMelody(MELODY_TX_DENY_HOLD);
						break;
					case S6_PTT_TONE_STOP:
						if (melody_play == (volatile int16_t *)MELODY_TX_DENY_HOLD)
						{
							soundStopMelody();
						}
						break;
					default:
						break;
				}
			}

			// S6 1.5.1: PTT still held after its transmission or refusal is over (a TOT): nothing is sent again until it is
			// let go, whatever other button changes meanwhile
			if (s6PttSpentTick(&s6PttRekey, pttDown))
			{
				buttons &= ~BUTTON_PTT; // the event stays: it is another button's (Monitor ends when its button is let go)
				if (txInhibitShown)
				{
					(void)txInhibitCheckAndWarn(true);
				}
			}
			else
			{
				txInhibitShown = false;
			}
		}

		// Clear PTT button event when TX Inhibit is turned on.
		if (settingsIsOptionBitSet(BIT_TX_INHIBIT) && (buttons & BUTTON_PTT))
		{
			if (buttons == BUTTON_PTT)
			{
				button_event = EVENT_BUTTON_NONE;
			}

			buttons &= ~BUTTON_PTT;

			// S6 1.5.2 (spec 4.5): silent, and without the text, on the brand, PIN and power-off screens
			bool refused = (pttIsSilentHere() == false);

			if (refused)
			{
				(void)txInhibitCheckAndWarn(false);
				txInhibitShown = true;
			}
			pttPressDone(refused); // S6 1.3.21
		}

		if (((key_event != EVENT_KEY_NONE) && (keys.key != 0)) || (button_event != EVENT_BUTTON_NONE) || (rotary_event != EVENT_ROTARY_NONE))
		{
			keyOrButtonChanged = true;
		}

		// Settings reset information screen
		if (wasRestoringDefaultsettings && (menuSystemGetRootMenuNumber() != UI_SPLASH_SCREEN))
		{
			wasRestoringDefaultsettings = false;
			updateMessageOnScreen = true;

			snprintf(uiDataGlobal.MessageBox.message, MESSAGEBOX_MESSAGE_LEN_MAX, "%s", "Settings\nUpdated");
			uiDataGlobal.MessageBox.type = MESSAGEBOX_TYPE_INFO;
			uiDataGlobal.MessageBox.decoration = MESSAGEBOX_DECORATION_FRAME;
			uiDataGlobal.MessageBox.buttons =
#if defined(PLATFORM_MD9600)
					MESSAGEBOX_BUTTONS_ENT;
#else
					MESSAGEBOX_BUTTONS_OK;
#endif
			uiDataGlobal.MessageBox.validatorCallback = validateUpdateCallback;
			menuSystemPushNewMenu(UI_MESSAGE_BOX);

			(void)addTimerCallback(settingsUpdateAudioAlert, 100, UI_MESSAGE_BOX, false);// Need to delay playing this for a while, because otherwise it may get played before the volume is turned up enough to hear it.
		}

		// If the settings update message is still on screen, don't permit to start xmitting.
		if (updateMessageOnScreen && (buttons & BUTTON_PTT))
		{
			button_event = EVENT_BUTTON_CHANGE;
			buttons &= ~BUTTON_PTT;
			pttPressDone(true); // S6 1.3.21
		}

		// S6 1.3.26: the antenna's down arrow follows the FM squelch: the top bar is drawn again when it opens or closes
		// (it was only drawn again at the next whole redraw, a transmission)
		{
			static bool fmWasReceiving = false;
			bool fmReceiving = ((trxTransmissionEnabled == false) && (trxGetMode() == RADIO_MODE_ANALOG) &&
					(currentRadioDevice->analogSignalReceived != 0));

			if (fmReceiving != fmWasReceiving)
			{
				fmWasReceiving = fmReceiving;
				if (uiUtilityHomeScreenIsActive())
				{
					headerRowIsDirty = true;
				}
			}
		}

		if (headerRowIsDirty)
		{
			int currentMenu = menuSystemGetCurrentMenuNumber();

			if ((currentMenu == UI_CHANNEL_MODE) || (currentMenu == UI_VFO_MODE))
			{
#if defined(PLATFORM_RD5R)
				displayFillRect(0, 0, DISPLAY_SIZE_X, 9, true);
#else
				displayFillRect(0, 0, DISPLAY_SIZE_X, 14, true); // 2 rows are two much (16 pixels), switched to FillRect.
#endif

				// S6 1.3.31: in channel mode, with the displayed channel's data (the scan's receiver may be elsewhere)
				if (currentMenu == UI_CHANNEL_MODE)
				{
					uiChannelModeHeaderDraw(false, ((buttons & BUTTON_SK1) == BUTTON_SK1));
				}
				else
				{
					uiUtilityRenderHeader(((buttons & BUTTON_SK1) == BUTTON_SK1));
				}

				if (uiNotificationIsVisible())
				{
					displayRender();
				}
				else
				{
					displayRenderRows(0, 2);
				}
			}

			headerRowIsDirty = false;
		}

		// S6 1.5.2: Backlight, before anything can take the press away: the lock, a menu, the TX screen, PTT Latch
		bool lightPress = ((syntheticEvent == false) && lightPressIsOfBacklightButton(&keys, key_event, buttonsForBacklight(buttons), button_event));

		displayLightPress(lightPress);
		if (backlightButtonActs(&keys, key_event, buttonsForBacklight(buttons)))
		{
			displayLightToggle();
			if ((key_event == EVENT_KEY_CHANGE) && (keys.key != 0)) // * or # held: used up, the screen sees nothing of it
			{
				if (((buttons & BUTTON_PTT) == 0) && (PTTToggledDown == false) && (uiVFOModeIsScanning() == false) && (uiChannelModeIsScanning() == false))
				{
					soundSetMelody(MELODY_KEY_LONG_BEEP);
				}
				key_event = EVENT_KEY_NONE;
				keys.key = 0;
				keys.event = 0;
				keyboardReset();
			}
		}

		if (keypadLocked || PTTLocked)
		{
			if (keypadLocked && lightPress && ((buttons & BUTTON_PTT) == 0)) // PTT stays with the PTT lock below
			{
				key_event = EVENT_KEY_NONE; // no lock message, and nothing else runs
				keys.key = 0;
				keys.event = 0;
				button_event = EVENT_BUTTON_NONE;
			}
			else if (keypadLocked && ((buttons & BUTTON_PTT) == 0))
			{
				// TYT project: the press that has the Keypad Lock function unlocks
				if ((syntheticEvent == false) &&
						(((key_event == EVENT_KEY_CHANGE) && tytButtonsUnlockRequested(keys.key, keys.event, buttons)) ||
						((button_event == EVENT_BUTTON_CHANGE) && tytButtonsUnlockRequested(0, 0, buttons))))
				{
					uiLockScreenUnlock();
					key_event = EVENT_KEY_NONE;
					button_event = EVENT_BUTTON_NONE;
					keys.key = 0;
					keys.event = 0;
					buttons &= ~(BUTTON_SK1_SHORT_UP | BUTTON_SK1_LONG_DOWN | BUTTON_SK2_SHORT_UP | BUTTON_SK2_LONG_DOWN);
				}

				// S6 1.3.46: the channel knob locks with the keypad unless the CPS option leaves it
				// free; then a plain turn (no side button held: its knob function stays locked) passes through
				if ((key_event == EVENT_KEY_CHANGE) && (syntheticEvent == false) && settingsIsOptionBitSet(BIT_KNOB_FREE_WHEN_LOCKED) &&
						((keys.key == KEY_ROTARY_INCREMENT) || (keys.key == KEY_ROTARY_DECREMENT)) &&
						((buttons & (BUTTON_SK1 | BUTTON_SK2)) == 0) && (menuSystemGetCurrentMenuNumber() != UI_MESSAGE_BOX))
				{
					uiLockScreenDismissForKnob();
				}
				else
				if ((key_event == EVENT_KEY_CHANGE) && (syntheticEvent == false))
				{
					bool continueToFilterKeys = true;

					// A key is pressed, but a message box is currently displayed (probably a private call notification)
					if (menuSystemGetCurrentMenuNumber() == UI_MESSAGE_BOX)
					{
						// Clear any key but RED and GREEN
						if ((keys.key == KEY_RED) || (keys.key == KEY_GREEN))
						{
							continueToFilterKeys = false;
						}
					}

					if (continueToFilterKeys)
					{
						if (PTTToggledDown == false)
						{
							lockScreenShow();
						}

						key_event = EVENT_KEY_NONE;
					}

					if (settingsIsOptionBitSet(BIT_PTT_LATCH) && PTTToggledDown)
					{
						PTTToggledDown = false;
					}
				}

				// Lockout ORANGE AND BLUE (BLACK stay active regardless lock status, useful to trigger backlight)
				if ((button_event == EVENT_BUTTON_CHANGE) && ((buttons & BUTTON_ORANGE) || (buttons & BUTTON_SK2)))
				{
					if (PTTToggledDown == false)
					{
						lockScreenShow();
					}

					button_event = EVENT_BUTTON_NONE;

					if (settingsIsOptionBitSet(BIT_PTT_LATCH) && PTTToggledDown)
					{
						PTTToggledDown = false;
					}
				}
			}
			else if (PTTLocked)
			{
				if ((buttons & BUTTON_PTT) && (button_event == EVENT_BUTTON_CHANGE))
				{
					// PTT button is pressed, but a message box is currently displayed, and PC allowance is set to PTT,
					// hence it's probably a private call accept, so let the PTT button being handled later in the code
					if (((menuSystemGetCurrentMenuNumber() == UI_MESSAGE_BOX) && (nonVolatileSettings.privateCalls == ALLOW_PRIVATE_CALLS_PTT)) == false)
					{
						pttPressDone(true); // S6 1.5.1: as every refused PTT

						lockScreenShow();

						button_event = EVENT_BUTTON_NONE;
						// Clear PTT button
						buttons &= ~BUTTON_PTT;
					}
				}
				else if ((buttons & BUTTON_SK2) && KEYCHECK_DOWN(keys, KEY_STAR))
				{
					lockScreenShow();
				}
			}
		}

		int trxMode = trxGetMode();

		// Long press RED
		if ((key_event == EVENT_KEY_CHANGE) && ((buttons & BUTTON_PTT) == 0) && (keys.key != 0))
		{
			int currentMenu = menuSystemGetCurrentMenuNumber();

			// Longpress RED send back to root menu, it's only available from
			// any menu but VFO, Channel, UI_MESSAGE_BOX and CPS
			if (((currentMenu != UI_CHANNEL_MODE) && (currentMenu != UI_VFO_MODE) && (currentMenu != UI_CPS) && (currentMenu != UI_MESSAGE_BOX) &&
					(currentMenu != UI_TX_SCREEN)) && // S6 1.5.1: the TX screen stays while the radio sends (PTT Latch)
					KEYCHECK_LONGDOWN(keys, KEY_RED) && (uiVFOModeIsScanning() == false) && (uiChannelModeIsScanning() == false))
			{
				uiDataGlobal.currentSelectedContactIndex = 0;
				menuSystemPopAllAndDisplayRootMenu();
				if (settingsIsOptionBitSet(BIT_KEY_BEEP_OFF) == false)
				{
					soundSetMelody(MELODY_KEY_LONG_BEEP); // S6 1.5.2: the long press is reached
				}

				// If an option menu was currently running, ensure the
				// settings copy is reset.
				resetOriginalSettingsData();

				// Clear button/key event/state.
				buttons = BUTTON_NONE;
				rotary = 0;
				key_event = EVENT_KEY_NONE;
				button_event = EVENT_BUTTON_NONE;
				rotary_event = EVENT_ROTARY_NONE;
				keys.key = 0;
				keys.event = 0;
			}
		}
		//
		// PTT toggle feature
		//
		// PTT is locked down, but any button, except SK1 or SK2(1750Hz in FM),
		// or Up/Down with LH on screen in Digital, is pressed, virtually release PTT (S6 1.3.24: no DTMF keys any more)
		if ((settingsIsOptionBitSet(BIT_PTT_LATCH) && PTTToggledDown) &&
				(((button_event & EVENT_BUTTON_CHANGE) && (
#if ! defined(PLATFORM_RD5R)
						(buttons & BUTTON_ORANGE) ||
#endif
						((trxMode != RADIO_MODE_ANALOG) && (buttons & BUTTON_SK2) && (lightPress == false)))) ||
						((keys.key != 0) && (keys.event & KEY_MOD_UP) &&
								(((trxMode == RADIO_MODE_DIGITAL) && menuTxScreenDisplaysLastHeard() && ((keys.key == KEY_UP) || (keys.key == KEY_DOWN))) == false))))
		{
			PTTToggledDown = false;
			button_event = EVENT_BUTTON_CHANGE;
			buttons = BUTTON_NONE;
			key_event = EVENT_KEY_NONE;
			keys.key = 0;
		}

		// S6 1.5.2 (spec 4.3): a key held that has no long function does its short function, when it is held
		if ((key_event == EVENT_KEY_CHANGE) && (syntheticEvent == false) && heldKeyActsAsShort(&keys, buttons))
		{
			keys.event = KEY_MOD_UP;
			keyboardReset(); // its release does nothing more
		}

		// PTT toggle action
		if (settingsIsOptionBitSet(BIT_PTT_LATCH))
		{
			if (button_event == EVENT_BUTTON_CHANGE)
			{
				if (buttons & BUTTON_PTT)
				{
					if (PTTToggledDown == false)
					{
						// PTT toggle works only if a TOT value is defined.
						// S6 1.5.2: by the press itself, never by another button while PTT is still down (a refusal or a key has ended it)
						if (pttNewPress && (currentChannelData->tot != 0))
						{
							PTTToggledDown = true;
						}
					}
					else
					{
						PTTToggledDown = false;
					}
				}
			}

			if (PTTToggledDown && ((buttons & BUTTON_PTT) == 0))
			{
				buttons |= BUTTON_PTT;
			}
		}
		else
		{
			if (PTTToggledDown)
			{
				PTTToggledDown = false;
			}
		}

		hasSignal = false;

		if(trxGetMode() == RADIO_MODE_ANALOG)
		{
			// S6 1.3.18: nor while the scan's carrier check has the AT1846S on another frequency
			if (uiChannelModeScanIsPeeking() == false)
			{
				hasSignal = trxCheckAnalogSquelch();
			}
		}
		else
		{
			if (slotState == DMR_STATE_IDLE)
			{
				trxReadRSSIAndNoise(false);

				hasSignal = trxCheckDigitalSquelch(RADIO_DEVICE_PRIMARY);
			}
			else
			{
				if (ticksTimerHasExpired((ticksTimer_t *)&readDMRRSSITimer))
				{
					trxReadRSSIAndNoise(false);
					ticksTimerStart((ticksTimer_t *)&readDMRRSSITimer, 10000); // hold of for a very long time
				}
				hasSignal = true;
			}
		}

		// S6 1.3.17: the RF activity log is gone with the RSSI screen (it wrote to the flash at the end of every transmission and reception)

		if (!trxTransmissionEnabled && updateLastHeard)
		{
			lastHeardListUpdate((uint8_t *)DMR_frame_buffer, false);
			updateLastHeard = false;
			// S6 1.3.62: Last Heard (spec 6.8): the caller of this DMR call, the name as the CALL card's
			if ((LinkHead != NULL) && ((LinkHead->id & 0xFFFFFFU) != 0U))
			{
				s6LhRadioDmr((LinkHead->id & 0xFFFFFFU), ((LinkHead->talkGroupOrPcId >> 24) == PC_CALL_FLAG), LinkHead->contact,
						LinkHead->contactIsName, LinkHead->talkerAlias);
			}
		}

		// S6 1.3.5: Hotspot is removed, so this is always the normal radio path
		{
			if ((uiDataGlobal.PrivateCall.state == PRIVATE_CALL_DECLINED) &&
					(slotState == DMR_STATE_IDLE))
			{
				menuPrivateCallClear();
			}

			// S6 1.5.1: a call that is not heard rings nowhere; an encrypted call that is joined late rings once it is heard
			static bool callToSee = false;

			if (uiDataGlobal.displayQSOState == QSO_DISPLAY_CALLER_DATA)
			{
				callToSee = true;
			}
			else if (slotState == DMR_STATE_IDLE)
			{
				callToSee = false;
			}

			if ((trxTransmissionEnabled == false) && (trxIsTransmitting == false) && callToSee && HRC6000CallIsHeard() &&
					(menuSystemGetCurrentMenuNumber() != UI_TX_SCREEN) && // S6 1.5.1: never over the TX screen
					(nonVolatileSettings.privateCalls > ALLOW_PRIVATE_CALLS_OFF))
			{
				callToSee = false;
				if (HRC6000GetReceivedTgOrPcId() == (trxDMRID | (PC_CALL_FLAG << 24)))
				{
					int receivedSrcId = HRC6000GetReceivedSrcId();

					if ((uiDataGlobal.PrivateCall.state == PRIVATE_CALL_NOT_IN_CALL) &&
							(trxTalkGroupOrPcId != (receivedSrcId | (PC_CALL_FLAG << 24))) &&
							(receivedSrcId != uiDataGlobal.PrivateCall.lastID))
					{
						if ((receivedSrcId & 0xFFFFFF) >= 1000000)
						{
							menuSystemPushNewMenu(UI_PRIVATE_CALL);
						}
					}
				}
			}
		}

		if (button_event == EVENT_BUTTON_CHANGE)
		{
			if (syntheticEvent == false)
			{
				displayLightTrigger(true);
			}

			if ((buttons & BUTTON_PTT) != 0)
			{
				int currentMenu = menuSystemGetCurrentMenuNumber();

				if ((trxGetMode() != RADIO_MODE_NONE) &&
						(settingsUsbMode != USB_MODE_HOTSPOT) &&
						(currentMenu != UI_POWER_OFF) &&
						(currentMenu != UI_SPLASH_SCREEN) &&
						(currentMenu != UI_TX_SCREEN))
				{
					bool wasScanning = false;

					monitorModeEnd(); // S6 1.5.1: first, while the channel it began on is still the one loaded

					// S6 1.5.1: PTT works with the keypad locked, while a scan runs too
					if (currentMenu == UI_LOCK_SCREEN)
					{
						menuLockScreenPop();
						currentMenu = menuSystemGetCurrentMenuNumber();
					}

					uiVFOModeApplySetup(); // S6 1.5.2: PTT in VFO Setup sends what the lines show

					// S6 1.5.2: a digital channel with no Contact: the refused PTT's tone; a scan goes on. Not when this press answers a private call
					bool answersCall = ((currentMenu == UI_MESSAGE_BOX) && (menuSystemGetPreviousMenuNumber() == UI_PRIVATE_CALL) &&
							(nonVolatileSettings.privateCalls == ALLOW_PRIVATE_CALLS_PTT));
					bool noContact = ((answersCall == false) && uiChannelModeNoContact());

					// A press that answers a call accepts it below, which ends the scan on the caller's channel (VFO: frequency)
					if ((noContact == false) && (answersCall == false) && (uiDataGlobal.Scan.active || uiDataGlobal.Scan.toneActive))
					{
						if (currentMenu == UI_VFO_MODE)
						{
							uiVFOModeStopScanning();
							wasScanning = true;
							pttPressDone(false); // the next press sends
						}
						else if ((currentMenu == UI_CHANNEL_MODE) && uiChannelModeScanPtt())
						{
							// S6 1.3.18: the zone scan goes on; the transmission is on the selected channel, now loaded
						}
						else
						{
							uiChannelModeStopScanning();
							wasScanning = true;
							pttPressDone(true); // a refused press has its tone
						}
					}

					currentMenu = menuSystemGetCurrentMenuNumber();

					if (noContact)
					{
						pttPressDone(true);
						headerRowIsDirty = true; // Monitor may have ended with this press: its icon goes
					}
					else if (wasScanning)
					{
						// Mode was blinking, hence it needs to be redrawn as it could be in its hidden phase.
						if (currentMenu == UI_CHANNEL_MODE) // S6 1.3.31: the displayed channel's data
						{
							uiChannelModeHeaderDraw(true, ((buttons & BUTTON_SK1) == BUTTON_SK1));
						}
						else
						{
							uiUtilityRedrawHeaderOnly(((buttons & BUTTON_SK1) == BUTTON_SK1));
						}
					}
					else
					{
						if (answersCall)
						{
							acceptPrivateCall(uiDataGlobal.receivedPcId, uiDataGlobal.receivedPcTS);
							menuPrivateCallDismiss();
						}

						// Need to call menuSystemGetCurrentMenuNumber() again, as something has probably
						// changed since last above calls
						if (menuSystemGetCurrentMenuNumber() != UI_MESSAGE_BOX)
						{
							if (currentChannelData->txFreq != 0)
							{
								rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);
								if (currentMenu == UI_CHANNEL_MODE)
								{
									uiChannelModeScanTxStarted(); // S6 1.3.19: a paused scan waits 5 s after the transmission
								}

								s6PttKeyUpAsk(&s6PttRekey); // S6 1.5.1: the TX screen sends for this press only
								menuSystemPushNewMenu(UI_TX_SCREEN);
							}
							else
							{
								pttPressDone(true); // S6 1.3.21: no transmit frequency
							}
						}
						else
						{
							button_event = EVENT_BUTTON_NONE;
							buttons &= ~BUTTON_PTT;
							pttPressDone(pttIsSilentHere() == false); // S6 1.3.21: a message box; the PIN screen is silent
						}
					}
				}
				else if (currentMenu != UI_TX_SCREEN)
				{
					// a press on the brand screen, at power-off or with the CPS is used up
					pttPressDone(pttIsSilentHere() == false);
				}
			}
		}

		ev.function = 0;
		function_event = NO_EVENT;
		keyFunction = NO_EVENT;
		int currentMenu = menuSystemGetCurrentMenuNumber();
		if (KEYCHECK_SHORTUP_NUMBER(keys) && (buttons & BUTTON_SK2) && ((currentMenu == UI_VFO_MODE) || (currentMenu == UI_CHANNEL_MODE)))
		{
			keyFunction = codeplugGetQuickkeyFunctionID(keys.key);
			int menuFunction = QUICKKEY_MENUID(keyFunction);

#if 0 // For demo screen
			if (keys.key == '0')
			{
				static uint8_t demo = 90;
				keyFunction = (0 << 8) | demo; // Hotspot demo mode (able to take screengrabs)

				if (++demo > 99)
				{
					demo = 90;
				}
			}
#endif

#if defined(PLATFORM_RD5R)
			if (keys.key == '5')
			{
				menuFunction = 0;
				keyFunction = FUNC_TOGGLE_TORCH;
				keyboardReset();
			}
			else
			{
#endif
				if ((keyFunction != 0) &&
						((currentMenu == UI_CHANNEL_MODE) || (currentMenu == UI_VFO_MODE) || (currentMenu == menuFunction)))
				{
					if (QUICKKEY_TYPE(keyFunction) == QUICKKEY_MENU)
					{
						bool qkIsValid = true;

						// S6 1.3.17: a QuickKey that holds a menu which is gone does nothing. 1.3.42: only the QuickKey menus
						// (the numbers under UI_MESSAGE_BOX) open: a QuickKey set before 1.3.42 never opens a screen
						if (qkIsValid && (menuFunction > 0) && (menuFunction < UI_MESSAGE_BOX) && (currentMenu != menuFunction))
						{
							if (((menuFunction != MENU_GPS) || GPS_IS_FITTED()) && menuSystemPushNewMenu(menuFunction))
							{
								// Store the beep build by the new menu status. It will be restored after
								// the call of menuSystemCallCurrentMenuTick(), below
								quickkeyPushedMenuMelody = nextKeyBeepMelody;
							}
							else
							{
								qkIsValid = false;
								keyFunction = NO_EVENT;
								key_event = EVENT_KEY_NONE; // the key press is used up: nothing else happens
								keys.key = 0;
								keys.event = 0;
								soundSetMelody(MELODY_ERROR_BEEP);
							}
						}

						if (qkIsValid)
						{
							ev.function = keyFunction;
							buttons = BUTTON_NONE;
							rotary = 0;
							key_event = EVENT_KEY_NONE;
							button_event = EVENT_BUTTON_NONE;
							rotary_event = EVENT_ROTARY_NONE;
							keys.key = 0;
							keys.event = 0;
							function_event = FUNCTION_EVENT;
						}
						else
						{
							menuFunction = 0;
						}
					}
					else if ((QUICKKEY_TYPE(keyFunction) == QUICKKEY_CONTACT) && (currentMenu != menuFunction))
					{
						int contactIndex = QUICKKEY_CONTACTVALUE(keyFunction);

						if (menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE)
						{
							// S6 1.5.2: a QuickKey chooses no group on a programmed channel: the error beep, nothing else
							key_event = EVENT_KEY_NONE;
							keys.key = 0;
							keys.event = 0;
							soundSetMelody(MELODY_ERROR_BEEP);
						}
						else if ((contactIndex >= CODEPLUG_CONTACTS_MIN) && (contactIndex <= CODEPLUG_CONTACTS_MAX))
						{
							if (codeplugContactGetDataForIndex(contactIndex, &currentContactData))
							{
								// Use quickkey contact as overrides (contact and its TS, if any)
								menuPrivateCallClear();
								if (vfoPrivateCallIsOn())
								{
									vfoPrivateCallEnd(); // S6 1.5.2
								}
								setOverrideTGorPC(currentContactData.tgNumber, (currentContactData.callType == CONTACT_CALLTYPE_PC));

								trxTalkGroupOrPcId = currentContactData.tgNumber;
								if (currentContactData.callType == CONTACT_CALLTYPE_PC)
								{
									trxTalkGroupOrPcId |= (PC_CALL_FLAG << 24);
								}

								// Contact has a TS override set
								if ((currentContactData.reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00)
								{
									int ts = ((currentContactData.reserve1 & CODEPLUG_CONTACT_FLAG_TS_OVERRIDE_TIMESLOT_MASK) >> 1);
									trxSetDMRTimeSlot(ts, true);
									tsSetManualOverride((CHANNEL_VFO_A + nonVolatileSettings.currentVFONumber), (ts + 1));
								}
								ev.function = FUNC_REDRAW;
								function_event = FUNCTION_EVENT;
							}
						}
					}
				}
				keyboardReset();
#if defined(PLATFORM_RD5R)
			}
#endif
		}
#if defined(ENABLE_KEY_INJECTION)
		// DEV: a USB-injected FUNCTION event (CPS 0x97), delivered the same way a
		// quick-key delivers one. Only when nothing else is happening this iteration, so
		// it can never mask a real key or button.
		if ((function_event == NO_EVENT) && (key_event == EVENT_KEY_NONE) &&
				(button_event == EVENT_BUTTON_NONE))
		{
			uint16_t injFunction;
			if (usbFuncInjectTick(&injFunction))
			{
				ev.function = injFunction;
				function_event = FUNCTION_EVENT;
			}
		}
#endif
		ev.buttons = buttons;
		ev.keys = keys;
		ev.rotary = rotary;
		ev.events = function_event | (button_event << 1) | (rotary_event << 3) | key_event | (syntheticEvent ? SYNTHETIC_EVENT : 0);
		ev.hasEvent = keyOrButtonChanged || (function_event != NO_EVENT);
		ev.time = ticksGetMillis();


		// Clear the Quickkey slot on SK2 + longdown 0..9 KEY
		if (KEYCHECK_LONGDOWN_NUMBER(ev.keys) && BUTTONCHECK_DOWN(&ev, BUTTON_SK2))
		{
			// Only allow quick keys to be cleared on the 2 main screens
			if (currentMenu == UI_CHANNEL_MODE || currentMenu == UI_VFO_MODE)
			{
				saveQuickkeyMenuLongValue(ev.keys.key, 0, 0);
				soundSetMelody(MELODY_QUICKKEYS_CLEAR_ACK_BEEP);
			}
			else
			{
				soundSetMelody(MELODY_NACK_BEEP);
			}

			// Reset keyboard and event, as this keyboard event HAVE to
			// be ignore by the current menu.
			keyboardReset();
			ev.buttons = BUTTON_NONE;
			ev.keys.event = 0;
			ev.keys.key = 0;
			ev.rotary = 0;
			ev.events = NO_EVENT;
			ev.hasEvent = false;
		}

		{
			SCANPROF_START(tMenuTick);
			if ((ev.events & KEY_EVENT) && (ev.keys.event & KEY_MOD_PRESS) && ((ev.keys.event & KEY_MOD_LONG) == 0))
			{
				keyBeepSilentRelease = false; // S6 1.5.2: a new press has its own tone
			}
			menuSystemCallCurrentMenuTick(&ev);
			menuMainScanPoll(); // S6 1.5.2: the menu's Scan line acts, whichever key left the menu (before the key's beep)
			SCANPROF_END(SCANPROF_MENUTICK, tMenuTick);
		}

		// Restore the beep built when a menu was pushed by the quickkey above.
		if (quickkeyPushedMenuMelody)
		{
			nextKeyBeepMelody = quickkeyPushedMenuMelody;
			quickkeyPushedMenuMelody = NULL;
			ev.keys.event = KEY_MOD_UP; // Trick to force keyBeepHandler() to set that beep
		}

		// S6 1.3.47: no Prompt setting (it was Silent / Beep / No Keys); the radio acts as Prompt = Beep did.
		// Key Beep is the switch for key tones, TX Beep / RX Beep / TOT Beep for theirs, the channel's No Beep for the rest.
		if (rxBeepsHandler() == false)
		{
			if ((menuSystemGetCurrentMenuNumber() != UI_SPLASH_SCREEN) &&
					((((key_event == EVENT_KEY_CHANGE) || (button_event == EVENT_BUTTON_CHANGE))
							&& ((buttons & BUTTON_PTT) == 0) && (ev.keys.key != 0))
							|| (function_event == FUNCTION_EVENT)))
			{
				keyBeepHandler(&ev, PTTToggledDown);
			}
		}

		if (uiNotificationHasTimedOut())
		{
			uiNotificationHide(true);
		}

		batteryChecking(&ev);
		s6LhRadioSpdrPoll(); // S6 1.3.66: an SPDR caller heard goes into Last Heard, with its position when one came
		s6SpdrCardFollowsChannel(); // S6 1.5.1: the SPDR caller's card goes when the channel changes (after the line above)
		s6LhRadioTick(); // S6 1.3.62: Last Heard saved at most once a minute, only while the radio is idle

#if !defined(PLATFORM_GD77S)
		// APO checkings
		apoTick((keyOrButtonChanged || (function_event != NO_EVENT) ||
				(settingsIsOptionBitSet(BIT_APO_WITH_RF) ? (audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) : false)));

		// Autolock trigger/reset
		if (ticksTimerIsEnabled(&autolockTimer))
		{
			if (((keyOrButtonChanged || (function_event != NO_EVENT)) && (syntheticEvent == false)) || // key event resets the timer
					((currentMenu != UI_CHANNEL_MODE) && (currentMenu != UI_VFO_MODE))) // and could only auto locks while in Channel/VFO menus
			{
				ticksTimerStart(&autolockTimer, (nonVolatileSettings.autolockTimer * 30000U));
			}
			else
			{
				if (ticksTimerHasExpired(&autolockTimer))
				{
					keypadLocked = PTTLocked = true;
					ticksTimerReset(&autolockTimer);
					uiNotificationShow(NOTIFICATION_TYPE_MESSAGE, NOTIFICATION_ID_MESSAGE, 1000, currentLanguage->auto_lock, true);
				}
			}
		}
#endif

		// Mode None: the light stays as the Backlight button left it
		if ((nonVolatileSettings.backlightMode != BACKLIGHT_MODE_NONE) && (menuDataGlobal.lightTimer > 0))
		{
			menuDataGlobal.lightTimer--;

			if (menuDataGlobal.lightTimer == 0)
			{
				displayEnableBacklight(false, nonVolatileSettings.displayBacklightPercentageOff);
			}
		}

		menuTxScreenMicTick(); // S6 1.5.1: FM: the microphone is off before a tone set in this round starts
		soundTickMelody();
		gpsTick();
		settingsSaveIfNeeded(); // S6 1.5.1: a change is saved soon after it

		if (((trxTransmissionEnabled || trxIsTransmitting) == false))
		{
			rxPowerSavingTick(&ev, hasSignal);
			// After rxPowerSavingTick(), so the owner sees this tick's Eco state.
			ledsTick();
		}

		int8_t latestVolume = getVolumeControl();
		if (soundPowerOnToneIsOn()) // S6 1.5.2: its loudness is fixed; the knob counts again when it is over
		{
			powerOnToneSounded = true;
		}
		else if (powerOnToneSounded)
		{
			powerOnToneSounded = false;
			volumeIsStillChanging = false;
			lastVolume = latestVolume;
			lastDisplayedVolume = latestVolume;
			HRC6000SetDmrRxGain(latestVolume);
		}
		else if (latestVolume != lastVolume)
		{
			volumeIsStillChanging = true;

			lastVolume = latestVolume;

			ticksTimerStart(&volumeControlTimer, VOLUME_UPDATE_TIMEOUT);

			if (abs(lastDisplayedVolume - lastVolume) >= 6)
			{
				updateVolumeGain(currentMenu);
			}
		}
		else if (volumeIsStillChanging && ticksTimerHasExpired(&volumeControlTimer))
		{
			volumeIsStillChanging = false;
			updateVolumeGain(currentMenu);
		}

		SCANPROF_END(SCANPROF_LOOP_BODY, tLoopBody);

#if defined(SPDR_C2_TIMING)
		spdrLoadMainSpin(true);
#endif
		while(ticksGetMillis() < startTime + 1)				// ensure this Task runs at 1ms intervals. Regardless of clock speed.
		{
			vTaskDelay(0U);
		}
#if defined(SPDR_C2_TIMING)
		spdrLoadMainSpin(false);
#endif
	}
}
