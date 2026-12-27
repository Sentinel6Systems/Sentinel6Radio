/*
 * S6 1.3.62: Last Heard on the radio (include/functions/s6_lastheard_radio.h).
 * The list logic is functions/s6_lastheard.c (host-tested); here the flash
 * ring, the clock, the hooks and the distance text.
 */
#include <string.h>
#include <stdio.h>
#include "functions/s6_lastheard_radio.h"
#include "functions/s6_location.h"
#include "functions/s6_wmm_store.h"
#include "functions/settings.h"
#include "functions/codeplug.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "hardware/SPI_Flash.h"
#include "io/LEDs.h"
#include "user_interface/uiGlobals.h"
#include "interfaces/gps.h" // after uiGlobals.h (time_t_custom)
#include "user_interface/menuSystem.h"
#include "crypto/dmr_aes_hook.h"
#include "user_interface/uiUtilities.h"
#include "functions/s6_spdr_channel.h" // always: the SPDR channel test must never be compiled out
#include "functions/s6_spdr_tx.h" // S6_SPDR_SENDER
#include "functions/s6_spdr_rx.h"
#include "functions/s6_spdr_card.h"

// In CCM RAM (not zeroed at start-up: s6LhRadioInit sets it before anything reads it)
__attribute__((section(".ccmram"))) s6Lh_t s6LastHeard;
__attribute__((section(".ccmram"))) static uint8_t s6LhBuf[S6_LH_SNAP_SIZE];
static uint32_t s6LhExpireAt;
static bool s6LhReady = false;

static uint32_t s6LhRtcNow(void)
{
	return (uint32_t)uiDataGlobal.dateTimeSecs;
}

static bool s6LhReadSlot(int slot, uint8_t *buf, void *ctx)
{
	(void)ctx;
	return SPI_Flash_read(S6_LH_FLASH_ADDR + ((uint32_t)slot * S6_LH_SLOT_SIZE), buf, S6_LH_SNAP_SIZE);
}

void s6LhRadioInit(void)
{
	s6LhInit(&s6LastHeard);
	(void)s6LhRingLoad(&s6LastHeard, s6LhReadSlot, NULL, s6LhBuf); // only our own snapshots; anything else: empty
	memset(s6LhBuf, 0, sizeof(s6LhBuf));
	s6LhExpireAt = ticksGetMillis();
	s6LhReady = true;
}

static void s6LhSave(uint32_t now)
{
	int slot = ((s6LastHeard.slot < 0) ? 0 : ((s6LastHeard.slot + 1) % (int)S6_LH_SLOTS));
	uint32_t addr = S6_LH_FLASH_ADDR + ((uint32_t)slot * S6_LH_SLOT_SIZE);

	s6LhSnapMake(&s6LastHeard, now, s6LhRtcNow(), s6LastHeard.seq + 1U, s6LhBuf);
	if ((addr % 4096U) == 0U)
	{
		SPI_Flash_eraseSector(addr); // this slot and the next one (both older than the newest)
	}
	SPI_Flash_write(addr, s6LhBuf, (int)S6_LH_SNAP_SIZE);
	memset(s6LhBuf, 0, sizeof(s6LhBuf));
	s6LastHeard.slot = (int8_t)slot;
	s6LastHeard.dirty = false;
	s6LastHeard.saved = true;
	s6LastHeard.lastSave = now;
}

static bool s6LhRadioIdle(void)
{
	return ((trxTransmissionEnabled == false) && (trxIsTransmitting == false) && (ledsGreenShouldBeOn() == false));
}

void s6LhRadioTick(void)
{
	uint32_t now = ticksGetMillis();

	if (s6LhReady == false)
	{
		return;
	}
	// 1.3.66: SPDR callers are taken in by s6LhRadioSpdrPoll()
	if ((uint32_t)(now - s6LhExpireAt) >= S6_LH_SAVE_MS)
	{
		s6LhExpireAt = now;
		s6LhExpire(&s6LastHeard, now, s6LhRtcNow());
	}
	if (s6LastHeard.dirty && ((s6LastHeard.saved == false) || ((uint32_t)(now - s6LastHeard.lastSave) >= S6_LH_SAVE_MS)) &&
			s6LhRadioIdle())
	{
		s6LhSave(now);
	}
}

