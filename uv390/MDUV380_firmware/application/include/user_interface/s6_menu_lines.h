/*
 * Sentinel6: the entry numbers of the two quick menus (still held by QuickKeys stored on a radio), and
 * the lines of the radio's one menu (menuMain.c). Kept in a header so that the host test
 * checks the real tables.
 *
 * QuickKeys stored on a radio hold entry numbers, so the quick menu numbers must never change: the
 * _Static_asserts below stop the build if one moves.
 *
 * S6 1.3.17: the General options, Radio options and Channel Details menus are gone (their settings are
 * set with the CPS; the firmware still uses the stored values), and their tables with them. A QuickKey
 * that still holds one of those menus is refused (menuSystemPushNewMenu()).
 *
 * The menu part is only compiled where S6_MENU_LINES_MAIN is defined before the include.
 */
#ifndef _S6_MENU_LINES_H_
#define _S6_MENU_LINES_H_

#include <stdint.h>

// QuickMenus
enum CHANNEL_SCREEN_QUICK_MENU_ITEMS
{
	CH_SCREEN_QUICK_MENU_COPY2VFO = 0,
	CH_SCREEN_QUICK_MENU_COPY_FROM_VFO,
	CH_SCREEN_QUICK_MENU_FILTER_FM,
	CH_SCREEN_QUICK_MENU_FILTER_DMR,
	CH_SCREEN_QUICK_MENU_DMR_CC_SCAN,
	CH_SCREEN_QUICK_MENU_FILTER_DMR_TS,
	CH_SCREEN_QUICK_MENU_TALKAROUND,
	CH_SCREEN_QUICK_MENU_AUDIO_MUTE,
	NUM_CH_SCREEN_QUICK_MENU_ITEMS,
	CH_SCREEN_QUICK_MENU_ROAMING // TYT project: hidden (behind the end of the list), roaming is always off
};

enum VFO_SCREEN_QUICK_MENU_ITEMS
{
#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_RD5R) || defined(PLATFORM_DM1801A) || defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
	VFO_SCREEN_QUICK_MENU_VFO_A_B = 0,
	VFO_SCREEN_QUICK_MENU_TX_SWAP_RX,
#elif defined(PLATFORM_DM1801)
	VFO_SCREEN_QUICK_MENU_TX_SWAP_RX = 0,
#endif
	VFO_SCREEN_QUICK_MENU_BOTH_TO_RX,
	VFO_SCREEN_QUICK_MENU_BOTH_TO_TX,
	VFO_SCREEN_QUICK_MENU_FILTER_FM,
	VFO_SCREEN_QUICK_MENU_FILTER_DMR,
	VFO_SCREEN_QUICK_MENU_DMR_CC_SCAN,
	VFO_SCREEN_QUICK_MENU_FILTER_DMR_TS,
	VFO_SCREEN_QUICK_MENU_VFO_TO_NEW,
	VFO_SCREEN_QUICK_MENU_TONE_SCAN,
	VFO_SCREEN_QUICK_MENU_DUAL_SCAN, // S6 1.3.24: Dual Scan is gone; the number stays, the line is not shown
	VFO_SCREEN_QUICK_MENU_FREQ_BIND_MODE,
	VFO_SCREEN_QUICK_MENU_AUDIO_MUTE,
	NUM_VFO_SCREEN_QUICK_MENU_ITEMS
};

