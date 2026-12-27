// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The codeplug as the core sees it: channels, zones, contacts and RX group lists, whatever format is stored
// underneath. This is the editing model the UI and the CPS share (docs/spec/codeplug-native.md 2).
// Today it is stored in the open-firmware layout (docs/spec/open-firmware-cps.md 7), read on demand and written through
// the sector journal (core/storage); with nothing stored, a small built-in set of channels, which the first edit
// turns into a stored codeplug. The native format comes later behind the same calls.
// All calls may come from any task (they take the storage lock); writes can take some 100 ms (sector rewrites).
#ifndef CODEPLUG_H
#define CODEPLUG_H

#include <stdint.h>
#include <stdbool.h>
#include "hal_radio.h"
#include "config.h"

#define CODEPLUG_NAME_LEN	16
// A name field's text valid: Latin-1 and 3-byte UTF-8 mixed, no stray continuation or control byte; a 3-byte lead
// without its continuations is a Latin-1 byte. The rule the CPS and the radio use, also exposed for tests
// (core/codeplug/codeplug.c)
bool name_field_ok(const uint8_t *p, unsigned len, bool *empty);
#define CODEPLUG_ZONE_MAX	80	// channels per zone
#define CODEPLUG_DMR_ID_MAX	16776415u	// a radio's own ID; the IDs above it are the system's (gateways, all call)

typedef struct {
	char name[CODEPLUG_NAME_LEN + 1];
	uint32_t rx_hz;
	uint32_t tx_hz;
	uint8_t mode;		// radio_mode_t
	uint8_t bw;		// radio_bw_t
	subtone_t rx_tone;
	subtone_t tx_tone;
	uint8_t power;		// board power level index, or CODEPLUG_POWER_DEFAULT
	bool rx_only;
	// DMR (unused by FM)
	uint8_t color_code;
	uint8_t timeslot;	// 1 or 2
	uint16_t contact;	// talk target contact index, 0 = none
	uint16_t listen_list;	// RX group list index, 0 = none
	uint32_t dmr_id;	// own DMR ID for this channel, 0 = the radio's
	bool dmo;		// direct mode even when RX and TX differ (open-firmware "force DMO")
	bool accept_bad_crc;	// control messages and voice LC that fail their check, taken when they repeat (fec/rx_seen.h)
	uint16_t tot_s;		// TX time-out, 0 = the radio's
	uint8_t alias_tx;	// talker alias TX: CODEPLUG_ALIAS_TS1_* / _TS2_* bits
	bool scan_skip;		// left out of zone scans
	bool vox;		// VOX allowed on this channel (FM)
	bool no_beep;		// no DMR talk permit / call end beeps on this channel
	bool no_eco;		// no receiver battery saving on this channel
	bool roam;		// a roaming site (the open-firmware Roaming flag; docs/spec/dmr-roaming.md 5.2), read only
	bool tone_burst;	// FM: the 1750 Hz access burst at each PTT key-up (repeaters that need it)
	// SFR (docs/spec/sfr.md 4): flag 1 bit 1 and the two SFR bytes as stored, for sfrChannelDecode(); read only
	// (the encoder keeps them as read), all 0 when the channel has none
	uint8_t sfr_flag1;
	uint8_t sfr_a;
	uint8_t sfr_b;
	// A channel tag's (codeplug_tag.h, docs/spec/channel-modes.md): the channel's kind, 0 for a plain FM or DMR
	// channel, and with a kind its system (0xFF none). rx_only is then the tag's. The kind's own fields are in its
	// parameter block, which its mode module fetches (codeplug_tag_params); none of them live here
	uint8_t kind;
	uint8_t system;
#if CONFIG_S6_CODEPLUG
	uint8_t s6_type;	// S6_TYPE_*: what byte 24 says beyond FM and DMR
	uint8_t s6_key;		// DMR, SPDR: 1-12 = Key 1-12, 0 = none, S6_KEY_BAD = a value that is neither
	uint8_t s6_rate;	// SPDR: 1 = 2400, 2 = 1600, 3 = 1200, 4 = 3200 (byte 42; SPDR_RATE_*), chosen in the CPS only
	bool talkaround;	// flag 4 bit 0x08, as the UV390 stores it: transmit on the receive frequency
	uint8_t s6_squelch;	// Squelch, byte 55: 1-21, 0 = "From Radio" (the settings' level of the band)
	uint8_t s6_admit;	// Admit Criteria, byte 37: S6_ADMIT_* (any other stored value reads as Always, as the UV390)
#endif
#if CONFIG_DMR_AES
	uint16_t aes_ref;  // 1 + the eight-bit PI key ID, zero for a missing or malformed reference
#endif
} channel_t;

