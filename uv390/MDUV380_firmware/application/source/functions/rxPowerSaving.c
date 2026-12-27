/*
 * Copyright (C) 2021-2025 Roger Clark, VK3KYY / G4KYF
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

#include "functions/rxPowerSaving.h"
#include "functions/s6_batt_saver.h"
#include "functions/trx.h"
#include "functions/ticks.h"
#include "hardware/HR-C6000.h"
#include "usb/usb_com.h"

// S6 1.5.2 (spec 9.3): Batt Saver Off / On, the times in functions/s6_batt_saver.h. No channel has an exception.
static ecoPhase_t rxPowerSavingState = ECOPHASE_POWERSAVE_INACTIVE;
static ticksTimer_t ecoPhaseTimer = { 0, 0 };
volatile static int powerSavingLevel = 1;
static bool hrc6000IsPoweredOff = false;

bool rxPowerSavingIsRxOn(void)
{
	return (rxPowerSavingState != ECOPHASE_POWERSAVE_ACTIVE___RX_IS_OFF);
}

void rxPowerSavingSetLevel(int newLevel)
{
	if (powerSavingLevel != newLevel)
	{
		if (newLevel == 0)
		{
			rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);
		}

		powerSavingLevel = newLevel;
	}
}

// The receiver on again: AT1846S, C6000 and preamp
static void receiverOn(void)
{
	hrc6000IsPoweredOff = trxPowerUpDownRxAndC6000(true, hrc6000IsPoweredOff, false);
	// Give it a bit of time before checking the RSSI and noise: a low reading on a receiver that has only just been
	// re-enabled is indistinguishable from a carrier, which latches the squelch open.
	trxPostponeReadRSSIAndNoise(0);

	// S6 1.5.2: DMR and SPDR: the search for a signal starts again now, once at each wake, and so does its 0.6 s idle
	// timer. The first bursts of a call are then heard whole.
	if ((trxGetMode() == RADIO_MODE_DIGITAL) && (trxTransmissionEnabled == false) && (trxIsTransmitting == false))
	{
		HRC6000ResetTimeSlotDetection();
		HRC6000InitDigitalDmrRx();
	}
}

void rxPowerSavingSetState(ecoPhase_t newState)
{
	if (rxPowerSavingState != newState)
	{
		if (rxPowerSavingState == ECOPHASE_POWERSAVE_ACTIVE___RX_IS_OFF)
		{
			receiverOn();
		}

		rxPowerSavingState = newState;

		// Avoid to instantly jump to power saving mode
		if (rxPowerSavingState == ECOPHASE_POWERSAVE_INACTIVE)
		{
			ticksTimerStart(&ecoPhaseTimer, S6_SAVER_AWAKE_MS);
		}
	}
}

void rxPowerSavingTick(uiEvent_t *ev, bool hasSignal)
{
	if ((settingsUsbMode != USB_MODE_HOTSPOT) || (rxPowerSavingState != ECOPHASE_POWERSAVE_INACTIVE))
	{
		// Not a wake condition (it was never true): it forces the full-speed clock while USB is connected.
		usbEnsureFullClockIfConnected();

		if (isCompressingAMBE || hasSignal || trxTransmissionEnabled || trxIsTransmitting ||
				(menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN) || (menuSystemGetCurrentMenuNumber() == UI_CPS) ||
				(uiDataGlobal.Scan.active && uiDataGlobal.Scan.scanType == SCAN_TYPE_NORMAL_STEP) || ev->hasEvent)
		{
			if (rxPowerSavingState == ECOPHASE_POWERSAVE_ACTIVE___RX_IS_OFF)
			{
				receiverOn();
			}
			rxPowerSavingState = ECOPHASE_POWERSAVE_INACTIVE;

			// Fully awake for 30 s from now
			ticksTimerStart(&ecoPhaseTimer, S6_SAVER_AWAKE_MS);
		}
		else if (ticksTimerHasExpired(&ecoPhaseTimer) && (powerSavingLevel > 0) && (melody_play == NULL))
		{
			if (rxPowerSavingState == ECOPHASE_POWERSAVE_ACTIVE___RX_IS_OFF)
			{
				receiverOn();
				ticksTimerStart(&ecoPhaseTimer, S6_SAVER_ON_MS);
				rxPowerSavingState = ECOPHASE_POWERSAVE_ACTIVE___RX_IS_ON;
			}
			else // the 30 s, or a look, are over
			{
				hrc6000IsPoweredOff = trxPowerUpDownRxAndC6000(false, false, false); // the C6000 too, always on this radio
				ticksTimerStart(&ecoPhaseTimer, S6_SAVER_OFF_MS);
				rxPowerSavingState = ECOPHASE_POWERSAVE_ACTIVE___RX_IS_OFF;
			}
		}
	}
}