void s6LhRadioPowerOff(void)
{
	if (s6LhReady && s6LastHeard.dirty)
	{
		s6LhSave(ticksGetMillis());
	}
}

void s6LhRadioClear(void)
{
	for (uint32_t a = S6_LH_FLASH_ADDR; a < (S6_LH_FLASH_ADDR + S6_LH_FLASH_SIZE); a += 4096U)
	{
		SPI_Flash_eraseSector(a);
	}
	s6LhClear(&s6LastHeard);
	s6LastHeard.slot = -1;
	s6LastHeard.dirty = false;
}

void s6LhRadioClockTrue(void)
{
	if (s6LhReady)
	{
		s6LhClockTrue(&s6LastHeard, ticksGetMillis(), s6LhRtcNow());
	}
}

void s6LhRadioNameFor(uint32_t id, const char *source, bool isName, char out[S6_LH_NAME_LEN + 1])
{
	int n = 0;

	memset(out, 0, S6_LH_NAME_LEN + 1);
	if ((source == NULL) || (source[0] == 0) || (strncmp(source, "ID:", 3) == 0))
	{
		snprintf(out, S6_LH_NAME_LEN + 1, "%u", (unsigned)(id & 0xFFFFFFU));
		return;
	}
	while ((source[n] == ' ') && (n < 32))
	{
		n++;
	}
	source += n;
	for (n = 0; (n < S6_LH_NAME_LEN) && (source[n] != 0) && (isName || (source[n] != ' ')); n++)
	{
		out[n] = source[n];
	}
	while ((n > 0) && (out[n - 1] == ' '))
	{
		out[--n] = 0;
	}
	if (n == 0)
	{
		snprintf(out, S6_LH_NAME_LEN + 1, "%u", (unsigned)(id & 0xFFFFFFU));
	}
}

// "On" what: the channel's name, or "VFO"
static void s6LhChannelName(char out[S6_LH_CHAN_LEN + 1])
{
	memset(out, 0, S6_LH_CHAN_LEN + 1);
	if (menuSystemGetRootMenuNumber() == UI_VFO_MODE)
	{
		snprintf(out, S6_LH_CHAN_LEN + 1, "VFO");
	}
	else if (currentChannelData != NULL)
	{
		char name[S6_LH_CHAN_LEN + 1];

		codeplugUtilConvertBufToString(currentChannelData->name, name, S6_LH_CHAN_LEN);
		memcpy(out, name, S6_LH_CHAN_LEN);
	}
}

static bool s6LhOnSpdrChannel(void)
{
	return ((currentChannelData != NULL) && s6SpdrChannelIs(currentChannelData->NOT_IN_CODEPLUG_flag));
}

void s6LhRadioDmr(uint32_t id, bool privateCall, const char *contact, bool contactIsName, const char *talkerAlias)
{
	char name[S6_LH_NAME_LEN + 1];
	char chan[S6_LH_CHAN_LEN + 1];
	int state = dmrAesRxState(); // 0 clear, 1 being decrypted, 2 encrypted with no key that fits

	if ((s6LhReady == false) || s6LhOnSpdrChannel() || (id == 0U))
	{
		return; // on an SPDR channel the DMR LC holds encrypted IDs: only s6LhRadioSpdr records there
	}
	if (state == 2)
	{
		// an encrypted call the radio cannot decrypt: not in Last Heard; if this call was taken in before its PI
		// header told that, it goes again
		s6LhDropCall(&s6LastHeard, ticksGetMillis(), id);
		return;
	}
	if ((contactIsName == false) && (contact != NULL) && (strncmp(contact, "ID:", 3) == 0) && (talkerAlias != NULL) && (talkerAlias[0] != 0))
	{
		s6LhRadioNameFor(id, talkerAlias, false, name);
	}
	else
	{
		s6LhRadioNameFor(id, contact, contactIsName, name);
	}
	s6LhChannelName(chan);
	s6LhHeard(&s6LastHeard, ticksGetMillis(), s6LhRtcNow(), id, ((state == 1) ? S6_LH_KIND_DMR_KEY : S6_LH_KIND_DMR),
			privateCall, name, chan);
}