#if CONFIG_S6_CODEPLUG
#define S6_ADMIT_ALWAYS		0
#define S6_ADMIT_CHANNEL_FREE	1	// refused while any signal is on the channel
#define S6_ADMIT_CC_FREE	2	// DMR: refused while a call with the channel's Color Code is received; FM: as Channel Free
#define S6_TYPE_PLAIN	0	// FM or DMR
#define S6_TYPE_SPDR	1	// mode is RADIO_MODE_DMR: SPDR is built from DMR bursts
#define S6_TYPE_OTHER	2	// a type this firmware doesn't know: never keyed, never played
#define S6_KEYS		12
#define S6_KEY_BAD	0xFFu
#endif

// channel_t.alias_tx: what the channel sends as talker alias on each timeslot (text = our radio name)
#define CODEPLUG_ALIAS_TS1_TEXT	0x01u
#define CODEPLUG_ALIAS_TS2_TEXT	0x02u
// ... and whether its calls on that timeslot carry our position (GPS Info, docs/spec/dmr-voice.md 3.1), whatever the
// radio-wide "Send in DMR calls" setting says. The codeplug's own name for the bit is APRS
#define CODEPLUG_ALIAS_TS1_GPS	0x04u
#define CODEPLUG_ALIAS_TS2_GPS	0x08u

#define CODEPLUG_POWER_DEFAULT	0xFF

typedef struct {
	char name[CODEPLUG_NAME_LEN + 1];
	uint16_t count;
	uint16_t channels[CODEPLUG_ZONE_MAX];	// codeplug channel numbers, 1-based
} zone_t;

typedef enum { CODEPLUG_NONE, CODEPLUG_BUILTIN, CODEPLUG_OPENFW } codeplug_source_t;

// Find and check the stored codeplug. Call once the board's flash works
codeplug_source_t codeplug_init(void);
codeplug_source_t codeplug_source(void);
// The open-firmware area holds records in use that aren't an open-firmware codeplug: another firmware's own
// codeplug, left there when RadioFoundry was installed over it. Decided at every index (start-up, codeplug_reload) by
// the rule the web editor uses (docs/spec/codeplug-stock-tyt.md 2, step 1), unless the owner accepted it (below). The
// radio then shows no codeplug (the built-in set, source CODEPLUG_BUILTIN) and writes nothing there: every edit fails
// until codeplug_start_new or codeplug_accept (the UI asks which first)
bool codeplug_foreign(void);
// The evidence counts behind it: the good and bad open-firmware records found
void codeplug_evidence(uint16_t *good, uint16_t *bad);
// "Start new": clear what the radio reads of the other firmware's codeplug (general settings up to the hang times,
// boot text, quick keys, contacts) and start a stored one from the built-in set. true when the codeplug is ours after
bool codeplug_start_new(void);
// "Use anyway": the codeplug is the radio's own (on) or judged again (off), erasing nothing; codeplug_reload shows it.
// The settings store keeps it (settings_t.cp_flags, app.c). codeplug_written drops it
void codeplug_accept(bool on);
typedef enum { CODEPLUG_ACCEPT_NO, CODEPLUG_ACCEPT_YES, CODEPLUG_ACCEPT_DROPPED } codeplug_accept_t;
// DROPPED: a codeplug was written since start-up or the last codeplug_accept, so the stored acceptance goes
codeplug_accept_t codeplug_acceptance(void);
// The housekeeping task's: true once after a change of the acceptance, with the state to store (YES or NO; DROPPED
// becomes NO here). No flag of its own in app.c: RAM is short
bool codeplug_accept_take(codeplug_accept_t *store);

// Highest channel number that may be in use (channels are 1..count, some may be empty)
uint16_t codeplug_channel_count(void);
// false if the slot is empty or unreadable
bool codeplug_channel(uint16_t number, channel_t *out);
// Reads of a used channel that failed (flash read or record decode), since start-up
uint32_t codeplug_channel_errors(void);

