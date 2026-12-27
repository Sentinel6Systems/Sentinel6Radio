/*
 * Sentinel6 1.3.5: "Wipe Radio". See include/functions/s6_wipe.h for what it does and why.
 */
#include <string.h>
#include <stdio.h>
#include "main.h"
#include "cmsis_os.h"
#include "functions/s6_lastheard.h" // S6 1.3.62: its 64 KB is wiped with the keys
#include "functions/s6_wipe.h"
#include "functions/settings.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "functions/sound.h"
#include "hardware/SPI_Flash.h"
#include "hardware/HX8353E.h"
#include "io/display.h"
#include "io/LEDs.h"
#include "interfaces/gpio.h"
#include "usb/usb_com.h"
#include "crypto/dmr_aes_hook.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"

// The mark, in the first page of sector S6_WIPE_MARK_ADDR. Flash bits only go from 1 to 0
// without an erase, so each stage is one more byte programmed to S6_MARK_SET.
#define S6_MARK_SET        0x5A
#define S6_MARK_O_MAGIC    0   // 'S' '6' 'W' 'P'
#define S6_MARK_O_RUN      4   // wipe asked for
#define S6_MARK_O_LOCKED   5   // keys and codeplug erased: the radio is locked
#define S6_MARK_O_FILLED   6   // noise fill finished
#define S6_MARK_O_CLEANING 7   // unlock under way: the bitmap below is valid
#define S6_MARK_O_BITMAP   16  // 7 slots of 32 bytes: one bit per 4 KB sector the CPS session wrote.
#define S6_MARK_BITMAP_SLOTS 7 // A new unlock attempt uses the next blank slot (flash bits cannot go back
                               // to 1, so a slot is never written twice); the last used slot is the valid one.

// Addresses of the key material, erased first (step 1). The other sectors follow in order.
static const uint32_t S6_KEY_SECTORS[] = { 0x0D9000U, 0x0DA000U, 0x020000U };

// Codeplug check for the unlock: the "channel in use" bits of the first 128 channels.
#define S6_CHANNEL_HEADER_ADDR 0x3780U

static bool    s6Locked = false;                   // lock active: reads of unwritten sectors are blank
static uint8_t s6Written[S6_WIPE_SECTORS / 8];     // sectors written since this power-on
static bool s6EndAsked = false;                    // the CPS sent its end-of-session command
static uint32_t s6LastCommandAt = 0;               // tick of the last CPS request of any kind while locked
static uint32_t s6UpdateAt = 0;                    // tick at which the locked loop restarts into firmware update (0 = none)

static bool s6SectorInArea(uint32_t sector)
{
	return ((sector < S6_WIPE_SECTORS) && (sector != (S6_WIPE_KEEP_SECTOR / 4096U)));
}

static bool s6SectorWritten(uint32_t sector)
{
	return ((s6Written[sector >> 3] & (1U << (sector & 7U))) != 0);
}

bool s6WipeIsLocked(void)
{
	return s6Locked;
}

bool s6WipeReadIsBlank(uint32_t addr)
{
	uint32_t sector = addr / 4096U;

	return (s6Locked && s6SectorInArea(sector) && (s6SectorWritten(sector) == false));
}

// A read while locked, decided sector by sector: blank for a wiped sector not yet written.
bool s6WipeLockedRead(uint32_t addr, uint8_t *dataBuf, int size, void (*rawRead)(uint32_t, uint8_t *, int))
{
	int done = 0;

	while (done < size)
	{
		uint32_t a = addr + (uint32_t)done;
		int chunk = (int)(4096U - (a % 4096U));

		if (chunk > (size - done))
		{
			chunk = size - done;
		}
		if (s6WipeReadIsBlank(a))
		{
			memset(dataBuf + done, 0xFF, (size_t)chunk);
		}
		else
		{
			rawRead(a, dataBuf + done, chunk);
		}
		done += chunk;
	}
	return true;
}

void s6WipeNoteSectorWrite(uint32_t addr)
{
	uint32_t sector = addr / 4096U;

	if (s6Locked && (sector < S6_WIPE_SECTORS))
	{
		s6Written[sector >> 3] |= (uint8_t)(1U << (sector & 7U));
	}
}

// Erases a sector and checks that it is blank (3 tries). False: the sector is not blank. The caller's lock is off.
#define S6_ERASE_TRIES 3
static bool s6EraseChecked(uint32_t addr)
{
	uint8_t page[256];

	for (int i = 0; i < S6_ERASE_TRIES; i++)
	{
		bool blank = SPI_Flash_eraseSector(addr);

		for (uint32_t p = 0; blank && (p < 4096U); p += sizeof(page))
		{
			SPI_Flash_read(addr + p, page, sizeof(page));
			for (unsigned int b = 0; b < sizeof(page); b++)
			{
				blank = (blank && (page[b] == 0xFF));
			}
		}
		if (blank)
		{
			return true;
		}
	}
	return false;
}

