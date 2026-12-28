/*
 * Sentinel6 1.3.17: the radio's one menu.
 *
 *   Menu      (S6 1.3.27, the top menu) Channel Setup (channel screen only), Radio Setup, Contact
 *             Setup, Location Setup, Zone Setup, About
 *   Channel   Channel Setup (S6 1.3.27): the editor of the channel on the card, saved into the channel when the
 *             page is left: Type, RX, TX, then Bandwidth and the tones (FM) or Color Code, Time Slot, Contact,
 *             RX Group and Encryption (DMR), then TX Power, Talkaround, RX Only, Zone Skip
 *   Radio     Radio Setup: Scan, Auto Lock, Display, VFO (or Channel, on the VFO screen), VFO Setup (on the
 *             VFO screen only), Wipe Radio
 *   Display   Mode (Day / Night), Brightness, Light Time, Units (S6 1.3.27: a page of Radio Setup)
 *   VFO Setup the VFO's field programming: Type, RX, TX (1.3.57: each set on its own, in
 *             place of Duplex and Offset), Step, then Bandwidth and the tones (Analog) or Color Code, Time Slot,
 *             Contact and RX Group (Digital), TX Power
 *   Location  GPS, Location Info (the GPS screens), Mag (read-only, 1.3.62)
 *
 * Every other setting is set with the CPS; the firmware keeps obeying the stored values. There is one menu
 * level, the Menu (S6 1.3.42: "There is just The Menu"): the stored menu level (option bit 23) and the
 * menu PIN (codeplug 0x7538) are not read, and the numbers of the menus that are gone are removed (menuSystem.h).
 *
 * Keys: Up / Down move, Left / Right change a value, Green opens a line (on a value it keeps it and goes
 * back to the main screen), Red goes back one level.
 */
#include <stddef.h>
#include <string.h>
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiUtilities.h"
#include "functions/settings.h"
#include "functions/sound.h"
#include "functions/trx.h"
#include "functions/codeplug.h"
#include "interfaces/settingsStorage.h"
#include "interfaces/gps.h"
#include "hardware/HR-C6000.h"
#include "functions/rxPowerSaving.h"
#include "io/LEDs.h"
#include "interfaces/gpio.h" // S6 1.3.32: the Timeout brightness shown while set

#define S6_MENU_LINES_MAIN // the lines of the menu (in a header, for the host test)
#include "user_interface/s6_menu_lines.h"
#include "functions/s6_shown.h"
#include "functions/s6_wmm_store.h" // S6 1.3.62: the Mag line on Location Setup
#if defined(ENABLE_SPDR)
#include "functions/s6_spdr_channel.h"
#endif

typedef enum
{
	PAGE_TOP = 0,
	PAGE_DISPLAY,
	PAGE_RADIO,
	PAGE_LOCATION,
	PAGE_VFO,       // VFO Setup, opened from Radio on the VFO screen
	PAGE_CHANNEL    // Channel Setup (S6 1.3.27), on the channel screen
} menuPage_t;

static menuStatus_t menuMainExitCode = MENU_STATUS_SUCCESS;
static menuPage_t page = PAGE_TOP;
static int topIndex = 0;          // the line of the top list that opened the page
static bool openOnVfoSetup = false; // S6 1.3.26: set by the VFO screen's Menu key
static bool scanWanted = false;   // the Scan line; S6 1.5.2: a choice acts when the menu is left, by whichever key
static bool scanChosen = false;   // the user changed the Scan line since the menu was opened
typedef enum { SCAN_LEFT_NONE = 0, SCAN_LEFT_OFF, SCAN_LEFT_ON } scanLeft_t;
static scanLeft_t scanLeftChannel = SCAN_LEFT_NONE; // the menu was left with a choice for the channels' scan
static scanLeft_t scanLeftVfo = SCAN_LEFT_NONE;     // and for the VFO's

// S6 1.3.27: Channel Setup edits a copy of the channel on the card; the copy is saved when the page is left
static CodeplugChannel_t chEdit;
static CodeplugChannel_t chBefore;  // as it was stored, to see whether anything changed
static int16_t chIndex = 0;         // its codeplug number, 0: no page open
static int chTypingLine = -1;       // the RX or TX line (Channel Setup or, 1.3.57, VFO Setup) while a frequency is typed

// The record the shared editors work on: Channel Setup's copy, or the VFO's own record (VFO Setup)
#define EDC ((page == PAGE_CHANNEL) ? &chEdit : currentChannelData)
#define CH_KNOB_STEP 1250U          // 12.5 kHz in 10 Hz units

// S6 1.3.23: the power of the channel in use (the VFO's on the VFO screen); there is no radio-wide power any more
static uint8_t currentPowerLevel(void)
{
	return s6ChannelPowerLevel(currentChannelData->libreDMR_Power);
}

static void changePower(bool up)
{
	(void)s6PowerStep(up);
}

static bool inVFO(void)
{
	return (menuSystemGetRootMenuNumber() == UI_VFO_MODE);
}

// ---- VFO Setup (S6 1.3.17): edits the VFO record in place; the VFO screen loads it again when the menu is left ----


static bool vfoIsDigital(void)
{
	return (EDC->chMode == RADIO_MODE_DIGITAL);
}

// S6 1.3.54 (Channel Type, Encryption Type and Key Type are fixed and not in the radio's
// menu): a channel's type is read only (set in the CPS); no key line and no SPDR Rate line anywhere. The VFO keeps
// Analog / Digital, except a VFO with the SPDR type, which stays SPDR.
static bool recIsSpdr(const CodeplugChannel_t *rec)
{
#if defined(ENABLE_SPDR)
	return s6SpdrChannelIs(rec->NOT_IN_CODEPLUG_flag);
#else
	(void)rec;
	return false;
#endif
}

static bool vfoIsSpdr(void)
{
	return recIsSpdr(EDC);
}

// "Type": Analog / Digital / SPDR
static void typeText(const CodeplugChannel_t *rec, char *value, size_t valueSize)
{
	snprintf(value, valueSize, "%s", (recIsSpdr(rec) ? "SPDR" : ((rec->chMode == RADIO_MODE_DIGITAL) ? "Digital" : "Analog")));
}

// A read-only line: its value is drawn grey and cannot be changed (error beep)
static bool vfoLineReadOnly(int id)
{
	return ((id == MENU_LINE_VFO_TYPE) && vfoIsSpdr());
}

// S6 1.3.57: VFO Setup sets RX and TX each on its own, as Channel Setup does
// (typed, or stepped by the VFO's Step with Left / Right); RX does not move TX here (the VFO screen's retune does).
// Refused (error beep) if the radio cannot tune it (its hardware range; no other check: the firmware is unlocked).
static bool vfoSetFreq(bool isTx, uint32_t freq)
{
	if ((freq == 0U) || (trxGetBandFromFrequency(freq) == FREQUENCY_OUT_OF_BAND))
	{
		keyToneInstead(MELODY_ERROR_BEEP);
		return false;
	}

	if (isTx)
	{
		EDC->txFreq = freq;
	}
	else
	{
		EDC->rxFreq = freq;
	}
	uiVFOModeSetupChanged();
	settingsSetVFODirty();
	return true;
}