// Zones 0..count-1. With no zones stored there is one zone "All Channels" holding every used channel
uint16_t codeplug_zone_count(void);
bool codeplug_zone(uint16_t index, zone_t *out);
// The name alone, false as codeplug_channel / codeplug_zone: a search by name reads 16 bytes a record, not all of it
bool codeplug_channel_name(uint16_t number, char out[CODEPLUG_NAME_LEN + 1]);
bool codeplug_zone_name(uint16_t index, char out[CODEPLUG_NAME_LEN + 1]);
// Channel to's record takes channel from's mode, receive-only bit and bandwidth, the rest of it kept: a copy of a
// channel whose tag says the record is a channel of its own (codeplug_tag_copy, docs/spec/channel-modes.md 2.4).
// False when either number holds no channel or the write fails
bool codeplug_base_copy(uint16_t from, uint16_t to);
// Whether a channel number holds a channel, from the in-use bitmap: no flash read
bool codeplug_channel_used(uint16_t number);
// Every channel 1..codeplug_channel_count() in order with its name, NULL for an empty number, a few records per flash
// read (as codeplug_contacts_each, whose rules fn follows). names false: only which numbers are used, from the in-use
// bitmap without a flash read; the name is "" then. False when the codeplug can't be read
typedef bool (*codeplug_name_fn)(uint16_t number, const char *name, void *ctx);
bool codeplug_channel_names_each(codeplug_name_fn fn, void *ctx, bool names);
// true when the zones are stored ones (false: the virtual "All Channels" zone)
bool codeplug_zones_stored(void);

// --- Editing. Each returns false if nothing is stored and can't be (no flash), the argument is invalid, or the
// flash failed. A change bumps codeplug_serial(), so the radio core knows to re-read its channel ---
#define CODEPLUG_CHANNELS_MAX	1024
#define CODEPLUG_ZONES_MAX	68