// A sector of old data: when it cannot be erased, zeros over it: the data are gone all the same
static void s6EraseData(uint32_t addr)
{
	if (s6EraseChecked(addr) == false)
	{
		uint8_t zeros[256];

		memset(zeros, 0, sizeof(zeros));
		for (uint32_t p = 0; p < 4096U; p += sizeof(zeros))
		{
			SPI_Flash_writePage(addr + p, zeros);
		}
	}
}

// ---- the mark ----
static void s6MarkRead(uint8_t *page)
{
	SPI_Flash_read(S6_WIPE_MARK_ADDR, page, 256);
}

static bool s6MarkValid(const uint8_t *page)
{
	return ((page[0] == 'S') && (page[1] == '6') && (page[2] == 'W') && (page[3] == 'P') && (page[S6_MARK_O_RUN] == S6_MARK_SET));
}

// Program more bytes of the mark page (no erase: only 1 -> 0 changes are made).
static void s6MarkSet(int offset, const uint8_t *data, int size)
{
	uint8_t page[256];

	memset(page, 0xFF, sizeof(page));
	memcpy(&page[offset], data, size);
	SPI_Flash_writePage(S6_WIPE_MARK_ADDR, page);
}

static void s6MarkSetByte(int offset)
{
	uint8_t b = S6_MARK_SET;

	s6MarkSet(offset, &b, 1);
}

void s6WipeRequest(void)
{
	static const uint8_t start[5] = { 'S', '6', 'W', 'P', S6_MARK_SET };
	uint8_t page[256];

	(void)s6EraseChecked(S6_WIPE_MARK_ADDR);
	s6MarkSet(S6_MARK_O_MAGIC, start, sizeof(start));
	s6MarkRead(page);
	if (s6MarkValid(page))
	{
		NVIC_SystemReset(); // the wipe runs at power-on, before anything is read from the flash
	}
	// The mark did not take (flash fault): nothing was wiped, go back to the caller.
}

// ---- screens (fixed English lines; no setting, theme or language is loaded here) ----
static void s6Screen(const char *line1, const char *line2)
{
	displaySetForegroundAndBackgroundColours(0xFFFF, 0x0000); // white on black
	displayClearBuf();
	displayFillRect(0, 0, DISPLAY_SIZE_X, DISPLAY_SIZE_Y, true); // black, whatever the clear colour is
	displayPrintCentered((line2 ? 40 : ((DISPLAY_SIZE_Y - FONT_SIZE_3_HEIGHT) >> 1)), line1, FONT_SIZE_3);
	if (line2)
	{
		displayPrintCentered(64, line2, FONT_SIZE_3);
	}
	displayRender();
}

static void s6ScreenInit(void)
{
	nonVolatileSettings.batteryCalibration = (0x05) + (0x07 << 4);
	displayInit(false, false);
	gpioInitDisplay();
	themeInitToDefaultValues(DAY, false);
	nonVolatileSettings.displayBacklightPercentage[DAY] = 100;
	displayEnableBacklight(true, -1);
	gpioSetDisplayBacklightIntensityPercentage(100);
	menuDataGlobal.controlData.stack[0] = MENU_EMPTY;
	menuDataGlobal.currentItemIndex = 0;
}

static void s6Progress(int percent)
{
	char buf[8];

	snprintf(buf, sizeof(buf), "%d%%", percent);
	s6Screen("Wiping", buf);
}

// ---- noise ----
static uint32_t s6Random(void)
{
	static uint32_t fallback = 0x6D2B79F5U;

	RCC->AHB2ENR |= RCC_AHB2ENR_RNGEN;
	RNG->CR |= RNG_CR_RNGEN;
	for (int i = 0; i < 2000; i++)
	{
		if (RNG->SR & RNG_SR_DRDY)
		{
			return RNG->DR;
		}
	}
	// The generator gave nothing: a simple counter-based mix, still not the old data.
	fallback ^= (fallback << 13);
	fallback ^= (fallback >> 17);
	fallback ^= (fallback << 5);
	return (fallback ^ ticksGetMillis());
}

static void s6FillSector(uint32_t addr)
{
	uint32_t page[64];

	for (int p = 0; p < 16; p++)
	{
		for (int i = 0; i < 64; i++)
		{
			page[i] = s6Random();
		}
		SPI_Flash_writePage(addr + (p * 256U), (uint8_t *)page);
	}
}

