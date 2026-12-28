/*
 * S6 1.3.18: zone scan with a priority channel.
 * S6 1.3.23: one priority channel, P1; P2 is gone.
 *
 * The radio stays on the selected channel's screen and looks at the zone's channels in the background:
 * P1 first, then the channels in their order; P1 again after 4 of them or 1 s (S6 1.5.2, spec 7). When a channel has a call, scan stops there and the screen shows it. After the call:
 * 3 s on another channel, 5 s on the selected or P1 channel. While stopped on another channel, P1 is looked at
 * every "priority sample time" (per zone, default 2 s); a call there takes over, with the priority tone. PTT always
 * transmits on the selected channel.
 *
 * A P1 channel on the same frequency as the DMR call being heard (the other time slot, or another talkgroup)
 * is not sampled: the caller watches it without retuning (sameFrequency, heardOnFrequency), and the switch is
 * immediate. Only a P1 on another frequency, or on FM, is sampled by a short retune (sampleLookMs: a carrier
 * check only; the full confirm follows only if it finds a carrier).
 *
 * Pure logic, no hardware: the caller tunes the channel this code asks for and reports what it hears. Tested on the
 * PC.
 */
#ifndef _S6_SCAN_H_
#define _S6_SCAN_H_

#include <stdbool.h>
#include <stdint.h>

// The zone-scan block in the codeplug's custom data area (type 11)
#define S6_SCAN_BLOCK_TYPE            11
#define S6_SCAN_BLOCK_VERSION         1
#define S6_SCAN_BLOCK_ENTRIES         69   // zones 0..67 by slot, then "All Channels"
#define S6_SCAN_BLOCK_ALL_CHANNELS    68
#define S6_SCAN_BLOCK_ENTRY_SIZE      6
#define S6_SCAN_BLOCK_LEN             (2 + (S6_SCAN_BLOCK_ENTRIES * S6_SCAN_BLOCK_ENTRY_SIZE)) // 416
#define S6_SCAN_PRI_NONE              0xFFFFU
#define S6_SCAN_PRI_SELECTED          0x0000U
#define S6_SCAN_CHANNEL_MAX           1024

// Times, in milliseconds
#define S6_SCAN_SAMPLE_UNIT_MS        250U
#define S6_SCAN_SAMPLE_DEFAULT_MS     2000U   // TYT's Priority Sample Time default
#define S6_SCAN_SAMPLE_MIN_MS         500U
#define S6_SCAN_CONFIRM_MS            500U    // FM, carrier heard: time for the tone to open the audio
// S6 1.5.2 (spec 7): DMR and SPDR, a signal heard: how long the call may take to open the audio
#define S6_SCAN_SIGNAL_KEEP_MS        150U    // a signal heard this short a time ago is still there (the 30 ms gaps of direct mode)
#define S6_SCAN_CONFIRM_CC_MS         700U    // from the first signal: for a DMR signal with the channel's Color Code
#define S6_SCAN_CONFIRM_CALL_MS       1500U   // from the first signal: once that is there, for the call to open (late entry, a key)
#define S6_SCAN_CONFIRM_SPDR_MS       1900U   // the same on an SPDR channel: its late entry needs three whole superframes (1.4 s), and one may be unreadable
#define S6_SCAN_CANNOT_PLAY_MS        400U    // "cannot play" counts when it has held for a superframe: the HR-C6000 can hand out the previous call's LC first
#define S6_SCAN_P1_EVERY_MS           1000U   // while searching: P1 again this long after the last look at it,
#define S6_SCAN_P1_EVERY_CHANNELS     4       // or after this many other channels, whichever comes first;
                                              // only the time counts after a signal on P1 that was no call for this radio
