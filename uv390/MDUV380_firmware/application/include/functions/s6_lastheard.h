/*
 * S6 1.3.62: Last Heard. The pure part:
 * the list, the ages, the clock rules and the flash snapshot form (functions/s6_lastheard.c, host-tested).
 * The flash, the menu and the card are in user_interface/menuLastHeard.c.
 *
 * - 32 callers, newest first, no duplicates: a caller heard again moves to the top. Only digital calls whose caller
 *   the radio decodes: clear DMR, DMR it decrypts, SPDR with its key. Never FM.
 * - A new call clears the caller's position; a position that comes with this call (DMR GPS Info LC, SPDR position
 *   packet) is kept with it. No position with the call: "No Location".
 *   1.3.66: an SPDR caller
 *   is recorded and saved like a DMR caller, with the position when one came.
 * - Ages: a call heard since power-on counts from the uptime tick (always right). A call from before power-on shows
 *   its age only when it was stored under a true clock AND the clock has been set true this session (a GPS fix or a
 *   CPS write): else "Heard: time unknown". That holds whether the RTC runs, stops or resets while the radio is off
 *   (a bench check). S6_LH_RTC_KEEPS_TIME 1, if the bench shows the RTC runs,
 *   trusts the RTC at power-on too.
 * - Entries with a known age over 30 days drop off.
 * - The flash: 32 slots of 2 KB in 64 KB (S6_LH_FLASH_ADDR): each save writes the whole list into the next slot (the
 *   sector erased first when the slot starts one), with a sequence number and a CRC-32; at power-on the valid slot
 *   with the highest sequence number is read back. At most one save a minute, only when something changed, and at
 *   power-off. Wipe Radio and Clear List erase the 64 KB. Never read or written over USB (s6_flash_map.c).
 */
#ifndef _S6_LASTHEARD_H_
#define _S6_LASTHEARD_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_LH_MAX            32
#define S6_LH_NAME_LEN       16
#define S6_LH_CHAN_LEN       16
#define S6_LH_SAME_CALL_MS   5000U      // the same caller again within 5 s: the same call (a position may follow)
#define S6_LH_DROP_SECS      (30U * 86400U)
#define S6_LH_SAVE_MS        60000U     // at most one save a minute
#define S6_LH_RTC_KEEPS_TIME 0          // set to 1 if the bench shows the RTC keeps time while the radio is off

// The flash ring
#define S6_LH_FLASH_ADDR     0x810000U
#define S6_LH_FLASH_SIZE     0x10000U   // 64 KB: 16 sectors
#define S6_LH_SLOT_SIZE      2048U
#define S6_LH_SLOTS          (S6_LH_FLASH_SIZE / S6_LH_SLOT_SIZE)
#define S6_LH_REC_SIZE       48U
#define S6_LH_HDR_SIZE       16U
#define S6_LH_SNAP_SIZE      (S6_LH_HDR_SIZE + (S6_LH_MAX * S6_LH_REC_SIZE)) // 1552

typedef enum
{
	S6_LH_KIND_DMR = 0,     // clear DMR
	S6_LH_KIND_DMR_KEY,     // DMR the radio decrypted
	S6_LH_KIND_SPDR         // SPDR with its key
} s6LhKind_t;

#define S6_LH_F_KIND      0x03U
#define S6_LH_F_POS       0x04U  // a position came with the last call
#define S6_LH_F_TIMETRUE  0x08U  // heardRtc was taken from a true clock
#define S6_LH_F_PRIVATE   0x10U  // a private call
#define S6_LH_F_SESSION   0x20U  // heard since power-on (RAM only: heardTick is valid; never stored)

typedef struct
{
	uint32_t id;
	uint32_t heardRtc;            // UTC seconds
	uint32_t heardTick;           // ticksGetMillis() (only with S6_LH_F_SESSION)
	int32_t  lat;                 // 1e-7 degree
	int32_t  lon;
	uint8_t  flags;
	char     name[S6_LH_NAME_LEN + 1];
	char     chan[S6_LH_CHAN_LEN + 1];
} s6LhEntry_t;

typedef struct
{
	s6LhEntry_t e[S6_LH_MAX];
	uint8_t     count;
	bool        clockTrue;        // the clock has been set true this session (or S6_LH_RTC_KEEPS_TIME)
	bool        dirty;            // changed since the last save
	uint32_t    lastSave;         // ticksGetMillis() of the last save
	bool        saved;            // a save has happened this session
	uint32_t    seq;              // the sequence number of the slot last written or read
	int8_t      slot;             // that slot, -1 none
} s6Lh_t;

void s6LhInit(s6Lh_t *lh);
// A call heard (its caller decoded). now = ticksGetMillis(), rtcNow = the clock's UTC seconds.
void s6LhHeard(s6Lh_t *lh, uint32_t now, uint32_t rtcNow, uint32_t id, s6LhKind_t kind, bool privateCall,
		const char *name, const char *chan);
// A position that came with the call of id (only if it is the newest entry's current call).
void s6LhPosition(s6Lh_t *lh, uint32_t now, uint32_t id, double latDeg, double lonDeg);
// The call going on now (id on top, heard within 5 s) turns out to be one the radio cannot decrypt: its row goes.
void s6LhDropCall(s6Lh_t *lh, uint32_t now, uint32_t id);
// The clock was set true (GPS fix with its time, CPS write).
void s6LhClockTrue(s6Lh_t *lh, uint32_t now, uint32_t rtcNow);
// The age of entry i in seconds; false: unknown ("Heard: time unknown").
bool s6LhAge(const s6Lh_t *lh, int i, uint32_t now, uint32_t rtcNow, uint32_t *secs);
// Drops the entries with a known age over 30 days; true if any went.
bool s6LhExpire(s6Lh_t *lh, uint32_t now, uint32_t rtcNow);
void s6LhClear(s6Lh_t *lh);
// "12 s", "5 min", "3 h", "2 d" (out: at least 8 bytes)
void s6LhAgeText(uint32_t secs, char *out, int outSize);

// The flash snapshot. Make: the whole list into buf (S6_LH_SNAP_SIZE bytes) with the next sequence number; session
// entries get heardRtc from their tick. Load: true if buf holds a valid snapshot (magic, version, CRC); entries come
// back without S6_LH_F_SESSION.
void s6LhSnapMake(s6Lh_t *lh, uint32_t now, uint32_t rtcNow, uint32_t seq, uint8_t *buf);
bool s6LhSnapCheck(const uint8_t *buf, uint32_t *seq);
void s6LhSnapLoad(s6Lh_t *lh, const uint8_t *buf);
uint32_t s6LhCrc32(const uint8_t *p, uint32_t n);
// Which slot is newest of n slot headers (seqs[i], valid[i]); -1 none
int s6LhNewestSlot(const uint32_t *seqs, const bool *valid, int n);
// Power-on: read every slot (read(slot, buf, ctx) fills S6_LH_SNAP_SIZE bytes, false on a read error), keep only those
// with the "S6LH" magic, version and CRC, and load the newest into lh (after s6LhInit). Anything else in the ring
// (erased flash, the TYT bytes a Restore to OEM wrote back, a torn save) counts as no snapshot: the list stays empty.
// Returns the slot loaded, or -1.
int s6LhRingLoad(s6Lh_t *lh, bool (*read)(int slot, uint8_t *buf, void *ctx), void *ctx, uint8_t *buf);

#endif