// Steps 1 to 4. Safe to run again from the start at any time.
static void s6WipeRun(const uint8_t *markPage)
{
	int lastPercent = -1;
	bool erasedNow = false; // the area was erased in this run: the fill needs no second erase

	if (markPage[S6_MARK_O_LOCKED] != S6_MARK_SET)
	{
		s6Progress(0);

		// Step 1: the keys.
		for (unsigned int i = 0; i < (sizeof(S6_KEY_SECTORS) / sizeof(S6_KEY_SECTORS[0])); i++)
		{
			s6EraseData(S6_KEY_SECTORS[i]);
		}
		// S6 1.3.62: Last Heard (other people's IDs and positions), above 1 MB: erased with the keys
		for (uint32_t a = S6_LH_FLASH_ADDR; a < (S6_LH_FLASH_ADDR + S6_LH_FLASH_SIZE); a += 4096U)
		{
			s6EraseData(a);
		}

		// Step 2: settings, codeplug, ID database, voice prompts.
		for (uint32_t sector = 0; sector < S6_WIPE_SECTORS; sector++)
		{
			int percent = (int)((sector * 50U) / S6_WIPE_SECTORS);

			if (s6SectorInArea(sector))
			{
				s6EraseData(sector * 4096U);
			}
			if (percent != lastPercent)
			{
				lastPercent = percent;
				s6Progress(percent);
			}
		}

		// Step 3: locked from here on, also after a battery pull.
		s6MarkSetByte(S6_MARK_O_LOCKED);
		erasedNow = true;
	}

	// Step 4: noise over the same area. After a battery pull the fill starts again, and each
	// sector is then erased first (a page that already holds noise cannot take new noise).
	for (uint32_t sector = 0; sector < S6_WIPE_SECTORS; sector++)
	{
		int percent = 50 + (int)((sector * 50U) / S6_WIPE_SECTORS);

		if (s6SectorInArea(sector))
		{
			if (erasedNow == false)
			{
				s6EraseData(sector * 4096U);
			}
			s6FillSector(sector * 4096U);
		}
		if (percent != lastPercent)
		{
			lastPercent = percent;
			s6Progress(percent);
		}
	}
	s6MarkSetByte(S6_MARK_O_FILLED);
}

// The bitmap slot to use: the last one that is not blank (-1 = none), and the first blank one (-1 = none).
static void s6BitmapSlots(const uint8_t *page, int *lastUsed, int *firstBlank)
{
	*lastUsed = -1;
	*firstBlank = -1;
	for (int slot = 0; slot < S6_MARK_BITMAP_SLOTS; slot++)
	{
		bool blank = true;

		for (int i = 0; i < (int)sizeof(s6Written); i++)
		{
			blank = (blank && (page[S6_MARK_O_BITMAP + (slot * (int)sizeof(s6Written)) + i] == 0xFF));
		}
		if (blank == false)
		{
			*lastUsed = slot;
		}
		else if (*firstBlank < 0)
		{
			*firstBlank = slot;
		}
	}
	if ((*firstBlank >= 0) && (*firstBlank < *lastUsed))
	{
		*firstBlank = ((*lastUsed + 1) < S6_MARK_BITMAP_SLOTS) ? (*lastUsed + 1) : -1; // always after the last used one
	}
}

// Unlock, second half: erase every wiped sector the session did not write, clear the mark, restart.
static void s6Cleanup(const uint8_t *bitmap)
{
	static const uint8_t zeros[8] = { 0 };

	for (uint32_t sector = 0; sector < S6_WIPE_SECTORS; sector++)
	{
		if (s6SectorInArea(sector) && ((bitmap[sector >> 3] & (1U << (sector & 7U))) == 0))
		{
			(void)s6EraseChecked(sector * 4096U);
		}
	}
	// The mark is first overwritten with zeros, then erased: an erase cut short can then not
	// leave something that still reads as a mark.
	s6MarkSet(S6_MARK_O_MAGIC, zeros, sizeof(zeros));
	(void)s6EraseChecked(S6_WIPE_MARK_ADDR);
	NVIC_SystemReset();
}

// End of a CPS session while locked. A codeplug was written (channels in use, read through the
// "blank unless written" rule): lift the lock. Otherwise restart and stay locked.
static void s6SessionEnd(void)
{
	uint8_t header[16];
	bool anyChannel = false;
	bool blank = true;

	SPI_Flash_read(S6_CHANNEL_HEADER_ADDR, header, sizeof(header));
	for (unsigned int i = 0; i < sizeof(header); i++)
	{
		anyChannel = (anyChannel || (header[i] != 0x00));
		blank = (blank && (header[i] == 0xFF));
	}

	if (anyChannel && (blank == false))
	{
		uint8_t page[256];
		int lastUsed, firstBlank;

		s6MarkRead(page);
		s6BitmapSlots(page, &lastUsed, &firstBlank);
		if (firstBlank < 0)
		{
			// Seven unlocks in a row were cut short by a battery pull and no slot is left:
			// start the whole wipe again (the radio comes back locked and clean).
			s6Locked = false;
			s6WipeRequest();
			NVIC_SystemReset();
		}

		// Saved first, so that a battery pull during the clean-up continues it at power-on.
		s6MarkSet(S6_MARK_O_BITMAP + (firstBlank * (int)sizeof(s6Written)), s6Written, sizeof(s6Written));
		s6MarkSetByte(S6_MARK_O_CLEANING);
		s6Locked = false; // real reads from here on
		s6Screen("Finishing Write", "Please wait"); // S6 1.3.8: the clean-up takes several seconds
		s6Cleanup(s6Written);
	}
	NVIC_SystemReset();
}

