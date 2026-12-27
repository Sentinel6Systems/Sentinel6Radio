// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the zone scan with a priority channel, P1: the rules of the UV390 1.5.0's functions/s6_scan.c, step for step
// (tests/host/s6ScanTest.c runs both through the same made-up events).
//
// The radio stays on the selected channel's screen and looks at the zone's channels in the background:
// P1 first, then Ch1, Ch2, ... with P1 again after 4 channels, or once p1_every_ms has passed since the last look at it,
// whichever comes first; after a look that found a signal there but no call for this radio only the time (the UV390 1.5.0 took P1 between every two channels, p1_every_ms 0). When a channel has a call, scan stops there and the screen shows it. After the call:
// 3 s on another channel, 5 s on the selected or P1 channel. While stopped on another channel, P1 is looked at
// every "priority sample time" (per zone, default 2 s); a call there takes over, with the priority tone. PTT always
// transmits on the selected channel.
//
// A P1 channel on the same frequency as the DMR call being heard is not sampled: the caller watches it without
// retuning (same_frequency, heard_on_frequency), and the switch is immediate.
//
// Pure logic, no hardware: the caller tunes the channel this code asks for and reports what it hears. Channels are
// codeplug channel numbers from 1 on; 0 is "none".
#ifndef RADIO_S6_SCAN_H
#define RADIO_S6_SCAN_H

#include <stdbool.h>
#include <stdint.h>

// The zone-scan block in the codeplug's custom data area (type 11), as the CPS writes it
#define S6_SCAN_BLOCK_TYPE		11
#define S6_SCAN_BLOCK_VERSION		1
#define S6_SCAN_BLOCK_ENTRIES		69	// zones 0..67 by slot, then "All Channels"
#define S6_SCAN_BLOCK_ALL_CHANNELS	68
#define S6_SCAN_BLOCK_ENTRY_SIZE	6
#define S6_SCAN_BLOCK_LEN		(2 + (S6_SCAN_BLOCK_ENTRIES * S6_SCAN_BLOCK_ENTRY_SIZE))	// 416
#define S6_SCAN_PRI_NONE		0xFFFFu
#define S6_SCAN_PRI_SELECTED		0x0000u
#define S6_SCAN_CHANNEL_MAX		1024

// Times, in milliseconds
#define S6_SCAN_SAMPLE_UNIT_MS		250u
#define S6_SCAN_SAMPLE_DEFAULT_MS	2000u
#define S6_SCAN_SAMPLE_MIN_MS		500u
#define S6_SCAN_CONFIRM_MS		500u	// carrier heard: time for the tone / colour code to open the audio
#define S6_SCAN_CONFIRM_DMR_MAX_MS	900u	// a DMR carrier (the sync) may hold the confirm this long (late entry)
#define S6_SCAN_P1_EVERY_MS		1000u	// searching: P1 again this long after the last look at it,
#define S6_SCAN_P1_EVERY_CHANNELS	4u	// or after this many other channels, whichever comes first
// A signal on a DMR or SPDR channel: the 30 ms gaps of direct mode are no silence; how long, from the first
// signal, for bursts with the channel's color code, and with them for the call to open
#define S6_SCAN_DIGITAL_GAP_MS		150u
#define S6_SCAN_DIGITAL_SIGNAL_MS	700u
#define S6_SCAN_DMR_CALL_MS		1500u
#define S6_SCAN_SPDR_CALL_MS		1900u	// SPDR: a short break in the signal costs it more
#define S6_SCAN_HOLD_OTHER_MS		3000u	// after a call on another channel
#define S6_SCAN_HOLD_PRIORITY_MS	5000u	// after a call or a transmission on the selected or P1 channel
#define S6_SCAN_USER_PAUSE_MS		2000u	// after the knob or a key, before the scan looks again

#define S6_SCAN_MAX_NUISANCE		16

// One zone's priority settings as stored: raw P1 (S6_SCAN_PRI_NONE, S6_SCAN_PRI_SELECTED or a channel number)
typedef struct {
	uint16_t p1;
	uint16_t sample_ms;
} s6_scan_zone_cfg_t;