void s6LhRadioPosition(uint32_t id, double latDeg, double lonDeg)
{
	if (s6LhReady)
	{
		s6LhPosition(&s6LastHeard, ticksGetMillis(), id, latDeg, lonDeg);
	}
}

void s6LhRadioSpdr(uint32_t id, bool privateCall, const char *contact, bool contactIsName, const char *chan)
{
	char name[S6_LH_NAME_LEN + 1];

	if ((s6LhReady == false) || (id == 0U))
	{
		return;
	}
	s6LhRadioNameFor(id, contact, contactIsName, name);
	s6LhHeard(&s6LastHeard, ticksGetMillis(), s6LhRtcNow(), id, S6_LH_KIND_SPDR, privateCall, name, chan);
	memset(name, 0, sizeof(name));
}

bool s6LhRadioStrip(bool callerHasPos, double callerLat, double callerLon, char out[S6_GEO_STRIP_SIZE])
{
	if ((callerHasPos == false) || (GPS_IS_FITTED() == false) || ((gpsData.Status & GPS_STATUS_HAS_FIX) == 0))
	{
		snprintf(out, S6_GEO_STRIP_SIZE, "---  ---"); // S6 1.5.2 (spec 11.3): the distance and the bearing are not known
		return false;
	}
	double lat = gpsData.LatitudeHiRes, lon = gpsData.LongitudeHiRes;
	int shown;
	int trueBearing = s6GeoBearingTrue(lat, lon, callerLat, callerLon);
	char letter = s6BearingShown(s6BearingRefFromByte(nonVolatileSettings.bearingReference), s6WmmStoreModel(),
			((gpsData.Status & GPS_STATUS_HAS_TIME) != 0), gpsData.Time, lat, lon, trueBearing, &shown);

	s6GeoStrip(s6GeoDistanceM(lat, lon, callerLat, callerLon), TYT_UNITS_METRIC(), shown, letter, out);
	return true;
}

bool s6LhRadioCallPos(uint32_t id, double *latDeg, double *lonDeg)
{
	uint32_t now = ticksGetMillis();

	for (int i = 0; i < s6LastHeard.count; i++)
	{
		const s6LhEntry_t *e = &s6LastHeard.e[i];

		if ((e->id == (id & 0xFFFFFFU)) && (e->flags & S6_LH_F_SESSION) && ((uint32_t)(now - e->heardTick) <= S6_LH_SAME_CALL_MS))
		{
			if ((e->flags & S6_LH_F_POS) == 0)
			{
				return false;
			}
			*latDeg = ((double)e->lat / 10000000.0);
			*lonDeg = ((double)e->lon / 10000000.0);
			return true;
		}
	}
	return false; // not (yet) in Last Heard: no position with this call
}

#if defined(S6_SPDR_SENDER)
// What makes it another channel: name (which VFO), frequency, colour code, key and type
typedef struct
{
	char chan[S6_LH_CHAN_LEN + 1];
	uint32_t rxFreq;
	uint8_t color, key, flags;
} s6CardChannel_t;

static s6CardChannel_t cardOn;      // the channel of what is shown
static s6CardChannel_t cardSampled; // the priority channel the scan looked at last

static void spdrCardChannelNow(s6CardChannel_t *is)
{
	memset(is, 0, sizeof(*is));
	s6LhChannelName(is->chan);
	is->rxFreq = currentChannelData->rxFreq;
	is->color = currentChannelData->txColor;
	is->key = currentChannelData->encrypt;
	is->flags = currentChannelData->NOT_IN_CODEPLUG_flag;
}

