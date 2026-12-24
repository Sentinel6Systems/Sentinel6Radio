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

#include "functions/s6_talk_permit.h"
#include <math.h>
#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
#include "hardware/EEPROM.h"
#endif
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiTelemetry.h"
#include "user_interface/uiHomeScreen.h"
#include "crypto/dmr_aes_hook.h"
#include "functions/s6_lastheard_radio.h" // S6 1.3.62
#include "crypto/dmr_aes.h" // S6 1.3.22: dmr_aes_key_ptr()
#include "functions/s6_shown.h" // S6 1.3.22
#include "io/LEDs.h"
#include "functions/s6_battery.h" // S6 1.3.43: the shown battery percent // S6 1.3.42: ledsGreenShouldBeOn(), the key icon's receive traffic
#include "functions/s6_spdr_channel.h" // S6 1.3.34: the SPDR badge
#include "functions/s6_spdr_rx.h" // S6 1.3.36: the down arrow during an SPDR call
#include "functions/s6_spdr_card.h" // S6 1.3.40 (M18): the CALL card follows the SPDR call
#include "functions/s6_caller_name.h" // S6 1.3.41: the caller's name whole on the CALL card
#include "hardware/SPI_Flash.h"
#include "functions/trx.h"
#include "functions/rxPowerSaving.h"
#if defined(PLATFORM_MD9600) || defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#include "interfaces/batteryAndPowerManagement.h"
#include "hardware/radioHardwareInterface.h"
#endif

#if defined(HAS_GPS)
#if defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#include "interfaces/gps.h"

// S6 1.3.24: the voice prompts are gone; their flash area (address kept) is the second part of the DMR ID database
const uint32_t VOICE_PROMPTS_FLASH_HEADER_ADDRESS = 0x8F400 + FLASH_ADDRESS_OFFSET;
#endif
#endif

#if !defined(SQUARE)
#define SQUARE(a) ((a) * (a))
#endif