// S6 1.3.11: "DMR Filter" is not shown in the Channel and VFO quick menus. The entry numbers stay as they
// were, so QuickKeys set on the radio keep pointing at the same lines: the list position on screen
// (menuDataGlobal.currentItemIndex) and the entry number differ by one after that line.
// S6 1.3.26: "Channel to VFO"
// (entry 0) is not shown either; it keeps its entry number. Positions: 0 is entry 1, 1 is entry 2, from 2 on the entry
// is the position + 2. A QuickKey set on a hidden entry only opens the menu.
#define S6_CH_QM_SHOWN            (NUM_CH_SCREEN_QUICK_MENU_ITEMS - 2)
#define S6_CH_QM_ID(pos)          (((pos) >= (CH_SCREEN_QUICK_MENU_FILTER_DMR - 1)) ? ((pos) + 2) : ((pos) + 1))
#define S6_CH_QM_POS(id)          ((((id) == CH_SCREEN_QUICK_MENU_COPY2VFO) || ((id) == CH_SCREEN_QUICK_MENU_FILTER_DMR)) ? -1 : \
		(((id) > CH_SCREEN_QUICK_MENU_FILTER_DMR) ? ((id) - 2) : ((id) - 1)))
// S6 1.3.24: "Dual Scan" is not shown in the VFO quick menu either (it is gone); it keeps its entry number, so
// after it the position and the entry number differ by two. A QuickKey set on it only opens the menu.
#define S6_VFO_QM_SHOWN           (NUM_VFO_SCREEN_QUICK_MENU_ITEMS - 2)
#define S6_VFO_QM_ID(pos)         (((pos) >= (VFO_SCREEN_QUICK_MENU_DUAL_SCAN - 1)) ? ((pos) + 2) : (((pos) >= VFO_SCREEN_QUICK_MENU_FILTER_DMR) ? ((pos) + 1) : (pos)))
#define S6_VFO_QM_POS(id)         ((((id) == VFO_SCREEN_QUICK_MENU_FILTER_DMR) || ((id) == VFO_SCREEN_QUICK_MENU_DUAL_SCAN)) ? -1 : \
		(((id) > VFO_SCREEN_QUICK_MENU_DUAL_SCAN) ? ((id) - 2) : (((id) > VFO_SCREEN_QUICK_MENU_FILTER_DMR) ? ((id) - 1) : (id))))

_Static_assert((CH_SCREEN_QUICK_MENU_FILTER_DMR == 3) && (NUM_CH_SCREEN_QUICK_MENU_ITEMS == 8), "Channel quick menu entry numbers moved");
_Static_assert((VFO_SCREEN_QUICK_MENU_FILTER_DMR == 5) && (VFO_SCREEN_QUICK_MENU_DUAL_SCAN == 10) && (NUM_VFO_SCREEN_QUICK_MENU_ITEMS == 13), "VFO quick menu entry numbers moved");

#endif // _S6_MENU_LINES_H_

#if defined(S6_MENU_LINES_MAIN) && !defined(_S6_MENU_LINES_MAIN_DONE_)
#define _S6_MENU_LINES_MAIN_DONE_
// S6 1.3.17: the radio's one menu (menuMain.c), the top list and its sub-lists. No QuickKey is stored for these
// lists, so a line may be moved. S6 1.3.27, the top menu: Channel Setup, Radio
// Setup, Contact Setup, Location Setup, Zone Setup, About; Display moved into Radio Setup.
// S6 1.3.29: Display Setup is at the top level, just under Radio Setup.
// S6 1.3.62: "Last Heard" is line 1, on both screens.
enum
{
	MENU_LINE_TOP_LAST_HEARD = 0,    // "Last Heard" (spec 6.8)
	MENU_LINE_TOP_CHANNEL,           // "Channel Setup", only shown on the channel screen
	MENU_LINE_TOP_RADIO,             // "Radio Setup"
	MENU_LINE_TOP_DISPLAY,           // "Display Setup" (S6 1.3.29)
	MENU_LINE_TOP_CONTACTS,          // "Contact Setup"
	MENU_LINE_TOP_LOCATION,          // "Location Setup"
	MENU_LINE_TOP_ZONES,             // "Zone Setup"
	MENU_LINE_TOP_ABOUT,
	NUM_MENU_LINE_TOP_ITEMS
};

