#include "functions/s6_shown.h"

uint8_t s6ChannelKeyId(bool optionalDmrIdFlag, uint8_t chEncrypt)
{
	// S6 1.3.25: no radio-wide TX key. Key 1..12 or clear, as the CPS (1.3.20) reads the byte. A record
	// with the Optional DMR ID flag still set was not read through codeplugChannelGetDataForIndex() (which turns
	// byte 42 into the key choice and clears the flag): its byte holds part of an ID, not a key.
	if (optionalDmrIdFlag)
	{
		return 0;
	}
	return (((chEncrypt >= 1) && (chEncrypt <= S6_CHANNEL_KEYS)) ? chEncrypt : 0);
}

bool s6ChannelKeyByteBad(bool optionalDmrIdFlag, uint8_t chEncrypt)
{
	// With the own-ID flag still set the byte holds part of an ID, not a key (see above): not judged here
	return ((optionalDmrIdFlag == false) && (chEncrypt > S6_CHANNEL_KEYS) && (chEncrypt != 0xFFU));
}

uint8_t s6ChannelKeyFromOwnIdMark(uint8_t mark)
{
	if ((mark >= 0xA1U) && (mark <= 0xACU))
	{
		return (uint8_t)(mark - 0xA0U);
	}
	return ((mark == 0xAFU) ? 0xFFU : S6_KEY_BYTE_DAMAGED);
}

uint8_t s6ChannelKeyForType(uint8_t storedType, uint8_t chEncrypt)
{
	return ((storedType > 2U) ? S6_KEY_BYTE_DAMAGED : chEncrypt);
}

bool s6ChannelNamesKey(bool optionalDmrIdFlag, uint8_t chEncrypt)
{
	return ((s6ChannelKeyId(optionalDmrIdFlag, chEncrypt) != 0) || s6ChannelKeyByteBad(optionalDmrIdFlag, chEncrypt));
}

bool s6TxKeyRefused(bool channelDigital, bool radioDigital, bool namesKey, bool keyMissing)
{
	return (radioDigital ? keyMissing : (channelDigital && namesKey));
}

uint8_t s6ChannelEncState(bool digital, uint8_t keyId, bool keyLoaded)
{
	if ((digital == false) || (keyId == 0))
	{
		return 0;
	}
	return (keyLoaded ? 1 : 2);
}

// S6 1.3.34: the levels, lowest first: their bytes (the same on both radio types), their transmitter steps, names
#if defined(PLATFORM_VARIANT_UV380_PLUS_10W)
static const uint8_t LEVEL_BYTE[S6_POWER_NAMED] = { 1, 3, 6, 8, 9 };
static const uint8_t LEVEL_STEP[S6_POWER_NAMED] = { 0, 2, 5, 7, 8 }; // 50 mW, 500 mW, 2 W, 5 W, 10 W
static const char *const LEVEL_NAME[S6_POWER_NAMED] = { "V-LO", "LO", "MED", "HI", "V-HI" };
#else
static const uint8_t LEVEL_BYTE[S6_POWER_NAMED] = { 1, 3, 6, 8 };
static const uint8_t LEVEL_STEP[S6_POWER_NAMED] = { 0, 2, 5, 8 };    // 50 mW, 500 mW, 2 W, 5 W (the high point)
static const char *const LEVEL_NAME[S6_POWER_NAMED] = { "V-LO", "LO", "MED", "HI" };
#endif

// The level's place in the lists; any other byte is the top level
static int levelIndex(uint8_t librePower)
{
	for (int i = 0; i < S6_POWER_NAMED; i++)
	{
		if (LEVEL_BYTE[i] == librePower)
		{
			return i;
		}
	}
	return (S6_POWER_NAMED - 1);
}

uint8_t s6ChannelPowerByte(uint8_t librePower)
{
	return LEVEL_BYTE[levelIndex(librePower)];
}

uint8_t s6ChannelPowerLevel(uint8_t librePower)
{
	return LEVEL_STEP[levelIndex(librePower)];
}