static const uint8_t DECOMPRESS_LUT[64] = { ' ', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z', '.' };

#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
static  __attribute__((section(".ccmram")))
#else // MD9600 and MK22
static  __attribute__((section(".data.$RAM2")))
#endif
LinkItem_t callsList[NUM_LASTHEARD_STORED];

#if defined(HAS_TELEMETRY)
// Signal strength of each entry of the Last Heard list (dBm, 0 means unknown), indexed like callsList[].
// It is not part of LinkItem_t to keep the size of the firmware binary: this section is not stored in the Flash.
static int8_t callsListRssi[NUM_LASTHEARD_STORED];   // main RAM: CCM is full in the DMR_DATA build
#endif

static uint32_t dmrIdDataArea_1_Size;
const uint32_t DMRID_HEADER_LENGTH = 0x0C;
const uint32_t DMRID_MEMORY_LOCATION_1 = 0x30000 + FLASH_ADDRESS_OFFSET;
const uint32_t DMRID_MEMORY_LOCATION_2 = 0xB8000 + FLASH_ADDRESS_OFFSET;
uint32_t dmrIDDatabaseMemoryLocation2 = DMRID_MEMORY_LOCATION_2;

static dmrIDsCache_t dmrIDsCache;
static uint32_t lastTG = 0;

volatile uint32_t lastID = 0;// This needs to be volatile as lastHeardClearLastID() is called from an ISR
LinkItem_t *LinkHead = callsList;

DECLARE_SMETER_ARRAY(rssiMeterHeaderBar, DISPLAY_SIZE_X);

static uint32_t DMRID_IdLength = 4U;

static uint8_t bufferTA[32] = { 0 };
static uint8_t blocksTA = 0x00;
static bool overrideTA = false;
static bool contactDefinedForTA = false; // lockout TA data storage until a valid DMR ID is received.

static void dmrDbTextDecode(uint8_t *compressedBufIn, uint8_t *decompressedBufOut, int compressedSize);

// Set TS manual override
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
// ts: 1, 2, TS_NO_OVERRIDE
void tsSetManualOverride(Channel_t chan, int8_t ts)
{
	uint16_t tsOverride = nonVolatileSettings.tsManualOverride;

	// Clear TS override for given channel
	tsOverride &= ~(0x03 << (2 * ((int8_t)chan)));
	if (ts != TS_NO_OVERRIDE)
	{
		// Set TS override for given channel
		tsOverride |= (ts << (2 * ((int8_t)chan)));
	}

	settingsSet(nonVolatileSettings.tsManualOverride, tsOverride);
}

// Set TS manual override from contact TS override
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
// contact: apply TS override from contact setting
void tsSetFromContactOverride(Channel_t chan, CodeplugContact_t *contact)
{
	if ((contact->reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00)
	{
		tsSetManualOverride(chan, (((contact->reserve1 & CODEPLUG_CONTACT_FLAG_TS_OVERRIDE_TIMESLOT_MASK) >> 1) + 1));
	}
	else
	{
		tsSetManualOverride(chan, TS_NO_OVERRIDE);
	}
}

// Get TS override value
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
// returns (TS + 1, 0 no override)
int8_t tsGetManualOverride(Channel_t chan)
{
	return (nonVolatileSettings.tsManualOverride >> (2 * (int8_t)chan)) & 0x03;
}

// Get manually overridden TS, if any, from currentChannelData
// returns (TS + 1, 0 no override)
int8_t tsGetManualOverrideFromCurrentChannel(void)
{
	Channel_t chan = (((currentChannelData->NOT_IN_CODEPLUG_flag & 0x01) == 0x01) ?
			(((currentChannelData->NOT_IN_CODEPLUG_flag & 0x02) == 0x02) ? CHANNEL_VFO_B : CHANNEL_VFO_A) : CHANNEL_CHANNEL);

	return tsGetManualOverride(chan);
}

// Check if TS is overrode
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
// returns true on overrode for the specified channel
bool tsIsManualOverridden(Channel_t chan)
{
	return (nonVolatileSettings.tsManualOverride & (0x03 << (2 * ((int8_t)chan))));
}

// Keep track of an override when the selected contact has a TS override set
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
void tsSetContactHasBeenOverriden(Channel_t chan, bool isOverriden)
{
	uint16_t tsOverride = nonVolatileSettings.tsManualOverride;

	if (isOverriden)
	{
		tsOverride |= (1 << ((3 * 2) + ((int8_t)chan)));
	}
	else
	{
		tsOverride &= ~(1 << ((3 * 2) + ((int8_t)chan)));
	}

	settingsSet(nonVolatileSettings.tsManualOverride, tsOverride);
}

// Get TS override status, of a selected contact which have a TS override set
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
bool tsIsContactHasBeenOverriddenFromCurrentChannel(void)
{
	Channel_t chan = (((currentChannelData->NOT_IN_CODEPLUG_flag & 0x01) == 0x01) ?
			(((currentChannelData->NOT_IN_CODEPLUG_flag & 0x02) == 0x02) ? CHANNEL_VFO_B : CHANNEL_VFO_A) : CHANNEL_CHANNEL);

	return tsIsContactHasBeenOverridden(chan);
}

// Get manual TS override of the selected contact (which has a TS override set)
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
bool tsIsContactHasBeenOverridden(Channel_t chan)
{
	return (nonVolatileSettings.tsManualOverride >> ((3 * 2) + (int8_t)chan)) & 0x01;
}

bool isQSODataAvailableForCurrentTalker(void)
{
	LinkItem_t *item = NULL;
	uint32_t rxID = HRC6000GetReceivedSrcId();

	// We're in digital mode, RXing, and current talker is already at the top of last heard list,
	// hence immediately display complete contact/TG info on screen
	if ((trxTransmissionEnabled == false) && ((trxGetMode() == RADIO_MODE_DIGITAL) && (rxID != 0) && (lastID != 0) && (HRC6000GetReceivedTgOrPcId() != 0)) &&
			(audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF)
			&& HRC6000CheckTalkGroupFilter() &&
			(((item = lastHeardFindInList(rxID)) != NULL) && (item == LinkHead)))
	{
		return true;
	}

	return false;
}

#if 0
int alignFrequencyToStep(int freq, int step)
{
	int r = freq % step;

	return (r ? freq + (step - r) : freq);
}
#endif

/*
 * Remove space at the end of the array, and return pointer to first non space character
 */
char *chomp(char *str)
{
	char *sp = str, *ep = str;

	while (*ep != '\0')
	{
		ep++;
	}

	// Spaces at the end
	while (ep > str)
	{
		if (*ep == '\0')
		{
		}
		else if (*ep == ' ')
		{
			*ep = '\0';
		}
		else
		{
			break;
		}

		ep--;
	}

	// Spaces at the beginning
	while (*sp == ' ')
	{
		sp++;
	}

	return sp;
}

int32_t getFirstSpacePos(const char *str)
{
	char *p = (char *)str;

	while(*p != '\0')
	{
		if (*p == ' ')
		{
			return (p - str);
		}

		p++;
	}

	return -1;
}

void lastHeardInitList(void)
{
	LinkHead = callsList;

#if defined(HAS_TELEMETRY)
	memset(callsListRssi, 0x00, sizeof(callsListRssi));
#endif

	for(int i = 0; i < NUM_LASTHEARD_STORED; i++)
	{
		callsList[i].id = 0;
		callsList[i].talkGroupOrPcId = 0;
		callsList[i].contact[0] = 0;
		callsList[i].contactIsName = false;
		callsList[i].talkgroup[0] = 0;
		callsList[i].talkerAlias[0] = 0;
		callsList[i].locationLat = NAN;
		callsList[i].locationLon = NAN;
		callsList[i].time = 0;
		callsList[i].receivedTS = 0;
		callsList[i].dmrMode = DMR_MODE_AUTO;
		callsList[i].rxAGCGain = 0U;

		if (i == 0)
		{
			callsList[i].prev = NULL;
		}
		else
		{
			callsList[i].prev = &callsList[i - 1];
		}

		if (i < (NUM_LASTHEARD_STORED - 1))
		{
			callsList[i].next = &callsList[i + 1];
		}
		else
		{
			callsList[i].next = NULL;
		}
	}

	uiDataGlobal.lastHeardCount = 0;
}

void lastHeardSetRssi(const LinkItem_t *item, int dBm)
{
#if defined(HAS_TELEMETRY)
	if ((item >= &callsList[0]) && (item <= &callsList[NUM_LASTHEARD_STORED - 1]))
	{
		callsListRssi[item - &callsList[0]] = (int8_t)CLAMP(dBm, -127, -1);
	}
#endif
}

int lastHeardGetRssi(const LinkItem_t *item)
{
#if defined(HAS_TELEMETRY)
	if ((item >= &callsList[0]) && (item <= &callsList[NUM_LASTHEARD_STORED - 1]))
	{
		return callsListRssi[item - &callsList[0]];
	}
#endif

	return 0;
}

LinkItem_t *lastHeardFindInList(uint32_t id)
{
	LinkItem_t *item = LinkHead;

	while (item->next != NULL)
	{
		if (item->id == id)
		{
			// found it
			return item;
		}
		item = item->next;
	}
	return NULL;
}

// returns pointer to maidenheadBuffer
uint8_t *coordsToMaidenhead(uint8_t *maidenheadBuffer, double latitude, double longitude)
{
	double l, l2;
	uint8_t c;

	l = longitude;

	for (uint8_t i = 0; i < 2; i++)
	{
		l = l / ((i == 0) ? 20.0 : 10.0) + 9.0;
		c = (uint8_t) l;
		maidenheadBuffer[0 + i] = c + 'A';
		l2 = c;
		l -= l2;
		l *= 10.0;
		c = (uint8_t) l;
		maidenheadBuffer[2 + i] = c + '0';
		l2 = c;
		l -= l2;
		l *= 24.0;
		c = (uint8_t) l;
		maidenheadBuffer[4 + i] = c + 'A';

#if 0
		if (extended)
		{
			l2 = c;
			l -= l2;
			l *= 10.0;
			c = (uint8_t) l;
			maidenheadBuffer[6 + i] = c + '0';
			l2 = c;
			l -= l2;
			l *= 24.0;
			c = (uint8_t) l;
			maidenheadBuffer[8 + i] = c + (extended ? 'A' : 'a');
			l2 = c;
			l -= l2;
			l *= 10.0;
			c = (uint8_t) l;
			maidenheadBuffer[10 + i] = c + '0';
			l2 = c;
			l -= l2;
			l *= 24.0;
			c = (uint8_t) l;
			maidenheadBuffer[12 + i] = c + (extended ? 'A' : 'a');
		}
#endif

		l = latitude;
	}

#if 0
	maidenheadBuffer[extended ? 14 : 6] = '\0';
#else
	maidenheadBuffer[6] = '\0';
#endif

	return maidenheadBuffer;
}

static void buildMaidenHead(char *maidenheadBuffer, uint32_t intPartLat, uint32_t decPartLat, bool isSouthern, uint32_t intPartLon, uint32_t decPartLon, bool isWestern)
{
	double latitude = intPartLat + (decPartLat * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32_DOUBLE);
	double longitude = intPartLon + (decPartLon * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32_DOUBLE);

	if (isSouthern)
	{
		latitude *= -1;
	}

	if (isWestern)
	{
		longitude *= -1;
	}

	coordsToMaidenhead((uint8_t *)maidenheadBuffer, latitude, longitude);
}

void buildLocationAndMaidenheadStrings(char *locationBufferOrNull, char *maidenheadBufferOrNull, bool locIsValid)
{
	if (locIsValid)
	{
		bool southernHemisphere = ((nonVolatileSettings.location.lat & 0x80000000) != 0);
		bool westernHemisphere  = ((nonVolatileSettings.location.lon & 0x80000000) != 0);
		uint32_t intPartLat     = (nonVolatileSettings.location.lat & 0x7FFFFFFF) >> 23;
		uint32_t decPartLat     = (nonVolatileSettings.location.lat & 0x7FFFFF);
		uint32_t intPartLon     = (nonVolatileSettings.location.lon & 0x7FFFFFFF) >> 23;
		uint32_t decPartLon     = (nonVolatileSettings.location.lon & 0x7FFFFF);

		if (maidenheadBufferOrNull)
		{
			buildMaidenHead(maidenheadBufferOrNull, intPartLat, decPartLat, southernHemisphere, intPartLon, decPartLon, westernHemisphere);
		}

		if (locationBufferOrNull)
		{
			snprintf(locationBufferOrNull, LOCATION_TEXT_BUFFER_SIZE, "%02u.%04u%c %03u.%04u%c",
					intPartLat, decPartLat/10, currentLanguageGetSymbol(southernHemisphere ? SYMBOLS_SOUTH : SYMBOLS_NORTH),
					intPartLon, decPartLon/10, currentLanguageGetSymbol(westernHemisphere ? SYMBOLS_WEST : SYMBOLS_EAST));
		}
	}
	else
	{
		if (locationBufferOrNull)
		{
			snprintf(locationBufferOrNull, LOCATION_TEXT_BUFFER_SIZE, "%s", "??.???? ???.????");
		}

		if (maidenheadBufferOrNull)
		{
			maidenheadBufferOrNull[0] = 0;
		}
	}
}

double latLonFixed24ToDouble(uint32_t fixedVal)
{
	// Bit 23 is the sign
	// Bits 22 to 15 (8 bits) are the integer part
	// Lower 15 bits are the decimal.
	double intPart = (fixedVal & 0x7FFFFF) >> 15;
	double decimalPart = (fixedVal & 0x7FFF);
	double result = (intPart + (decimalPart * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_24_DOUBLE));

	return ((fixedVal & 0x800000) ? -result : result);
}

uint32_t latLonDoubleToFixed24(double value)
{
	double intPart;
	int decimalPart = abs((int)(modf(value, &intPart) * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_24));
	uint32_t fixedVal = (abs((int)intPart) << 15) + decimalPart;

	if (value < 0.0)
	{
		fixedVal |= 0x800000;// set MSB to indicate negative number
	}

	return fixedVal;
}

double latLonFixed32ToDouble(uint32_t fixedVal)
{
	// MS bit is the sign
	// Bits 30 to 23 (8 bits) are the integer part
	// Lower 23 bits are the fixed point to the right of the point.
	double intPart = (fixedVal & 0x7FFFFFFF) >> 23;
	double decimalPart = (fixedVal & 0x7FFFFF);
	double result = (intPart + (decimalPart * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32_DOUBLE));

	return ((fixedVal & 0x80000000) ? -result : result);
}

uint32_t latLonDoubleToFixed32(double value)
{
	double intPart;
	int decimalPart = abs((int)(modf(value, &intPart) * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32));
	uint32_t fixedVal = (abs((int)intPart) << 23) + decimalPart;

	if (value < 0.0)
	{
		fixedVal |= 0x80000000;// set MSB to indicate negative number
	}

	return fixedVal;
}

double distanceToLocation(double latitude, double longitude)
{
	return distanceBetweenTwoCoords(latitude, longitude, settingsLocationGetLatitude(), settingsLocationGetLongitude(), true);
}

double distanceBetweenTwoCoords(double lat1, double lon1, double lat2, double lon2, bool inKm)
{
	// returns distance in meters between two positions, both specified
	// as signed decimal-degrees latitude and longitude. Uses great-circle
	// distance computation for hypothetical sphere of radius 6372795 meters.
	// Because Earth is no exact sphere, rounding errors may be up to 0.5%.
	// Courtesy of Maarten Lamers

	double mToKm = (inKm ? 1E-3 : 1E0);

	double delta = ((lon1 - lon2) * DEG_TO_RAD);
	double sdlon = sin(delta);
	double cdlon = cos(delta);
	lat1 = (lat1 * DEG_TO_RAD);
	lat2 = (lat2 * DEG_TO_RAD);
	double slat1 = sin(lat1);
	double clat1 = cos(lat1);
	double slat2 = sin(lat2);
	double clat2 = cos(lat2);
	delta = (clat1 * slat2) - (slat1 * clat2 * cdlon);
	delta = SQUARE(delta);
	delta += SQUARE(clat2 * sdlon);
	delta = sqrt(delta);
	double denom = (slat1 * slat2) + (clat1 * clat2 * cdlon);
	delta = atan2(delta, denom);

	return ((delta * 6372795) * mToKm);
}

double courseTo(double lat1, double lon1, double lat2, double lon2)
{
	// returns course in degrees (North=0, West=270) from position 1 to position 2,
	// both specified as signed decimal-degrees latitude and longitude.
	// Because Earth is no exact sphere, calculated course may be off by a tiny fraction.
	// Courtesy of Maarten Lamers
	double dlon = ((lon2 - lon1) * DEG_TO_RAD);
	lat1 = (lat1 * DEG_TO_RAD);
	lat2 = (lat2 * DEG_TO_RAD);
	double a1 = sin(dlon) * cos(lat2);
	double a2 = sin(lat1) * cos(lat2) * cos(dlon);
	a2 = cos(lat1) * sin(lat2) - a2;
	a2 = atan2(a1, a2);

	if (a2 < 0.0)
	{
		a2 += TWO_PI;
	}

	return (a2 * RAD_TO_DEG);
}

static double roundPosition(double val)
{
	return ((double)((int)((val * 10000) + ((val > 0 ) ? 0.5 : -0.5)))) / 10000;
}

static void decodeGPSPosition(uint8_t *data, double *latitude, double *longitude)
{
#if 0
	uint8_t errorI = (data[2U] & 0x0E) >> 1U;
	const char* error;
	switch (errorI) {
	case 0U:
		error = "< 2m";
		break;
	case 1U:
		error = "< 20m";
		break;
	case 2U:
		error = "< 200m";
		break;
	case 3U:
		error = "< 2km";
		break;
	case 4U:
		error = "< 20km";
		break;
	case 5U:
		error = "< 200km";
		break;
	case 6U:
		error = "> 200km";
		break;
	default:
		error = "not known";
		break;
	}
#endif

	int32_t longitudeI = ((data[2U] & 0x01U) << 31) | (data[3U] << 23) | (data[4U] << 15) | (data[5U] << 7);
	longitudeI >>= 7;

	int32_t latitudeI = (data[6U] << 24) | (data[7U] << 16) | (data[8U] << 8);
	latitudeI >>= 8;


	double lon = ((double)longitudeI * 360.0F) / 33554432.0F;
	double lat = ((double)latitudeI  * 180.0F) / 16777216.0F;

	*longitude = roundPosition(lon);
	*latitude =  roundPosition(lat);
}

static uint8_t decodeTA(uint8_t *dest, uint8_t destLen, uint8_t *talkerAlias)
{
	uint8_t TAformat = (talkerAlias[0] >> 6U) & 0x03U;
	uint8_t TAsize   = (talkerAlias[0] >> 1U) & 0x1FU;

	*dest = 0;

	switch (TAformat)
	{
		case 0U:		// 7 bit
			{
				uint8_t *b = &talkerAlias[0];
				uint8_t t1 = 0U, t2 = 0U, c = 0U;

				memset(dest, 0x00U, destLen);

				for (uint8_t i = 0U; (i < 32U) && (t2 < TAsize); i++)
				{
					for (int8_t j = 7; j >= 0; j--)
					{
						c = (c << 1U) | (b[i] >> j);

						if (++t1 == 7U)
						{
							if (i > 0U)
							{
								dest[t2++] = c & 0x7FU;
							}

							t1 = 0U;
							c = 0U;
						}
					}
				}
				dest[TAsize] = 0;
			}
			break;

		case 1U:		// ISO 8 bit
		case 2U:		// UTF8
			memcpy(dest, talkerAlias + 1U, (destLen - 1));
			break;

		case 3U:		// UTF16 poor man's conversion
			{
				uint8_t t2 = 0U;

				memset(dest, 0x00U, destLen);

				for (uint8_t i = 0U; (i < 15U) && (t2 < TAsize); i++)
				{
					if (talkerAlias[2U * i + 1U] == 0)
					{
						dest[t2++] = talkerAlias[2U * i + 2U];
					}
					else
					{
						dest[t2++] = '?';
					}
				}
				dest[TAsize] = 0;
			}
			break;
	}

	return (strlen((char *)dest));
}

void lastHeardClearLastID(void)
{
	memset(bufferTA, 0, 32);// Clear any TA data in TA buffer (used for decode)
	blocksTA = 0x00;
	overrideTA = false;
	contactDefinedForTA = false;
	lastID = 0;
}

static void updateLHItem(LinkItem_t *item)
{
	static const int bufferLen = 33; // displayChannelNameOrRxFrequency() use 6x8 font
	char buffer[bufferLen];// buffer passed to the DMR ID lookup function, needs to be large enough to hold worst case text length that is returned. Currently 16+1
	dmrIdDataStruct_t currentRec;

	item->contactIsName = false; // S6 1.3.41: set where the contact text is a name from the radio's contacts

	if ((item->talkGroupOrPcId >> 24) == PC_CALL_FLAG)
	{
		// Its a Private call
		switch (nonVolatileSettings.contactDisplayPriority)
		{
			case CONTACT_DISPLAY_PRIO_CC_DB_TA:
			case CONTACT_DISPLAY_PRIO_TA_CC_DB:
				if (contactIDLookup(item->id, CONTACT_CALLTYPE_PC, buffer))
				{
					snprintf(item->contact, SCREEN_LINE_BUFFER_SIZE, "%s", buffer);
					item->contactIsName = true;
				}
				else
				{
					dmrIDLookup(item->id, &currentRec);
					snprintf(item->contact, SCREEN_LINE_BUFFER_SIZE, "%s", currentRec.text);
				}
				break;

			case CONTACT_DISPLAY_PRIO_DB_CC_TA:
			case CONTACT_DISPLAY_PRIO_TA_DB_CC:
				if (dmrIDLookup(item->id, &currentRec))
				{
					snprintf(item->contact, SCREEN_LINE_BUFFER_SIZE, "%s", currentRec.text);
				}
				else
				{
					if (contactIDLookup(item->id, CONTACT_CALLTYPE_PC, buffer))
					{
						snprintf(item->contact, SCREEN_LINE_BUFFER_SIZE, "%s", buffer);
					item->contactIsName = true;
					}
					else
					{
						snprintf(item->contact, SCREEN_LINE_BUFFER_SIZE, "%s", currentRec.text);
					}
				}
				break;
		}

		if (item->talkGroupOrPcId != (trxDMRID | (PC_CALL_FLAG << 24)))
		{
			if (contactIDLookup(item->talkGroupOrPcId & 0x00FFFFFF, CONTACT_CALLTYPE_PC, buffer))
			{
				snprintf(item->talkgroup, SCREEN_LINE_BUFFER_SIZE, "%s", buffer);
			}
			else
			{
				dmrIDLookup(item->talkGroupOrPcId & 0x00FFFFFF, &currentRec);
				snprintf(item->talkgroup, SCREEN_LINE_BUFFER_SIZE, "%s", currentRec.text);
			}
		}
	}
	else
	{
		// TalkGroup
		if (contactIDLookup(item->talkGroupOrPcId, CONTACT_CALLTYPE_TG, buffer))
		{
			snprintf(item->talkgroup, SCREEN_LINE_BUFFER_SIZE, "%s", buffer);
		}
		else
		{
			if ((item->talkGroupOrPcId & 0x00FFFFFF) == ALL_CALL_VALUE)
			{
				snprintf(item->talkgroup, SCREEN_LINE_BUFFER_SIZE, "%s", currentLanguage->all_call);
			}
			else
			{
				snprintf(item->talkgroup, SCREEN_LINE_BUFFER_SIZE, "%s %u", currentLanguage->tg, (item->talkGroupOrPcId & 0x00FFFFFF));
			}
		}

		switch (nonVolatileSettings.contactDisplayPriority)
		{
			case CONTACT_DISPLAY_PRIO_CC_DB_TA:
			case CONTACT_DISPLAY_PRIO_TA_CC_DB:
				if (contactIDLookup(item->id, CONTACT_CALLTYPE_PC, buffer))
				{
					snprintf(item->contact, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "%s", buffer);
					item->contactIsName = true;
				}
				else
				{
					dmrIDLookup((item->id & 0x00FFFFFF), &currentRec);
					snprintf(item->contact, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "%s", currentRec.text);
				}
				break;

			case CONTACT_DISPLAY_PRIO_DB_CC_TA:
			case CONTACT_DISPLAY_PRIO_TA_DB_CC:
				if (dmrIDLookup((item->id & 0x00FFFFFF), &currentRec))
				{
					snprintf(item->contact, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "%s", currentRec.text);
				}
				else
				{
					if (contactIDLookup(item->id, CONTACT_CALLTYPE_PC, buffer))
					{
						snprintf(item->contact, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "%s", buffer);
					item->contactIsName = true;
					}
					else
					{
						snprintf(item->contact, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "%s", currentRec.text);
					}
				}
				break;
		}
	}
}

void lastHeardClearWorkingTAData(void)
{
	memset(bufferTA, 0, 32);// Clear any TA data in TA buffer (used for decode)
	blocksTA = 0x00;
	overrideTA = false;
	contactDefinedForTA = false;
}

bool lastHeardListUpdate(uint8_t *dmrDataBuffer, bool forceOnHotspot)
{
	uint32_t talkGroupOrPcId = (dmrDataBuffer[0] << 24) + (dmrDataBuffer[3] << 16) + (dmrDataBuffer[4] << 8) + (dmrDataBuffer[5] << 0);

	if ((HRC6000GetReceivedTgOrPcId() != 0) || forceOnHotspot)
	{
		if (dmrDataBuffer[0] == TG_CALL_FLAG || dmrDataBuffer[0] == PC_CALL_FLAG)
		{
			uint32_t id = (dmrDataBuffer[6] << 16) + (dmrDataBuffer[7] << 8) + (dmrDataBuffer[8] << 0);

			if ((id != 0) && (talkGroupOrPcId != 0))
			{
				if (id != lastID)
				{
					lastHeardClearWorkingTAData();

					lastID = id;

					LinkItem_t *item = lastHeardFindInList(id);

					// Already in the list
					if (item != NULL)
					{
						if (item->talkGroupOrPcId != talkGroupOrPcId)
						{
							item->talkGroupOrPcId = talkGroupOrPcId; // update the TG in case they changed TG
							updateLHItem(item);
						}

						item->time = ticksGetMillis();
#if defined(HAS_TELEMETRY)
						lastHeardSetRssi(item, trxGetRSSIdBm(RADIO_DEVICE_PRIMARY));
#endif
						lastTG = talkGroupOrPcId;
						dmrRxAGCrxPeakAverage = (float)item->rxAGCGain;

						if (item == LinkHead)
						{
							uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;// flag that the display needs to update
							contactDefinedForTA = true;
							return true;// already at top of the list
						}
						else
						{
							// not at top of the list
							// Move this item to the top of the list
							LinkItem_t *next = item->next;
							LinkItem_t *prev = item->prev;

							// set the previous item to skip this item and link to 'items' next item.
							prev->next = next;

							if (item->next != NULL)
							{
								// not the last in the list
								next->prev = prev;// backwards link the next item to the item before us in the list.
							}

							item->next = LinkHead;// link our next item to the item at the head of the list

							LinkHead->prev = item;// backwards link the hold head item to the item moving to the top of the list.

							item->prev = NULL;// change the items prev to NULL now we are at teh top of the list
							LinkHead = item;// Change the global for the head of the link to the item that is to be at the top of the list.
							if (item->talkGroupOrPcId != 0)
							{
								uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;// flag that the display needs to update
							}
						}
					}
					else
					{
						// Not in the list
						item = LinkHead;// setup to traverse the list from the top.

						if (uiDataGlobal.lastHeardCount < NUM_LASTHEARD_STORED)
						{
							uiDataGlobal.lastHeardCount++;
						}

						// need to use the last item in the list as the new item at the top of the list.
						// find last item in the list
						while(item->next != NULL)
						{
							item = item->next;
						}
						//item is now the last

						(item->prev)->next = NULL;// make the previous item the last

						LinkHead->prev = item;// set the current head item to back reference this item.
						item->next = LinkHead;// set this items next to the current head
						LinkHead = item;// Make this item the new head

						item->id = id;
						item->talkGroupOrPcId = talkGroupOrPcId;
						item->time = ticksGetMillis();
#if defined(HAS_TELEMETRY)
						lastHeardSetRssi(item, trxGetRSSIdBm(RADIO_DEVICE_PRIMARY));
#endif
						item->receivedTS = (dmrMonitorCapturedTS != -1) ? dmrMonitorCapturedTS : trxGetDMRTimeSlot();
						item->dmrMode = currentRadioDevice->trxDMRModeRx;
						dmrRxAGCrxPeakAverage = DMR_RX_AGC_DEFAULT_PEAK_SAMPLES;
						item->rxAGCGain = (uint16_t)dmrRxAGCrxPeakAverage;
						lastTG = talkGroupOrPcId;

						memset(item->contact, 0, sizeof(item->contact)); // Clear contact's datas
						memset(item->talkgroup, 0, sizeof(item->talkgroup));
						memset(item->talkerAlias, 0, sizeof(item->talkerAlias));
						item->locationLat = NAN;
						item->locationLon = NAN;

						updateLHItem(item);

						if (item->talkGroupOrPcId != 0)
						{
							uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;// flag that the display needs to update
						}
					}

					contactDefinedForTA = true;
				}
				else // update TG even if the DMRID did not change
				{
					LinkItem_t *item = lastHeardFindInList(id);

					if (lastTG != talkGroupOrPcId)
					{
						if (item != NULL)
						{
							// Already in the list
							item->talkGroupOrPcId = talkGroupOrPcId;// update the TG in case they changed TG
							updateLHItem(item);
							item->time = ticksGetMillis();
#if defined(HAS_TELEMETRY)
						lastHeardSetRssi(item, trxGetRSSIdBm(RADIO_DEVICE_PRIMARY));
#endif
						}

						lastTG = talkGroupOrPcId;
						lastHeardClearWorkingTAData();
					}

					item->receivedTS = (dmrMonitorCapturedTS != -1) ? dmrMonitorCapturedTS : trxGetDMRTimeSlot();// Always update this in case the TS changed.
					item->dmrMode = currentRadioDevice->trxDMRModeRx;
					contactDefinedForTA = true;
				}
			}
		}
		else
		{
			if (contactDefinedForTA)
			{
				// Data contains the Talker Alias Data
				uint8_t blockID = (forceOnHotspot ? dmrDataBuffer[0] : DMR_frame_buffer[0]);

				if (blockID >= 4)
				{
					blockID -= 4; // shift the blockID for maths reasons

					if (blockID < 4) // ID 0x04..0x07: TA
					{

						// Already stored first byte in block TA Header has changed, lets clear other blocks too
						if ((blockID == 0) && ((blocksTA & (1 << blockID)) != 0) &&
								(bufferTA[0] != (forceOnHotspot ? dmrDataBuffer[2] : DMR_frame_buffer[2])))
						{
							blocksTA &= ~(1 << 0);

							// Clear all other blocks if they're already stored
							if ((blocksTA & (1 << 1)) != 0)
							{
								blocksTA &= ~(1 << 1);
								memset(bufferTA + 7, 0, 7); // Clear 2nd TA block
							}
							if ((blocksTA & (1 << 2)) != 0)
							{
								blocksTA &= ~(1 << 2);
								memset(bufferTA + 14, 0, 7); // Clear 3rd TA block
							}
							if ((blocksTA & (1 << 3)) != 0)
							{
								blocksTA &= ~(1 << 3);
								memset(bufferTA + 21, 0, 7); // Clear 4th TA block
							}
							overrideTA = true;
						}

						// We don't already have this TA block
						if ((blocksTA & (1 << blockID)) == 0)
						{
							static const uint8_t blockLen = 7;
							uint32_t blockOffset = blockID * blockLen;

							blocksTA |= (1 << blockID);

							if ((blockOffset + blockLen) < sizeof(bufferTA))
							{
								memcpy(bufferTA + blockOffset, (void *)(forceOnHotspot ? &dmrDataBuffer[2] : &DMR_frame_buffer[2]), blockLen);

								// Format and length infos are available, we can decode now
								if (bufferTA[0] != 0x0)
								{
									uint8_t bufferTADest[32];
									uint8_t taLen = 0U;

									if ((taLen = decodeTA(&bufferTADest[0], sizeof(bufferTADest), &bufferTA[0])) > 0)
									{
										// TAs doesn't match, update contact and screen.
										if (overrideTA || (taLen > strlen((const char *)&LinkHead->talkerAlias)))
										{
											memcpy(&LinkHead->talkerAlias, &bufferTADest[0], 31);// Brandmeister seems to send callsign as 6 chars only

											if ((blocksTA & (1 << 1)) != 0) // we already received the 2nd TA block, check for 'DMR ID:'
											{
												char *p = NULL;

												// Get rid of 'DMR ID:xxxxxxx' part of the TA, sent by BM
												if (((p = strstr(&LinkHead->talkerAlias[0], "DMR ID:")) != NULL) || ((p = strstr(&LinkHead->talkerAlias[0], "DMR I")) != NULL))
												{
													*p = 0;
												}
											}

											overrideTA = false;
											uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;
										}
									}
								}
							}
						}
					}
					else if (blockID == 4) // ID 0x08: GPS
					{
						double longitude, latitude;
						decodeGPSPosition((uint8_t *)(forceOnHotspot ? &dmrDataBuffer[0] : &DMR_frame_buffer[0]), &latitude,&longitude);
						s6LhRadioPosition((LinkHead->id & 0xFFFFFFU), latitude, longitude); // S6 1.3.62: with this call

						if ((LinkHead->locationLat != latitude) || (LinkHead->locationLon != longitude))
						{
							LinkHead->locationLat = latitude;
							LinkHead->locationLon = longitude;

							// If we received the location but no TA text, then insert ID:xxxxx so that the rest of the QSO display system works and displays the maindenhead
							if (LinkHead->talkerAlias[0] == 0x00)
							{
								snprintf(LinkHead->talkerAlias, 16, "ID:%u", LinkHead->id);
							}

							uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA_UPDATE;
						}
					}
				}
			}
		}
	}

	return true;
}

static bool dmrIDReadContactInFlash(uint32_t contactOffset, uint8_t *data, uint32_t len)
{
	uint32_t address;

	if (contactOffset >= dmrIdDataArea_1_Size)
	{
		address = dmrIDDatabaseMemoryLocation2 + (contactOffset - dmrIdDataArea_1_Size);
	}
	else
	{
		address = DMRID_MEMORY_LOCATION_1 + DMRID_HEADER_LENGTH + contactOffset;
	}

	return SPI_Flash_read(address, data, len);
}

void dmrIDCacheInit(void)
{
	uint8_t headerBuf[32];

	dmrIDCacheClear();
	memset(&headerBuf, 0, sizeof(headerBuf));

	SPI_Flash_read(DMRID_MEMORY_LOCATION_1, headerBuf, DMRID_HEADER_LENGTH);

	// Break backward compatibility with old "ID{N,n} tag, as we had too
	// much problems with corrupted database.
	if ((headerBuf[0] != 'I') || (headerBuf[1] != 'd') )
	{
		return;
	}

	if (headerBuf[2] == 'N' || headerBuf[2] == 'n')
	{
		DMRID_IdLength = 3U;// default is 4
		if (headerBuf[2] == 'n')
		{
			dmrIDDatabaseMemoryLocation2 = VOICE_PROMPTS_FLASH_HEADER_ADDRESS; // overwrite the VP
		}
	}

	dmrIDsCache.contactLength = (uint8_t)headerBuf[3] - 0x4a;
	// Check that data in DMR ID DB does not have a larger record size than the code has, nor
	// a zero one (header byte 0x4a): it is a divisor below, and a corrupted database must
	// not divide by zero.
	if ((dmrIDsCache.contactLength == 0) || (dmrIDsCache.contactLength > sizeof(dmrIdDataStruct_t)))
	{
		return;
	}

	dmrIDsCache.entries = ((uint32_t)headerBuf[8] | (uint32_t)headerBuf[9] << 8 | (uint32_t)headerBuf[10] << 16 | (uint32_t)headerBuf[11] << 24);

	// Size of number of complete DMR ID records for the first storage location
	dmrIdDataArea_1_Size = (dmrIDsCache.contactLength * ((0x40000 - DMRID_HEADER_LENGTH) / dmrIDsCache.contactLength));

	if (dmrIDsCache.entries > 0)
	{
		dmrIdDataStruct_t dmrIDContact;

		// Set Min and Max IDs boundaries
		// First available ID

		dmrIDContact.id = 0;
		dmrIDReadContactInFlash(0, (uint8_t *)&dmrIDContact, DMRID_IdLength);
		dmrIDsCache.slices[0] = dmrIDContact.id;

		// Last available ID
		dmrIDContact.id = 0;
		dmrIDReadContactInFlash((dmrIDsCache.contactLength * (dmrIDsCache.entries - 1)), (uint8_t *)&dmrIDContact, DMRID_IdLength);
		dmrIDsCache.slices[ID_SLICES - 1] = dmrIDContact.id;

		if (dmrIDsCache.entries > MIN_ENTRIES_BEFORE_USING_SLICES)
		{
			dmrIDsCache.IDsPerSlice = dmrIDsCache.entries / (ID_SLICES - 1);

			for (uint8_t i = 0; i < (ID_SLICES - 2); i++)
			{
				dmrIDContact.id = 0;
				dmrIDReadContactInFlash((dmrIDsCache.contactLength * ((dmrIDsCache.IDsPerSlice * i) + dmrIDsCache.IDsPerSlice)), (uint8_t *)&dmrIDContact, DMRID_IdLength);
				dmrIDsCache.slices[i + 1] = dmrIDContact.id;
			}
		}
	}
}

void dmrIDCacheClear(void)
{
	memset(&dmrIDsCache, 0, sizeof(dmrIDsCache_t));
}

uint32_t dmrIDCacheGetCount(void)
{
	return dmrIDsCache.entries;
}

static void dmrDbTextDecode(uint8_t *decompressedBufOut, uint8_t *compressedBufIn, int compressedSize)
{
	uint8_t *outPtr = decompressedBufOut;
	uint8_t cb1, cb2, cb3;
	int d = 0;
	do
	{
		cb1 = compressedBufIn[d++];
		*outPtr++ = DECOMPRESS_LUT[cb1 >> 2];//A
		if (d == compressedSize)
		{
			break;
		}
		cb2 = compressedBufIn[d++];
		*outPtr++ = DECOMPRESS_LUT[((cb1 & 0x03) << 4) + (cb2 >> 4)];//B
		if (d == compressedSize)
		{
			break;
		}
		cb3 = compressedBufIn[d++];
		*outPtr++ = DECOMPRESS_LUT[((cb2 & 0x0F) << 2) + (cb3 >> 6)];//C
		*outPtr++ = DECOMPRESS_LUT[cb3 & 0x3F];//D

	} while (d < compressedSize);

	// algorithm can result in a extra space at the end of the decompressed string
	// so trim the string
	uint32_t l = (outPtr - decompressedBufOut);
	if (l)
	{
		uint8_t *p = ((decompressedBufOut + l) - 1);
		while ((p >= decompressedBufOut) && (*p == ' '))
		{
			*p-- = 0;
		}
	}
}

bool dmrIDLookup(uint32_t targetId, dmrIdDataStruct_t *foundRecord)
{
	uint32_t targetIdBCD;

	if (DMRID_IdLength == 4U)
	{
		targetIdBCD = int2bcd(targetId);
	}
	else
	{
		targetIdBCD = targetId;
	}

	if ((dmrIDsCache.entries > 0) && (targetIdBCD >= dmrIDsCache.slices[0]) && (targetIdBCD <= dmrIDsCache.slices[ID_SLICES - 1]))
	{
		uint32_t startPos = 0;
		uint32_t endPos = dmrIDsCache.entries - 1;
		uint32_t curPos;

		// Contact's text length == (dmrIDsCache.contactLength - DMRID_IdLength) aren't NULL terminated,
		// so clearing the whole destination array is mandatory
		memset(foundRecord->text, 0, sizeof(foundRecord->text));

		uint8_t compressedBuf[MAX_DMR_ID_CONTACT_TEXT_LENGTH];// worst case length with no compression

		if (dmrIDsCache.entries > MIN_ENTRIES_BEFORE_USING_SLICES) // Use slices
		{
			for (uint8_t i = 0; i < ID_SLICES - 1; i++)
			{
				// Check if ID is in slices boundaries, with a special case for the last slice as [ID_SLICES - 1] is the last ID
				if ((targetIdBCD >= dmrIDsCache.slices[i]) &&
						((i == ID_SLICES - 2) ? (targetIdBCD <= dmrIDsCache.slices[i + 1]) : (targetIdBCD < dmrIDsCache.slices[i + 1])))
				{
					// targetID is the min slice limit, don't go further
					if (targetIdBCD == dmrIDsCache.slices[i])
					{
						foundRecord->id = dmrIDsCache.slices[i];

						if (dmrIDReadContactInFlash((dmrIDsCache.contactLength * (dmrIDsCache.IDsPerSlice * i)) + DMRID_IdLength, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength)))
						{
							if (DMRID_IdLength == 3U)
							{
								dmrDbTextDecode((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
							}
							else
							{
								memcpy((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
							}
							return true;
						}
						else
						{
							goto spiReadFailure;
						}
					}

					startPos = dmrIDsCache.IDsPerSlice * i;
					endPos = (i == ID_SLICES - 2) ? (dmrIDsCache.entries - 1) : dmrIDsCache.IDsPerSlice * (i + 1);

					break;
				}
			}
		}
		else // Not enough contact to use slices
		{
			bool isMin;

			// Check if targetID is equal to the first or the last in the IDs list
			if ((isMin = (targetIdBCD == dmrIDsCache.slices[0])) || (targetIdBCD == dmrIDsCache.slices[ID_SLICES - 1]))
			{
				foundRecord->id = dmrIDsCache.slices[(isMin ? 0 : (ID_SLICES - 1))];

				if (dmrIDReadContactInFlash((dmrIDsCache.contactLength * (dmrIDsCache.IDsPerSlice * (isMin ? 0 : (ID_SLICES - 1)))) + DMRID_IdLength, (uint8_t *) &compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength)))
				{
					if (DMRID_IdLength == 3U)
					{
						dmrDbTextDecode((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
					}
					else
					{
						memcpy((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
					}

					return true;
				}
				else
				{
					goto spiReadFailure;
				}
			}
		}

		// Look for the ID now
		while (startPos <= endPos)
		{
			curPos = (startPos + endPos) >> 1;

			foundRecord->id = 0;

			if (dmrIDReadContactInFlash((dmrIDsCache.contactLength * curPos), (uint8_t *)foundRecord, DMRID_IdLength))
			{
				if (foundRecord->id < targetIdBCD)
				{
					startPos = curPos + 1;
				}
				else if (foundRecord->id > targetIdBCD)
				{
					endPos = curPos - 1;
				}
				else
				{
					dmrIDReadContactInFlash((dmrIDsCache.contactLength * curPos) + DMRID_IdLength, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));

					if (DMRID_IdLength == 3U)
					{
						dmrDbTextDecode((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
					}
					else
					{
						memcpy((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
					}

					return true;
				}
			}
			else
			{
				goto spiReadFailure;
			}
		}
	}

	spiReadFailure:
	snprintf(foundRecord->text, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "ID:%d", targetId);
	return false;
}

bool contactIDLookup(uint32_t id, ContactCalltype_t calltype, char *buffer)
{
	CodeplugContact_t contact;
	int8_t manTS = tsGetManualOverrideFromCurrentChannel();

	int contactIndex = codeplugContactIndexByTGorPC((id & 0x00FFFFFF), calltype, &contact,
			((monitorModeData.isEnabled && (dmrMonitorCapturedTS != -1)) ? (dmrMonitorCapturedTS + 1) :
			(manTS ? manTS : (trxGetDMRTimeSlot() + 1))));

	if (contactIndex != -1)
	{
		codeplugUtilConvertBufToString(contact.name, buffer, 16);
		return true;
	}

	return false;
}

// S6 1.3.25: the classic drawing of the channel name, frequency, contact and caller lines is gone (uiHomeScreen.c draws them)

// S6 1.3.42 (the key icon tells the user clearly when the transmission or the
// reception is CONFIRMED encrypted): the key icon now, by the rule of s6KeyIcon (test_shown). Transmitting: the DMR chip's set-up
// of this transmission (hrc6000TxEncState: the key only once DMR AES or SPDR is engaged), FM always clear. Receiving:
// traffic on the channel shown (the green LED's rule), confirmed encrypted only while DMR AES decrypts the call or an
// SPDR call plays. Nothing for the channel shown while the receiver is on another one (the zone scan).
uint8_t uiUtilityKeyIconNow(void)
{
	bool digital = (trxGetMode() == RADIO_MODE_DIGITAL);
	uint8_t txState = 0;
	bool rxTraffic = false;
	bool rxConfirmed = false;

	if (trxTransmissionEnabled || trxIsTransmitting)
	{
		txState = (digital ? hrc6000TxEncState() : 1U);
	}
	else if ((uiChannelModeScanIsAway() == false) && (uiChannelModeScanShowsOther() == false))
	{
		bool spdrPlaying = false;

#if defined(S6_SPDR_SENDER)
		spdrPlaying = (digital && (currentChannelData != NULL) && s6SpdrChannelIs(currentChannelData->NOT_IN_CODEPLUG_flag) &&
				s6SpdrRxPlaying());
		rxConfirmed = (digital && (currentChannelData != NULL) && s6SpdrChannelIs(currentChannelData->NOT_IN_CODEPLUG_flag)) ?
				spdrPlaying : (digital && (dmrAesRxState() == 1));
#else
		rxConfirmed = (digital && (dmrAesRxState() == 1));
#endif
		rxTraffic = (ledsGreenShouldBeOn() || spdrPlaying);
	}

	return (uint8_t)s6KeyIcon(txState, rxTraffic, rxConfirmed);
}

// S6 1.3.42: the key icon follows the call and the transmission at once, not only at the next full drawing. Called on
// every pass of the Channel and VFO screens and each pass of a transmission; a notification delays it.
void uiUtilityKeyIconCheck(void)
{
#if defined(HAS_TELEMETRY)
	uint8_t now;

	if ((uiUtilityHomeScreenIsActive() == false) || uiNotificationIsVisible())
	{
		return;
	}
	now = uiUtilityKeyIconNow();
	if (now != uiHomeScreenDrawnKeyIcon())
	{
		uiHomeScreenRedrawKeyIcon(now);
	}
#endif
}

// S6 1.3.40 (M18): the main screen follows an SPDR call (the status bar's down arrow since 1.3.36, the CALL card and
// its caller since 1.3.39). Called on every pass of the Channel and VFO screens, whatever the event, the power saving
// or the 200 ms meter update; a notification over the screen delays it until it closes. Only the receiver's call
// count is kept here, never the caller's ID.
void uiUtilitySpdrCallScreenCheck(void)
{
#if defined(S6_SPDR_SENDER) && defined(HAS_TELEMETRY)
	static s6SpdrCardState_t card = { false, 0U };

	if (uiUtilityHomeScreenIsActive() == false)
	{
		return;
	}
	// S6 1.3.66: the card follows what the receiver shows for the SPDR caller (s6SpdrCardNumber): the call, a position
	// that came for it, the end of the over, and the end of the 10 s the card stays after it
	uint32_t cardNumber = s6SpdrCardNumber();

	if (s6SpdrCardRedraw(&card, (cardNumber != 0U), cardNumber, uiNotificationIsVisible()))
	{
		int menu = menuSystemGetCurrentMenuNumber();

		if (menu == UI_CHANNEL_MODE)
		{
			if (uiDataGlobal.displayQSOState == QSO_DISPLAY_IDLE)
			{
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN; // from IDLE the Channel screen draws nothing (1.3.39's fault)
			}
			uiChannelModeUpdateScreen(0);
		}
		else if (menu == UI_VFO_MODE)
		{
			uiVFOModeUpdateScreen(0);
		}
		else
		{
			uiUtilityRedrawHeaderOnly(false, false); // the TX screen: the status bar only
		}
	}
#endif
}

// A timer callback: the caller's data, once it is known, on the main screen of the Channel or the VFO mode
void uiUtilityRenderQSODataAndUpdateScreen(void)
{
	if (isQSODataAvailableForCurrentTalker())
	{
		int currentMenu = menuSystemGetCurrentMenuNumber();

		if (currentMenu == UI_CHANNEL_MODE)
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;
			uiChannelModeUpdateScreen(0);
		}
		else if (currentMenu == UI_VFO_MODE)
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;
			uiVFOModeUpdateScreen(0);
		}
	}
}

// S6 1.3.25: the main screen's status bar, wherever the header was drawn (the classic header is gone)
void uiUtilityRenderHeader(bool isVFOSweepScanning, bool forceBatteryDisplay)
{
	UNUSED_PARAMETER(isVFOSweepScanning);
	UNUSED_PARAMETER(forceBatteryDisplay);
	uiUtilityHomeScreenDrawStatusBar();
}

void uiUtilityRedrawHeaderOnly(bool isVFOSweepScanning, bool forceBatteryDisplay)
{
	// The status bar fills its own area: clearing the two first rows would erase the top of the channel name.
	// S6 1.3.25: the sweep has it too (its graph starts under it); the classic header is gone.
	UNUSED_PARAMETER(isVFOSweepScanning);
	UNUSED_PARAMETER(forceBatteryDisplay);
	uiUtilityHomeScreenDrawStatusBar();
	displayRenderRows(0, 2);
}

static void drawHeaderBar(int *barWidth, int16_t barHeight)
{
	int16_t y = DISPLAY_Y_POS_BAR;

#if defined(HAS_TELEMETRY)
	// The redesigned main screen has the Mic level bar in its Tx area
	if (uiUtilityHomeScreenIsActive())
	{
		*barWidth = CLAMP(*barWidth, 0, DISPLAY_SIZE_X);
		uiHomeScreenDrawMicBar(*barWidth); // TYT project: a track with a fill, in the colours of the home screen
		return;
	}
#endif

	*barWidth = CLAMP(*barWidth, 0, DISPLAY_SIZE_X);

	displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG_HEADER_TEXT);
	if (*barWidth)
	{
		displayFillRect(0, y, *barWidth, barHeight, false);
	}

	// Clear the end of the bar area, if needed
	if (*barWidth < DISPLAY_SIZE_X)
	{
		displayFillRect(*barWidth, y, (DISPLAY_SIZE_X - *barWidth), barHeight, true);
	}

	displayThemeResetToDefault();
}

// Renders the display rows of the bar graph drawn by uiUtilityDrawRSSIBarGraph() and uiUtilityDraw*MicLevelBarGraph()
void uiUtilityRenderLevelBarRows(void)
{
#if defined(HAS_TELEMETRY)
	if (uiUtilityHomeScreenIsActive())
	{
		displayRenderRows((HOME_Y_POS_MIC_BAR / 8), ((HOME_Y_POS_MIC_BAR + HOME_MIC_BAR_HEIGHT + 7) / 8));
		return;
	}
#endif

	displayRenderRows(1, 2);
}

void uiUtilityDrawRSSIBarGraph(void)
{
	int rssi = trxGetRSSIdBm(RADIO_DEVICE_PRIMARY);

#if defined(HAS_TELEMETRY)
	// The redesigned main screen has its own S-meter
	if (uiUtilityHomeScreenIsActive())
	{
		return;
	}
#endif

	if ((rssi > SMETER_S9) && (trxGetMode() == RADIO_MODE_ANALOG))
	{
		// In Analog mode, the max RSSI value from the hardware is over S9+60.
		// So scale this to fit in the last 30% of the display
		rssi = ((rssi - SMETER_S9) / STRONG_SIGNAL_RESCALE) + SMETER_S9;

		// in Digital mode. The maximum signal is around S9+10 dB.
		// So no scaling is required, as the full scale value is approximately S9+10dB
	}


	// Scale the entire bar by 2.
	// Because above S9 the values are scaled to 1/5. This results in the signal below S9 being doubled in scale
	// Signals above S9 the scales is compressed to 2/5.
	rssi = (rssi - SMETER_S0) * 2;

	int barWidth = ((rssi * rssiMeterHeaderBarNumUnits) / rssiMeterHeaderBarDivider);

	drawHeaderBar(&barWidth, 4);

#if defined(HAS_COLOURS)
	int xPos = 0;

	if (rssi > SMETER_S9)
	{
		xPos = (rssiMeterHeaderBar[9] * 2);

		if (barWidth > xPos)
		{
			displayThemeApply(THEME_ITEM_FG_RSSI_BAR_S9P, THEME_ITEM_BG_HEADER_TEXT);
			displayFillRect(xPos, DISPLAY_Y_POS_BAR, (barWidth - xPos), 4, false);
			displayThemeResetToDefault();
		}
	}
#endif

#if 0 // Commented for now, maybe an option later.
	int currentMode = trxGetMode();
	for (uint8_t i = 1; ((i < 10) && (xPos <= barWidth)); i += 2)
	{
		if ((i <= 9) || (currentMode == RADIO_MODE_DIGITAL))
		{
			xPos = rssiMeterHeaderBar[i];
		}
		else
		{
			xPos = ((rssiMeterHeaderBar[i] - rssiMeterHeaderBar[9]) / STRONG_SIGNAL_RESCALE) + rssiMeterHeaderBar[9];
		}
		xPos *= 2;

		ucDrawFastVLine(xPos, (DISPLAY_Y_POS_BAR + 1), 2, false);
	}
#endif
}

#if defined(HAS_TELEMETRY)
static void telemetryCollect(uiTelemetryData_t *data)
{
	uint8_t powerLevel = trxGetPowerLevel();

	data->rssidBm = trxGetRSSIdBm(RADIO_DEVICE_PRIMARY);
	data->noiseRaw = trxGetNoiseRaw(RADIO_DEVICE_PRIMARY);
	data->batteryDeciVolts = (uint16_t)averageBatteryVoltage;
	data->temperatureDeciCelsius = getTemperature();
	data->powerLevel = getPowerLevel(powerLevel);
	data->powerUnit = getPowerLevelUnit(powerLevel);
}
#endif

// Draws the Rx technical data (S-meter, dBm, SNR...) in the screen buffer, if the current content of the Channel or VFO screen leaves the room for it.
// The signal strength history graph is drawn at historyY, if not negative.
// Returns true if something has been drawn.
bool uiUtilityDrawTelemetryRx(int16_t y, int16_t historyY, int16_t historyHeight)
{
#if defined(HAS_TELEMETRY)
	static uint32_t historyLastSampleTime = 0;
	static uint32_t historyFrequency = 0;


	bool isHomeScreen = uiUtilityHomeScreenIsActive(); // it has the room for everything, whatever is displayed

	// On the classic screens, the double height font and the notifications are using the same area
	if ((isHomeScreen || (settingsIsOptionBitSet(BIT_UI_USES_DOUBLE_HEIGHT) == false)) &&
			(uiNotificationIsVisible() == false))
	{
		uiTelemetryData_t data;
		uint32_t now = ticksGetMillis();

		telemetryCollect(&data);
		if (isHomeScreen)
		{
			// TYT project: the home screen only has the signal bars. S6 1.3.31: empty while the receiver is elsewhere
			uiHomeScreenDrawSignal(s6ShownSignalDbm(uiChannelModeScanIsAway(), data.rssidBm));
		}
		else
		uiTelemetryDrawRx(&data, y, (isHomeScreen || (uiDataGlobal.isDisplayingQSOData == false))); // The second line of the caller's data uses the details line

		// The history is about one frequency. It is not sampled while transmitting, or while another screen is displayed: this is leaving a gap in it.
		if (historyFrequency != currentChannelData->rxFreq)
		{
			uiTelemetryHistoryClear();
			historyFrequency = currentChannelData->rxFreq;
			historyLastSampleTime = (now - TELEMETRY_HISTORY_SAMPLE_PERIOD_MS);
		}
		else if ((now - historyLastSampleTime) > (TELEMETRY_HISTORY_SAMPLE_PERIOD_MS * 10U))
		{
			uiTelemetryHistoryAddGap();
			historyLastSampleTime = (now - TELEMETRY_HISTORY_SAMPLE_PERIOD_MS);
		}

		if ((now - historyLastSampleTime) >= TELEMETRY_HISTORY_SAMPLE_PERIOD_MS)
		{
			historyLastSampleTime = now;
			uiTelemetryHistoryAdd(data.rssidBm);
		}

		if ((historyY >= 0) && (isHomeScreen == false))
		{
			uiTelemetryHistoryDraw(historyY, historyHeight);
		}

		return true;
	}
#endif

	return false;
}

// The redesigned main screen is used in Channel mode (including while transmitting).
// S6 1.3.25: always (the classic screens are gone; BIT_CLASSIC_MAIN_SCREEN stays in the settings and is not read).
bool uiUtilityHomeScreenIsActive(void)
{
	int currentMenu = menuSystemGetCurrentMenuNumber();

	return (((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && ((currentMenu == UI_CHANNEL_MODE) || (currentMenu == UI_TX_SCREEN))) ||
			// S6 1.3.17: the VFO too, in every state but the sweep (its graph is under the status bar, no card)
			((menuSystemGetRootMenuNumber() == UI_VFO_MODE) && ((currentMenu == UI_VFO_MODE) || (currentMenu == UI_TX_SCREEN)) && uiVFOModeHomeScreenAllowed()));
}

#if defined(HAS_TELEMETRY)
// Storage of the texts of uiHomeScreenData_t
typedef struct
{
	char name[SCREEN_LINE_BUFFER_SIZE];
	char zone[SCREEN_LINE_BUFFER_SIZE + 8]; // TYT project: a whole zone name (16) and the channel position
	char contact[SCREEN_LINE_BUFFER_SIZE];
	char side[SCREEN_LINE_BUFFER_SIZE];
	char flags[8];
	char callsign[SCREEN_LINE_BUFFER_SIZE];
	char callText[HOME_INFO_MAX_LEN + 1];
	char callStrip[S6_GEO_STRIP_SIZE]; // S6 1.3.62: distance and bearing to the caller
	char callLine1[S6_GEO_LINE_SIZE];  // S6 1.3.66: the caller's coordinates, or the state text
} homeScreenTexts_t;

// Reads from the radio, the codeplug and the settings everything displayed by the redesigned main screen
static void homeScreenBuildData(uiHomeScreenData_t *data, homeScreenTexts_t *texts, int txTimeSecs, bool showCall, const char *zoneText)
{
	uint32_t rxFreq = (uiDataGlobal.reverseRepeaterChannel ? currentChannelData->txFreq : currentChannelData->rxFreq);
	// S6 1.3.29: the Talkaround of the channel shown (the global one is the channel the scan's receiver is on)
	bool talkaround = (uiChannelModeScanShowsOther() ?
			((codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_TALKAROUND) != 0) && (currentChannelData->txFreq != currentChannelData->rxFreq)) :
			uiDataGlobal.talkaround);
	uint32_t txFreq = (talkaround ? rxFreq : (uiDataGlobal.reverseRepeaterChannel ? currentChannelData->rxFreq : currentChannelData->txFreq));
	char *p = texts->flags;

	memset(data, 0x00, sizeof(uiHomeScreenData_t));
	memset(texts, 0x00, sizeof(homeScreenTexts_t));

	data->isDigital = (trxGetMode() == RADIO_MODE_DIGITAL);
	data->isTransmitting = trxTransmissionEnabled;
	data->encState = dmrAesUiState();
	data->tgOverridden = (data->isDigital && (nonVolatileSettings.overrideTG != 0));
	// S6 1.3.18: the zone scan's icon stays while it is stopped on a call (with the priority dot for P1)
	// S6 1.3.19: the zone scan's icon stays while the scan is paused (a key, a menu), until the scan is turned off
	data->isScanning = (uiChannelModeScanIsActive() || uiChannelModeScanIsOn() || (uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state != SCAN_STATE_PAUSED)));
	data->scanPriorityDot = uiChannelModeScanPriorityDot();
	// S6 1.3.29: "the top bar follows whatever channel is displayed": a signal on the channel the
	// scan's receiver looks at is not shown on the channel the card shows
	// S6 1.3.31: also during a short peek (the receiver hears another channel then too)
	data->receiverElsewhere = uiChannelModeScanIsAway();
	data->scanCooldownPermille = uiChannelModeScanCooldown();
	data->timeSlot = (uint8_t)(trxGetDMRTimeSlot() + 1);
	data->colourCode = trxGetDMRColourCode();
	data->bandwidthIs25kHz = trxGetBandwidthIs25kHz();
	data->scanSkipped = uiChannelModeShownChannelSkipped(); // S6 1.3.26

	// S6 1.3.18: while the scan's receiver is on another channel, the screen's channel is described by its own data
	if (uiChannelModeScanIsAway())
	{
		data->isDigital = (currentChannelData->chMode == RADIO_MODE_DIGITAL);
		data->timeSlot = ((codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_TIMESLOT_TWO) != 0) ? 2 : 1);
		data->colourCode = currentChannelData->txColor;
		data->bandwidthIs25kHz = (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K) != 0);
	}
	// S6 1.3.22: a channel the receiver is not on (the 2 s knob display during a call, the
	// selected channel while the scan looks): its encryption state from its own record; the override mark with its mode
	if (uiChannelModeScanShowsOther())
	{
		uint8_t keyId = s6ChannelKeyId((codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_OPTIONAL_DMRID) != 0), currentChannelData->encrypt);

		data->encState = s6ShownEncState(true, data->encState,
				s6ChannelEncState(data->isDigital, keyId, ((keyId != 0) && ((dmr_aes_key_ptr(keyId) != NULL) ||
						// S6 1.3.44: a MOTOTRBO Basic / Vertex Enhanced Privacy key counts, except on an SPDR channel
						((dmrKeyPrivType(keyId) != 0) && (s6SpdrChannelIs(currentChannelData->NOT_IN_CODEPLUG_flag) == false))))));
	}
	data->tgOverridden = (data->isDigital && (nonVolatileSettings.overrideTG != 0));
	// S6 1.3.34: the channel shown is SPDR (the badge and the card edge in violet); while the scan looks elsewhere too
	data->isSpdr = (data->isDigital && (currentChannelData != NULL) && s6SpdrChannelIs(currentChannelData->NOT_IN_CODEPLUG_flag));
#if defined(S6_SPDR_SENDER)
	// S6 1.3.36 (no down arrow on the receiving radio): an SPDR call never reaches the DMR caller data
	data->spdrReceiving = (data->isSpdr && (data->receiverElsewhere == false) && s6SpdrRxPlaying());
#endif
	data->keyIcon = uiUtilityKeyIconNow(); // S6 1.3.42
	data->rxFrequency = rxFreq;
	data->txFrequency = txFreq;
	data->batteryPercentage = (uint8_t)getBatteryPercentage();
	data->txTimeSecs = (uint16_t)((txTimeSecs < 0) ? 0 : txTimeSecs);
	data->totTotalSecs = (currentChannelData->tot * 15);

	telemetryCollect(&data->telemetry);
	// S6 1.3.22: the power of the channel shown (tuning set the radio's from the channel the receiver is on)
	if (uiChannelModeScanShowsOther())
	{
		uint8_t level = s6ChannelPowerLevel(currentChannelData->libreDMR_Power);

		data->telemetry.powerLevel = getPowerLevel(level);
		data->telemetry.powerUnit = getPowerLevelUnit(level);
	}

	codeplugUtilConvertBufToString(currentChannelData->name, texts->name, 16);
	data->channelName = texts->name;

	snprintf(texts->zone, sizeof(texts->zone), "%s", ((zoneText != NULL) ? zoneText : ""));
	data->zoneText = texts->zone;

	// Talkgroup, or CSS tone and squelch level
	if (data->isDigital)
	{
		if (nonVolatileSettings.overrideTG != 0)
		{
			uiUtilityBuildTgOrPCDisplayName(texts->contact, sizeof(texts->contact));
		}
		else
		{
			codeplugUtilConvertBufToString(currentContactData.name, texts->contact, 16);
		}
	}
	else
	{
		CodeplugCSSTypes_t type = codeplugGetCSSType(currentChannelData->rxTone);

		if (type == CSS_TYPE_CTCSS)
		{
			snprintf(texts->contact, sizeof(texts->contact), "CTCSS %d.%d", (currentChannelData->rxTone / 10), (currentChannelData->rxTone % 10));
		}
		else if (type & CSS_TYPE_DCS)
		{
			dcsPrintf(texts->contact, sizeof(texts->contact), "DCS ", currentChannelData->rxTone);
		}
		else
		{
			snprintf(texts->contact, sizeof(texts->contact), "FM");
		}

		// S6 1.3.22: the default squelch of the shown channel's band (the receiver may be on another band)
		uint32_t sqlBand = currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND];

		if (uiChannelModeScanShowsOther())
		{
			uint32_t band = trxGetBandFromFrequency(currentChannelData->rxFreq);

			sqlBand = ((band < RADIO_BANDS_TOTAL_NUM_SQUELCH) ? band : sqlBand); // out of band: as before
		}

		snprintf(texts->side, sizeof(texts->side), "SQL %d%%", (5 * (((currentChannelData->sql == 0) ?
				nonVolatileSettings.squelchDefaults[sqlBand] : currentChannelData->sql) - 1)));
		data->sideText = texts->side;
	}
	data->contactText = texts->contact;

	// Status letters
	if (uiDataGlobal.reverseRepeaterChannel)
	{
		*p++ = 'R';
	}
	if (uiDataGlobal.talkaround)
	{
		*p++ = 'T';
	}
	if (monitorModeData.isEnabled)
	{
		*p++ = 'M';
	}
	// S6 1.3.43 (USB PTT "as an option the CPS can enable/disable"): while PTT from USB is allowed
	if (settingsIsOptionBitSet(BIT_USB_PTT_ALLOWED))
	{
		*p++ = 'U';
	}
	*p = 0;
	data->statusFlags = texts->flags;

	// Clock, like in the classic header
	data->hours = -1;
	data->minutes = -1;
	if (settingsIsOptionBitSet(BIT_DISPLAY_TIME_IN_HEADER))
	{
		time_t_custom t = uiDataGlobal.dateTimeSecs + ((nonVolatileSettings.timezone & 0x80) ? ((nonVolatileSettings.timezone & 0x7F) - 64) * (15 * 60) : 0);
		struct tm timeAndDate;

		gmtime_r_Custom(&t, &timeAndDate);
		data->hours = (int8_t)timeAndDate.tm_hour;
		data->minutes = (int8_t)timeAndDate.tm_min;
	}

	// Received DMR call: same rules as uiUtilityRenderQSOData()
	if (showCall && data->isDigital && (HRC6000GetReceivedTgOrPcId() != 0) && (LinkHead != NULL) && (LinkHead->id != 0))
	{
		const char *source = LinkHead->contact;
		bool isPrivate = ((LinkHead->talkGroupOrPcId >> 24) == PC_CALL_FLAG);
		bool different = (((LinkHead->talkGroupOrPcId & 0xFFFFFF) != trxTalkGroupOrPcId ) ||
				(((currentRadioDevice->trxDMRModeRx != DMR_MODE_DMO) && (dmrMonitorCapturedTS != -1)) && (dmrMonitorCapturedTS != trxGetDMRTimeSlot())) ||
				(trxGetDMRColourCode() != currentChannelData->txColor));

		switch (nonVolatileSettings.contactDisplayPriority)
		{
			case CONTACT_DISPLAY_PRIO_CC_DB_TA:
			case CONTACT_DISPLAY_PRIO_DB_CC_TA:
				// No contact found in codeplug and DMRIDs, use TA as fallback, if any.
				if ((strncmp(LinkHead->contact, "ID:", 3) == 0) && (LinkHead->talkerAlias[0] != 0x00))
				{
					source = LinkHead->talkerAlias;
				}
				break;

			case CONTACT_DISPLAY_PRIO_TA_CC_DB:
			case CONTACT_DISPLAY_PRIO_TA_DB_CC:
				if (LinkHead->talkerAlias[0] != 0x00)
				{
					source = LinkHead->talkerAlias;
				}
				break;
		}

		// S6 1.3.41: a name from the radio's contacts is shown whole ("Radio B"). A DMR ID database entry or a talker
		// alias keeps the split: the callsign is the first word, the remaining goes on the line under it.
		s6CallerSplit(source, ((source == LinkHead->contact) && LinkHead->contactIsName),
				texts->callsign, sizeof(texts->callsign), texts->callText, sizeof(texts->callText));

		data->isReceivingCall = true;
		data->callIsPrivate = isPrivate;
		data->callMatchesTxSettings = (isPrivate || (different == false));
		data->callTalkgroupText = (isPrivate ? currentLanguage->private_call : LinkHead->talkgroup);
		data->callerCallsign = texts->callsign;
		data->callerText = texts->callText;
		data->callerId = (LinkHead->id & 0x00FFFFFF);
		data->timeSlot = (uint8_t)(((dmrMonitorCapturedTS != -1) ? dmrMonitorCapturedTS : trxGetDMRTimeSlot()) + 1);
	}

	bool cardPos = false; // S6 1.3.66: the caller's position for the card's two lines
	double cardLat = 0.0, cardLon = 0.0;

#if defined(S6_SPDR_SENDER)
	// S6 1.3.39: an SPDR call being played shows its caller on the CALL card, from the decrypted LC, looked up in the
	// radio's contacts only.
	// S6 1.3.66: the card's two bottom lines. Line 1: the caller's coordinates in the Coordinate
	// Format on one line (s6GeoCardLine), or "Location Pending" / "Caller: No Fix" / "No Location". Line 2: the
	// distance and bearing from this radio, or "My GPS: No Fix". The card stays 10 s after every SPDR over.
	// A DMR call that brought a position has the same two lines; one that brought none has them empty.
	{
		s6SpdrCardView_t v;

		if ((data->isTransmitting == false) && data->isSpdr && (data->receiverElsewhere == false) && s6SpdrCardGet(&v))
		{
			char name[SCREEN_LINE_BUFFER_SIZE + 1];
			const char *source = "ID:";
			const char *fixed = s6CcPosText((s6CcPos_t)v.pos);

			s6SpdrWipe(texts->callsign, sizeof(texts->callsign));
			s6SpdrWipe(texts->callText, sizeof(texts->callText));
			s6SpdrWipe(name, sizeof(name));
			if (contactIDLookup((v.src & 0x00FFFFFF), CONTACT_CALLTYPE_PC, name) && (name[0] != 0))
			{
				source = name;
			}
			// S6 1.3.41: a contact's name is shown whole ("Radio B"), never cut at its first space
			s6CallerSplit(source, (source == name), texts->callsign, sizeof(texts->callsign), texts->callText, sizeof(texts->callText));
			s6SpdrWipe(name, sizeof(name)); // M18: the contact's name, a copy of the caller's

			data->isReceivingCall = true;
			data->callIsPrivate = v.privateCall;
			data->callMatchesTxSettings = true;
			data->callTalkgroupText = (v.privateCall ? currentLanguage->private_call : NULL);
			data->callerCallsign = texts->callsign;
			data->callerText = texts->callText;
			data->callerId = (v.src & 0x00FFFFFF);
			data->timeSlot = (uint8_t)(trxGetDMRTimeSlot() + 1);
			if (fixed != NULL)
			{
				snprintf(texts->callLine1, sizeof(texts->callLine1), "%s", fixed);
				data->callLine1Text = texts->callLine1;
			}
			else
			{
				cardPos = true;
				cardLat = v.latDeg;
				cardLon = v.lonDeg;
			}
		}
		s6SpdrWipe(&v, sizeof(v)); // M18: not removable
	}
#endif

	// S6 1.3.62 (spec 6.8): a DMR call's position is the one that came with this call (Last Heard holds it)
	if (data->isReceivingCall && (data->isTransmitting == false) && (data->isSpdr == false))
	{
		cardPos = s6LhRadioCallPos(data->callerId, &cardLat, &cardLon);
	}
	if (data->isReceivingCall && (data->isTransmitting == false) && cardPos)
	{
		s6GeoCardLine(s6CoordFormatFromByte(nonVolatileSettings.coordinateFormat), cardLat, cardLon, texts->callLine1);
		data->callLine1Text = texts->callLine1;
		s6LhRadioStrip(true, cardLat, cardLon, texts->callStrip);
		data->callLine2Text = texts->callStrip;
	}
#if defined(S6_SPDR_SENDER)
	s6SpdrWipe(&cardLat, sizeof(cardLat)); // the position, like the caller, only in this drawing's texts
	s6SpdrWipe(&cardLon, sizeof(cardLon));
#endif
}
#endif

// Draws the redesigned main screen in the screen buffer.
// showCall: the data of the caller is displayed, if a DMR call is received.
// zoneText: zone name and channel number, built by the Channel mode.
void uiUtilityHomeScreenDraw(int txTimeSecs, bool showCall, const char *zoneText)
{
#if defined(HAS_TELEMETRY)
	uiHomeScreenData_t data;
	homeScreenTexts_t texts;

	// TYT project: the caller screen is drawn without the zone text, keep the last one
	static char lastZoneText[SCREEN_LINE_BUFFER_SIZE + 8] = "";

	if (zoneText != NULL)
	{
		snprintf(lastZoneText, sizeof(lastZoneText), "%s", zoneText);
	}
	else
	{
		zoneText = lastZoneText;
	}

	homeScreenBuildData(&data, &texts, txTimeSecs, showCall, zoneText);

	if (data.isReceivingCall)
	{
		uiDataGlobal.receivedPcId = 0x00; //reset the received PcId

		// Like the classic screen: a short beep tells the TG / TS / CC does not match the current Tx config
	}

	uiHomeScreenDraw(&data);
#if defined(S6_SPDR_SENDER)
	s6SpdrWipe(&texts, sizeof(texts)); // M18: the caller's name or ID is not left on the stack
	s6SpdrWipe(&data, sizeof(data));
#endif
#endif
}

// S6 1.3.17: the VFO in the frame of the main screen.
// view: the VFO's state and its texts (S6 1.3.25: all of its states, the classic drawing is gone).
void uiUtilityHomeScreenDrawVFO(int txTimeSecs, bool showCall, const uiUtilityVfoView_t *view)
{
#if defined(HAS_TELEMETRY)
	uiHomeScreenData_t data;
	homeScreenTexts_t texts;
	char duplex[24];
	char detail[SCREEN_LINE_BUFFER_SIZE + 8];
	char step[24];
	uint32_t rxFreq = currentChannelData->rxFreq;
	uint32_t txFreq = currentChannelData->txFreq;
	int stepValue = VFO_FREQ_STEP_TABLE[(currentChannelData->VFOflag5 >> 4) & 0x07]; // in 10 Hz

	homeScreenBuildData(&data, &texts, txTimeSecs, showCall, "VFO");
	data.isVFO = true;
	data.rxFrequency = rxFreq;
	data.txFrequency = txFreq;

	if (txFreq == rxFreq)
	{
		snprintf(duplex, sizeof(duplex), "DIRECT"); // S6 1.3.58: as the status bar's Direct icon
	}
	else
	{
		uint32_t offset = ((txFreq > rxFreq) ? (txFreq - rxFreq) : (rxFreq - txFreq));

		snprintf(duplex, sizeof(duplex), "DUPLEX %c%u.%03u", ((txFreq > rxFreq) ? '+' : '-'), (unsigned int)(offset / 100000U), (unsigned int)((offset % 100000U) / 100U));
	}
	data.vfoState = view->state;
	data.vfoCursor = view->cursor;
	data.vfoLimitLow = view->limitLow;
	data.vfoLimitHigh = view->limitHigh;
	data.vfoDuplexText = ((view->state == HOME_VFO_NORMAL) ? duplex : view->topRightText);

	if (view->detailText != NULL)
	{
		snprintf(detail, sizeof(detail), "%s", view->detailText);
	}
	else if (view->state == HOME_VFO_SCAN_LIMITS)
	{
		detail[0] = 0;
	}
	else if (data.isDigital)
	{
		snprintf(detail, sizeof(detail), "CC%u TS%u %.10s", data.colourCode, data.timeSlot, texts.contact);
	}
	else
	{
		snprintf(detail, sizeof(detail), "%.11s  %s", ((strcmp(texts.contact, "FM") == 0) ? "No tone" : texts.contact), (data.bandwidthIs25kHz ? "25k" : "12.5k"));
	}
	data.vfoDetailText = ((detail[0] != 0) ? detail : NULL);

	if ((stepValue % 100) == 0)
	{
		snprintf(step, sizeof(step), "STEP %dk", (stepValue / 100));
	}
	else if ((stepValue % 10) == 0)
	{
		snprintf(step, sizeof(step), "STEP %d.%dk", (stepValue / 100), ((stepValue % 100) / 10));
	}
	else
	{
		snprintf(step, sizeof(step), "STEP %d.%02dk", (stepValue / 100), (stepValue % 100));
	}
	data.stripRightText = step;
	data.vfoEntryText = view->entryText;

	if (data.isReceivingCall)
	{
		uiDataGlobal.receivedPcId = 0x00; //reset the received PcId

	}

	uiHomeScreenDraw(&data);
#if defined(S6_SPDR_SENDER)
	s6SpdrWipe(&texts, sizeof(texts)); // M18
	s6SpdrWipe(&data, sizeof(data));
#endif
#else
	(void)txTimeSecs;
	(void)showCall;
	(void)view;
#endif
}

void uiUtilityHomeScreenDrawStatusBar(void)
{
#if defined(HAS_TELEMETRY)
	uiHomeScreenData_t data;
	homeScreenTexts_t texts;

	homeScreenBuildData(&data, &texts, 0, uiDataGlobal.isDisplayingQSOData, NULL);
	uiHomeScreenDrawStatusBar(&data);
#if defined(S6_SPDR_SENDER)
	s6SpdrWipe(&texts, sizeof(texts)); // M18
	s6SpdrWipe(&data, sizeof(data));
#endif
#endif
}

void uiUtilityDrawFMMicLevelBarGraph(void)
{
	trxReadVoxAndMicStrength();

	uint16_t micdB =
#if defined(PLATFORM_MD9600) || defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
			trxTxMic + // trxTxMic is in 0.2dB unit
			((nonVolatileSettings.micGainFM) * 15)   //  mic gain adjustment is 3dB per increment of micGainFM, so scale it to 0.2dB increments

#else
			(trxTxMic >> 1) // trxTxMic is in 0.5dB unit, displaying 50dB .. 100dB
#endif
			;

	int barWidth = SAFE_MIN(
#if defined(PLATFORM_MD9600) || defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
			((uint16_t)(((float)DISPLAY_SIZE_X / 200.0) * ((float)micdB - 150.0))) // display from 30dB to 70dB, = 150 to  350 units and span over 160pix
#else
			((uint16_t)(((float)DISPLAY_SIZE_X / 50.0) * ((float)micdB - 50.0))) // display from 50dB to 100dB, span over 128pix
#endif
			, DISPLAY_SIZE_X);

	drawHeaderBar(&barWidth, 4);
}

void uiUtilityDrawDMRMicLevelBarGraph(void)
{
	int barWidth = ((uint16_t)(sqrt(micAudioSamplesTotal) * 1.5));
	drawHeaderBar(&barWidth, 4);
}

void setOverrideTGorPC(uint32_t tgOrPc, bool privateCall)
{
	uiDataGlobal.tgBeforePcMode = 0;

	if (privateCall)
	{
		// Private Call

		if ((trxTalkGroupOrPcId >> 24) != PC_CALL_FLAG)
		{
			// if the current Tx TG is a TalkGroup then save it so it can be restored after the end of the private call
			uiDataGlobal.tgBeforePcMode = trxTalkGroupOrPcId;
		}

		tgOrPc |= (PC_CALL_FLAG << 24);
	}

	settingsSet(nonVolatileSettings.overrideTG, tgOrPc);
}

size_t dcsPrintf(char *dest, size_t maxLen, char *prefix, uint16_t tone)
{
	return snprintf(dest, maxLen, "%sD%03X%c", (prefix ? prefix : ""), (tone & ~CSS_TYPE_DCS_MASK), ((tone & CSS_TYPE_DCS_INVERTED) ? 'I' : 'N'));
}

void freqEnterReset(void)
{
	memset(uiDataGlobal.FreqEnter.digits, '-', FREQ_ENTER_DIGITS_MAX);
	uiDataGlobal.FreqEnter.index = 0;
}

int freqEnterRead(int startDigit, int endDigit, bool simpleDigits)
{
	int result = 0;

	if (((startDigit >= 0) && (startDigit <= FREQ_ENTER_DIGITS_MAX)) && ((endDigit >= 0) && (endDigit <= FREQ_ENTER_DIGITS_MAX)))
	{
		for (int i = startDigit; i < endDigit; i++)
		{
			result = result * 10;
			if ((uiDataGlobal.FreqEnter.digits[i] >= '0') && (uiDataGlobal.FreqEnter.digits[i] <= '9'))
			{
				result = result + uiDataGlobal.FreqEnter.digits[i] - '0';
			}
			else
			{
				if (simpleDigits) // stop here, simple numbers are wanted
				{
					result /= 10;
					break;
				}
			}
		}
	}

	return result;
}

// S6 1.3.43: the shown percent (functions/s6_battery.h): 1 point at a time, held against flicker, frozen while
// transmitting and 30 s after. batteryShownPercentTick() (batteryChecking) moves it; until its first step, the exact one.
static s6BatShown_t batteryShown = { .ready = false };

void batteryShownPercentTick(uint32_t nowMs, bool transmitting)
{
	s6BatShownTick(&batteryShown, nowMs, s6BatteryExactPercent(averageBatteryVoltage), transmitting);
}

int getBatteryPercentage(void)
{
	return (batteryShown.ready ? batteryShown.shown : (int)(s6BatteryExactPercent(averageBatteryVoltage) + 0.5f));
}

void getBatteryVoltage(int *volts, int *mvolts)
{
	*volts = (int)(averageBatteryVoltage / 10);
	*mvolts = (int)(averageBatteryVoltage - (*volts * 10));
}

// S6 1.3.23: one step of the power of the channel in use (its record's byte 25; the VFO's in its VFO record). True if
// the level changed. A channel's change is written to the codeplug by tytChannelPowerSave() (the caller), the VFO's
// with the settings.
bool s6PowerStep(bool up)
{
	uint8_t before = s6ChannelPowerLevel(currentChannelData->libreDMR_Power);

	currentChannelData->libreDMR_Power = s6ChannelPowerStep(currentChannelData->libreDMR_Power, up);
	trxSetPowerFromLevel(s6ChannelPowerLevel(currentChannelData->libreDMR_Power));
	if (menuSystemGetRootMenuNumber() == UI_VFO_MODE)
	{
		settingsSetVFODirty();
	}

	return (s6ChannelPowerLevel(currentChannelData->libreDMR_Power) != before);
}

// S6 1.3.26: no pop-up while the power changes, the card shows it: the card is drawn again
static void s6PowerRedrawCard(bool changed)
{
	if (changed && uiUtilityHomeScreenIsActive())
	{
		switch (menuSystemGetCurrentMenuNumber())
		{
			case UI_CHANNEL_MODE:
				uiChannelModeUpdateScreen(0);
				break;
			case UI_VFO_MODE:
				uiVFOModeUpdateScreen(0);
				break;
			default:
				break;
		}
	}
}

// S6 1.3.26 (a held # gave a high beep, then a lower one, and did nothing): a press which does nothing
// gives the error beep, and only that (1.3.21's rule): the key's release beep is not played (applicationMain.c)
bool keyBeepSilentRelease = false;

void tytButtonsPressDoesNothing(bool isKey)
{
	if (isKey) // a key's Long Press (* or #): the key beep of the Long Press plays it
	{
		nextKeyBeepMelody = (int16_t *)MELODY_ERROR_BEEP;
		keyBeepSilentRelease = true;
	}
	else // the side buttons are not keys: no key beep plays it
	{
		soundSetMelody(MELODY_ERROR_BEEP);
	}
}

bool increasePowerLevel(bool allowFullPower)
{
	bool powerHasChanged = false;

	(void)allowFullPower; // TYT project: the +W- step is removed, the calibrated watt steps are the only ones

	powerHasChanged = s6PowerStep(true);
	s6PowerRedrawCard(powerHasChanged);

	return powerHasChanged;
}

bool decreasePowerLevel(void)
{
	bool powerHasChanged = false;

	powerHasChanged = s6PowerStep(false);
	s6PowerRedrawCard(powerHasChanged);

	return powerHasChanged;
}

void uiUtilityBuildTgOrPCDisplayName(char *nameBuf, int bufferLen)
{
	int contactIndex;
	CodeplugContact_t contact;
	uint32_t id = (trxTalkGroupOrPcId & 0x00FFFFFF);
	int8_t manTS = tsGetManualOverrideFromCurrentChannel();

	if ((trxTalkGroupOrPcId >> 24) == TG_CALL_FLAG)
	{
		contactIndex = codeplugContactIndexByTGorPC(id, CONTACT_CALLTYPE_TG, &contact, (manTS ? manTS : (trxGetDMRTimeSlot() + 1)));
		if (contactIndex == -1)
		{
			if (id == ALL_CALL_VALUE)
			{
				snprintf(nameBuf, bufferLen, "%s", currentLanguage->all_call);
			}
			else
			{
				snprintf(nameBuf, bufferLen, "%s %u", currentLanguage->tg, (trxTalkGroupOrPcId & 0x00FFFFFF));
			}
		}
		else
		{
			codeplugUtilConvertBufToString(contact.name, nameBuf, 16);
		}
	}
	else
	{
		contactIndex = codeplugContactIndexByTGorPC(id, CONTACT_CALLTYPE_PC, &contact, (manTS ? manTS : (trxGetDMRTimeSlot() + 1)));
		if (contactIndex == -1)
		{
			dmrIdDataStruct_t currentRec;
			if (dmrIDLookup(id, &currentRec))
			{
				snprintf(nameBuf, bufferLen, currentRec.text);
			}
			else
			{
				// check LastHeard for TA data.
				LinkItem_t *item = lastHeardFindInList(id);
				if ((item != NULL) && (strlen(item->talkerAlias) != 0))
				{
					snprintf(nameBuf, bufferLen, item->talkerAlias);
				}
				else
				{
					if (id == ALL_CALL_VALUE)
					{
						snprintf(nameBuf, bufferLen, "%s", currentLanguage->all_call);
					}
					else
					{
						snprintf(nameBuf, bufferLen, "ID:%u", id);
					}
				}
			}
		}
		else
		{
			codeplugUtilConvertBufToString(contact.name, nameBuf, 16);
		}
	}
}

void acceptPrivateCall(uint32_t id, int timeslot)
{
	uiDataGlobal.PrivateCall.state = PRIVATE_CALL;
	uiDataGlobal.PrivateCall.lastID = (id & 0xffffff);
	uiDataGlobal.receivedPcId = 0x00;

	setOverrideTGorPC(uiDataGlobal.PrivateCall.lastID, true);

#if !defined(PLATFORM_GD77S)
	if (timeslot != trxGetDMRTimeSlot())
	{
		trxSetDMRTimeSlot(timeslot, true);
		tsSetManualOverride(((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) ? CHANNEL_CHANNEL : (CHANNEL_VFO_A + nonVolatileSettings.currentVFONumber)), (timeslot + 1));
	}
#else
	UNUSED_PARAMETER(timeslot);
#endif

}

// TYT project: programmable buttons, the table of the codeplug.
// A value that is not a function (0xFF in a codeplug that the CPS never wrote) gives the standard of that press.
static uint8_t tytButtonsTable[TYT_BTN_NUM];
static bool tytButtonsLoaded = false;
static uint16_t tytTalkPermitDelay = 0;

void tytButtonsLoad(void)
{
	// Side Button 1 + knob: TX Power. S6 1.3.19: Side Button 1 Short Press
	// Scan On/Off, Side Button 2 + knob Talkgroup, Up/Down Short Press Zone Up/Down, Up/Down Long Press Squelch Up/Down.
	static const uint8_t standard[TYT_BTN_NUM] = { TYT_FN_SCAN, TYT_FN_UNASSIGNED, TYT_FN_UNASSIGNED, TYT_FN_MONITOR,
			TYT_KNOB_TX_POWER, TYT_KNOB_TALKGROUP, TYT_FN_KEYPAD_LOCK, TYT_FN_UNASSIGNED, TYT_UPDOWN_ZONE, TYT_UPDOWN_LONG_SQUELCH };
	uint8_t raw[TYT_BTN_NUM];

	if (EEPROM_Read(TYT_BUTTONS_ADDR, raw, TYT_BTN_NUM) == false)
	{
		memset(raw, 0xFF, sizeof(raw));
	}

	for (int i = 0; i < TYT_BTN_NUM; i++)
	{
		bool isKnob = ((i == TYT_BTN_SB1_KNOB) || (i == TYT_BTN_SB2_KNOB));
		bool isSideLong = ((i == TYT_BTN_SB1_LONG) || (i == TYT_BTN_SB2_LONG));
		bool isUpDown = ((i == TYT_BTN_UPDOWN_SHORT) || (i == TYT_BTN_UPDOWN_LONG));
		uint8_t limit = (isKnob ? TYT_KNOB_NUM : ((i == TYT_BTN_UPDOWN_SHORT) ? TYT_UPDOWN_SHORT_NUM :
				((i == TYT_BTN_UPDOWN_LONG) ? TYT_UPDOWN_LONG_NUM : TYT_FN_NUM)));

		if (raw[i] >= limit)
		{
			tytButtonsTable[i] = standard[i];
		}
		else if ((isKnob == false) && (isUpDown == false) && (raw[i] == TYT_FN_MONITOR) && (isSideLong == false))
		{
			tytButtonsTable[i] = TYT_FN_UNASSIGNED; // Monitor needs a button that is held
		}
		else
		{
			tytButtonsTable[i] = raw[i];
		}
	}

	uint8_t delay;

	if (EEPROM_Read(S6_TALK_PERMIT_DELAY_ADDR, &delay, 1) == false)
	{
		delay = 0xFF;
	}
	tytTalkPermitDelay = s6TalkPermitDelayFromByte(delay);

	tytButtonsLoaded = true;
}

uint16_t tytTalkPermitDelayMs(void)
{
	if (tytButtonsLoaded == false)
	{
		tytButtonsLoad();
	}

	return tytTalkPermitDelay;
}

uint8_t tytButtonsGet(int slot)
{
	if (tytButtonsLoaded == false)
	{
		tytButtonsLoad();
	}

	return (((slot >= 0) && (slot < TYT_BTN_NUM)) ? tytButtonsTable[slot] : 0);
}

// The keypad is locked: true when this key or button event is the press that has the Keypad Lock function (it unlocks).
bool tytButtonsUnlockRequested(uint8_t key, uint16_t keyEvent, uint32_t buttons)
{
	// The * or # key with the Keypad Lock function unlocks with its own 4 second hold, in the lock screen (uiLockScreen.c).
	(void)keyEvent;

	if (key == 0)
	{
		if (((buttons & BUTTON_SK1_SHORT_UP) && (tytButtonsGet(TYT_BTN_SB1_SHORT) == TYT_FN_KEYPAD_LOCK)) ||
				((buttons & BUTTON_SK1_LONG_DOWN) && (tytButtonsGet(TYT_BTN_SB1_LONG) == TYT_FN_KEYPAD_LOCK)) ||
				((buttons & BUTTON_SK2_SHORT_UP) && (tytButtonsGet(TYT_BTN_SB2_SHORT) == TYT_FN_KEYPAD_LOCK)) ||
				((buttons & BUTTON_SK2_LONG_DOWN) && (tytButtonsGet(TYT_BTN_SB2_LONG) == TYT_FN_KEYPAD_LOCK)))
		{
			return true;
		}
	}

	return false;
}

// TYT project: Monitor is the Long Press function of a side button (the standard: Side Button 2). It starts when
// that button, alone, is held to the extra long time, and it ends when the button is released.
static uint32_t tytMonitorButton = BUTTON_SK2;

static bool tytMonitorStartRequested(uiEvent_t *ev)
{
	if (ev->keys.key != 0)
	{
		return false;
	}

	if ((tytButtonsGet(TYT_BTN_SB2_LONG) == TYT_FN_MONITOR) && (ev->buttons == (BUTTON_SK2_EXTRA_LONG_DOWN | BUTTON_SK2)))
	{
		tytMonitorButton = BUTTON_SK2;
		return true;
	}

	if ((tytButtonsGet(TYT_BTN_SB1_LONG) == TYT_FN_MONITOR) && (ev->buttons == (BUTTON_SK1_EXTRA_LONG_DOWN | BUTTON_SK1)))
	{
		tytMonitorButton = BUTTON_SK1;
		return true;
	}

	return false;
}

static bool tytMonitorButtonIsHeld(uiEvent_t *ev)
{
	if (tytMonitorButton == BUTTON_SK1)
	{
		return (BUTTONCHECK_UNIQUE_DOWN(ev, BUTTON_SK1) && (ev->keys.key == 0));
	}

	return (BUTTONCHECK_UNIQUE_DOWN(ev, BUTTON_SK2) && (ev->keys.key == 0));
}

bool handleMonitorMode(uiEvent_t *ev)
{
	// Time by which a DMR signal should have been decoded, including locking on to a DMR signal on a different CC
	const int DMR_MODE_CC_DETECT_TIME_MS = 375;// WAS:250;// Normally it seems to take about 125mS to detect DMR even if the CC is incorrect.

	if (monitorModeData.isEnabled)
	{
#if defined(PLATFORM_GD77S)
		if ((BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) || (BUTTONCHECK_DOWN(ev, BUTTON_SK1) == 0) || BUTTONCHECK_DOWN(ev, BUTTON_ORANGE) || (ev->events & ROTARY_EVENT))
#else
		if (tytMonitorButtonIsHeld(ev) == false) // TYT project: the button that has the Monitor function
#endif
		{
			monitorModeData.isEnabled = false;

			// Blindly set mode and BW, as maybe only FM BW has changed (MonitorMode ends to FM 25kHz if no DMR is detected)
			// Anyway, trxSetModeAndBandwidth() won't do anything if the current mode and BW are identical,
			trxSetModeAndBandwidth(currentChannelData->chMode, (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K) != 0));

			currentChannelData->sql = monitorModeData.savedSquelch;
			nonVolatileSettings.dmrCcTsFilter = monitorModeData.savedDMRCcTsFilter;
			nonVolatileSettings.dmrDestinationFilter = monitorModeData.savedDMRDestinationFilter;

			switch (monitorModeData.savedRadioMode)
			{
				case RADIO_MODE_ANALOG:
					trxSetRxCSS(RADIO_DEVICE_PRIMARY, currentChannelData->rxTone);
					break;
				case RADIO_MODE_DIGITAL:
					trxSetDMRColourCode(monitorModeData.savedDMRCc);
					trxSetDMRTimeSlot(monitorModeData.savedDMRTs, true);
					HRC6000InitDigitalDmrRx();
					audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
					break;
				default: // RADIO_MODE_NONE
					break;
			}

			headerRowIsDirty = true;

			if (uiVFOModeSweepScanning(true))
			{
				uiVFOSweepScanModePause(false, false);
			}
			else
			{
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				(void)addTimerCallback(uiUtilityRenderQSODataAndUpdateScreen, 2000, menuSystemGetCurrentMenuNumber(), true);
			}

			return true;
		}
	}
	else
	{
#if defined(PLATFORM_GD77S)
		if (BUTTONCHECK_LONGDOWN(ev, BUTTON_SK1) && BUTTONCHECK_LONGDOWN(ev, BUTTON_SK2)
#else
		if (tytMonitorStartRequested(ev) // TYT project: the button that has the Monitor function
#endif
				&& (trxGetMode() != RADIO_MODE_NONE)
				&& (((uiDataGlobal.Scan.toneActive == false) &&
						((uiDataGlobal.Scan.active == false) || (uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state == SCAN_STATE_PAUSED))))
						|| uiVFOModeSweepScanning(false))
		)
		{

			if (uiVFOModeSweepScanning(false))
			{
				uiVFOSweepScanModePause(true, true);
			}

			monitorModeData.savedRadioMode = trxGetMode();
			monitorModeData.savedSquelch = currentChannelData->sql;
			monitorModeData.savedDMRCcTsFilter = nonVolatileSettings.dmrCcTsFilter;
			monitorModeData.savedDMRDestinationFilter = nonVolatileSettings.dmrDestinationFilter;
			monitorModeData.savedDMRCc = trxGetDMRColourCode();
			monitorModeData.savedDMRTs = trxGetDMRTimeSlot();

			// Temporary override DMR filtering
			nonVolatileSettings.dmrCcTsFilter = DMR_CCTS_FILTER_NONE;
			nonVolatileSettings.dmrDestinationFilter = DMR_DESTINATION_FILTER_NONE;
			monitorModeData.dmrTimeout = DMR_MODE_CC_DETECT_TIME_MS;

			monitorModeData.dmrIsValid = false;
			monitorModeData.qsoInfoUpdated = true;
			monitorModeData.triggered = true;
			monitorModeData.isEnabled = true;

			// Start with DMR autodetection
			if (monitorModeData.savedRadioMode != RADIO_MODE_DIGITAL)
			{
				trxSetModeAndBandwidth(RADIO_MODE_DIGITAL, false);

				// current Channels|VFO mode has reverseRepeater set, handle this.
				if (uiDataGlobal.reverseRepeaterChannel && (menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE))
				{
					uint32_t rxFreq = currentChannelData->txFreq;
					uint32_t txFreq = (uiDataGlobal.talkaround ? rxFreq : currentChannelData->rxFreq);

					trxSetFrequency(rxFreq, txFreq, DMR_MODE_DMO);
				}
			}

			trxSetDMRColourCode(0);
			trxSetDMRTimeSlot(0, true);
			HRC6000ClearActiveDMRID();
			HRC6000ClearColorCodeSynchronisation();
			lastHeardClearLastID();

			HRC6000InitDigitalDmrRx();
			audioAmpDisable(AUDIO_AMP_CHANNEL_RF);

			headerRowIsDirty = true;
			return true;
		}
	}
	return false;
}

// Helper function that manages the returned value from the codeplug quickkey code
static bool setQuickkeyFunctionID(char key, uint16_t functionId, bool silent)
{
	if (
#if defined(PLATFORM_RD5R)
			// '5' is reserved for torch on RD-5R
			(key != '5') &&
#endif
			codeplugSetQuickkeyFunctionID(key, functionId))
	{
		if (silent == false)
		{
			nextKeyBeepMelody = (int16_t *)MELODY_ACK_BEEP;
		}
		return true;
	}

	nextKeyBeepMelody = (int16_t *)MELODY_ERROR_BEEP;

	return false;
}

void saveQuickkeyMenuIndex(char key, uint8_t menuId, uint8_t entryId, uint8_t function)
{
	uint16_t functionID;

	functionID = QUICKKEY_MENUVALUE(menuId, entryId, function);
	if (setQuickkeyFunctionID(key, functionID, false))
	{
		menuDataGlobal.menuOptionsTimeout = -1;// Flag to indicate that a QuickKey has just been set.
	}
}

void saveQuickkeyMenuLongValue(char key, uint8_t menuId, uint16_t entryId)
{
	uint16_t functionID;

	functionID = QUICKKEY_MENULONGVALUE(menuId, entryId);
	setQuickkeyFunctionID(key, functionID, ((menuId == 0) && (entryId == 0)));
}

void saveQuickkeyContactIndex(char key, uint16_t contactId)
{
	setQuickkeyFunctionID(key, QUICKKEY_CONTACTVALUE(contactId), false);
}

// Returns the index in either the CTCSS or DCS list of the tone (or closest match)
uint8_t cssGetToneIndex(uint16_t tone, CodeplugCSSTypes_t type)
{
	uint16_t *start = NULL;
	uint16_t *end = NULL;

	if (type & CSS_TYPE_CTCSS)
	{
		start = (uint16_t *)TRX_CTCSSTones;
		end = start + (TRX_NUM_CTCSS - 1);
	}
	else if (type & CSS_TYPE_DCS)
	{
		tone &= ~CSS_TYPE_DCS_MASK;
		start = (uint16_t *)TRX_DCSCodes;
		end = start + (TRX_NUM_DCS - 1);
	}

	if (start && end)
	{
		uint16_t *p = start;

		while((p <= end) && (*p < tone))
		{
			p++;
		}

		if (p <= end)
		{
			return (p - start);
		}
	}

	return 0U;
}

uint16_t cssGetToneFromIndex(uint8_t index, CodeplugCSSTypes_t type)
{
	if (type & CSS_TYPE_CTCSS)
	{
		if (index >= TRX_NUM_CTCSS)
		{
			index = 0;
		}
		return TRX_CTCSSTones[index];
	}
	else if (type & CSS_TYPE_DCS)
	{
		if (index >= TRX_NUM_DCS)
		{
			index = 0;
		}
		return (TRX_DCSCodes[index] | type);
	}

	return CODEPLUG_CSS_TONE_NONE;
}

void cssIncrement(uint16_t *tone, uint8_t *index, uint8_t step, CodeplugCSSTypes_t *type, bool loop, bool stayInCSSType)
{
	*index += step;

	if (*type & CSS_TYPE_CTCSS)
	{
		if (*index >= TRX_NUM_CTCSS)
		{
			if (stayInCSSType)
			{
				*index = 0;
			}
			else
			{
				*tone = cssGetToneFromIndex((*index = 0), (*type = CSS_TYPE_DCS));
				return;
			}
		}
		*tone = TRX_CTCSSTones[*index];
	}
	else if (*type & CSS_TYPE_DCS)
	{
		if (*index >= TRX_NUM_DCS)
		{
			if (stayInCSSType)
			{
				*index = 0;
			}
			else
			{
				if (*type & CSS_TYPE_DCS_INVERTED)
				{
					if (loop)
					{
						*tone = cssGetToneFromIndex((*index = 0), (*type = CSS_TYPE_CTCSS));
						return;
					}
					// We are at the end of whole list
					*index = TRX_NUM_DCS - 1;
				}
				else
				{
					*tone = cssGetToneFromIndex((*index = 0), (*type = (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED)));
					return;
				}
			}
		}
		*tone = TRX_DCSCodes[*index] | *type;
	}
	else if (*type & CSS_TYPE_NONE)
	{
		*tone = cssGetToneFromIndex((*index = 0), (*type = CSS_TYPE_CTCSS));
	}
}

void cssDecrement(uint16_t *tone, uint8_t *index, uint8_t step, CodeplugCSSTypes_t *type, bool loop, bool stayInCSSType)
{
	int16_t idx = *index - step;

	if (*type & CSS_TYPE_CTCSS)
	{
		if (idx < 0)
		{
			if (stayInCSSType)
			{
				idx = TRX_NUM_CTCSS - 1;
			}
			else
			{
				if (loop)
				{
					*tone = cssGetToneFromIndex((*index = (TRX_NUM_DCS - 1)), (*type = (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED)));
				}
				else
				{
					*tone = cssGetToneFromIndex((*index = 0), (*type = CSS_TYPE_NONE));
				}
				return;
			}
		}
		*tone = TRX_CTCSSTones[(*index = (uint8_t)idx)];
	}
	else if (*type & CSS_TYPE_DCS)
	{
		if (idx < 0)
		{
			if (stayInCSSType)
			{
				idx = TRX_NUM_DCS - 1;
			}
			else
			{
				if (*type & CSS_TYPE_DCS_INVERTED)
				{
					*tone = cssGetToneFromIndex((*index = (TRX_NUM_DCS - 1)), (*type = CSS_TYPE_DCS));
				}
				else
				{
					*tone = cssGetToneFromIndex((*index = (TRX_NUM_CTCSS - 1)), (*type = CSS_TYPE_CTCSS));
				}
				return;
			}
		}
		*tone = TRX_DCSCodes[(*index = (uint8_t)idx)] | *type;
	}
	else if (*type & CSS_TYPE_NONE)
	{
		if (loop)
		{
			*tone = cssGetToneFromIndex((*index = (TRX_NUM_DCS - 1)), (*type = (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED)));
		}
		else
		{
			*tone = cssGetToneFromIndex((*index = 0), (*type = CSS_TYPE_NONE));
		}
	}
}

bool uiQuickKeysShowChoices(char *buf, const int bufferLen, const char *menuTitle)
{
	bool settingOption = (menuDataGlobal.menuOptionsSetQuickkey != 0) || (menuDataGlobal.menuOptionsTimeout > 0);

	if (menuDataGlobal.menuOptionsSetQuickkey != 0)
	{
		snprintf(buf, bufferLen, "%s %c", currentLanguage->set_quickkey, menuDataGlobal.menuOptionsSetQuickkey);
		menuDisplayTitle(buf);
		displayDrawChoice(CHOICES_OKARROWS, true);

	}
	else if (settingOption == false)
	{
		menuDisplayTitle(menuTitle);
	}

	return settingOption;
}

bool uiQuickKeysIsStoring(uiEvent_t *ev)
{
	return ((ev->events & KEY_EVENT) && (menuDataGlobal.menuOptionsSetQuickkey != 0) && (menuDataGlobal.menuOptionsTimeout == 0));
}

void uiQuickKeysStore(uiEvent_t *ev, menuStatus_t *status)
{
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		menuDataGlobal.menuOptionsSetQuickkey = 0;
		menuDataGlobal.menuOptionsTimeout = 0;
		*status |= MENU_STATUS_ERROR;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		saveQuickkeyMenuIndex(menuDataGlobal.menuOptionsSetQuickkey, menuSystemGetCurrentMenuNumber(), menuDataGlobal.currentItemIndex, 0);
		menuDataGlobal.menuOptionsSetQuickkey = 0;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_LEFT))
	{
		saveQuickkeyMenuIndex(menuDataGlobal.menuOptionsSetQuickkey, menuSystemGetCurrentMenuNumber(), menuDataGlobal.currentItemIndex, FUNC_LEFT);
		menuDataGlobal.menuOptionsSetQuickkey = 0;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_RIGHT))
	{
		saveQuickkeyMenuIndex(menuDataGlobal.menuOptionsSetQuickkey, menuSystemGetCurrentMenuNumber(), menuDataGlobal.currentItemIndex, FUNC_RIGHT);
		menuDataGlobal.menuOptionsSetQuickkey = 0;
	}
}