static void vfoStepFreq(bool isTx, bool up)
{
	uint32_t f = (isTx ? EDC->txFreq : EDC->rxFreq);
	uint32_t step = VFO_FREQ_STEP_TABLE[((EDC->VFOflag5 >> 4) & 0x07)];

	if (up ? ((UINT32_MAX - f) > step) : (f > step))
	{
		(void)vfoSetFreq(isTx, (up ? (f + step) : (f - step)));
	}
}

static void vfoChangeTone(uint16_t *tone, bool up)
{
	CodeplugCSSTypes_t type = codeplugGetCSSType(*tone);
	uint8_t index = cssGetToneIndex(*tone, type);

	if (up)
	{
		cssIncrement(tone, &index, 1, &type, false, false);
	}
	else
	{
		cssDecrement(tone, &index, 1, &type, false, false);
	}
}

// The next (or previous) contact or RX group list the codeplug holds; 0 is None. In the VFO the other one is cleared.
static void vfoChangeContactOrGroup(bool isContact, bool up)
{
	CodeplugContact_t contact;
	CodeplugRxGroup_t group;
	int max = (isContact ? CODEPLUG_CONTACTS_MAX : CODEPLUG_RX_GROUPLIST_MAX);
	int value = (isContact ? EDC->contact : EDC->rxGroupList);

	for (value += (up ? 1 : -1); (value > 0) && (value <= max); value += (up ? 1 : -1))
	{
		if (isContact ? (codeplugContactGetDataForIndex(value, &contact) && (contact.name[0] != 0xFF)) : codeplugRxGroupGetDataForIndex(value, &group))
		{
			break;
		}
	}

	if (value > max)
	{
		return; // no further one
	}
	if (value < 0)
	{
		value = 0;
	}

	if (isContact)
	{
		EDC->contact = value;
		if (value != 0)
		{
			EDC->rxGroupList = 0;
		}
	}
	else
	{
		EDC->rxGroupList = value;
		if (value != 0)
		{
			EDC->contact = 0;
		}
	}

	if (vfoPrivateCallIsOn())
	{
		vfoPrivateCallEnd(); // S6 1.5.2: the caller's time slot goes with the call
	}
	settingsSet(nonVolatileSettings.overrideTG, 0); // the VFO uses what was chosen here
}

static void vfoChangeValue(int id, bool up)
{
	int step;

	switch (id)
	{
		case MENU_LINE_VFO_TYPE:
			if (vfoIsSpdr()) // 1.3.53: an SPDR VFO stays SPDR (R5); 1.3.54: the error beep, nothing changes
			{
				keyToneInstead(MELODY_ERROR_BEEP);
				return;
			}
			EDC->chMode = (up ? RADIO_MODE_DIGITAL : RADIO_MODE_ANALOG);
			break;
		case MENU_LINE_VFO_RX:
		case MENU_LINE_VFO_TX:
			vfoStepFreq((id == MENU_LINE_VFO_TX), up);
			break;
		case MENU_LINE_VFO_STEP:
			step = ((EDC->VFOflag5 >> 4) & 0x07);
			step = (up ? SAFE_MIN((step + 1), 7) : SAFE_MAX((step - 1), 0));
			EDC->VFOflag5 = ((EDC->VFOflag5 & 0x0F) | (step << 4));
			break;
		case MENU_LINE_VFO_BANDWIDTH:
			codeplugChannelSetFlag(EDC, CHANNEL_FLAG_BW_25K, (up ? 1 : 0));
			break;
		case MENU_LINE_VFO_RX_TONE:
			vfoChangeTone(&EDC->rxTone, up);
			break;
		case MENU_LINE_VFO_TX_TONE:
			vfoChangeTone(&EDC->txTone, up);
			break;
		case MENU_LINE_VFO_COLOUR_CODE:
			if (up && (EDC->txColor < 15))
			{
				EDC->txColor++;
			}
			else if ((up == false) && (EDC->txColor > 0))
			{
				EDC->txColor--;
			}
			break;
		case MENU_LINE_VFO_TIME_SLOT:
			codeplugChannelSetFlag(EDC, CHANNEL_FLAG_TIMESLOT_TWO, (up ? 1 : 0));
			tsSetManualOverride(((Channel_t)nonVolatileSettings.currentVFONumber), TS_NO_OVERRIDE);
			break;
		case MENU_LINE_VFO_CONTACT:
		case MENU_LINE_VFO_CONTACT_NAME:
			vfoChangeContactOrGroup(true, up);
			break;
		case MENU_LINE_VFO_RX_GROUP:
		case MENU_LINE_VFO_RX_GROUP_NAME:
			vfoChangeContactOrGroup(false, up);
			break;
		case MENU_LINE_VFO_POWER:
			changePower(up);
			break;
	}

	uiVFOModeSetupChanged();
	settingsSetVFODirty();
}