// The look while searching (spec 7): the same on every S6 radio, from the channel change. Scan Dwell
// Time can only make it longer
#define S6_SCAN_LOOK_MS               75U     // FM, and DMR and SPDR through a repeater
#define S6_SCAN_LOOK_DIRECT_MS        100U    // direct DMR and SPDR
// The look at P1 while stopped on a call is shorter, for the call's sound. Direct DMR and SPDR: 60 ms of good readings (a station sends 30 ms, then is silent for 30 ms),
// after the time the noise reading needs to be right after a retune (4 to 6 ms)
#define S6_SCAN_DIRECT_READINGS_MS    60U
#define S6_SCAN_READING_GOOD_MS       6U
#define S6_SCAN_HOLD_OTHER_MS         3000U   // after a call on another channel
#define S6_SCAN_HOLD_PRIORITY_MS      5000U   // after a call or a transmission on the selected or P1 channel
#define S6_SCAN_USER_PAUSE_MS         2000U   // S6 1.3.19: after the knob or a key, before the scan looks again

// The short carrier check of a sample on the same band (the AT1846S alone is retuned, for S6_SCAN_PEEK_MS)
#define S6_SCAN_PEEK_MS               8U

#define S6_SCAN_MAX_NUISANCE          16

// One zone's priority settings as stored: raw P1 (S6_SCAN_PRI_NONE, S6_SCAN_PRI_SELECTED or a channel number).
// The entry's P2 field (bytes 2..3, until 1.3.22) is not read; the CPS writes 0xFFFF there.
typedef struct
{
	uint16_t p1;
	uint16_t sampleMs;
} s6ScanZoneConfig_t;

// Reads one zone's entry from the block (blk may be NULL when the codeplug has none). zoneIndexNumber is the zone's
// slot (0..67) or -1 for "All Channels". Anything missing or out of range gives the defaults: P1 Selected, 2 s.
void s6ScanZoneConfigFromBlock(const uint8_t *blk, int len, int zoneIndexNumber, s6ScanZoneConfig_t *cfg);
// S6 1.5.2 (spec 7): P1 is always a channel of its zone; one that is not there counts as "Selected"
void s6ScanP1InZone(s6ScanZoneConfig_t *cfg, bool (*isInZone)(int16_t channel));

typedef enum
{
	S6_SCAN_ICON_NONE = 0,
	S6_SCAN_ICON_SCAN,     // scanning, or stopped on a channel that is not P1
	S6_SCAN_ICON_P1        // a call on P1: the icon with a dot
} s6ScanIcon_t;

typedef enum
{
	S6_SCAN_STATE_OFF = 0,
	S6_SCAN_STATE_LOOK,           // tuned to a channel for its look time
	S6_SCAN_STATE_CONFIRM,        // carrier heard there, waiting for the audio to open
	S6_SCAN_STATE_CALL,           // stopped on a channel with a call
	S6_SCAN_STATE_HOLD,           // the call ended: 3 s or 5 s more there
	S6_SCAN_STATE_SAMPLE_LOOK,    // while stopped: a short look at a higher priority channel
	S6_SCAN_STATE_SAMPLE_CONFIRM, // carrier heard on it, waiting for the audio to open
	S6_SCAN_STATE_TX              // transmitting on the selected channel
} s6ScanState_t;

// What the caller does after each call into this code
typedef struct
{
	int16_t tune;        // channel to tune now; 0: stay where it is
	int16_t show;        // channel the screen shows
	bool tone;           // play the priority tone now
	s6ScanIcon_t icon;
} s6ScanOutput_t;

// What the caller hears on the tuned channel
typedef struct
{
	bool carrier;        // RF (after the settling time)
	bool open;           // the audio is open: a real call
	bool colorCode;      // a DMR signal with the channel's Color Code is being received
	bool cannotPlay;     // a DMR call that the radio is known not to play (its key)
} s6ScanHeard_t;