static void spdrRecordCaller(const s6SpdrCardView_t *v, const char *chan)
{
	char name[MAX_DMR_ID_CONTACT_TEXT_LENGTH];
	bool isContact;

	(void)uiUtilitySpdrCallerName(v->src, name, &isContact); // S6 1.5.2: as the CALL card; empty: the ID is shown
	s6LhRadioSpdr(v->src, v->privateCall, name, isContact, chan);
	if (v->pos == (uint8_t)S6_CC_POS_FIX)
	{
		s6LhRadioPosition(v->src, v->latDeg, v->lonDeg); // the position that came with this call
	}
	s6SpdrWipe(name, sizeof(name));
}

// S6 1.5.1: a position packet that is not shown (another caller, another channel or a transmission came): its caller all the same
static void spdrRecordLone(const char *chan)
{
	s6SpdrCardView_t v;

	if (s6SpdrCardLoneTake(&v))
	{
		spdrRecordCaller(&v, chan);
		s6SpdrWipe(&v, sizeof(v));
	}
}
#endif

void s6SpdrCardFollowsChannel(void)
{
#if defined(S6_SPDR_SENDER)
	static bool have = false;
	static bool sampled = false;
	static uint32_t cardCalls = 0;
	s6CardChannel_t is;
	uint32_t calls = s6SpdrCardCalls();

	spdrCardChannelNow(&is);
	if (uiChannelModeScanIsSampling())
	{
		// a short look of the scan at the priority channel: the card stays
		if (have && (memcmp(&is, &cardOn, sizeof(is)) != 0)) // the very short look keeps this channel loaded: nothing can be heard there
		{
			memcpy(&cardSampled, &is, sizeof(is));
			sampled = true;
		}
		return;
	}
	if (s6SpdrCardMustGo((have && (memcmp(&is, &cardOn, sizeof(is)) != 0)), sampled, (calls != cardCalls)))
	{
		s6SpdrCardForget();
		spdrRecordLone(cardOn.chan);
	}
	else if (sampled && (memcmp(&is, &cardSampled, sizeof(is)) != 0))
	{
		s6SpdrCardWaitRelease(); // a packet heard on the priority channel is not shown on this one
		spdrRecordLone(cardSampled.chan);
	}
	sampled = false;
	cardCalls = calls;
	memcpy(&cardOn, &is, sizeof(is));
	have = true;
#endif
}

void s6LhRadioSpdrPoll(void)
{
#if defined(S6_SPDR_SENDER)
	static uint32_t seen;
	static uint32_t callsSeen;
	static s6SpdrLightState_t light;
	static char callChan[S6_LH_CHAN_LEN + 1]; // the channel the call shown came on
	uint32_t n = s6SpdrCardNumber();
	s6SpdrCardView_t v;
	s6CardChannel_t is;
	bool have;

	if (trxTransmissionEnabled)
	{
		s6SpdrCardWaitRelease(); // its call is not heard any more
	}
	spdrCardChannelNow(&is);
	if (s6SpdrCardCalls() != callsSeen)
	{
		callsSeen = s6SpdrCardCalls();
		memcpy(callChan, is.chan, sizeof(callChan));
	}
	spdrRecordLone(uiChannelModeScanIsSampling() ? cardOn.chan : is.chan); // before the caller who came after it
	if (n == seen)
	{
		return;
	}
	seen = n;
	have = ((n != 0U) && s6SpdrCardGet(&v));
	if (s6SpdrLightNow(&light, (have && v.live), callsSeen))
	{
		displayLightForCall(); // S6 1.5.2: an SPDR call lights the screen like a DMR call, on every screen
	}
	if (have)
	{
		spdrRecordCaller(&v, callChan);
	}
	s6SpdrWipe(&v, sizeof(v));
#endif
}