// The top list: "Channel Setup" is hidden on the VFO screen (VFO Setup, in Radio Setup, is the VFO's); "Last Heard"
// stays first on both
#include <stdbool.h>
// S6 1.5.2: "Location Setup" is hidden on a radio without a GPS receiver
static inline int s6MenuLineTopShown(bool inVFO, bool hasGps)
{
	return (NUM_MENU_LINE_TOP_ITEMS - (inVFO ? 1 : 0) - (hasGps ? 0 : 1));
}

static inline int s6MenuLineTopId(int pos, bool inVFO, bool hasGps)
{
	int id = ((inVFO && (pos >= MENU_LINE_TOP_CHANNEL)) ? (pos + 1) : pos);

	return (((hasGps == false) && (id >= MENU_LINE_TOP_LOCATION)) ? (id + 1) : id);
}

static inline int s6MenuLineTopPos(int id, bool inVFO, bool hasGps)
{
	return (id - ((inVFO && (id > MENU_LINE_TOP_CHANNEL)) ? 1 : 0) - (((hasGps == false) && (id > MENU_LINE_TOP_LOCATION)) ? 1 : 0));
}

// S6 1.3.32: the Display Setup has three settings for the screen again:
// Day Brightness, Night Brightness and the Timeout Brightness. They replace the one Brightness line (the current
// mode's). Timeout Bright is the CPS's Minimum Brightness: the level when the Light Time runs out (0 % = off).
enum
{
	MENU_LINE_DISPLAY_MODE = 0,          // "Mode": Day / Night
	MENU_LINE_DISPLAY_DAY_BRIGHT,        // "Day Bright": settings +78, 1..9 %, then 10..100 % in tens
	MENU_LINE_DISPLAY_NIGHT_BRIGHT,      // "Nite Bright": settings +79, the same steps
	MENU_LINE_DISPLAY_LIGHT_TIME,
	MENU_LINE_DISPLAY_TIMEOUT_BRIGHT,    // "Timeout Brt": settings +80, 0..9 %, then 10..100 %; under Day and Night
	MENU_LINE_DISPLAY_UNITS,
	NUM_MENU_LINE_DISPLAY_ITEMS
};

// The brightness steps, as the CPS's (s6cps tyt_og_settings._percent): 1 % below 10 %, then 10 %. 'low' is 1 for Day and
// Night, 0 for Timeout. A value between steps (set elsewhere) moves to the next step in the direction turned.
static inline int s6BrightStep(int value, int up, int low)
{
	int v;

	if (up)
	{
		v = ((value < 10) ? (value + 1) : (((value / 10) * 10) + 10));
	}
	else
	{
		v = ((value <= 10) ? (value - 1) : ((((value + 9) / 10) * 10) - 10));
	}

	return ((v < low) ? low : ((v > 100) ? 100 : v));
}

// The highest Timeout brightness under a Day or Night brightness (the CPS: "Must be lower than the Day Brightness
// and the Night Brightness")
static inline int s6BrightTimeoutMax(int day, int night)
{
	return s6BrightStep(((day < night) ? day : night), 0, 0);
}

// Radio Setup. S6 1.3.27: TX Power and Talkaround moved to Channel Setup. S6 1.3.29: Display back on the top list;
// LEDs and Batt Saver added (a switch for the LED indicator and the
// Battery Saver level).
enum
{
	MENU_LINE_RADIO_SCAN = 0,        // Off / On
	MENU_LINE_RADIO_AUTO_LOCK,
	MENU_LINE_RADIO_LEDS,            // "LEDs": On / Off (the CPS's LED Indicator, option bit 6 inverted)
	MENU_LINE_RADIO_BATT_SAVER,      // "Batt Saver": Off / On (ecoLevel 0, 1)
	MENU_LINE_RADIO_VFO,             // "VFO" on the channel screen, "Channel" on the VFO screen
	MENU_LINE_RADIO_VFO_SETUP,       // "VFO Setup", only shown on the VFO screen
	MENU_LINE_RADIO_WIPE,            // "Wipe Radio", always the last line
	NUM_MENU_LINE_RADIO_ITEMS
};