// Bumped on every change (edits, and codeplug_reload after the CPS wrote the image)
uint32_t codeplug_serial(void);
#if CONFIG_S6_CODEPLUG
// S6: the ten bytes of the button table (0x7560; core/input/s6_keys.h). False: no stored codeplug
bool codeplug_s6_buttons(uint8_t out[10]);
#define CODEPLUG_S6_TALK_PERMIT	0x756Au
// S6: the Talk Permit Delay's byte (the one after the button table, 0x756A; radio/s6_sound.h s6_talk_permit_ms). No
// stored codeplug: 0xFF, as the UV390 takes a byte it cannot read
uint8_t codeplug_s6_talk_permit(void);
// S6: the codeplug info block the S6 CPS writes (named block type 12, 48 bytes: ui/s6_home.h S6_INFO_LEN). False: no
// stored codeplug or no such block; out is then all zeros
bool codeplug_s6_info(uint8_t out[48]);
// The three location settings of the S6 settings record (0x604B, mark 0x4781), as the UV390 reads them: Units (option
// bit 8 set = metric), Bearing (byte 82) and Coordinate Format (byte 83), the bytes as stored. False: no S6 record:
// the UV390's defaults (ft / mph / mi, 0, 0)
bool codeplug_s6_location(bool *metric, uint8_t *bearing, uint8_t *coord);
// DMR Pos of the same record, as the UV390 reads it (byte 87, its dmrPosOff): Off only when the byte is 0xD0. No S6
// record: On, the UV390's default
bool codeplug_s6_dmr_pos(void);
// The call filters of the same record, as the UV390 reads them: Private Calls (byte 94, its privateCalls: 0 = off) and
// the CC / TS Filter (byte 92, its dmrCcTsFilter: bit 0 the color code filter, bit 1 the time slot filter). No S6
// record: all three on, the UV390's defaults
void codeplug_s6_filters(bool *private_calls, bool *cc_filter, bool *ts_filter);
// The whole S6 settings record (0x604B, 116 bytes, mark 0x4781; the UV390's settings as the CPS reads and writes
// them). False: no S6 record. The write makes the record in a codeplug that has none
#define CODEPLUG_S6_SETTINGS_LEN	116u
// The bytes and option bits of the record the radio core reads itself (the UV390's settingsStruct_t; s6SettingsTest
// holds them against the UV390's own layout, s6SetRecUv390Answers.h)
#define CODEPLUG_S6_REC_BITS		36u	// the option bits, 32 of them, low byte first
#define CODEPLUG_S6_REC_SCAN_MODE	84u	// 0 Hold, 1 Pause, 2 Stop: the VFO scan
#define CODEPLUG_S6_REC_SCAN_DELAY	85u	// seconds: the VFO scan
#define CODEPLUG_S6_REC_RX_AGC		86u	// DMR RX AGC: 0 off, 1..8
#define CODEPLUG_S6_REC_SCAN_DWELL	88u	// Scan Dwell: 0..15 = 30..480 ms in steps of 30; 16..19 = 20, 15, 10, 6 ms
#define CODEPLUG_S6_REC_CAPTURE		91u	// seconds a time slot is held after a call played (TS Filter off)
#define CODEPLUG_S6_REC_ANALOG_FILTER	93u	// 0: none, 1: CTCSS / DCS
#define CODEPLUG_S6_REC_SQUELCH_VHF	102u	// 1-21
#define CODEPLUG_S6_REC_SQUELCH_UHF	104u
#define CODEPLUG_S6_REC_BATT_CAL	101u	// low half: 5 = no correction, 0.1 V a step
#define CODEPLUG_S6_BIT_PTT_LATCH	1u
#define CODEPLUG_S6_BIT_SCAN_ON		7u	// the UV390's BIT_SCAN_ON_BOOT_ENABLED: Scan is on
#define CODEPLUG_S6_BIT_CRC_IGNORED	12u	// DMR CRC Check is Off
#define CODEPLUG_S6_BIT_TX_INHIBIT	25u
bool codeplug_s6_settings(uint8_t out[CODEPLUG_S6_SETTINGS_LEN]);
// The radio's own write. It moves codeplug_s6_settings_serial(), not codeplug_serial() (the CPS writes move that one)
bool codeplug_s6_settings_write(const uint8_t in[CODEPLUG_S6_SETTINGS_LEN]);
uint32_t codeplug_s6_settings_serial(void);
// The codeplug's boot tune (named block type 2, the UV390's CODEPLUG_CUSTOM_DATA_TYPE_BEEP): up to max of its bytes
// into out. Returns how many, 0 for a block of no length, -1: no such block (the standard power-on tone)
int codeplug_s6_boot_tune(uint8_t *out, uint16_t max);
// The Welcome Picture (named block type 1, 128 x 64 points, 1024 bytes: 8 bands of 128 columns, a byte a column, its low
// bit on top): band 0..7 into out. False: no whole picture, or the codeplug's intro byte (0x7518) does not ask for it
#define CODEPLUG_S6_PICTURE_BAND	128u
bool codeplug_s6_picture(uint8_t band, uint8_t out[CODEPLUG_S6_PICTURE_BAND]);
// The zone's entry of the zone-scan block (named block type 11, 416 bytes: version 1, the count of entries, then six
// bytes a zone by its slot in the zone list, "All Channels" last; radio/s6_scan.h reads the entry). index: the zone
// as codeplug_zone counts them. False: no such block, another version or length, or no entry for the zone
bool codeplug_s6_zone_scan(uint16_t index, uint8_t out[6]);
// The PIN asked for at power-on, as the UV390's codeplugGetPasswordPin reads it: on when bit 0 of 0x7519 is set; up to
// six digits, two a byte from 0x751C, high half first, ended by a half of 0xF. Returns the count of digits, 0: no PIN.
// It can't be read, tried again too: 6 digits that no entry matches, so the radio stays held until a later read or a
// restart gives the PIN
#define CODEPLUG_S6_PIN_UNREAD	0xFFFFFFFFu
uint8_t codeplug_s6_pin(uint32_t *pin);
// The PIN box's question when an entry is checked and the PIN could not be read before: true when it can be read now and
// the codeplug has none. The box then goes and lets the radio core go with it (radio_req_s6_unlock). codeplug_s6_pin
// itself stays at "unread" until this said so: a task that asks it alone must not see another answer than the other did
bool codeplug_s6_pin_off(void);
#endif
// Store a channel at number 1..CODEPLUG_CHANNELS_MAX (new or replaced; fields the model doesn't know are kept)
bool codeplug_set_channel(uint16_t number, const channel_t *ch);
bool codeplug_delete_channel(uint16_t number);
// Once at start-up, before anything reads channels: on a board with power_legacy (board.h), when saved_levels (the
// level count the settings were saved under) is its power_legacy_count or 0, rewrite each channel's power byte to the
// level nearest the power it was saved for, one write per flash sector. On DONE the caller saves the new count at
// once; on FAILED it keeps the old one, so the next start runs the migration again
typedef enum {
	CODEPLUG_MIGRATE_NONE,		// nothing to migrate
	CODEPLUG_MIGRATE_DONE,		// every channel holds its new level
	CODEPLUG_MIGRATE_FAILED,	// a read or write failed: some channels may still hold their old bytes
} codeplug_migrate_t;
codeplug_migrate_t codeplug_power_migrate(uint8_t saved_levels);
// The lowest unused channel number, 0 if all are used
uint16_t codeplug_free_channel(void);
// Replace zone index (0..count-1), or add one with index == codeplug_zone_count() (when only the virtual zone
// exists, index 0 replaces it with a stored zone). Channels that aren't stored are refused
bool codeplug_set_zone(uint16_t index, const zone_t *z);
bool codeplug_delete_zone(uint16_t index);
// The index of the zone the last successful codeplug_set_zone wrote. An added zone takes the lowest free record, so
// it can land before zones that were there (core/codeplug/zone_edit.c follows it)
uint16_t codeplug_zone_written(void);
// The index a zone added now (codeplug_set_zone with index == count) would take
uint16_t codeplug_zone_add_index(void);
// Channels one zone can hold: CODEPLUG_ZONE_MAX, or 16 in a codeplug with the older 16-channel zone records
uint16_t codeplug_zone_capacity(void);
// The radio name (the open-firmware callsign field, 8 characters), "" if none
#define CODEPLUG_RADIO_NAME_LEN	8
void codeplug_radio_name(char out[CODEPLUG_NAME_LEN + 1]);
bool codeplug_set_radio_name(const char *name);
// The two boot screen text lines the CPS writes (empty when unset or not in this codeplug)
void codeplug_boot_text(char line1[CODEPLUG_NAME_LEN + 1], char line2[CODEPLUG_NAME_LEN + 1]);
bool codeplug_set_boot_text(const char *line1, const char *line2);
// The quick-key slots (EEPROM 0x7524, 10 x 2 bytes LE): RadioFoundry keeps the side key assignment there
// (core/input/keyassign.h). Read: all 0 and false without an open-firmware codeplug. Write: the first edit stores the
// built-in set, as other edits do
#define CODEPLUG_QUICK_KEYS	10
bool codeplug_quick_keys(uint16_t out[CODEPLUG_QUICK_KEYS]);
bool codeplug_set_quick_keys(const uint16_t in[CODEPLUG_QUICK_KEYS]);
#if CONFIG_S6_CODEPLUG
// S6: one Quick Key (there the slots are Quick Keys, core/ui/ui_s6_quick.c), only into a codeplug that is there. The
// serial does not move: nothing else is read again for it
bool codeplug_s6_quick_key_write(uint8_t key, uint16_t v);
#endif