// The frequency as typed so far: xxx.xxxxx, the missing digits as '_'
static void chTypedText(char *value, size_t valueSize)
{
	char d[8];

	for (int i = 0; i < 8; i++)
	{
		d[i] = ((uiDataGlobal.FreqEnter.digits[i] >= '0') && (uiDataGlobal.FreqEnter.digits[i] <= '9')) ? uiDataGlobal.FreqEnter.digits[i] : '_';
	}
	snprintf(value, valueSize, "%c%c%c.%c%c%c%c%c", d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
}

static const char *vfoLineText(int id, char *value, size_t valueSize)
{
	char name[20];
	int step;

	switch (id)
	{
		case MENU_LINE_VFO_TYPE:
			typeText(EDC, value, valueSize);
			return "Type";
		case MENU_LINE_VFO_RX:
		case MENU_LINE_VFO_TX:
			if ((page == PAGE_VFO) && (chTypingLine == id))
			{
				chTypedText(value, valueSize);
			}
			else
			{
				uint32_t f = ((id == MENU_LINE_VFO_RX) ? EDC->rxFreq : EDC->txFreq);

				snprintf(value, valueSize, "%u.%05u", (unsigned int)(f / 100000U), (unsigned int)(f % 100000U));
			}
			return ((id == MENU_LINE_VFO_RX) ? "RX" : "TX");
		case MENU_LINE_VFO_STEP:
			step = VFO_FREQ_STEP_TABLE[((EDC->VFOflag5 >> 4) & 0x07)];
			snprintf(value, valueSize, "%d.%02dkHz", (step / 100), (step % 100));
			return "Step";
		case MENU_LINE_VFO_BANDWIDTH:
			snprintf(value, valueSize, "%skHz", ((codeplugChannelGetFlag(EDC, CHANNEL_FLAG_BW_25K) != 0) ? "25" : "12.5"));
			return "BW"; // 1.3.54: "Bandwidth:12.5kHz" was 17 characters, the row holds 16
		case MENU_LINE_VFO_RX_TONE:
		case MENU_LINE_VFO_TX_TONE:
			{
				uint16_t tone = ((id == MENU_LINE_VFO_RX_TONE) ? EDC->rxTone : EDC->txTone);
				CodeplugCSSTypes_t type = codeplugGetCSSType(tone);

				if (type == CSS_TYPE_CTCSS)
				{
					snprintf(value, valueSize, "%u.%uHz", (tone / 10), (tone % 10));
				}
				else if (type & CSS_TYPE_DCS)
				{
					dcsPrintf(value, valueSize, "", tone);
				}
				else
				{
					snprintf(value, valueSize, "None");
				}
			}
			return ((id == MENU_LINE_VFO_RX_TONE) ? "RX Tone" : "TX Tone");
		case MENU_LINE_VFO_COLOUR_CODE:
			snprintf(value, valueSize, "%u", EDC->txColor);
			return "Color Code";
		case MENU_LINE_VFO_TIME_SLOT:
			snprintf(value, valueSize, "%u", ((codeplugChannelGetFlag(EDC, CHANNEL_FLAG_TIMESLOT_TWO) != 0) ? 2 : 1));
			return "Time Slot";
		case MENU_LINE_VFO_CONTACT: // S6 1.3.42: the label alone; the name is on the line under it (all 15 characters fit there)
			return "Contact";
		case MENU_LINE_VFO_CONTACT_NAME:
			{
				CodeplugContact_t contact;

				if ((EDC->contact != 0) && codeplugContactGetDataForIndex(EDC->contact, &contact) && ((uint8_t)contact.name[0] != 0xFFU)) // 0xFF: S6 1.5.2: an empty place
				{
					codeplugUtilConvertBufToString(contact.name, name, 16);
					snprintf(value, valueSize, "%.15s", name);
				}
				else
				{
					snprintf(value, valueSize, "None");
				}
			}
			return ""; // a name line: drawn indented, in the value colour
		case MENU_LINE_VFO_RX_GROUP:
			return "RX Group";
		case MENU_LINE_VFO_RX_GROUP_NAME:
			{
				CodeplugRxGroup_t group;

				if ((EDC->rxGroupList != 0) && codeplugRxGroupGetDataForIndex(EDC->rxGroupList, &group))
				{
					codeplugUtilConvertBufToString(group.name, name, 16);
					snprintf(value, valueSize, "%.15s", name);
				}
				else
				{
					snprintf(value, valueSize, "None");
				}
			}
			return ""; // a name line
		case MENU_LINE_VFO_POWER:
			snprintf(value, valueSize, "%s%s", getPowerLevel(currentPowerLevel()), getPowerLevelUnit(currentPowerLevel()));
			return "TX Power";
	}

	return "";
}

// ---- Channel Setup (S6 1.3.27): the editor of the channel on the card ----

static bool chIsDigital(void)
{
	return (chEdit.chMode == RADIO_MODE_DIGITAL);
}

static bool chLineReadOnly(int id)
{
	// 1.3.54: every channel's type is fixed; 1.5.2: and whom it calls and hears, set in the CPS only
	return ((id == MENU_LINE_CH_TYPE) || (id == MENU_LINE_CH_CONTACT) || (id == MENU_LINE_CH_CONTACT_NAME) ||
			(id == MENU_LINE_CH_RX_GROUP) || (id == MENU_LINE_CH_RX_GROUP_NAME));
}

static bool chTalkaroundPossible(void)
{
	return (chEdit.txFreq != chEdit.rxFreq);
}

// A frequency the radio can tune (its hardware range; no other check, the firmware is unlocked)
static bool chCanTune(uint32_t freq)
{
	return ((freq != 0U) && (trxGetBandFromFrequency(freq) != FREQUENCY_OUT_OF_BAND));
}

// RX moves; TX keeps its offset from RX (a repeater pair moves together). A TX that would fall outside what the radio
// can tune becomes RX (simplex). Refused (error beep) if the radio cannot tune the new RX.
static bool chSetRx(uint32_t rx)
{
	int64_t tx = ((int64_t)rx + ((int64_t)chEdit.txFreq - (int64_t)chEdit.rxFreq));

	if (chCanTune(rx) == false)
	{
		keyToneInstead(MELODY_ERROR_BEEP);
		return false;
	}

	chEdit.txFreq = (((tx > 0) && (tx <= (int64_t)UINT32_MAX) && chCanTune((uint32_t)tx)) ? (uint32_t)tx : rx);
	chEdit.rxFreq = rx;
	return true;
}

static bool chSetTx(uint32_t tx)
{
	if (chCanTune(tx) == false)
	{
		keyToneInstead(MELODY_ERROR_BEEP);
		return false;
	}

	chEdit.txFreq = tx;
	return true;
}

// The power of the channel on the card applies at once, as the power keys do (when the card shows the channel in use)
static bool chIsInUse(void)
{
	return ((chIndex == uiDataGlobal.currentSelectedChannelNumber) && (currentChannelData->rxFreq == chBefore.rxFreq));
}

static void chChangeValue(int id, bool up)
{
	if (chLineReadOnly(id))
	{
		keyToneInstead(MELODY_ERROR_BEEP);
		return;
	}

	switch (id)
	{
		case MENU_LINE_CH_RX:
			if (up ? ((UINT32_MAX - chEdit.rxFreq) > CH_KNOB_STEP) : (chEdit.rxFreq > CH_KNOB_STEP))
			{
				(void)chSetRx(up ? (chEdit.rxFreq + CH_KNOB_STEP) : (chEdit.rxFreq - CH_KNOB_STEP));
			}
			break;
		case MENU_LINE_CH_TX:
			if (up ? ((UINT32_MAX - chEdit.txFreq) > CH_KNOB_STEP) : (chEdit.txFreq > CH_KNOB_STEP))
			{
				(void)chSetTx(up ? (chEdit.txFreq + CH_KNOB_STEP) : (chEdit.txFreq - CH_KNOB_STEP));
			}
			break;
		case MENU_LINE_CH_BANDWIDTH:
			codeplugChannelSetFlag(&chEdit, CHANNEL_FLAG_BW_25K, (up ? 1 : 0));
			break;
		case MENU_LINE_CH_RX_TONE:
			vfoChangeTone(&chEdit.rxTone, up);
			break;
		case MENU_LINE_CH_TX_TONE:
			vfoChangeTone(&chEdit.txTone, up);
			break;
		case MENU_LINE_CH_COLOUR_CODE:
			if (up && (chEdit.txColor < 15))
			{
				chEdit.txColor++;
			}
			else if ((up == false) && (chEdit.txColor > 0))
			{
				chEdit.txColor--;
			}
			break;
		case MENU_LINE_CH_TIME_SLOT:
			codeplugChannelSetFlag(&chEdit, CHANNEL_FLAG_TIMESLOT_TWO, (up ? 1 : 0));
			break;
		case MENU_LINE_CH_POWER:
			chEdit.libreDMR_Power = s6ChannelPowerStep(chEdit.libreDMR_Power, up);
			if (chIsInUse())
			{
				currentChannelData->libreDMR_Power = chEdit.libreDMR_Power;
				trxSetPowerFromLevel(s6ChannelPowerLevel(chEdit.libreDMR_Power));
			}
			break;
		case MENU_LINE_CH_TALKAROUND:
			if (chTalkaroundPossible())
			{
				codeplugChannelSetFlag(&chEdit, CHANNEL_FLAG_TALKAROUND, (up ? 1 : 0));
			}
			else
			{
				keyToneInstead(MELODY_ERROR_BEEP); // S6 1.5.2: "N/A" cannot be turned
			}
			break;
		case MENU_LINE_CH_RX_ONLY:
			codeplugChannelSetFlag(&chEdit, CHANNEL_FLAG_RX_ONLY, (up ? 1 : 0));
			break;
		case MENU_LINE_CH_ZONE_SKIP:
			codeplugChannelSetFlag(&chEdit, CHANNEL_FLAG_ZONE_SKIP, (up ? 1 : 0));
			break;
	}
}


static const char *chLineText(int id, char *value, size_t valueSize)
{
	switch (id)
	{
		case MENU_LINE_CH_TYPE:
			typeText(&chEdit, value, valueSize);
			return "Type";
		case MENU_LINE_CH_RX:
		case MENU_LINE_CH_TX:
			if (chTypingLine == id)
			{
				chTypedText(value, valueSize);
			}
			else
			{
				uint32_t f = ((id == MENU_LINE_CH_RX) ? chEdit.rxFreq : chEdit.txFreq);

				snprintf(value, valueSize, "%u.%05u", (unsigned int)(f / 100000U), (unsigned int)(f % 100000U));
			}
			return ((id == MENU_LINE_CH_RX) ? "RX" : "TX");
		case MENU_LINE_CH_BANDWIDTH:
			return vfoLineText(MENU_LINE_VFO_BANDWIDTH, value, valueSize);
		case MENU_LINE_CH_RX_TONE:
			return vfoLineText(MENU_LINE_VFO_RX_TONE, value, valueSize);
		case MENU_LINE_CH_TX_TONE:
			return vfoLineText(MENU_LINE_VFO_TX_TONE, value, valueSize);
		case MENU_LINE_CH_COLOUR_CODE:
			return vfoLineText(MENU_LINE_VFO_COLOUR_CODE, value, valueSize);
		case MENU_LINE_CH_TIME_SLOT:
			return vfoLineText(MENU_LINE_VFO_TIME_SLOT, value, valueSize);
		case MENU_LINE_CH_CONTACT:
			return vfoLineText(MENU_LINE_VFO_CONTACT, value, valueSize);
		case MENU_LINE_CH_CONTACT_NAME:
			return vfoLineText(MENU_LINE_VFO_CONTACT_NAME, value, valueSize);
		case MENU_LINE_CH_RX_GROUP:
			return vfoLineText(MENU_LINE_VFO_RX_GROUP, value, valueSize);
		case MENU_LINE_CH_RX_GROUP_NAME:
			return vfoLineText(MENU_LINE_VFO_RX_GROUP_NAME, value, valueSize);
		case MENU_LINE_CH_POWER:
			snprintf(value, valueSize, "%s%s", getPowerLevel(s6ChannelPowerLevel(chEdit.libreDMR_Power)), getPowerLevelUnit(s6ChannelPowerLevel(chEdit.libreDMR_Power)));
			return "TX Power";
		case MENU_LINE_CH_TALKAROUND:
			snprintf(value, valueSize, "%s", (chTalkaroundPossible() ? ((codeplugChannelGetFlag(&chEdit, CHANNEL_FLAG_TALKAROUND) != 0) ? "On" : "Off") : "N/A"));
			return "Talkaround";
		case MENU_LINE_CH_RX_ONLY:
			snprintf(value, valueSize, "%s", ((codeplugChannelGetFlag(&chEdit, CHANNEL_FLAG_RX_ONLY) != 0) ? "On" : "Off"));
			return "RX Only";
		case MENU_LINE_CH_ZONE_SKIP:
			snprintf(value, valueSize, "%s", ((codeplugChannelGetFlag(&chEdit, CHANNEL_FLAG_ZONE_SKIP) != 0) ? "On" : "Off"));
			return "Zone Skip";
	}

	return "";
}

// Opens Channel Setup on the channel the card shows; false (error beep) when there is none (an empty zone)
static bool chOpen(void)
{
	int16_t index = uiChannelModeCardChannel();

	if (index <= 0)
	{
		keyToneInstead(MELODY_ERROR_BEEP);
		return false;
	}

	codeplugChannelGetDataForIndex(index, &chEdit);
	chBefore = chEdit;
	chIndex = index;
	chTypingLine = -1;
	return true;
}

// Saves the channel when anything changed: the whole record, once. A Talkaround that is set
// on a channel with TX equal to RX means nothing and is cleared.
static void chSave(void)
{
	if (chIndex <= 0)
	{
		return;
	}

	if (chTalkaroundPossible() == false)
	{
		codeplugChannelSetFlag(&chEdit, CHANNEL_FLAG_TALKAROUND, 0);
	}

	if (memcmp(&chEdit, &chBefore, offsetof(CodeplugChannel_t, NOT_IN_CODEPLUG_flag)) != 0)
	{
		CodeplugChannel_t stored = chEdit; // the save converts the record to the codeplug form

		if (codeplugChannelSaveDataForIndex(chIndex, &stored))
		{
			uiChannelModeChannelSaved(chIndex, &chBefore, &chEdit);
		}
		else
		{
			keyToneInstead(MELODY_ERROR_BEEP);
			uiNotificationShow(NOTIFICATION_TYPE_MESSAGE, NOTIFICATION_ID_MESSAGE, 2000U, "Not saved", true);
		}
	}

	chIndex = 0;
	chTypingLine = -1;
}

// The RX or TX line of the page open: Channel Setup's, or (1.3.57) VFO Setup's
static bool isFreqLine(int id)
{
	return ((page == PAGE_VFO) ? ((id == MENU_LINE_VFO_RX) || (id == MENU_LINE_VFO_TX)) :
			((page == PAGE_CHANNEL) && ((id == MENU_LINE_CH_RX) || (id == MENU_LINE_CH_TX))));
}

// A digit key on RX or TX starts typing the frequency (the first digit clears the line); then Green takes it, Red
// puts the old value back, Left removes the last digit. Returns true when the key was used. 1.3.57: VFO Setup too.
static bool chTypingKey(uiEvent_t *ev, int id)
{
	if (chTypingLine < 0)
	{
		if (isFreqLine(id) && KEYCHECK_SHORTUP_NUMBER(ev->keys))
		{
			freqEnterReset();
			chTypingLine = id;
		}
		else
		{
			return false;
		}
	}

	if (KEYCHECK_SHORTUP_NUMBER(ev->keys))
	{
		if (uiDataGlobal.FreqEnter.index < 8)
		{
			uiDataGlobal.FreqEnter.digits[uiDataGlobal.FreqEnter.index++] = (char)ev->keys.key;
		}
		else
		{
			tytButtonsPressDoesNothing(true);
		}
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_LEFT))
	{
		if (uiDataGlobal.FreqEnter.index > 0)
		{
			uiDataGlobal.FreqEnter.digits[--uiDataGlobal.FreqEnter.index] = '-';
		}
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		uint32_t freq = (uint32_t)freqEnterRead(0, 8, false); // the missing digits count as 0, as in the VFO

		bool taken = ((page == PAGE_VFO) ? vfoSetFreq((chTypingLine == MENU_LINE_VFO_TX), freq) :
				((chTypingLine == MENU_LINE_CH_RX) ? chSetRx(freq) : chSetTx(freq)));

		if (taken)
		{
			chTypingLine = -1;
			freqEnterReset();
			keyToneInstead(MELODY_ACK_BEEP); // S6 1.5.2 (spec 5): a typed value that is taken
		}
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED) || KEYCHECK_PRESS(ev->keys, KEY_UP) || KEYCHECK_PRESS(ev->keys, KEY_DOWN))
	{
		chTypingLine = -1; // the old value stays
		freqEnterReset();
	}
	else
	{
		keyPressDoesNothing(ev); // S6 1.5.2
	}

	return true;
}