#define S6_END_SILENCE_MS  2000U

// Every CPS request while locked (reads, writes, commands): called from tick_com_request.
void s6WipeNoteActivity(void)
{
	s6LastCommandAt = ticksGetMillis();
}

bool s6WipeLockedCommand(uint8_t command, const uint8_t *request)
{
	if (s6Locked == false)
	{
		return false;
	}

	switch (command)
	{
		case 0x9D: // restart into firmware update: the CPS's "Update Firmware" works on a locked radio.
			// The mark is not touched, so the radio is still locked after the update, until a codeplug is written.
			s6UpdateAt = (ticksGetMillis() + 500U) | 1U; // after the acknowledge has gone out
			return false;
		case 0x80: // store a key
		case 0x87: // S6 1.3.44: store a key with its type
		case 254:  // ping
			return false; // handled by the normal code (flash only, no screen)
		case 6:
			if ((request[2] == 0) || (request[2] == 1)) // end of the CPS session: "save and restart" / "restart"
			{
				// S6 1.3.8: acknowledged at once; the unlock and its clean-up start only when the
				// CPS has then been silent for S6_END_SILENCE_MS (agreed with S6 CPS), so a
				// last step after this command still gets its answer.
				s6EndAsked = true;
			}
			else if (request[2] == 7) // set the clock: the RTC only
			{
				uint32_t t;

				memcpy(&t, &request[3], sizeof(t));
				setRtc_custom(t);
			}
			return true;
		default:
			return true; // screen, LED and every other command: acknowledged, nothing done
	}
}

static void s6LockedLoop(void)
{
	memset(s6Written, 0, sizeof(s6Written));
	s6EndAsked = false;
	s6LastCommandAt = ticksGetMillis();
	s6UpdateAt = 0;
	s6Locked = true;

	dmrAesInit(); // the key state is in RAM that the startup does not clear

	// As in the firmware's own "safe boot" loop: power switch released, audio and LEDs off, RF off.
	HAL_GPIO_WritePin(PWR_SW_GPIO_Port, PWR_SW_Pin, GPIO_PIN_RESET);
	audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
	audioAmpDisable(AUDIO_AMP_CHANNEL_BEEP);
	audioAmpDisable(AUDIO_AMP_CHANNEL_PROMPT);
	LedWrite(LED_GREEN, 0);
	LedWrite(LED_RED, 0);
	trxResetSquelchesState(RADIO_DEVICE_PRIMARY);
	trxPowerUpDownRxAndC6000(false, true, true);

	s6Screen("NO CODEPLUG", NULL);

	while (true)
	{
		tick_com_request();
		vTaskDelay((0U / portTICK_PERIOD_MS));

		if (s6EndAsked && ((uint32_t)(ticksGetMillis() - s6LastCommandAt) >= S6_END_SILENCE_MS))
		{
			s6SessionEnd(); // does not return
		}
		if ((s6UpdateAt != 0) && ((int32_t)(ticksGetMillis() - s6UpdateAt) >= 0))
		{
			s6JumpToBootloader(); // does not return
		}
	}
}

void s6WipeBootCheck(void)
{
	uint8_t page[256];

	s6MarkRead(page);
	if (s6MarkValid(page) == false)
	{
		return; // the normal case: no wipe was asked for
	}

	s6ScreenInit();

	if (page[S6_MARK_O_CLEANING] == S6_MARK_SET)
	{
		int lastUsed, firstBlank;

		s6BitmapSlots(page, &lastUsed, &firstBlank);
		s6Screen("Finishing Write", "Please wait"); // an unlock's clean-up, resumed after a power cut
		if (lastUsed >= 0)
		{
			s6Cleanup(&page[S6_MARK_O_BITMAP + (lastUsed * (int)sizeof(s6Written))]); // an unlock was cut short: finish it. Does not return
		}
	}

	if (page[S6_MARK_O_FILLED] != S6_MARK_SET)
	{
		// Keep the power on until the wipe is done, whatever the power knob does.
		HAL_GPIO_WritePin(PWR_SW_GPIO_Port, PWR_SW_Pin, GPIO_PIN_SET);
		s6WipeRun(page);
	}

	s6LockedLoop(); // does not return
}