void resetOriginalSettingsData(void)
{
	static const uint32_t unsetValue = 0xDEADBEEF;

	originalNonVolatileSettings.magicNumber = unsetValue;
}

void showErrorMessage(const char *message)
{
	displayClearBuf();
	displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG);
	displayPrintCentered(((DISPLAY_SIZE_Y - FONT_SIZE_3_HEIGHT) >> 1), message, FONT_SIZE_3);
	displayThemeResetToDefault();
	displayRender();
}

// S6 1.3.34: the power is shown by its name (V-LO, LO, MED, HI, V-HI), never in watts; no unit
const char *getPowerLevel(uint8_t level)
{
	return s6PowerName(level);
}

const char *getPowerLevelUnit(uint8_t level)
{
	(void)level;
	return "";
}

void uiSetUTCDateTimeInSecs(time_t_custom UTCdateTimeInSecs)
{
	uiDataGlobal.dateTimeSecs = UTCdateTimeInSecs;
#if ! defined(PLATFORM_GD77S)
	daytimeThemeChangeUpdate(true);
#endif
}

#ifdef USE_RTC
// Sun = 0.
uint8_t getDayOfTheWeek(uint8_t day, uint8_t month, uint8_t year)
{
	return ((day += (month < 3 ? year-- : (year - 2))), (23 * month / 9 + day + 4 + year / 4 - year / 100 + year / 400)) % 7;
}