static int pageItems(menuPage_t p)
{
	int ids[NUM_MENU_LINE_VFO_ITEMS];
	int chIds[NUM_MENU_LINE_CH_ITEMS];

	switch (p)
	{
		case PAGE_CHANNEL:
			return s6ChannelSetupLines(chIsDigital(), chIds);
		case PAGE_DISPLAY:
			return NUM_MENU_LINE_DISPLAY_ITEMS;
		case PAGE_RADIO:
			return S6_MENU_LINE_RADIO_SHOWN(inVFO());
		case PAGE_LOCATION:
			return NUM_MENU_LINE_LOCATION_ITEMS;
		case PAGE_VFO:
			return s6VFOSetupLines(vfoIsDigital(), ids);
		default:
			return s6MenuLineTopShown(inVFO(), GPS_IS_FITTED());
	}
}

// The line shown at a position of the page (Radio and VFO Setup hide lines)
static int itemId(int pos)
{
	int ids[NUM_MENU_LINE_VFO_ITEMS];
	int chIds[NUM_MENU_LINE_CH_ITEMS];

	switch (page)
	{
		case PAGE_TOP:
			return s6MenuLineTopId(pos, inVFO(), GPS_IS_FITTED());
		case PAGE_CHANNEL:
			return ((pos < s6ChannelSetupLines(chIsDigital(), chIds)) ? chIds[pos] : MENU_LINE_CH_ZONE_SKIP);
		case PAGE_RADIO:
			return S6_MENU_LINE_RADIO_ID(pos, inVFO());
		case PAGE_VFO:
			return ((pos < s6VFOSetupLines(vfoIsDigital(), ids)) ? ids[pos] : MENU_LINE_VFO_POWER);
		default:
			return pos;
	}
}

