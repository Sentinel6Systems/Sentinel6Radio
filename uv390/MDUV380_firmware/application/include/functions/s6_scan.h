/*
 * S6 1.3.18: zone scan with a priority channel.
 * S6 1.3.23: one priority channel, P1; P2 is gone.
 *
 * The radio stays on the selected channel's screen and looks at the zone's channels in the background:
 * P1, Ch1, P1, Ch2, ... When a channel has a call, scan stops there and the screen shows it. After the call:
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
#define S6_SCAN_CONFIRM_MS            500U    // carrier heard: time for the tone / colour code to open the audio
#define S6_SCAN_CONFIRM_DMR_MAX_MS    900U    // S6 1.3.23: a DMR carrier (the sync) may hold the confirm this long (late entry)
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

typedef struct
{
	// Filled by the caller before s6ScanStart
	int memberCount;                         // channels in the zone's scan order
	int16_t (*memberAt)(int i);              // channel number of member i; 0 for an empty place or a skip flag
	uint16_t (*lookMs)(int16_t channel);     // look time for that channel (FM or DMR, simplex or repeater)
	uint16_t (*sampleLookMs)(int16_t channel); // a sample's carrier check while stopped (NULL: lookMs)
	uint16_t (*confirmMaxMs)(int16_t channel); // S6 1.3.23: longest confirm while the carrier holds (NULL: S6_SCAN_CONFIRM_MS)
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
	int slot;                                // 0 P1, 1 the next member
	int memberPos;
	uint32_t deadline;                       // end of the look, the confirm wait or the hold
	uint32_t confirmStart;                   // S6 1.3.23: when the confirm began (the carrier was heard)
	uint32_t sampleDeadline;                 // the next sample (while stopped on a lower channel)
	uint32_t holdDeadline;                   // the hold's end, kept across samples
	int16_t nuisance[S6_SCAN_MAX_NUISANCE];
	int nuisanceCount;
	int nuisanceNext;
	bool cooldown;                           // S6 1.3.21: this hold follows a call on P1 (the cooldown bar)
	uint32_t cooldownMs;                     // its length
} s6Scan_t;

// Starts the scan with 'selected' as the selected channel. False if there is nothing to scan.
bool s6ScanStart(s6Scan_t *s, uint32_t nowMs, int16_t selected, s6ScanOutput_t *out);
void s6ScanStop(s6Scan_t *s);
// Every tick while scanning: carrier = RF heard on the tuned channel (after its settling time),
// open = the audio is open on it (the tone or the colour code matched: a real call).
void s6ScanTick(s6Scan_t *s, uint32_t nowMs, bool carrier, bool open, s6ScanOutput_t *out);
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

// S6 1.3.21: the P1 cooldown. After a call on P1 has ended, the part of the hold still to run,
// in thousandths (1000 = the call just ended); S6 1.3.23: 1000 during a call on P1. -1: no bar (looking, a call on
// another channel, the hold of another channel, after a transmission, after the knob or a key, the scan off). It runs
// through the samples taken in it.
int16_t s6ScanCooldown(const s6Scan_t *s, uint32_t nowMs);

// S6 1.3.23: while the scan runs, only a call on P1 lights the screen (the receiver is tuned to P1);
// the scan off: every call, as before. The light then stays on while s6ScanCooldown() >= 0 (the P1 call and its bar).
bool s6ScanCallLightAllowed(const s6Scan_t *s);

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