time_t getEpochTime(RTC_TimeTypeDef *rtcTime, RTC_DateTypeDef *rtcDate)
{
	uint8_t   hh = rtcTime->Hours;
	uint8_t   mm = rtcTime->Minutes;
	uint8_t   ss = rtcTime->Seconds;
	uint8_t   d = rtcDate->Date;
	uint8_t   m = rtcDate->Month;
	uint16_t  y = rtcDate->Year;
	uint16_t  yr = (uint16_t)(y + (2000 - 1900));
	struct tm tim = { 0 };

	tim.tm_year = yr;
	tim.tm_mon = m - 1;
	tim.tm_mday = d;
	tim.tm_hour = hh;
	tim.tm_min = mm;
	tim.tm_sec = ss;

	return mktime(&tim);
}
#endif


/*
 * gmtime_r.c
 * Original Author: Adapted from tzcode maintained by Arthur David Olson.
 * Modifications:
 * - Changed to mktm_r and added __tzcalc_limits - 04/10/02, Jeff Johnston
 * - Fixed bug in mday computations - 08/12/04, Alex Mogilnikov <alx@intellectronika.ru>
 * - Fixed bug in __tzcalc_limits - 08/12/04, Alex Mogilnikov <alx@intellectronika.ru>
 * - Move code from _mktm_r() to gmtime_r() - 05/09/14, Freddie Chopin <freddie_chopin@op.pl>
 * - Fixed bug in calculations for dates after year 2069 or before year 1901. Ideas for
 *   solution taken from musl's __secs_to_tm() - 07/12/2014, Freddie Chopin
 *   <freddie_chopin@op.pl>
 * - Use faster algorithm from civil_from_days() by Howard Hinnant - 12/06/2014,
 * Freddie Chopin <freddie_chopin@op.pl>
 *
 * Converts the calendar time pointed to by tim_p into a broken-down time
 * expressed as local time. Returns a pointer to a structure containing the
 * broken-down time.
 */