static void openPage(menuPage_t p, int index)
{
	chTypingLine = -1; // S6 1.3.57: typing never carries over to another page
	page = p;
	menuDataGlobal.numItems = pageItems(p);
	menuDataGlobal.currentItemIndex = index;
	menuMainExitCode |= (MENU_STATUS_LIST_TYPE | MENU_STATUS_FORCE_FIRST);
}

// Called by the menu system when this menu is left (to the main screen, or by a screen opened from here)
static void menuMainExited(void *data)
{
	(void)data;
	chSave(); // S6 1.3.27: Channel Setup left by any way
	page = PAGE_TOP;
	if (scanChosen)
	{
		*(inVFO() ? &scanLeftVfo : &scanLeftChannel) = (scanWanted ? SCAN_LEFT_ON : SCAN_LEFT_OFF);
	}
	scanChosen = false;
	scanWanted = false;
}

// S6 1.5.2: the Scan line acts like every other line, whichever key leaves the menu. Every pass of the main loop: once the
// screen it was chosen on shows. Channels: also after a visit to the VFO (their scan outlasts it); the VFO's scan ends with it.
void menuMainScanPoll(void)
{
	int menu = menuSystemGetCurrentMenuNumber();
	scanLeft_t choice;

	if (menu == UI_VFO_MODE)
	{
		choice = scanLeftVfo;
		scanLeftVfo = SCAN_LEFT_NONE;
		if (choice != SCAN_LEFT_NONE)
		{
			uiVFOModeScanSet(choice == SCAN_LEFT_ON); // S6 1.3.26
		}
		return;
	}
	if (menu != UI_CHANNEL_MODE)
	{
		return; // the menu, or another screen, still shows
	}
	choice = scanLeftChannel;
	scanLeftChannel = SCAN_LEFT_NONE;
	scanLeftVfo = SCAN_LEFT_NONE;
	if ((choice != SCAN_LEFT_NONE) && ((choice == SCAN_LEFT_ON) != uiChannelModeScanIsOn()))
	{
		if (choice == SCAN_LEFT_ON)
		{
			uiEvent_t e = { .buttons = BUTTON_NONE, .keys = NO_KEYCODE, .rotary = 0, .function = FUNC_START_SCANNING, .events = FUNCTION_EVENT, .hasEvent = true, .time = ticksGetMillis() };

			menuSystemCallCurrentMenuTick(&e);
		}
		else
		{
			uiChannelModeScanTurnOff();
		}
	}
}

// S6 1.5.2: a private call was accepted, the scan is off: a Scan choice made in the menu before it does not turn it on again
void menuMainScanForget(void)
{
	scanChosen = false;
	scanWanted = false;
	scanLeftChannel = SCAN_LEFT_NONE;
	scanLeftVfo = SCAN_LEFT_NONE;
}

// S6 1.5.2: a line that opens something, or shows a value of the radio's own: the knob does nothing on it
static bool lineHasValue(int item)
{
	return (((page == PAGE_TOP) || ((page == PAGE_RADIO) && ((item == MENU_LINE_RADIO_VFO) || (item == MENU_LINE_RADIO_VFO_SETUP) || (item == MENU_LINE_RADIO_WIPE))) ||
			((page == PAGE_LOCATION) && ((item == MENU_LINE_LOCATION_INFO) || (item == MENU_LINE_LOCATION_MAG)))) == false);
}