uint8_t s6ChannelPowerStep(uint8_t librePower, bool up)
{
	int i = levelIndex(librePower);

	if (up)
	{
		return LEVEL_BYTE[(i < (S6_POWER_NAMED - 1)) ? (i + 1) : i];
	}

	return LEVEL_BYTE[(i > 0) ? (i - 1) : i];
}

const char *s6PowerName(uint8_t level)
{
	for (int i = 0; i < S6_POWER_NAMED; i++)
	{
		if (LEVEL_STEP[i] == level)
		{
			return LEVEL_NAME[i];
		}
	}
	return LEVEL_NAME[S6_POWER_NAMED - 1]; // a step that is not a level: the radio only uses the levels' steps
}


uint8_t s6ShownEncState(bool showsOtherChannel, uint8_t receiverState, uint8_t channelState)
{
	return (showsOtherChannel ? channelState : receiverState);
}

bool s6ShownEnterSwaps(bool away, bool inWindow)
{
	return (away && (inWindow == false));
}

bool s6ShownLeaveSwaps(bool away, bool inWindow)
{
	return (away && inWindow);
}

bool s6ShownDrawOpensWindow(bool inWindow)
{
	return (inWindow == false);
}

int16_t s6ShownSignalDbm(bool receiverAway, int16_t receiverDbm)
{
	return (receiverAway ? S6_SHOWN_NO_SIGNAL_DBM : receiverDbm);
}

uint8_t s6RxKeyId(int16_t heldKeyId, uint8_t currentKeyId)
{
	return ((heldKeyId >= 0) ? (uint8_t)heldKeyId : currentKeyId);
}

s6Badge_t s6ModeBadge(bool isDigital, bool isSpdr, uint8_t encState)
{
	if (isDigital == false)
	{
		return S6_BADGE_FM;
	}

	if (isSpdr)
	{
		return S6_BADGE_SPDR;
	}

	(void)encState;
	return S6_BADGE_DMR; // 1.3.41: encrypted or clear, the mode: DMR; 1.3.42: the key missing too (no KEY?)
}

s6Badge_t s6SpdrBadge(s6Badge_t badge, bool channelBoth, bool callHeard, bool callBoth)
{
	return (((badge == S6_BADGE_SPDR) && (callHeard ? callBoth : channelBoth)) ? S6_BADGE_SPDR_PLUS : badge);
}

const char *s6ModeBadgeText(s6Badge_t badge)
{
	static const char *const TEXT[] = { "FM", "DMR", "SPDR", "SPDR+" };

	return (((unsigned)badge <= (unsigned)S6_BADGE_SPDR_PLUS) ? TEXT[badge] : "FM");
}

s6KeyIcon_t s6KeyIcon(uint8_t txState, bool rxTraffic, bool rxConfirmedEncrypted)
{
	if (txState != 0)
	{
		return ((txState == 2) ? S6_KEY_ICON_KEY : S6_KEY_ICON_CROSSED);
	}
	if (rxTraffic)
	{
#if defined(S6_KEY_ICON_NEG) && defined(__arm__)
#error "S6_KEY_ICON_NEG is a host-test negative control only"
#elif defined(S6_KEY_ICON_NEG)
		(void)rxConfirmedEncrypted;
		return S6_KEY_ICON_KEY; // host-test negative control: an assumed key (the channel is keyed)
#else
		return (rxConfirmedEncrypted ? S6_KEY_ICON_KEY : S6_KEY_ICON_CROSSED);
#endif
	}
	return S6_KEY_ICON_NONE;
}

s6TxGate_t s6TxGate(bool digital, uint8_t keyId, bool keyLoaded, bool hotspot)
{
	if ((digital == false) || (keyId == 0))
	{
		return S6_TX_GATE_CLEAR;
	}
	return ((keyLoaded && (hotspot == false)) ? S6_TX_GATE_ENCRYPTED : S6_TX_GATE_REFUSE);
}

bool s6TxArmedOk(bool keyed, bool spdrChannel, bool aesActive, bool spdrActive)
{
	if (spdrChannel)
	{
		return spdrActive;
	}
	return ((keyed == false) || aesActive);
}