/* Move epoch from 01.01.1970 to 01.03.0000 (yes, Year 0) - this is the first
 * day of a 400-year long "era", right after additional day of leap year.
 * This adjustment is required only for date calculation, so instead of
 * modifying time_t value (which would require 64-bit operations to work
 * correctly) it's enough to adjust the calculated number of days since epoch.
 */
#define EPOCH_ADJUSTMENT_DAYS	719468L
/* year to which the adjustment was made */
#define ADJUSTED_EPOCH_YEAR	0
/* 1st March of year 0 is Wednesday */
#define ADJUSTED_EPOCH_WDAY	3
/* there are 97 leap years in 400-year periods. ((400 - 97) * 365 + 97 * 366) */
#define DAYS_PER_ERA		146097L
/* there are 24 leap years in 100-year periods. ((100 - 24) * 365 + 24 * 366) */
#define DAYS_PER_CENTURY	36524L
/* there is one leap year every 4 years */
#define DAYS_PER_4_YEARS	(3 * 365 + 366)
/* number of days in a non-leap year */
#define DAYS_PER_YEAR		365
/* number of days in January */
#define DAYS_IN_JANUARY		31
/* number of days in non-leap February */
#define DAYS_IN_FEBRUARY	28
/* number of years per era */
#define YEARS_PER_ERA		400