static void changeValue(int pos, bool up)
{
	int item = itemId(pos);

	if (lineHasValue(item) == false)
	{
		keyToneInstead(MELODY_ERROR_BEEP);
		return;
	}

	if (page == PAGE_VFO)
	{
		vfoChangeValue(item, up);
	}
	else if (page == PAGE_CHANNEL)
	{
		chChangeValue(item, up);
	}
	else if (page == PAGE_DISPLAY)
	{
		switch (item)
		{
			case MENU_LINE_DISPLAY_MODE: // Day (the dark look) or Night (reds on black), kept across a power cycle
				uiDataGlobal.daytimeOverridden = (up ? NIGHT : DAY);
				settingsSetOptionBit(BIT_DISPLAY_MODE_SET, true);
				settingsSetOptionBit(BIT_DISPLAY_MODE_NIGHT, up);
				displayThemeResetToDefault();
				displayLightTrigger(true);
				break;

			case MENU_LINE_DISPLAY_DAY_BRIGHT:   // S6 1.3.32: each mode's own; seen at once in its own mode
			case MENU_LINE_DISPLAY_NIGHT_BRIGHT:
			{
				int mode = ((item == MENU_LINE_DISPLAY_DAY_BRIGHT) ? DAY : NIGHT);
				int value = s6BrightStep(nonVolatileSettings.displayBacklightPercentage[mode], up, 1);
				int timeoutMax;

				settingsSet(nonVolatileSettings.displayBacklightPercentage[mode], (int8_t)value);

				// The Timeout brightness stays under both
				timeoutMax = s6BrightTimeoutMax(nonVolatileSettings.displayBacklightPercentage[DAY], nonVolatileSettings.displayBacklightPercentage[NIGHT]);
				if (nonVolatileSettings.displayBacklightPercentageOff > timeoutMax)
				{
					settingsSet(nonVolatileSettings.displayBacklightPercentageOff, (int8_t)timeoutMax);
				}

				displayLightTrigger(true); // the current mode's brightness (the other mode's is kept for it)
				break;
			}

			case MENU_LINE_DISPLAY_TIMEOUT_BRIGHT: // S6 1.3.32: the level after the Light Time; shown while it is set
			{
				int value = s6BrightStep(nonVolatileSettings.displayBacklightPercentageOff, up, 0);
				int timeoutMax = s6BrightTimeoutMax(nonVolatileSettings.displayBacklightPercentage[DAY], nonVolatileSettings.displayBacklightPercentage[NIGHT]);

				value = ((value > timeoutMax) ? timeoutMax : value);
				settingsSet(nonVolatileSettings.displayBacklightPercentageOff, (int8_t)value);

				// The screen at that level until the next key (0 %, off: the screen stays lit, to be read)
				if ((value > 0) && (nonVolatileSettings.backlightMode != BACKLIGHT_MODE_NONE))
				{
					gpioSetDisplayBacklightIntensityPercentage((uint8_t)value);
				}
				else
				{
					displayLightTrigger(true);
				}
				break;
			}

			case MENU_LINE_DISPLAY_LIGHT_TIME:
			{
				int value = (((nonVolatileSettings.backLightTimeout / 5) * 5) + (up ? 5 : -5));

				value = ((value < 0) ? 0 : ((value > 120) ? 120 : value)); // S6 1.5.2: 0 = never off
				settingsSet(nonVolatileSettings.backLightTimeout, (uint8_t)value);
				break;
			}

			case MENU_LINE_DISPLAY_UNITS: // feet / mph / miles (default) or meters / km/h / km, kept across a power cycle
				settingsSetOptionBit(BIT_UNITS_METRIC, up);
				break;
		}
	}
	else if (page == PAGE_RADIO)
	{
		switch (item)
		{
			case MENU_LINE_RADIO_SCAN: // the zone in use; S6 1.3.26: on the VFO screen, the VFO's scan
				scanWanted = up;
				scanChosen = true;
				break;

			case MENU_LINE_RADIO_AUTO_LOCK: // in steps of 30 seconds, 0 is off
				if (up && (nonVolatileSettings.autolockTimer < 30))
				{
					settingsIncrement(nonVolatileSettings.autolockTimer, 1);
				}
				else if ((up == false) && (nonVolatileSettings.autolockTimer > 0))
				{
					settingsDecrement(nonVolatileSettings.autolockTimer, 1);
				}
				break;

			case MENU_LINE_RADIO_LEDS: // S6 1.3.29: right On, left Off (the option bit is "all LEDs disabled")
				settingsSetOptionBit(BIT_ALL_LEDS_DISABLED, (up == false));
				ledsEnabledChanged();
				break;

			case MENU_LINE_RADIO_BATT_SAVER: // S6 1.5.2: right On, left Off, at once
				settingsSet(nonVolatileSettings.ecoLevel, (uint8_t)(up ? 1 : 0));
				rxPowerSavingSetLevel(nonVolatileSettings.ecoLevel);
				break;
		}
	}
	else if ((page == PAGE_LOCATION) && (item == MENU_LINE_LOCATION_GPS)) // the receiver, kept across a power cycle
	{
		gpsSetEnabled(up);
	}
}