// Reads one zone's entry from the block (blk may be NULL when the codeplug has none). zone is the zone's slot (0..67)
// or -1 for "All Channels". Anything missing or out of range gives the defaults: P1 Selected, 2 s
void s6_scan_zone_cfg(const uint8_t *blk, int len, int zone, s6_scan_zone_cfg_t *cfg);
// The same from the zone's own entry (S6_SCAN_BLOCK_ENTRY_SIZE bytes), for a caller that reads only that entry from
// the codeplug; e NULL: no block or no entry, the defaults
void s6_scan_entry_cfg(const uint8_t *e, s6_scan_zone_cfg_t *cfg);

typedef enum {
	S6_SCAN_ICON_NONE = 0,
	S6_SCAN_ICON_SCAN,	// scanning, or stopped on a channel that is not P1
	S6_SCAN_ICON_P1		// a call on P1: the icon with a dot
} s6_scan_icon_t;

typedef enum {
	S6_SCAN_OFF = 0,
	S6_SCAN_LOOK,		// tuned to a channel for its look time
	S6_SCAN_CONFIRM,	// carrier heard there, waiting for the audio to open
	S6_SCAN_CALL,		// stopped on a channel with a call
	S6_SCAN_HOLD,		// the call ended: 3 s or 5 s more there
	S6_SCAN_SAMPLE_LOOK,	// while stopped: a short look at P1
	S6_SCAN_SAMPLE_CONFIRM,	// carrier heard on it, waiting for the audio to open
	S6_SCAN_TX		// transmitting on the selected channel
} s6_scan_state_t;

// What the caller does after each call into this code
typedef struct {
	int16_t tune;		// channel to tune now; 0: stay where it is
	int16_t show;		// channel the screen shows
	bool tone;		// play the priority tone now
	uint8_t icon;		// s6_scan_icon_t
} s6_scan_out_t;

typedef struct {
	// Filled by the caller before s6_scan_start
	void *ctx;					// handed to every function below
	int member_count;				// channels in the zone's scan order
	int16_t (*member_at)(void *ctx, int i);		// channel number of member i; 0 for an empty place or a skip flag
	uint16_t (*look_ms)(void *ctx, int16_t ch);	// look time for that channel
	uint16_t (*sample_look_ms)(void *ctx, int16_t ch);	// a sample's carrier check while stopped (NULL: look_ms)
	uint16_t (*confirm_max_ms)(void *ctx, int16_t ch);	// longest confirm while the carrier holds (NULL: S6_SCAN_CONFIRM_MS)
	// The channel waits by the S6_SCAN_DIGITAL_ times: how long for the call to open, 0: it does not (NULL: none does)
	uint16_t (*digital)(void *ctx, int16_t ch);
	bool (*same_frequency)(void *ctx, int16_t home, int16_t ch);	// DMR both, same receive frequency: watched, not sampled (NULL: never)
	bool (*heard_on_frequency)(void *ctx, int16_t ch);	// a call for that channel is being received now
	bool (*is_skipped)(void *ctx, int16_t ch);	// the channel has Zone Skip now (NULL: never). Skip wins over P1
	s6_scan_zone_cfg_t config;
	uint16_t p1_every_ms;				// S6_SCAN_P1_EVERY_MS; 0: P1 between every two channels
	// Digital channels: filled before each s6_scan_tick
	bool sync;					// bursts with the channel's color code are heard
	bool refused;					// the call heard is one the radio will not play

	// State
	uint8_t state;			// s6_scan_state_t
	uint8_t sample_return;		// CALL or HOLD, to go back to after a sample
	bool sample_done;		// this sample round has looked at P1
	bool cooldown;			// this hold follows a call (the cooldown bar)
	uint8_t slot;			// 0 P1, 1 the next member (with p1_every_ms: 0 P1 now, 1 when it is due)
	uint8_t p1_looks;		// other channels looked at since P1
	bool signal;			// this look has found a signal
	bool p1_busy;			// the last look at P1 found a signal, but no call for this radio
	bool synced;			// sync since the confirm began
	uint8_t nuisance_count, nuisance_next;
	int16_t selected;
	int16_t p1;			// resolved; 0 = none
	int16_t tuned;
	int16_t home;			// the channel scan is stopped on (CALL, HOLD, SAMPLE_*, TX)
	int16_t member_pos;
	int16_t sample_ch;		// P1, to sample by a retune while stopped on 'home'; 0: none
	int16_t watch_ch;		// P1, watched on the same frequency; 0: none
	int16_t nuisance[S6_SCAN_MAX_NUISANCE];
	uint32_t deadline;		// end of the look, the confirm wait or the hold
	uint32_t confirm_start;		// when the confirm began (the carrier was heard)
	uint32_t heard_ms;		// digital: the last signal
	uint32_t p1_ms;			// the end of the last look at P1
	uint32_t sample_deadline;	// the next sample (while stopped on a lower channel)
	uint32_t hold_deadline;		// the hold's end, kept across samples
	uint32_t cooldown_ms;		// the cooldown's length
} s6_scan_t;