#define SECSPERMIN	60L
#define MINSPERHOUR	60L
#define HOURSPERDAY	24L
#define SECSPERHOUR	(SECSPERMIN * MINSPERHOUR)
#define SECSPERDAY	(SECSPERHOUR * HOURSPERDAY)
#define DAYSPERWEEK	7
#define MONSPERYEAR	12
#define YEAR_BASE	1900
#define EPOCH_YEAR      1970
#define EPOCH_WDAY      4
#define EPOCH_YEARS_SINCE_LEAP 2
#define EPOCH_YEARS_SINCE_CENTURY 70
#define EPOCH_YEARS_SINCE_LEAP_CENTURY 370

#define isleap(y) ((((y) % 4) == 0 && ((y) % 100) != 0) || ((y) % 400) == 0)

struct tm *gmtime_r_Custom(const time_t_custom *__restrict tim_p, struct tm *__restrict res)
{
	long days, rem;
	const time_t_custom lcltime = *tim_p;
	int era, weekday, year;
	unsigned erayear, yearday, month, day;
	unsigned long eraday;

	days = lcltime / SECSPERDAY + EPOCH_ADJUSTMENT_DAYS;
	rem = lcltime % SECSPERDAY;
	if (rem < 0)
	{
		rem += SECSPERDAY;
		--days;
	}