// The text of a line: the label, and the value (empty for a line that opens something)
static const char *lineText(int mNum, char *value, size_t valueSize)
{
	value[0] = 0;

	switch (page)
	{
		case PAGE_TOP:
			switch (mNum)
			{
				case MENU_LINE_TOP_LAST_HEARD:
					return "Last Heard"; // S6 1.3.62
				case MENU_LINE_TOP_CHANNEL:
					return "Channel Setup";
				case MENU_LINE_TOP_RADIO:
					return "Radio Setup";
				case MENU_LINE_TOP_DISPLAY:
					return "Display Setup";
				case MENU_LINE_TOP_CONTACTS:
					return "Contact Setup";
				case MENU_LINE_TOP_LOCATION:
					return "Location Setup";
				case MENU_LINE_TOP_ZONES:
					return "Zone Setup";
				case MENU_LINE_TOP_ABOUT:
					return "About";
			}
			break;

		case PAGE_DISPLAY:
			switch (mNum)
			{
				case MENU_LINE_DISPLAY_MODE:
					snprintf(value, valueSize, "%s", ((DAYTIME_CURRENT == NIGHT) ? "Night" : "Day"));
					return "Mode";
				case MENU_LINE_DISPLAY_DAY_BRIGHT:
					snprintf(value, valueSize, "%d%%", nonVolatileSettings.displayBacklightPercentage[DAY]);
					return "Day Bright";
				case MENU_LINE_DISPLAY_NIGHT_BRIGHT:
					snprintf(value, valueSize, "%d%%", nonVolatileSettings.displayBacklightPercentage[NIGHT]);
					return "Nite Bright"; // 16 characters with "100%" (the line holds 16)
				case MENU_LINE_DISPLAY_TIMEOUT_BRIGHT:
					snprintf(value, valueSize, "%d%%", nonVolatileSettings.displayBacklightPercentageOff);
					return "Timeout Brt"; // "Timeout Bright:100%" is 19 characters, the line holds 16
				case MENU_LINE_DISPLAY_LIGHT_TIME:
					snprintf(value, valueSize, "%us", nonVolatileSettings.backLightTimeout);
					return "Light Time";
				case MENU_LINE_DISPLAY_UNITS:
					snprintf(value, valueSize, "%s", (TYT_UNITS_METRIC() ? "m km/h" : "ft mph"));
					return "Units";
			}
			break;

		case PAGE_RADIO:
			switch (mNum)
			{
				case MENU_LINE_RADIO_SCAN:
					snprintf(value, valueSize, "%s", (scanWanted ? "On" : "Off"));
					return "Scan";
				case MENU_LINE_RADIO_AUTO_LOCK:
					if (nonVolatileSettings.autolockTimer == 0)
					{
						snprintf(value, valueSize, "Off");
					}
					else
					{
						snprintf(value, valueSize, "%u%smin", (nonVolatileSettings.autolockTimer / 2), ((nonVolatileSettings.autolockTimer & 0x01) ? ".5" : ""));
					}
					return "Auto Lock";
				case MENU_LINE_RADIO_LEDS:
					snprintf(value, valueSize, "%s", (settingsIsOptionBitSet(BIT_ALL_LEDS_DISABLED) ? "Off" : "On"));
					return "LEDs";
				case MENU_LINE_RADIO_BATT_SAVER:
					snprintf(value, valueSize, "%s", ((nonVolatileSettings.ecoLevel == 0) ? "Off" : "On"));
					return "Batt Saver";
				case MENU_LINE_RADIO_VFO:
					return (inVFO() ? "Channel" : "VFO");
				case MENU_LINE_RADIO_VFO_SETUP:
					return "VFO Setup";
				case MENU_LINE_RADIO_WIPE:
					return "Wipe Radio";
			}
			break;

		case PAGE_VFO:
			return vfoLineText(mNum, value, valueSize);

		case PAGE_CHANNEL:
			return chLineText(mNum, value, valueSize);

		case PAGE_LOCATION:
			switch (mNum)
			{
				case MENU_LINE_LOCATION_GPS:
					snprintf(value, valueSize, "%s", ((SETTINGS_GPS_MODE_GET(nonVolatileSettings) <= GPS_MODE_OFF) ? "Off" : "On"));
					return "GPS";
				case MENU_LINE_LOCATION_INFO:
					return "Location Info";
				case MENU_LINE_LOCATION_MAG: // S6 1.3.62: read-only; "Mag: " then the model's name, or "None"
				{
					char model[S6_WMM_LINE_NAME + 1];

					s6WmmLineValue(s6WmmStoreModel(), model, sizeof(model));
					snprintf(value, valueSize, " %s", model);
					return "Mag";
				}
			}
			break;
	}

	return "";
}

static void updateScreen(void)
{
	static const char *const titles[] = { NULL, "Display Setup", "Radio Setup", "Location Setup", "VFO Setup", NULL };
	char buf[SCREEN_LINE_BUFFER_SIZE];
	char name[20];
	int numItems = pageItems(page);

	// VFO Setup: a change of Type changes the lines that are shown
	menuDataGlobal.numItems = numItems;
	if (menuDataGlobal.currentItemIndex >= numItems)
	{
		menuDataGlobal.currentItemIndex = (numItems - 1);
	}

	displayClearBuf();
	if (page == PAGE_CHANNEL) // S6 1.3.27: the channel's name, so that it is plain which channel is edited
	{
		codeplugUtilConvertBufToString(chEdit.name, name, 16);
		menuDisplayTitle(name);
	}
	else
	{
		menuDisplayTitle((page == PAGE_TOP) ? currentLanguage->menu : titles[page]);
	}

	for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
	{
		char rightSide[SCREEN_LINE_BUFFER_SIZE];
		const char *leftSide;
		int mNum = menuGetMenuOffset(numItems, i);

		if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
		{
			continue;
		}
		else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
		{
			break;
		}

		leftSide = lineText(itemId(mNum), rightSide, sizeof(rightSide));

		// S6 1.3.53: a read-only value in grey (1.3.54: a channel's Type; the VFO's Type when it is SPDR; 1.5.2: a channel's Contact and RX Group)
		bool readOnly = (((page == PAGE_CHANNEL) && chLineReadOnly(itemId(mNum))) || ((page == PAGE_VFO) && vfoLineReadOnly(itemId(mNum))) ||
				((page == PAGE_LOCATION) && (itemId(mNum) == MENU_LINE_LOCATION_MAG))); // S6 1.3.62: the Mag line

		if ((page == PAGE_RADIO) && (itemId(mNum) == MENU_LINE_RADIO_WIPE)) // S6 1.3.29: in its own colour
		{
			menuDisplayEntryWipe(i, mNum, leftSide);
		}
		else if ((rightSide[0] != 0) && (leftSide[0] == 0))
		{
			// S6 1.3.42: a name line (Contact, RX Group): one space in, the whole name (15 characters) in the value colour
			snprintfCut(buf, sizeof(buf), " %s", rightSide);
			menuDisplayEntry(i, mNum, buf, 1, THEME_ITEM_FG_MENU_ITEM, (readOnly ? THEME_ITEM_FG_OPTIONS_VALUE_RO : THEME_ITEM_FG_OPTIONS_VALUE), THEME_ITEM_BG);
		}
		else if (rightSide[0] != 0)
		{
			snprintfCut(buf, sizeof(buf), "%s:%s", leftSide, rightSide);
			menuDisplayEntry(i, mNum, buf, (strlen(leftSide) + 1), THEME_ITEM_FG_MENU_ITEM,
					(readOnly ? THEME_ITEM_FG_OPTIONS_VALUE_RO : THEME_ITEM_FG_OPTIONS_VALUE), THEME_ITEM_BG);
		}
		else
		{
			menuDisplayEntry(i, mNum, leftSide, 0, THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_COLOUR_NONE, THEME_ITEM_BG);
		}
	}

	displayRender();
}

// Keep what was changed and go back to the main screen. With "Scan:On", the scan of the zone starts there
// (S6 1.3.19: with "Scan:Off" a scan that is on is turned off).
static void leaveToMainScreen(void)
{
	tytChannelPowerSave(); // a channel's own power stays too
	menuDataGlobal.currentItemIndex = ((page == PAGE_TOP) ? menuDataGlobal.currentItemIndex : topIndex); // the menu opens there next time
	menuSystemPopAllAndDisplayRootMenu(); // calls menuMainExited()
}

void menuMainOpenOnVfoSetup(void)
{
	openOnVfoSetup = true;
}

// "VFO" on the channel screen, "Channel" on the VFO screen
static void switchVFOAndChannel(void)
{
	tytChannelPowerSave();
	menuDataGlobal.currentItemIndex = s6MenuLineTopPos(MENU_LINE_TOP_RADIO, (inVFO() == false), GPS_IS_FITTED()); // the menu opens on "Radio Setup" next time (on the other screen: Channel Setup shows on one only)

	if (inVFO())
	{
		// As the red key of the VFO screen does
		if ((trxGetMode() == RADIO_MODE_DIGITAL) && (audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF))
		{
			HRC6000ClearActiveDMRID();
		}

		menuSystemPopAllAndDisplaySpecificRootMenu(UI_CHANNEL_MODE, true);
	}
	else
	{
		menuSystemPopAllAndDisplaySpecificRootMenu(UI_VFO_MODE, true);
	}
}