// The Radio list: "VFO Setup" is only shown on the VFO screen, the lines after it move up one elsewhere
#define S6_MENU_LINE_RADIO_SHOWN(inVFO)     ((inVFO) ? NUM_MENU_LINE_RADIO_ITEMS : (NUM_MENU_LINE_RADIO_ITEMS - 1))
#define S6_MENU_LINE_RADIO_ID(pos, inVFO)   ((((inVFO) != 0) || ((pos) < MENU_LINE_RADIO_VFO_SETUP)) ? (pos) : ((pos) + 1))

// Channel Setup (S6 1.3.27): the editor of the channel on the card: mode, bandwidth,
// RX and TX frequency, RX and TX tones; digital channels have their
// own options.
enum
{
	MENU_LINE_CH_TYPE = 0,           // 1.3.54: read only on every channel: Analog / Digital / SPDR (set in the CPS)
	MENU_LINE_CH_RX,                 // typed
	MENU_LINE_CH_TX,                 // typed
	MENU_LINE_CH_BANDWIDTH,          // FM only
	MENU_LINE_CH_RX_TONE,            // FM only
	MENU_LINE_CH_TX_TONE,            // FM only
	MENU_LINE_CH_COLOUR_CODE,        // DMR only
	MENU_LINE_CH_TIME_SLOT,          // DMR only
	MENU_LINE_CH_CONTACT,            // DMR only; 1.3.42: the label alone, the name on the line under it
	MENU_LINE_CH_CONTACT_NAME,       // DMR only (1.3.42): the contact's name, 15 characters; changes the contact as its label does
	MENU_LINE_CH_RX_GROUP,           // DMR only; 1.3.42: the label alone
	MENU_LINE_CH_RX_GROUP_NAME,      // DMR only (1.3.42): the RX Group's name
	MENU_LINE_CH_POWER,
	MENU_LINE_CH_TALKAROUND,
	MENU_LINE_CH_RX_ONLY,
	MENU_LINE_CH_ZONE_SKIP,          // always the last line
	NUM_MENU_LINE_CH_ITEMS
};

// The lines Channel Setup shows, in order, for Analog or Digital (an SPDR channel shows the Digital lines). Returns how
// many (Analog 10, Digital 13). 1.3.54: no key line and no SPDR Rate line: the type, key and rate are set in
// the CPS only.
static inline int s6ChannelSetupLines(int isDigital, int ids[NUM_MENU_LINE_CH_ITEMS])
{
	int n = 0;

	ids[n++] = MENU_LINE_CH_TYPE;
	ids[n++] = MENU_LINE_CH_RX;
	ids[n++] = MENU_LINE_CH_TX;
	if (isDigital)
	{
		ids[n++] = MENU_LINE_CH_COLOUR_CODE;
		ids[n++] = MENU_LINE_CH_TIME_SLOT;
		ids[n++] = MENU_LINE_CH_CONTACT;
		ids[n++] = MENU_LINE_CH_CONTACT_NAME;
		ids[n++] = MENU_LINE_CH_RX_GROUP;
		ids[n++] = MENU_LINE_CH_RX_GROUP_NAME;
	}
	else
	{
		ids[n++] = MENU_LINE_CH_BANDWIDTH;
		ids[n++] = MENU_LINE_CH_RX_TONE;
		ids[n++] = MENU_LINE_CH_TX_TONE;
	}
	ids[n++] = MENU_LINE_CH_POWER;
	ids[n++] = MENU_LINE_CH_TALKAROUND;
	ids[n++] = MENU_LINE_CH_RX_ONLY;
	ids[n++] = MENU_LINE_CH_ZONE_SKIP;

	return n;
}