#if CONFIG_APRS_AFSK
// An open-firmware codeplug APRS configuration (open-firmware-cps.md 7.3.8; qdmr writes them): what the APRS engine
// takes from it. Not read: the fixed position (its encoding isn't in the interop spec yet)
#define CODEPLUG_APRS_CONFIGS	8
#define CODEPLUG_APRS_COMMENT	23
typedef struct {
	uint8_t ssid;
	char path[2][10];	// "WIDE1-1", "" = none
	char sym_table;
	char sym_code;
	char comment[CODEPLUG_APRS_COMMENT + 1];
	uint8_t ambiguity;	// 0-4
	uint32_t tx_hz;		// the APRS frequency, 0 = none
} codeplug_aprs_t;
// Configuration n (1..CODEPLUG_APRS_CONFIGS); false when empty, unknown or no open-firmware codeplug
bool codeplug_aprs(uint8_t n, codeplug_aprs_t *out);
// Rewrite configuration n's two path entries ("WIDE1-1", "" for none), the rest of the record kept; false when the
// record is empty or unknown (a new record isn't made: its other fields' encodings aren't all known)
bool codeplug_set_aprs_path(uint8_t n, const char *path1, const char *path2);
// Rewrite configuration n's SSID (0-15), the same way
bool codeplug_set_aprs_ssid(uint8_t n, uint8_t ssid);
// Rewrite configuration n's frequency, the same way
bool codeplug_set_aprs_freq(uint8_t n, uint32_t hz);
#endif