static void handleGreen(void)
{
	int item = itemId(menuDataGlobal.currentItemIndex);

	switch (page)
	{
		case PAGE_TOP:
			switch (item)
			{
				case MENU_LINE_TOP_CHANNEL:
					if (chOpen())
					{
						topIndex = menuDataGlobal.currentItemIndex;
						openPage(PAGE_CHANNEL, 0);
						updateScreen();
					}
					break;
				case MENU_LINE_TOP_LAST_HEARD: // S6 1.3.62
					menuSystemPushNewMenu(MENU_LAST_HEARD);
					break;
				case MENU_LINE_TOP_ZONES:
					menuSystemPushNewMenu(MENU_ZONE_LIST);
					break;
				case MENU_LINE_TOP_CONTACTS:
					menuSystemPushNewMenu(MENU_CONTACT_LIST);
					break;
				case MENU_LINE_TOP_RADIO:
					topIndex = menuDataGlobal.currentItemIndex;
					openPage(PAGE_RADIO, 0);
					updateScreen();
					break;
				case MENU_LINE_TOP_DISPLAY: // S6 1.3.29: a page of the top list again
					topIndex = menuDataGlobal.currentItemIndex;
					openPage(PAGE_DISPLAY, 0);
					updateScreen();
					break;
				case MENU_LINE_TOP_LOCATION:
					topIndex = menuDataGlobal.currentItemIndex;
					openPage(PAGE_LOCATION, 0);
					updateScreen();
					break;
				case MENU_LINE_TOP_ABOUT:
					menuSystemPushNewMenu(MENU_ABOUT); // the brand screen with the firmware version
					break;
			}
			break;

		case PAGE_RADIO:
			if (item == MENU_LINE_RADIO_VFO)
			{
				switchVFOAndChannel();
			}
			else if (item == MENU_LINE_RADIO_VFO_SETUP)
			{
				openPage(PAGE_VFO, 0);
				updateScreen();
			}
			else if (item == MENU_LINE_RADIO_WIPE)
			{
				menuSystemPushNewMenu(MENU_AES_KEYS); // the "Wipe Radio?" screen (hold Green 5 seconds)
			}
			else
			{
				leaveToMainScreen();
			}
			break;

		case PAGE_LOCATION:
			if (item == MENU_LINE_LOCATION_INFO)
			{
				menuSystemPushNewMenu(MENU_GPS); // 1/2 signal and satellites, 2/2 position
			}
			else if (item == MENU_LINE_LOCATION_MAG)
			{
				tytButtonsPressDoesNothing(true); // S6 1.3.62: read-only; Green does nothing here
			}
			else
			{
				leaveToMainScreen();
			}
			break;

		default: // a value: Green keeps it and leaves the menu
			leaveToMainScreen();
			break;
	}
}

static void handleEvent(uiEvent_t *ev)
{
	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		updateScreen();
		return;
	}

	if ((ev->events & KEY_EVENT) == 0)
	{
		return;
	}

	// S6 1.3.27: typing a frequency in Channel Setup; 1.3.57: and in VFO Setup
	if (((page == PAGE_CHANNEL) || (page == PAGE_VFO)) && chTypingKey(ev, itemId(menuDataGlobal.currentItemIndex)))
	{
		bool moved = (KEYCHECK_PRESS(ev->keys, KEY_UP) || KEYCHECK_PRESS(ev->keys, KEY_DOWN));

		if (moved == false)
		{
			updateScreen();
			return;
		}
	}

	if (KEYCHECK_PRESS(ev->keys, KEY_DOWN))
	{
		menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, pageItems(page));
		menuMainExitCode |= MENU_STATUS_LIST_TYPE;
		updateScreen();
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_UP))
	{
		menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, pageItems(page));
		menuMainExitCode |= MENU_STATUS_LIST_TYPE;
		updateScreen();
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_RIGHT))
	{
		changeValue(menuDataGlobal.currentItemIndex, true);
		updateScreen();
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_LEFT))
	{
		changeValue(menuDataGlobal.currentItemIndex, false);
		updateScreen();
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		handleGreen();
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		tytChannelPowerSave(); // a channel's own power stays too

		if (page == PAGE_VFO)
		{
			// S6 1.3.26: Red from VFO Setup goes to the menu's top page; Red there back to the VFO screen
			openPage(PAGE_TOP, topIndex);
			updateScreen();
		}
		else if (page == PAGE_CHANNEL) // S6 1.3.27: the channel is saved, back to the top page
		{
			chSave();
			openPage(PAGE_TOP, topIndex);
			updateScreen();
		}
		else if (page != PAGE_TOP)
		{
			openPage(PAGE_TOP, topIndex); // back one level, to the line that opened the page
			updateScreen();
		}
		else
		{
			menuSystemPopPreviousMenu(); // calls menuMainExited()
		}
	}
	else
	{
		menuKeyDoesNothing(ev); // S6 1.5.2 (spec 5.1 no. 8): in the menus too
	}
}

menuStatus_t menuMain(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		// Opened from the main screen (the page is back to the top list), or back from a screen opened here
		// (Zones, Contacts, About, Wipe Radio, Location Info): the menu system restores the line.
		if (page == PAGE_TOP)
		{
			// S6 1.3.19: the item shows whether the scan is on (1.3.26: the VFO's on the VFO screen)
			if (scanChosen == false) // a choice stays while a screen opened from the menu shows
			{
				scanWanted = (inVFO() ? uiVFOModeScanIsOn() : uiChannelModeScanIsOn());
			}
			topIndex = ((menuDataGlobal.currentItemIndex < pageItems(PAGE_TOP)) ? menuDataGlobal.currentItemIndex : 0);
			menuDataGlobal.currentItemIndex = topIndex;

			// S6 1.3.26: "Menu in VFO opens right to VFO setup"
			if (openOnVfoSetup && inVFO())
			{
				topIndex = s6MenuLineTopPos(MENU_LINE_TOP_RADIO, true, GPS_IS_FITTED());
				openPage(PAGE_VFO, 0);
			}
		}
		else if (menuDataGlobal.currentItemIndex >= pageItems(page))
		{
			menuDataGlobal.currentItemIndex = 0;
		}
		openOnVfoSetup = false;

		menuDataGlobal.numItems = pageItems(page);
		menuSystemRegisterExitCallback(menuMainExited, NULL);
		updateScreen();
		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}

	menuMainExitCode = MENU_STATUS_SUCCESS;

	if (ev->hasEvent)
	{
		handleEvent(ev);
	}

	return menuMainExitCode;
}
