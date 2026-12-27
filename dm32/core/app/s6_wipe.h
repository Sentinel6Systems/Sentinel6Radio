// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: "Wipe Radio", as the UV390 1.5.0 does it (its functions/s6_wipe.c), on this radio's flash.
 *
 * The four steps: 1) erase the keys (twice) and Last Heard, 2) erase the settings and the codeplug, 3) lock the radio
 * ("NO CODEPLUG"), 4) fill the codeplug's place, the settings' place and the key units with noise, then erase the
 * settings' place and the key units once more.
 *
 * Wiped: the key table's unit and the unit behind it, Last Heard, and the 1 MB that is the UV390's first 1 MB here
 * (256 units from hal_flash_map_t.openfw_eeprom: the codeplug image, the radio's settings and journal, the named
 * blocks, the ID database's first part) except the calibration copy (the second 64 KB's first unit). The radio's own
 * units in that 64 KB (settings, journal), which no CPS writes, and the two key units are filled like the rest and
 * erased again at the end of the wipe, not at the unlock: the storage layer does not work over bytes that are not
 * its own, and the key table is read where it lies. Baofeng's own data below the codeplug image is never touched. Kept: the calibration copy and the factory calibration, the SPDR call
 * counter's two units and the DMR AES-256 start numbers' two units (the CPS may load the same keys again, and a start
 * number must never be used twice under one key), the magnetic model, everything else outside that 1 MB, the firmware and the codec.
 *
 * Carried through the wipe of the settings: settings_t.aes_mi_res, by the mark. The DMR AES-256 start
 * numbers have their own place (above) and an S6 build leaves this number 0: there is nothing to carry.
 *
 * How it runs: the menu only writes a mark into its own unit (hal_flash_map_t.s6_wipe_addr) and restarts the radio.
 * The wipe runs at power-on, before any setting, codeplug or key is read, so a power cut at any point starts it again.
 * When it is done the radio stays locked: the cable for the CPS only. While locked, a unit of the wiped 1 MB that the
 * CPS has not written since power-on reads as blank (0xFF), so the noise is never taken for data. When a CPS session
 * that wrote a codeplug ends, every wiped unit the session did not write is erased, the mark is cleared and the radio
 * restarts as a normal radio.
 *
 * Every erased unit is read back, and erased again up to three times until it is blank. Marks 5 and 6 are set only when
 * all are; else the wipe starts again from its last mark, for as long as it takes. Between two such runs the power
 * switch works (s6_wipe_boot.c); the wipe then goes on at the next start.
 *
 * The mark, in the first 256 bytes of its unit (flash bits only go from 1 to 0 without an erase, so each stage is one
 * more byte programmed to 0x5A): 0-3 "S6WP", 4 wipe asked for, 5 locked (keys and codeplug erased), 6 noise fill
 * finished, 7 unlock under way, 8-11 the carried number (this radio's own field), 16.. seven places of 32 bytes: one bit per unit the CPS session wrote (a new unlock
 * uses the next blank place; the last one used counts).
 */
#ifndef S6_WIPE_H
#define S6_WIPE_H

#include <stdbool.h>
#include <stdint.h>

// The screens of the wipe at power-on, of the locked radio and of the unlock: the UV390's texts (its s6_wipe.c;
// s6WipeTest holds them against s6TextsUv390Answers.h). "Wiping" has the percentage under it
#define S6_WIPE_TEXT_WIPING	"Wiping"
#define S6_WIPE_TEXT_LOCKED	"NO CODEPLUG"
#define S6_WIPE_TEXT_FINISH	"Finishing Write"
#define S6_WIPE_TEXT_WAIT	"Please wait"

#define S6_WIPE_UNITS		256u		// the wiped area, in 4 KB units from the codeplug image's start
#define S6_WIPE_KEEP_UNIT	0x10u		// the calibration copy: never touched
#define S6_WIPE_OWN_END		0x20u		// 0x11-0x1F: the radio's own, filled and erased again by the wipe
#define S6_WIPE_HEADER		0x3780u		// the "channel in use" bits of the first 128 channels, 16 bytes
#define S6_WIPE_END_QUIET_MS	2000u		// the CPS silent this long after its end command: the session has ended

typedef enum { S6_WIPE_NONE, S6_WIPE_RUN, S6_WIPE_LOCKED, S6_WIPE_CLEANING } s6_wipe_state_t;
typedef enum { S6_WIPE_END_STAY, S6_WIPE_END_CLEAN } s6_wipe_end_t;

// The menu: write the mark, with the number to carry through the wipe. True: it is there, restart the radio now.
// False: nothing was wiped
bool s6_wipe_request(uint32_t carry);
// The number in the mark; 0 without a mark
uint32_t s6_wipe_carried(void);
// The same for the firmware (s6_wipe_boot.c), from the housekeeping task: the mark, then the restart. It comes back,
// false, only when the mark could not be written
bool s6_wipe_start(void);
// Power-on, right after the display is up and before anything else reads the flash (s6_wipe_boot.c). It comes back
// only on a radio without a mark; else it wipes, or stays locked for the CPS, or finishes an unlock, and restarts
void s6_wipe_boot(void);
// Power-on, before anything else reads the flash: what the mark says. RUN: s6_wipe_run is due. LOCKED: the wipe is
// done. CLEANING: an unlock was cut short, s6_wipe_cleanup is due
s6_wipe_state_t s6_wipe_state(void);
// Steps 1 to 4, from where the mark says; safe to run again from the start at any time. progress: 0 to 99. seed: any
// number that differs from start to start (the running time), for the noise. False: the keys could not be erased, and
// nothing else was: run it again
bool s6_wipe_run(void (*progress)(uint8_t percent), uint32_t seed);
// The lock, in RAM: on from here until the restart, nothing written yet
void s6_wipe_lock(void);
bool s6_wipe_locked(void);
// What the CPS reads while locked: the bytes of wiped units not written since power-on become 0xFF
void s6_wipe_read(uint32_t addr, uint8_t *buf, uint32_t len);
// The CPS wrote the unit at addr
void s6_wipe_wrote(uint32_t addr);
// The CPS session ended. CLEAN: a codeplug was written (channels in use): which units it wrote is in the mark, the
// lock is lifted, s6_wipe_cleanup is due. STAY: restart, the radio stays locked
s6_wipe_end_t s6_wipe_session_end(void);
// Erase every wiped unit the session did not write (not the radio's own units: they hold its fresh settings), then
// clear the mark. The radio restarts after it. step: called
// before each unit (NULL: none)
void s6_wipe_cleanup(void (*step)(void));

#endif