// Re-read everything after the image was written underneath (the CPS); bumps the serial
codeplug_source_t codeplug_reload(void);
// The same after a new codeplug was written (a CPS session or commit, a TFTP write): the acceptance goes with the old one
codeplug_source_t codeplug_written(void);

// The open-firmware 56-byte channel record (open-firmware-cps.md 7.3.3), for the CPS shim's VFO handling. decode: false
// if the frequencies are malformed. encode: updates rec in place, keeping the bytes the model doesn't own
#define CODEPLUG_OPENFW_CHANNEL_SIZE	56
bool codeplug_openfw_decode(const uint8_t *rec, channel_t *out);
void codeplug_openfw_encode(const channel_t *ch, uint8_t *rec);

#if CONFIG_DMR
#define CODEPLUG_CONTACTS_MAX	1024
#define CODEPLUG_LISTS_MAX	76	// RX group lists (listen lists)
#define CODEPLUG_LIST_LEN	32	// contacts per list

typedef enum { CONTACT_GROUP, CONTACT_PRIVATE, CONTACT_ALL_CALL } contact_type_t;

typedef struct {
	char name[CODEPLUG_NAME_LEN + 1];
	uint32_t id;		// talkgroup or DMR ID (24 bits)
	uint8_t type;		// contact_type_t
	uint8_t timeslot;	// 1 or 2 overrides the channel's, 0 = the channel's
} contact_t;

typedef struct {
	char name[CODEPLUG_NAME_LEN + 1];
	uint8_t count;
	uint16_t contacts[CODEPLUG_LIST_LEN];	// contact indices, 1-based
} listen_list_t;

// The radio's own DMR ID from the general settings, 0 if none is stored
uint32_t codeplug_dmr_id(void);
// Contacts 1..CODEPLUG_CONTACTS_MAX; false if empty or unreadable
bool codeplug_contact(uint16_t index, contact_t *out);
// Every contact slot in order, many records per flash read: a scan with codeplug_contact (one read per slot) took
// about 0.7 s for 1024 slots on an HR_C7000 radio and kept the idle task out. fn gets the slot (1-based) and the contact,
// or NULL for an empty slot, under the storage lock, and returns false to stop. It may call codeplug functions, a
// nested scan included (that one reads slot by slot). False when the codeplug can't be read
typedef bool (*codeplug_contact_fn)(uint16_t index, const contact_t *c, void *ctx);
bool codeplug_contacts_each(codeplug_contact_fn fn, void *ctx);
// RX group lists 1..CODEPLUG_LISTS_MAX; false if unused or unreadable
bool codeplug_listen_list(uint16_t index, listen_list_t *out);
// The contact a channel talks to by default: its TX contact, else the first talkgroup of its RX group list; 0 when
// it has neither (then talkgroup 9). codeplug_talk.c, docs/spec/dmr-voice.md 2
uint16_t codeplug_channel_talk_contact(const channel_t *ch);

bool codeplug_set_dmr_id(uint32_t id);		// 1..CODEPLUG_DMR_ID_MAX, 0 = none
bool codeplug_set_contact(uint16_t index, const contact_t *c);
bool codeplug_delete_contact(uint16_t index);
bool codeplug_set_listen_list(uint16_t index, const listen_list_t *l);
bool codeplug_delete_listen_list(uint16_t index);
// The first contact with this ID: group true finds a talkgroup (or all call for 0xFFFFFF), false a private contact.
// Reads every contact record (24 KB of flash) in the worst case: cache the answer
bool codeplug_contact_find(uint32_t id, bool group, contact_t *out);
// The same, its index (0: none, or a contact record that couldn't be read); out may be NULL
uint16_t codeplug_contact_find_index(uint32_t id, bool group, contact_t *out);

// General DMR settings (open-firmware general settings, docs/spec/open-firmware-cps.md 7.3.2)
typedef struct {
	char radio_name[CODEPLUG_RADIO_NAME_LEN + 1];	// callsign / radio name, "" if none
	uint16_t group_hang_ms;		// group call hang time, 0 = none stored
	uint16_t private_hang_ms;	// private call hang time, 0 = none stored
} codeplug_dmr_settings_t;

// false (and out zeroed) without an open-firmware codeplug
bool codeplug_dmr_settings(codeplug_dmr_settings_t *out);
#endif

#endif