	/* compute hour, min, and sec */
	res->tm_hour = (int) (rem / SECSPERHOUR);
	rem %= SECSPERHOUR;
	res->tm_min = (int) (rem / SECSPERMIN);
	res->tm_sec = (int) (rem % SECSPERMIN);

	/* compute day of week */
	if ((weekday = ((ADJUSTED_EPOCH_WDAY + days) % DAYSPERWEEK)) < 0)
		weekday += DAYSPERWEEK;
	res->tm_wday = weekday;

	/* compute year, month, day & day of year */
	/* for description of this algorithm see
	 * http://howardhinnant.github.io/date_algorithms.html#civil_from_days */
	era = (days >= 0 ? days : days - (DAYS_PER_ERA - 1)) / DAYS_PER_ERA;
	eraday = days - era * DAYS_PER_ERA;	/* [0, 146096] */
	erayear = (eraday - eraday / (DAYS_PER_4_YEARS - 1) + eraday / DAYS_PER_CENTURY -
			eraday / (DAYS_PER_ERA - 1)) / 365;	/* [0, 399] */
	yearday = eraday - (DAYS_PER_YEAR * erayear + erayear / 4 - erayear / 100);	/* [0, 365] */
	month = (5 * yearday + 2) / 153;	/* [0, 11] */
	day = yearday - (153 * month + 2) / 5 + 1;	/* [1, 31] */
	month += month < 10 ? 2 : -10;
	year = ADJUSTED_EPOCH_YEAR + erayear + era * YEARS_PER_ERA + (month <= 1);

	res->tm_yday = yearday >= DAYS_PER_YEAR - DAYS_IN_JANUARY - DAYS_IN_FEBRUARY ?
			yearday - (DAYS_PER_YEAR - DAYS_IN_JANUARY - DAYS_IN_FEBRUARY) :
			yearday + DAYS_IN_JANUARY + DAYS_IN_FEBRUARY + isleap(erayear);
	res->tm_year = year - YEAR_BASE;
	res->tm_mon = month;
	res->tm_mday = day;

	res->tm_isdst = 0;

	return (res);
}

time_t_custom mktime_custom(const struct tm * tb)
{
	const int totalDays[] = { -1, 30, 58, 89, 119, 150, 180, 211, 242, 272, 303, 333, 364 };
	time_t_custom t1;
	int days;

    days = totalDays[tb->tm_mon];
    if (!(tb->tm_year & 3) && (tb->tm_mon > 1))
	{
        days++;
	}

    t1 = (tb->tm_year - (EPOCH_YEAR - 1900)) * DAYS_PER_YEAR + ((tb->tm_year - 1L) / 4) - 17 + days + tb->tm_mday;
    t1 = (t1 * HOURSPERDAY) + tb->tm_hour;
	t1 = (t1 * MINSPERHOUR) + tb->tm_min;
	t1 = (t1 * SECSPERMIN) + tb->tm_sec;

    return (time_t_custom) t1;
}

#if defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
time_t_custom getRtcTime_custom(void)
{
	RTC_TimeTypeDef rtcTime = { 0 };
	RTC_DateTypeDef rtcDate = { 0 };
	struct tm RTCDateTime;

	HAL_RTC_GetTime(&hrtc, &rtcTime, RTC_FORMAT_BIN);
	HAL_RTC_GetDate(&hrtc, &rtcDate, RTC_FORMAT_BIN);


	memset(&RTCDateTime,0x00,sizeof(struct tm)); // clear entire struct
	RTCDateTime.tm_mday = rtcDate.Date;          /* day of the month, 1 to 31 */
	RTCDateTime.tm_mon = rtcDate.Month - 1;      /* months since January, 0 to 11 */
	RTCDateTime.tm_year = rtcDate.Year;          /* years since 1900 */
	RTCDateTime.tm_hour = rtcTime.Hours;
	RTCDateTime.tm_min = rtcTime.Minutes;
	RTCDateTime.tm_sec = rtcTime.Seconds;

	return mktime_custom(&RTCDateTime);
}