typedef struct
{
	// Filled by the caller before s6ScanStart
	int memberCount;                         // channels in the zone's scan order
	int16_t (*memberAt)(int i);              // channel number of member i; 0 for an empty place or a skip flag
	uint16_t (*lookMs)(int16_t channel);     // look time for that channel (FM or DMR, simplex or repeater)
	uint16_t (*sampleLookMs)(int16_t channel); // a sample's carrier check while stopped (NULL: lookMs)
	bool (*isDigital)(int16_t channel);      // S6 1.5.2: a DMR or SPDR channel (NULL: all FM)
	bool (*isSpdr)(int16_t channel);         // S6 1.5.2: an SPDR channel (NULL: none)
	bool (*sameFrequency)(int16_t home, int16_t channel); // DMR both, same receive frequency: watched, not sampled (NULL: never)
	bool (*heardOnFrequency)(int16_t channel); // a call for that channel (its slot, talkgroup, colour code) is being received now
	bool (*isSkipped)(int16_t channel);      // S6 1.3.30: the channel has Zone Skip now (NULL: never). Skip wins over P1
	s6ScanZoneConfig_t config;

	// State
	s6ScanState_t state;
	s6ScanState_t sampleReturnState;         // CALL or HOLD, to go back to after a sample
	int16_t selected;
	int16_t p1;                              // resolved; 0 = none
	int16_t tuned;
	int16_t home;                            // the channel scan is stopped on (CALL, HOLD, SAMPLE_*, TX)
	int16_t sampleList[1];                   // P1, to sample by a retune
	int sampleCount;
	int16_t watchList[1];                    // P1, watched on the same frequency
	int watchCount;
	int sampleIndex;
	bool p1Looked;                           // S6 1.5.2: P1 has been looked at in this search
	uint32_t p1LookedAt;                     // the end of that look (or confirm)
	int p1Since;                             // other channels looked at since then
	bool p1Busy;                             // that look found a signal, but no call for this radio
	int memberPos;
	uint32_t deadline;                       // end of the look, the confirm wait or the hold
	uint32_t confirmStart;                   // S6 1.3.23: when the wait for the audio began (the first signal)
	bool confirmDigital;                     // S6 1.5.2: that wait is on a DMR or SPDR channel
	uint32_t signalAt;                       // the last signal heard in it
	uint32_t confirmCallMs;                  // the longest wait on it for the call
	bool colorCodeSeen;                      // the channel's Color Code was received in it
	bool cannotPlay;                         // known now not to be played,
	uint32_t cannotPlaySince;                // since then
	uint32_t sampleDeadline;                 // the next sample (while stopped on a lower channel)
	uint32_t holdDeadline;                   // the hold's end, kept across samples
	int16_t nuisance[S6_SCAN_MAX_NUISANCE];
	int nuisanceCount;
	int nuisanceNext;
	bool cooldown;                           // S6 1.3.21: this hold follows a call (the cooldown bar); 1.5.2: on any channel
	bool cooldownP1;                         // S6 1.5.2: that call was on P1: the screen's light is held too
	bool callReturning;                      // S6 1.5.2: back on the call after a look at P1, its audio not open yet
	uint32_t cooldownMs;                     // its length
} s6Scan_t;

// Starts the scan with 'selected' as the selected channel. False if there is nothing to scan.
bool s6ScanStart(s6Scan_t *s, uint32_t nowMs, int16_t selected, s6ScanOutput_t *out);
void s6ScanStop(s6Scan_t *s);
// Every tick while scanning, with what is heard on the tuned channel
void s6ScanTick(s6Scan_t *s, uint32_t nowMs, const s6ScanHeard_t *heard, s6ScanOutput_t *out);
// S6 1.5.2: true while the signal is asked for (not only the audio): looking, or waiting for a call to open
bool s6ScanWantsSignal(const s6Scan_t *s);
// PTT pressed (down = true) or released
void s6ScanPtt(s6Scan_t *s, uint32_t nowMs, bool down, s6ScanOutput_t *out);
// The channel knob chose another channel: it becomes the selected channel; the scan goes on.
void s6ScanSetSelected(s6Scan_t *s, uint32_t nowMs, int16_t selected, s6ScanOutput_t *out);
// S6 1.3.30: a Zone Skip set or cleared while the scan runs counts at once. P1 is resolved again
// (a skipped channel is never P1), and a channel the scan is stopped on (or looking at) that is now skipped is left.
void s6ScanSkipCheck(s6Scan_t *s, uint32_t nowMs, s6ScanOutput_t *out);
// S6 1.3.20: a sample may use the short carrier check: a channel on the band the receiver is on, but not a simplex
// DMR channel (dmrSimplex: DMR, receive = transmit or forced DMO). A simplex DMR station sends in every other 30 ms
// timeslot only, and the short check can fall in the silent one: it gets the full retune and its DMR look instead.
bool s6ScanMayPeek(bool sameBand, bool dmrSimplex);
// The squelch level of the short carrier check: 0 (the band's default) for a DMR channel, as the radio judges a DMR
// carrier; an FM channel's own level
uint8_t s6ScanPeekSql(bool digital, uint8_t channelSql);

