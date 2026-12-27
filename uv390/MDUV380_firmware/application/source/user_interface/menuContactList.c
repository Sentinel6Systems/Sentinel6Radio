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
#include "functions/s6_contacts.h"

// S6 1.5.2: Contact Setup (MENU_CONTACT_LIST) only shows the contacts of the codeplug: one list of all types, in the CPS's order,
// an icon before each name. Nothing in it is selected, for any screen it is opened from.
// The quick list (MENU_CONTACT_QUICKLIST, Side Button 2 + #) chooses the VFO's group; it opens in the VFO only.
static void updateScreen(bool isFirstRun);
static void handleEvent(uiEvent_t *ev);

static CodeplugContact_t     contact;

static const char *const ICON_PERSON[] = { "....##....", "...####...", "...####...", "....##....", "..........", "..######..", ".########.", ".########.", ".########.", NULL };
static const char *const ICON_GROUP[] = { ".##....##.", "####..####", "####..####", ".##....##.", "..........", "####..####", "####..####", "####..####", "####..####", NULL }; // also All Call

static uint32_t contactCallType = CONTACT_CALLTYPE_TG;
static menuStatus_t menuContactListExitCode = MENU_STATUS_SUCCESS;

// Apply contact + its TS on selection for TX (the VFO's quick list)
static void overrideWithSelectedContact(void)
{
	menuPrivateCallClear();
	if (vfoPrivateCallIsOn())
	{
		vfoPrivateCallEnd(); // S6 1.5.2: the caller's time slot goes with the call
	}
	setOverrideTGorPC(contactListContactData.tgNumber, (contactListContactData.callType == CONTACT_CALLTYPE_PC));
	// Contact has a TS override set
	if ((contactListContactData.reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00)
	{
		int ts = ((contactListContactData.reserve1 & CODEPLUG_CONTACT_FLAG_TS_OVERRIDE_TIMESLOT_MASK) >> 1);
		trxSetDMRTimeSlot(ts, true);
		tsSetManualOverride((CHANNEL_VFO_A + nonVolatileSettings.currentVFONumber), (ts + 1));
	}
}

static bool isContactSetup(void)
{
	return (menuSystemGetCurrentMenuNumber() == MENU_CONTACT_LIST);
}

// The contact on line n (from 0) of the list, all types or the one type of the quick list; its index, 0: none
static int contactOnLine(int n, CodeplugContact_t *c)
{
	if (isContactSetup())
	{
		s6ContactIter_t it;
		s6ContactEntry_t entry;

		s6ContactsIterStart(&it, n);
		return ((s6ContactsIterNext(&it, &entry) && codeplugContactGetDataForIndex(entry.index, c)) ? entry.index : 0);
	}

	return codeplugContactGetDataForNumberInType(n + 1, contactCallType, c);
}

// S6 1.3.24: the DTMF contact list is gone: this list is the DMR contacts only
static void reloadContactList(void)
{
	menuDataGlobal.numItems = (isContactSetup() ? s6ContactsTotal() : codeplugContactsGetCount(contactCallType));

	if (menuDataGlobal.numItems > 0)
	{
		if (menuDataGlobal.currentItemIndex >= menuDataGlobal.numItems)
		{
			menuDataGlobal.currentItemIndex = 0;
		}
		uiDataGlobal.currentSelectedContactIndex = contactOnLine(menuDataGlobal.currentItemIndex, &contactListContactData);
	}
	else
	{
		uiDataGlobal.currentSelectedContactIndex = 0;
	}
}

menuStatus_t menuContactList(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		if (uiDataGlobal.currentSelectedContactIndex == 0)
		{
			contactCallType = CONTACT_CALLTYPE_TG;
		}
		else
		{
			codeplugContactGetDataForIndex(uiDataGlobal.currentSelectedContactIndex, &contactListContactData);
			contactCallType = contactListContactData.callType;
		}

		reloadContactList();
		updateScreen(true);
		menuContactListExitCode = (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}
	else
	{
		menuContactListExitCode = MENU_STATUS_SUCCESS;

		if (ev->hasEvent)
		{
			handleEvent(ev);
		}
	}

	return menuContactListExitCode;
}

static void updateScreen(bool isFirstRun)
{
	char nameBuf[33];
	int mNum;
	int idx;
	const char *calltypeName[] = { currentLanguage->group_call, currentLanguage->private_call, currentLanguage->all_call };

	displayClearBuf();
	menuDisplayTitle(isContactSetup() ? currentLanguage->contacts : calltypeName[contactCallType]);

	if (menuDataGlobal.numItems == 0)
	{
		displayThemeApply(THEME_ITEM_FG_WARNING_NOTIFICATION, THEME_ITEM_BG);
		displayPrintCentered((DISPLAY_SIZE_Y / 2), currentLanguage->list_empty, FONT_SIZE_3);
		displayThemeResetToDefault();
	}
	else
	{
		for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
		{
			mNum = menuGetMenuOffset(menuDataGlobal.numItems, i);
			if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
			{
				continue;
			}
			else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
			{
				break;
			}

			idx = contactOnLine(mNum, &contact);

			if (idx > 0)
			{
				codeplugUtilConvertBufToString(contact.name, nameBuf, 16); // need to convert to zero terminated string
				if (isContactSetup())
				{
					menuDisplayEntryIcon(i, mNum, ((contact.callType == CONTACT_CALLTYPE_PC) ? ICON_PERSON : ICON_GROUP), nameBuf);
				}
				else
				{
					menuDisplayEntry(i, mNum, (char*) nameBuf, 0, THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_COLOUR_NONE, THEME_ITEM_BG);
				}
			}
		}
	}

	displayRender();
}

static void handleEvent(uiEvent_t *ev)
{
	bool isQuickList = ((menuSystemGetCurrentMenuNumber() == MENU_CONTACT_QUICKLIST) && (menuSystemGetRootMenuNumber() != UI_CHANNEL_MODE));

	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		updateScreen(false);
		return;
	}

	if (KEYCHECK_PRESS(ev->keys, KEY_DOWN))
	{
		menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, menuDataGlobal.numItems);
		uiDataGlobal.currentSelectedContactIndex = contactOnLine(menuDataGlobal.currentItemIndex, &contactListContactData);
		updateScreen(false);
		menuContactListExitCode |= MENU_STATUS_LIST_TYPE;
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_UP))
	{
		menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, menuDataGlobal.numItems);
		uiDataGlobal.currentSelectedContactIndex = contactOnLine(menuDataGlobal.currentItemIndex, &contactListContactData);
		updateScreen(false);
		menuContactListExitCode |= MENU_STATUS_LIST_TYPE;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_HASH) && (isContactSetup() == false))
	{
		contactCallType = (contactCallType + 1) % (CONTACT_CALLTYPE_ALL + 1);
		reloadContactList();
		updateScreen(false);
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		if (isQuickList && (menuDataGlobal.numItems > 0) && (trxGetMode() == RADIO_MODE_DIGITAL))
		{
			overrideWithSelectedContact();
			uiDataGlobal.currentSelectedContactIndex = 0;
			menuSystemPopAllAndDisplayRootMenu();
		}
		else
		{
			menuContactListExitCode |= MENU_STATUS_ERROR;
		}
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		uiDataGlobal.currentSelectedContactIndex = 0;
		menuSystemPopPreviousMenu();
	}
	else if (KEYCHECK_SHORTUP_NUMBER(ev->keys) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2)))
	{
		if (isQuickList && (menuDataGlobal.numItems > 0))
		{
			saveQuickkeyContactIndex(ev->keys.key, (uint16_t)contactListContactData.NOT_IN_CODEPLUGDATA_indexNumber);
		}
		else
		{
			menuContactListExitCode |= MENU_STATUS_ERROR;
		}
	}
	else
	{
		menuKeyDoesNothing(ev); // S6 1.5.2
	}
}