void setRtc_custom(time_t_custom tc)
{
	RTC_TimeTypeDef rtcTime = { 0 };
	RTC_DateTypeDef rtcDate = { 0 };
	struct tm RTCDateTime;

	gmtime_r_Custom(&tc, &RTCDateTime);

	rtcDate.Date = RTCDateTime.tm_mday;        /* day of the month, 1 to 31 */
	rtcDate.Month = RTCDateTime.tm_mon + 1 ;   /* months since January, 0 to 11 */
	rtcDate.Year = RTCDateTime.tm_year ;       /* years since 1900 */
	rtcTime.Hours = RTCDateTime.tm_hour;
	rtcTime.Minutes = RTCDateTime.tm_min;
	rtcTime.Seconds = RTCDateTime.tm_sec ;
	rtcTime.TimeFormat = RTC_HOURFORMAT12_PM;
	rtcTime.DayLightSaving = RTC_DAYLIGHTSAVING_NONE;
	rtcTime.StoreOperation = RTC_STOREOPERATION_RESET;

	HAL_RTC_SetDate(&hrtc, &rtcDate, RTC_FORMAT_BIN);
	HAL_RTC_SetTime(&hrtc, &rtcTime, RTC_FORMAT_BIN);
}
#endif


#if ! defined(PLATFORM_GD77S)
ticksTimer_t daytimeThemeTimer;
/*

SUNRISET.C - computes Sun rise/set times, start/end of twilight, and
             the length of the day at any date and latitude

Written as DAYLEN.C, 1989-08-16

Modified to SUNRISET.C, 1992-12-01

(c) Paul Schlyter, 1989, 1992

Released to the public domain by Paul Schlyter, December 1992

*/
/* +++Date last modified: 05-Jul-1997 */

/******************************************************************/
/* This function reduces any angle to within the first revolution */
/* by subtracting or adding even multiples of 360.0 until the     */
/* result is >= 0.0 and < 360.0                                   */
/******************************************************************/
#define INV360    (1.0 / 360.0)

/*****************************************/
/* Reduce angle to within 0..360 degrees */
/*****************************************/
static double revolution(double x)
{
	return(x - 360.0 * floor(x * INV360));
}  /* revolution */

/*********************************************/
/* Reduce angle to within -180..+180 degrees */
/*********************************************/
static double rev180(double x)
{
	return(x - 360.0 * floor(x * INV360 + 0.5));
}  /* revolution */

/*******************************************************************/
/* This function computes GMST0, the Greenwhich Mean Sidereal Time */
/* at 0h UT (i.e. the sidereal time at the Greenwhich meridian at  */
/* 0h UT).  GMST is then the sidereal time at Greenwich at any     */
/* time of the day.  I've generelized GMST0 as well, and define it */
/* as:  GMST0 = GMST - UT  --  this allows GMST0 to be computed at */
/* other times than 0h UT as well.  While this sounds somewhat     */
/* contradictory, it is very practical:  instead of computing      */
/* GMST like:                                                      */
/*                                                                 */
/*  GMST = (GMST0) + UT * (366.2422/365.2422)                      */
/*                                                                 */
/* where (GMST0) is the GMST last time UT was 0 hours, one simply  */
/* computes:                                                       */
/*                                                                 */
/*  GMST = GMST0 + UT                                              */
/*                                                                 */
/* where GMST0 is the GMST "at 0h UT" but at the current moment!   */
/* Defined in this way, GMST0 will increase with about 4 min a     */
/* day.  It also happens that GMST0 (in degrees, 1 hr = 15 degr)   */
/* is equal to the Sun's mean longitude plus/minus 180 degrees!    */
/* (if we neglect aberration, which amounts to 20 seconds of arc   */
/* or 1.33 seconds of time)                                        */
/*                                                                 */
/*******************************************************************/
static double greenwhich_mean_sideral_time_at_0_UT(double d)
{
    double sidtim0;

    /* Sidtime at 0h UT = L (Sun's mean longitude) + 180.0 degr  */
    /* L = M + w, as defined in sunpos().  Since I'm too lazy to */
    /* add these numbers, I'll let the C compiler do it for me.  */
    /* Any decent C compiler will add the constants at compile   */
    /* time, imposing no runtime or code overhead.               */
    sidtim0 = revolution((180.0 + 356.0470 + 282.9404) + (0.9856002585 + 4.70935E-5) * d);
    return sidtim0;
}

/******************************************************/
/* Computes the Sun's ecliptic longitude and distance */
/* at an instant given in d, number of days since     */
/* 2000 Jan 0.0.  The Sun's ecliptic latitude is not  */
/* computed, since it's always very near 0.           */
/******************************************************/
static void sunpos(double d, double *lon, double *r)
{
    double M,         /* Mean anomaly of the Sun */
           w,         /* Mean longitude of perihelion */
           /* Note: Sun's mean longitude = M + w */
           e,         /* Eccentricity of Earth's orbit */
           E,         /* Eccentric anomaly */
           x, y,      /* x, y coordinates in orbit */
           v;         /* True anomaly */

    /* Compute mean elements */
    M = revolution(356.0470 + 0.9856002585 * d);
    w = 282.9404 + 4.70935E-5 * d;
    e = 0.016709 - 1.151E-9 * d;

    /* Compute true longitude and radius vector */
    E = M + e * RADEG * SIND(M) * (1.0 + e * COSD(M));
    x = COSD(E) - e;
    y = sqrt(1.0 - e*e) * SIND(E);
    *r = sqrt(x*x + y*y);              /* Solar distance */
    v = ATAN2D(y, x);                  /* True anomaly */
    *lon = v + w;                        /* True solar longitude */
    if (*lon >= 360.0)
    {
        *lon -= 360.0;                   /* Make it 0..360 degrees */
    }
}

/******************************************************/
/* Computes the Sun's equatorial coordinates RA, Decl */
/* and also its distance, at an instant given in d,   */
/* the number of days since 2000 Jan 0.0.             */
/******************************************************/
static void sun_RA_dec(double d, double *RA, double *dec, double *r)
{
	double lon, obl_ecl, x, y, z;

	/* Compute Sun's ecliptical coordinates */
	sunpos(d, &lon, r);

	/* Compute ecliptic rectangular coordinates (z=0) */
	x = *r * COSD(lon);
	y = *r * SIND(lon);

	/* Compute obliquity of ecliptic (inclination of Earth's axis) */
	obl_ecl = 23.4393 - 3.563E-7 * d;

	/* Convert to equatorial rectangular coordinates - x is unchanged */
	z = y * SIND(obl_ecl);
	y = y * COSD(obl_ecl);

	/* Convert to spherical coordinates */
	*RA = ATAN2D(y, x);
	*dec = ATAN2D(z, sqrt(x*x + y*y));
}

/***************************************************************************/
/* Note: year,month,date = calendar date, 1801-2099 only.             */
/*       Eastern longitude positive, Western longitude negative       */
/*       Northern latitude positive, Southern latitude negative       */
/*       The longitude value IS critical in this function!            */
/*       altit = the altitude which the Sun should cross              */
/*               Set to -35/60 degrees for rise/set, -6 degrees       */
/*               for civil, -12 degrees for nautical and -18          */
/*               degrees for astronomical twilight.                   */
/*         upper_limb: non-zero -> upper limb, zero -> center         */
/*               Set to non-zero (e.g. 1) when computing rise/set     */
/*               times, and to zero when computing start/end of       */
/*               twilight.                                            */
/*        *rise = where to store the rise time                        */
/*        *set  = where to store the set  time                        */
/*                Both times are relative to the specified altitude,  */
/*                and thus this function can be used to comupte       */
/*                various twilight times, as well as rise/set times   */
/* Return value:  0 = sun rises/sets this day, times stored at        */
/*                    *trise and *tset.                               */
/*               +1 = sun above the specified "horizon" 24 hours.     */
/*                    *trise set to time when the sun is at south,    */
/*                    minus 12 hours while *tset is set to the south  */
/*                    time plus 12 hours. "Day" length = 24 hours     */
/*               -1 = sun is below the specified "horizon" 24 hours   */
/*                    "Day" length = 0 hours, *trise and *tset are    */
/*                    both set to the time when the sun is at south.  */
/*                                                                    */
/**********************************************************************/
int sunriset(int year, int month, int day, double lon, double lat, double altit, int upper_limb, double *trise, double *tset)
{
	double  d,  /* Days since 2000 Jan 0.0 (negative before) */
	sr,         /* Solar distance, astronomical units */
	sRA,        /* Sun's Right Ascension */
	sdec,       /* Sun's declination */
	sradius,    /* Sun's apparent radius */
	t,          /* Diurnal arc */
	tsouth,     /* Time when Sun is at south */
	sidtime;    /* Local sidereal time */

	int rc = 0; /* Return cde from function - usually 0 */

	/* Compute d of 12h local mean solar time */
	d = DAYS_SINCE_2000_JAN_0(year, month, day) + 0.5 - lon / 360.0;

	/* Compute local sideral time of this moment */
	//Greenwhich Mean Sidereal Time at 0h UT
	sidtime = revolution(greenwhich_mean_sideral_time_at_0_UT(d) + 180.0 + lon);

	/* Compute Sun's RA + Decl at this moment */
	sun_RA_dec(d, &sRA, &sdec, &sr);

	/* Compute time when Sun is at south - in hours UT */
	tsouth = 12.0 - rev180(sidtime - sRA)/15.0;

	/* Compute the Sun's apparent radius, degrees */
	sradius = 0.2666 / sr;

	/* Do correction to upper limb, if necessary */
	if (upper_limb)
	{
		altit -= sradius;
	}

	/* Compute the diurnal arc that the Sun traverses to reach */
	/* the specified altitide altit: */
	{
		double cost;
		cost = (SIND(altit) - SIND(lat) * SIND(sdec)) / (COSD(lat) * COSD(sdec));
		if (cost >= 1.0)
		{
			rc = -1; t = 0.0;       /* Sun always below altit */
		}
		else if (cost <= -1.0)
		{
			rc = +1; t = 12.0;      /* Sun always above altit */
		}
		else
		{
			t = ACOSD(cost)/15.0;   /* The diurnal arc, hours */
		}
	}

	/* Store rise and set times - in hours UT */
	*trise = tsouth - t;
	*tset  = tsouth + t;

	return rc;
}  /* __sunriset__ */

void daytimeThemeChangeUpdate(bool startup)
{
	if (settingsLocationIsValid() && settingsIsOptionBitSet(BIT_AUTO_NIGHT))
	{
		ticksTimerStart(&daytimeThemeTimer, (startup ? 2000 : DAYTIME_THEME_TIMER_INTERVAL));
		return;
	}

	ticksTimerReset(&daytimeThemeTimer);
}

void daytimeThemeApply(DayTime_t daytime)
{
	uiEvent_t e = { .buttons = 0, .keys = NO_KEYCODE, .rotary = 0, .function = FUNC_REDRAW, .events = FUNCTION_EVENT, .hasEvent = true, .time = ticksGetMillis() };

	if (uiDataGlobal.daytimeOverridden == UNDEFINED)
	{
		uiDataGlobal.daytime = daytime;
	}

#if defined(HAS_COLOURS)
	displayThemeResetToDefault(); // Apply new theme.
#else
	// Need to perform a full reset on the display to change back to non-inverted
	displayInit(((daytime == NIGHT) ^ settingsIsOptionBitSet(BIT_INVERSE_VIDEO)));
#endif
	uiNotificationShow(NOTIFICATION_TYPE_MESSAGE, NOTIFICATION_ID_MESSAGE, 1000, ((daytime == DAY) ? currentLanguage->daytime_theme_day : currentLanguage->daytime_theme_night), true);
	menuSystemCallCurrentMenuTick(&e); // redraw the current screen.

	displayLightTrigger(true);

	// Don't interrupt VP or melody for this.
}

void daytimeThemeTick(void)
{
	struct tm gmt;
	time_t_custom now = uiDataGlobal.dateTimeSecs;

	if (gmtime_r_Custom(&now, &gmt))
	{
		double trise, tset; // offsets (+/-, in hours) from midnight UTC
		bool afterSunrise = false;
		bool afterSunset = false;

		if (sunriset((gmt.tm_year + 1900), (gmt.tm_mon + 1), gmt.tm_mday,
				settingsLocationGetLongitude(), settingsLocationGetLatitude(), (-35.0 / 60.0), 1, &trise, &tset) == 0)
		{
			struct tm gmtOfMidnightToday = { .tm_year = gmt.tm_year, .tm_mon = gmt.tm_mon, .tm_mday = gmt.tm_mday, .tm_hour = 0, .tm_min = 0, .tm_sec = 0 };
			time_t_custom timeMidnightToday = mktime_custom(&gmtOfMidnightToday);
			time_t_custom timeRise = timeMidnightToday + (3600.0 * trise);
			time_t_custom timeSet = timeMidnightToday + (3600.0 * tset);

			// We past the current computed sunset time, then add 24 hours
			// to get the next day Sunrise and Sunset times (approx).
			if (now > timeSet)
			{
				timeRise += 86400;
				timeSet += 86400;
			}

			if ((now >= timeRise) || (now < timeSet))
			{
				afterSunrise = true;
			}

			if ((now >= timeSet) || (now < timeRise))
			{
				afterSunset = true;
			}

			if (afterSunrise && (afterSunset == false) && (uiDataGlobal.daytime == NIGHT) && (uiDataGlobal.daytimeOverridden == UNDEFINED))
			{
				daytimeThemeApply(DAY);
			}
			else if (afterSunset && (uiDataGlobal.daytime == DAY) && (uiDataGlobal.daytimeOverridden == UNDEFINED))
			{
				daytimeThemeApply(NIGHT);
			}
		}
	}
}

void uiChannelModeOrVFOModeThemeDaytimeChange(bool toggle, bool isChannelMode)
{
	if (toggle)
	{
		if (uiDataGlobal.daytimeOverridden == UNDEFINED)
		{
			uiDataGlobal.daytimeOverridden = ((uiDataGlobal.daytime == DAY) ? NIGHT : DAY);
		}
		else
		{
			uiDataGlobal.daytimeOverridden = ((uiDataGlobal.daytimeOverridden == DAY) ? NIGHT : DAY);
		}

		if (settingsIsOptionBitSet(BIT_AUTO_NIGHT) == false)
		{
			settingsSetOptionBit(BIT_AUTO_NIGHT_OVERRIDE, true);
			settingsSetOptionBit(BIT_AUTO_NIGHT_DAYTIME, (bool)uiDataGlobal.daytimeOverridden);
		}
	}
	else
	{
		uiDataGlobal.daytimeOverridden = UNDEFINED;

		if (settingsIsOptionBitSet(BIT_AUTO_NIGHT) == false)
		{
			settingsSetOptionBit(BIT_AUTO_NIGHT_OVERRIDE, false);
		}
	}

	daytimeThemeApply(toggle ? uiDataGlobal.daytimeOverridden : uiDataGlobal.daytime);
	uiDataGlobal.displayQSOStatePrev = QSO_DISPLAY_DEFAULT_SCREEN;
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;

	if (isChannelMode)
	{
		uiChannelModeUpdateScreen(0);
	}
	else
	{
		uiVFOModeUpdateScreen(0);
	}
}

#endif

bool txInhibitCheckAndWarn(void)
{
	if (settingsIsOptionBitSet(BIT_TX_INHIBIT))
	{
		if ((uiNotificationIsVisible() == false) ||
				(uiNotificationIsVisible() && uiNotificationGetId() != NOTIFICATION_ID_TX_INHIBIT))
		{
			uiNotificationShow(NOTIFICATION_TYPE_MESSAGE, NOTIFICATION_ID_TX_INHIBIT, 1000, currentLanguage->tx_inhibit, true);

			soundSetMelody(MELODY_ERROR_BEEP);
		}

		return true;
	}

	return false;
}

#if defined(STM32F405xx) && ! defined(PLATFORM_MD9600)
uint32_t cpuGetSignature(void)
{
	return (DBGMCU->IDCODE & 0x00000FFF);
}

uint32_t cpuGetRevision(void)
{
	return ((DBGMCU->IDCODE >> 16) & 0x0000FFFF);
}

uint32_t cpuGetPackage(void)
{
	return (((*(__IO uint16_t *) (0x1FFF7BF0)) & 0x0700) >> 8);
}

int32_t cpuGetFlashSize(void)
{
	return (*(__IO uint16_t *) (0x1FFF7A22));
}
#endif