// S6 1.5.2 (spec 6, 7): P1 has the frequency, Color Code and slot of 'home', but another key or type (DMR, SPDR). A call that
// 'home' plays stays there. P1 takes one that 'home' cannot play and P1 can, once that has held for S6_SCAN_CANNOT_PLAY_MS.
typedef struct
{
	bool spdr;
	bool named;  // the channel names a key
	uint8_t key; // and that key is in the radio: its number, else 0
} s6ScanPlays_t;
typedef struct
{
	bool spdr;
	bool encrypted; // what its LC says; both false: not known yet
	bool clear;
	bool heard;     // it plays now
	bool forOther;  // its talkgroup is not one of 'home'
	bool otherKey;  // known: it cannot play on 'home'
	uint8_t key;    // the number of its key, 0: not known
} s6ScanCallIs_t;
bool s6ScanP1CanTake(const s6ScanPlays_t *home, const s6ScanPlays_t *p1, const s6ScanCallIs_t *call);

// S6 1.3.21: the cooldown bar. S6 1.5.2 (spec 7): at every stop of the scan. 1000 during the call; after it the part of the
// hold still to run, in thousandths. -1: no bar (looking, after a transmission, after the knob or a key, the scan off). It
// runs through the looks at P1 taken in it.
int16_t s6ScanCooldown(const s6Scan_t *s, uint32_t nowMs);

// S6 1.3.23: while the scan runs, only a call on P1 lights the screen (the receiver is tuned to P1);
// the scan off: every call, as before. The light then stays on through the P1 call and its bar (s6ScanHoldsLight()).
bool s6ScanCallLightAllowed(const s6Scan_t *s);
// S6 1.5.2: the light is held by a call on P1 and its bar only, not by the bar of another channel (C7b)
bool s6ScanHoldsLight(const s6Scan_t *s, uint32_t nowMs);
// S6 1.5.2 (spec 7): the green light: only while the scan is stopped on a call; receiving: what the receiver says
bool s6ScanGreenLight(const s6Scan_t *s, bool receiving);

// S6 1.3.19: a call is being received on the channel the scan stopped on (also during a sample taken from it)
bool s6ScanCallInProgress(const s6Scan_t *s);
// S6 1.3.19: the user acted on channel ch (the knob chose it, or a key changed it): stay there for ms, then look again.
// A call in progress is not left; a hold already on ch is made at least that long.
void s6ScanUserPause(s6Scan_t *s, uint32_t nowMs, int16_t ch, uint32_t ms, s6ScanOutput_t *out);
// Down while stopped on a channel: leave it out until the scan is turned off. Never the selected or P1 channel.
bool s6ScanNuisanceDelete(s6Scan_t *s, uint32_t nowMs, s6ScanOutput_t *out);
// S6 1.3.26: a left-out list (s6Scan_t's nuisance, or the copy kept for a paused scan): true if ch is in it
bool s6ScanListHas(const int16_t *list, int count, int16_t ch);
// S6 1.3.26: takes ch out of a left-out list, keeping the order of the others. Returns the new count; *next (the
// ring's next place) becomes the new count, the place after the last one kept.
int s6ScanListRemove(int16_t *list, int count, int *next, int16_t ch);

#endif
