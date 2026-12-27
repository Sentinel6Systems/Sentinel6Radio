// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: Last Heard, the pure part, as the UV390 1.5.0 has it (its functions/s6_lastheard.c):
 * the list, the ages, the clock rules and the form of a saved list. No radio parts: host-tested against the UV390's
 * own answers. The flash and the hooks are in s6_lastheard_radio.c, the screens in ui/ui_s6_heard.c.
 *
 * - 32 callers, newest first, no duplicates: a caller heard again moves to the top. Only digital calls whose caller
 *   the radio decodes: clear DMR, DMR it decrypts, SPDR with its key. Never FM.
 * - A new call clears the caller's position; a position that comes with this call (DMR GPS Info LC, SPDR position
 *   packet) is kept with it. No position with the call: "No Location".
 * - Ages: a call heard since power-on counts from the radio's own running time (always right). A call from before
 *   power-on shows its age only when it was stored under a true clock AND the clock has been set true this session
 *   (a GPS fix with its time): else "Heard: time unknown". The radio's clock is never trusted by itself.
 * - Entries with a known age over 30 days drop off.
 * - A saved list (1,552 bytes) has a sequence number and a CRC-32; the flash holds a ring of 2 KB slots and the
 *   valid slot with the highest sequence number is read back at power-on.
 */
#ifndef S6_LASTHEARD_H
#define S6_LASTHEARD_H

#include <stdbool.h>
#include <stdint.h>

#define S6_LH_MAX		32
#define S6_LH_NAME_LEN		16
#define S6_LH_CHAN_LEN		16
#define S6_LH_SAME_CALL_MS	5000u		// the same caller again within 5 s: the same call (a position may follow)
#define S6_LH_DROP_SECS		(30u * 86400u)
#define S6_LH_SAVE_MS		60000u		// at most one save a minute

#define S6_LH_SLOT_SIZE		2048u
#define S6_LH_SLOTS_MAX		32		// in 64 KB
#define S6_LH_REC_SIZE		48u
#define S6_LH_HDR_SIZE		16u
#define S6_LH_SNAP_SIZE		(S6_LH_HDR_SIZE + (S6_LH_MAX * S6_LH_REC_SIZE))	// 1552

typedef enum {
	S6_LH_KIND_DMR = 0,	// clear DMR
	S6_LH_KIND_DMR_KEY,	// DMR the radio decrypted
	S6_LH_KIND_SPDR		// SPDR with its key
} s6_lh_kind_t;

#define S6_LH_F_KIND		0x03u
#define S6_LH_F_POS		0x04u	// a position came with the last call
#define S6_LH_F_TIMETRUE	0x08u	// heard_rtc was taken from a true clock
#define S6_LH_F_PRIVATE		0x10u	// a private call
#define S6_LH_F_SESSION		0x20u	// heard since power-on (RAM only: heard_tick is valid; never stored)

typedef struct {
	uint32_t id;
	uint32_t heard_rtc;	// UTC seconds
	uint32_t heard_tick;	// the running time in ms (only with S6_LH_F_SESSION)
	int32_t lat, lon;	// 1e-7 degree
	uint8_t flags;
	char name[S6_LH_NAME_LEN + 1];
	char chan[S6_LH_CHAN_LEN + 1];
} s6_lh_entry_t;

typedef struct {
	s6_lh_entry_t e[S6_LH_MAX];
	uint8_t count;
	bool clock_true;	// the clock has been set true this session
	bool dirty;		// changed since the last save
	uint32_t last_save;	// the running time of the last save
	bool saved;		// a save has happened this session
	uint32_t seq;		// the sequence number of the slot last written or read
	int8_t slot;		// that slot, -1 none
} s6_lh_t;

void s6_lh_init(s6_lh_t *lh);
// A call heard (its caller decoded). now: the running time in ms. rtc_now: the clock's UTC seconds
void s6_lh_heard(s6_lh_t *lh, uint32_t now, uint32_t rtc_now, uint32_t id, s6_lh_kind_t kind, bool private_call,
		 const char *name, const char *chan);
// A position that came with the call of id (only if it is the newest entry's current call), in 1e-7 degree
void s6_lh_position(s6_lh_t *lh, uint32_t now, uint32_t id, int32_t lat_e7, int32_t lon_e7);
// The call going on now (id on top, heard within 5 s) turns out to be one the radio cannot decrypt: its row goes
void s6_lh_drop_call(s6_lh_t *lh, uint32_t now, uint32_t id);
// The clock was set true (a GPS fix with its time)
void s6_lh_clock_true(s6_lh_t *lh, uint32_t now, uint32_t rtc_now);
// The age of entry i in seconds; false: unknown ("Heard: time unknown")
bool s6_lh_age(const s6_lh_t *lh, int i, uint32_t now, uint32_t rtc_now, uint32_t *secs);
// Drops the entries with a known age over 30 days; true if any went
bool s6_lh_expire(s6_lh_t *lh, uint32_t now, uint32_t rtc_now);
void s6_lh_clear(s6_lh_t *lh);
// "12 s", "5 min", "3 h", "2 d" (out: at least 8 bytes)
void s6_lh_age_text(uint32_t secs, char *out, int out_size);

// The saved list. Make: the whole list into buf (S6_LH_SNAP_SIZE bytes) with this sequence number; entries of this
// session get heard_rtc from their running time. Check: true if buf holds a valid list (mark, version, CRC). Load:
// entries come back without S6_LH_F_SESSION
void s6_lh_snap_make(s6_lh_t *lh, uint32_t now, uint32_t rtc_now, uint32_t seq, uint8_t *buf);
bool s6_lh_snap_check(const uint8_t *buf, uint32_t *seq);
void s6_lh_snap_load(s6_lh_t *lh, const uint8_t *buf);
uint32_t s6_lh_crc32(const uint8_t *p, uint32_t n);
// Which slot is newest of n (seqs[i], valid[i]); -1 none
int s6_lh_newest_slot(const uint32_t *seqs, const bool *valid, int n);
// Power-on: read every slot (read(slot, buf, ctx) fills S6_LH_SNAP_SIZE bytes, false on a read error), keep only those
// with the mark, version and CRC, and load the newest into lh (after s6_lh_init). Anything else in the ring (erased
// flash, another firmware's bytes, a torn save) counts as no list. Returns the slot loaded, or -1
int s6_lh_ring_load(s6_lh_t *lh, int slots, bool (*read)(int slot, uint8_t *buf, void *ctx), void *ctx, uint8_t *buf);

#endif