// VFO Setup (S6 1.3.17, the VFO's field programming)
enum
{
	MENU_LINE_VFO_TYPE = 0,          // Analog / Digital (1.3.54); a VFO with the SPDR type shows SPDR, read only
	MENU_LINE_VFO_RX,                // 1.3.57: typed or stepped, as in Channel Setup; TX stays
	MENU_LINE_VFO_TX,                // 1.3.57: typed or stepped on its own (this is where a split is made)
	MENU_LINE_VFO_STEP,
	MENU_LINE_VFO_BANDWIDTH,         // FM only
	MENU_LINE_VFO_RX_TONE,           // FM only
	MENU_LINE_VFO_TX_TONE,           // FM only
	MENU_LINE_VFO_COLOUR_CODE,       // DMR only
	MENU_LINE_VFO_TIME_SLOT,         // DMR only
	MENU_LINE_VFO_CONTACT,           // DMR only; 1.3.42: the label alone, the name on the line under it
	MENU_LINE_VFO_CONTACT_NAME,      // DMR only (1.3.42)
	MENU_LINE_VFO_RX_GROUP,          // DMR only; 1.3.42: the label alone
	MENU_LINE_VFO_RX_GROUP_NAME,     // DMR only (1.3.42)
	MENU_LINE_VFO_POWER,             // always the last line
	NUM_MENU_LINE_VFO_ITEMS
};

// The lines VFO Setup shows, in order, for Analog or Digital (an SPDR VFO shows the Digital lines). Returns how many
// (Analog 8, Digital 11). 1.3.57: Duplex and Offset are gone; RX and TX as in
// Channel Setup, each set on its own.
static inline int s6VFOSetupLines(int isDigital, int ids[NUM_MENU_LINE_VFO_ITEMS])
{
	int n = 0;

	ids[n++] = MENU_LINE_VFO_TYPE;
	ids[n++] = MENU_LINE_VFO_RX;
	ids[n++] = MENU_LINE_VFO_TX;
	ids[n++] = MENU_LINE_VFO_STEP;
	if (isDigital)
	{
		ids[n++] = MENU_LINE_VFO_COLOUR_CODE;
		ids[n++] = MENU_LINE_VFO_TIME_SLOT;
		ids[n++] = MENU_LINE_VFO_CONTACT;
		ids[n++] = MENU_LINE_VFO_CONTACT_NAME;
		ids[n++] = MENU_LINE_VFO_RX_GROUP;
		ids[n++] = MENU_LINE_VFO_RX_GROUP_NAME;
	}
	else
	{
		ids[n++] = MENU_LINE_VFO_BANDWIDTH;
		ids[n++] = MENU_LINE_VFO_RX_TONE;
		ids[n++] = MENU_LINE_VFO_TX_TONE;
	}
	ids[n++] = MENU_LINE_VFO_POWER;

	return n;
}

enum
{
	MENU_LINE_LOCATION_GPS = 0,      // the receiver Off / On
	MENU_LINE_LOCATION_INFO,         // the GPS screens (1/2 signal and satellites, 2/2 position)
	MENU_LINE_LOCATION_MAG,          // S6 1.3.62: read-only, the magnetic model loaded ("Mag: WMM2025") or "Mag: None"
	NUM_MENU_LINE_LOCATION_ITEMS
};

_Static_assert((NUM_MENU_LINE_TOP_ITEMS == 8) && (NUM_MENU_LINE_DISPLAY_ITEMS == 6) && (NUM_MENU_LINE_RADIO_ITEMS == 7) && (NUM_MENU_LINE_VFO_ITEMS == 14) && (NUM_MENU_LINE_LOCATION_ITEMS == 3) && (NUM_MENU_LINE_CH_ITEMS == 16), "Menu lines moved"); // 1.3.42: + the two name lines each; 1.3.54: no key line; 1.3.62: + Last Heard at the top, + the Mag line
_Static_assert(MENU_LINE_RADIO_WIPE == (NUM_MENU_LINE_RADIO_ITEMS - 1), "Wipe Radio must stay the last line of Radio");
#endif