// Starts the scan with 'selected' as the selected channel. False if there is nothing to scan
bool s6_scan_start(s6_scan_t *s, uint32_t now_ms, int16_t selected, s6_scan_out_t *out);
void s6_scan_stop(s6_scan_t *s);
// Every tick while scanning: carrier = RF heard on the tuned channel (after its settling time),
// open = the audio is open on it (the tone or the colour code matched: a real call)
void s6_scan_tick(s6_scan_t *s, uint32_t now_ms, bool carrier, bool open, s6_scan_out_t *out);
// PTT pressed (down = true) or released
void s6_scan_ptt(s6_scan_t *s, uint32_t now_ms, bool down, s6_scan_out_t *out);
// The channel knob chose another channel: it becomes the selected channel; the scan goes on
void s6_scan_set_selected(s6_scan_t *s, uint32_t now_ms, int16_t selected, s6_scan_out_t *out);
// A Zone Skip set or cleared while the scan runs counts at once. P1 is resolved again (a skipped channel is never
// P1), and a channel the scan is stopped on (or looking at) that is now skipped is left
void s6_scan_skip_check(s6_scan_t *s, uint32_t now_ms, s6_scan_out_t *out);

// The cooldown bar, on every channel the scan stops on. After the call has ended, the part of the hold still to
// run, in thousandths (1000 = the call just ended); 1000 during the call. -1: no bar. It runs through the samples taken
// in it
int16_t s6_scan_cooldown(const s6_scan_t *s, uint32_t now_ms);
// ... and it is P1's: only that one holds the light on (C7b)
bool s6_scan_cooldown_p1(const s6_scan_t *s);
// While the scan runs, only a call on P1 lights the screen (the receiver is tuned to P1); the scan off: every call
bool s6_scan_call_light_allowed(const s6_scan_t *s);
// A call is being received on the channel the scan stopped on (also during a sample taken from it)
bool s6_scan_call_in_progress(const s6_scan_t *s);
// The user acted on channel ch (the knob chose it, or a key changed it): stay there for ms, then look again.
// A call in progress is not left; a hold already on ch is made at least that long
void s6_scan_user_pause(s6_scan_t *s, uint32_t now_ms, int16_t ch, uint32_t ms, s6_scan_out_t *out);
// * while stopped on a channel: leave it out until the scan is turned off. Never the selected or P1 channel
bool s6_scan_nuisance_delete(s6_scan_t *s, uint32_t now_ms, s6_scan_out_t *out);
// A left-out list (s6_scan_t's nuisance, or the copy kept for a paused scan): true if ch is in it
bool s6_scan_list_has(const int16_t *list, int count, int16_t ch);
// Takes ch out of a left-out list, keeping the order of the others. Returns the new count; *next (the ring's next
// place) becomes the new count, the place after the last one kept
int s6_scan_list_remove(int16_t *list, int count, uint8_t *next, int16_t ch);

#endif
