// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors (MIT)
// Copyright (c) 2026 Sentinel6 Systems (changes, GPL-3.0-or-later)
//
// The open-firmware CPS protocol engine
// (cps_openfw.h). Requests are assembled from the byte stream: the host link sees no USB packet boundaries, so a
// request ends when its header says it is complete (R, W/X, most C commands), or after CPS_GAP_MS of quiet for the rest
// (C 2 text without a NUL, D, unknown bytes). A request still short of its header's length waits CPS_STALL_MS, so a
// UART that delivers it in pieces doesn't cut it short; then a data write is taken with the data that came, and any
// other request is refused. The PC waits for each reply before it sends again.
#include <string.h>
#include "cps/cps_openfw.h"
#include "board.h"
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/s6_keystore.h"
#include "dmr/dmrAes.h"
#include "settings/settings.h"
#include "storage/storage.h"
#if CONFIG_S6_CODEPLUG
#include "app/s6_version.h"
#include "app/s6_wipe.h"
#include "position/s6_wmm.h"
#endif

#ifndef RFOUNDRY_GIT
#define RFOUNDRY_GIT "unknown"
#endif
// The commit's time as YYYYMMDDhhmmss UTC (the Makefile, from RFOUNDRY_GIT_TIME), not __DATE__/__TIME__: those would
// make two builds of one commit differ (gotchas 13.4). Empty without git
#ifndef RFOUNDRY_GIT_STAMP
#define RFOUNDRY_GIT_STAMP ""
#endif

#define NAK		0x2D	// '-': "error", and also the normal reply to every C command
#define CHUNK		64u
#if CONFIG_S6_CODEPLUG
// S6: radio information version 5: the 46 bytes of version 3 with the same places,
// then the radio's clock (4) and the Hardware ID (16)
#define INFO_LEN	66u
#define INFO_GPS_FOUND	0x40u	// features: a GPS receiver has sent data since the start
#define INFO_GPS_NONE	0x80u	// features: searched for a minute, no GPS receiver
#define INFO_WRITTEN	0x20u	// features: a codeplug block was written since the radio started
#define INFO_WIPED	0x10u	// features: wiped, no codeplug (locked after Wipe Radio, app/s6_wipe.h)
#else
#define INFO_LEN	46u
#endif

// EEPROM image ranges with special handling (open-firmware-cps.md 2.2, 7.2)
#define EE_VFO_A	0x7590u
#define EE_IMAGE_SIZE	0x10000u

static const cps_io_t *io;
static uint8_t req[CPS_REQUEST_MAX] RFOUNDRY_COLD_RAM;	// the CPS task's request being assembled (cps_feed)
static size_t req_len;
static bool overflow;
static uint32_t last_rx_ms;
static cps_stats_t stats;

// The pending sector (X 1 .. X 3)
static uint8_t *sector;			// the shared storage buffer while a sector is pending
static uint32_t sector_addr;
static bool sector_cal;			// the calibration sector: only the window may change
#if CONFIG_S6_CODEPLUG
static bool sector_model;		// S6: a block of the magnetic model: written only when it passes the check
#endif
static bool image_written;		// a commit since the session began: re-read the codeplug at its end
static int8_t reboot_req = -1;		// C 6 0 / 1 seen: reboot (1 = save first) once the bytes are handled
static bool programming;		// C 0 seen, and no quiet longer than CPS_SESSION_MS since: C 6 0 / 1 may reboot
#if CONFIG_S6_CODEPLUG
// A session is open: C 0 seen, or a block written (X 3) without it, and since then no C 5 and no restart. The radio is
// out of service for that long, with no time-out: a codeplug that is half written is never used (the UV390: deaf, no
// PTT and no keys from C 0 to C 5 or its restart, uiCPS.c). Read by the radio task and the UI task
static volatile bool session;
// The screen the CPS draws (C 1 clear, C 2 a line, C 3 show), as the UV390's uiCPSUpdate takes them. The lines are
// written here and read by the UI task after `shown` moved; a line the UI reads while it changes may show torn once
static cps_line_t lines[CPS_LINES];
static uint8_t line_count;
static volatile uint8_t shown;		// counts every C 3 of the session, 0 = none yet (never back to 0 in a session)
static bool written;			// a block was written (X 3) since the radio started: only a restart takes it back
// Locked after Wipe Radio (app/s6_wipe.h): the CPS's end command was seen, and then it was silent long enough: the
// session has ended, nothing more is answered (the start-up task takes it from there)
static bool wipe_end, wipe_due;
#endif

static uint32_t be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint16_t be16(const uint8_t *p)
{
	return (uint16_t)((p[0] << 8) | p[1]);
}

static void put32le(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static void send(const uint8_t *buf, size_t len)
{
	if (io != NULL && io->write != NULL) {
		io->write(buf, len);
	}
}

static void nak(void)
{
	static const uint8_t b = NAK;
	send(&b, 1);
}

static void refuse(void)
{
	stats.refused++;
	nak();
}

static const hal_flash_map_t *map(void)
{
	return storage_map();
}

static uint32_t flash_size(void)
{
	return board.flash != NULL ? board.flash->size : 0;
}

static void drop_sector(void)
{
	if (sector != NULL) {
		storage_buffer_release();
		sector = NULL;
	}
	stats.pending = false;
}

static void end_session(void)
{
	drop_sector();
	if (image_written) {
		image_written = false;
#if CONFIG_S6_CODEPLUG
		if (!s6_wipe_locked())	// locked after Wipe Radio: no codeplug is read before the restart
#endif
		codeplug_written();	// the radio core follows codeplug_serial()
	}
	stats.session = false;
}

// --- The live VFO in the image (open-firmware-cps.md 2.2 "VFO overlay") ---

static bool vfo_from_settings(channel_t *ch)
{
	settings_t st;
	settings_read(&st);
	if (st.vfo_rx_hz == 0) {
		return false;
	}
	memset(ch, 0, sizeof(*ch));
	strcpy(ch->name, "VFO A");
	ch->rx_hz = st.vfo_rx_hz;
	ch->tx_hz = st.vfo_tx_hz != 0 ? st.vfo_tx_hz : st.vfo_rx_hz;
	ch->mode = settings_vfo_mode(&st);
	ch->bw = settings_vfo_bw(&st);
	ch->rx_tone = (subtone_t){ st.vfo_rx_tone_type, st.vfo_rx_tone };
#if CONFIG_S6_CODEPLUG
	// S6: the VFO's squelch above the tone's type, its Contact and RX Group in the talk target (radio_sm.c)
	ch->rx_tone.type = st.vfo_rx_tone_type & 7u;
	ch->s6_squelch = st.vfo_rx_tone_type >> 3;
	ch->contact = (uint16_t)(settings_vfo_talk_id(&st) & 0xFFFu);
	ch->listen_list = (uint16_t)(settings_vfo_talk_id(&st) >> 12);
#endif
	ch->tx_tone = (subtone_t){ st.vfo_tx_tone_type, st.vfo_tx_tone };
	ch->power = st.vfo_power == SETTINGS_UNSET8 ? CODEPLUG_POWER_DEFAULT : st.vfo_power;
	ch->color_code = settings_vfo_cc(&st);
	ch->timeslot = settings_vfo_ts(&st);
	return true;
}

// The VFO A record as the radio would show it, built on the bytes stored (so the vendor bytes stay)
static bool vfo_record(uint8_t *rec)
{
	channel_t ch;
	uint32_t a = map()->openfw_eeprom + EE_VFO_A;
	if (!vfo_from_settings(&ch) || !board.flash->read(a, rec, CODEPLUG_OPENFW_CHANNEL_SIZE)) {
		return false;
	}
	codeplug_openfw_encode(&ch, rec);
	return true;
}

// Replace the bytes of [addr, addr + len) that fall in the VFO A record with the live VFO
static void overlay_vfo(uint32_t addr, uint8_t *buf, uint32_t len, const uint8_t *rec)
{
	uint32_t v = map()->openfw_eeprom + EE_VFO_A;
	for (uint32_t i = 0; i < CODEPLUG_OPENFW_CHANNEL_SIZE; i++) {
		if (v + i >= addr && v + i < addr + len) {
			buf[v + i - addr] = rec[i];
		}
	}
}

void cps_openfw_vfo_overlay(uint32_t addr, uint8_t *buf, uint32_t len)
{
	uint8_t rec[CODEPLUG_OPENFW_CHANNEL_SIZE];
	const hal_flash_map_t *m = map();
	uint32_t v = m != NULL ? m->openfw_eeprom + EE_VFO_A : 0;
	if (m != NULL && addr < v + CODEPLUG_OPENFW_CHANNEL_SIZE && addr + len > v && vfo_record(rec)) {
		overlay_vfo(addr, buf, len, rec);
	}
}

// A commit that changed the VFO A record (the CPS edited it): the VFO takes the new settings at the next boot
void cps_openfw_vfo_written(uint32_t addr, const uint8_t *data, uint32_t now_ms)
{
	uint32_t v = map()->openfw_eeprom + EE_VFO_A;
	uint8_t live[CODEPLUG_OPENFW_CHANNEL_SIZE];
	channel_t ch;
	if (v < addr || v + CODEPLUG_OPENFW_CHANNEL_SIZE > addr + STORAGE_SECTOR) {
		return;
	}
	const uint8_t *rec = &data[v - addr];
	if ((vfo_record(live) && memcmp(live, rec, sizeof(live)) == 0) || !codeplug_openfw_decode(rec, &ch)) {
		return;		// unchanged (written back as read), or not a valid record
	}
#if CONFIG_S6_CODEPLUG
	// The VFO has no key and no SPDR yet: a record with either is not taken, so it never becomes a clear VFO
	if (ch.s6_key != 0 || ch.s6_type != S6_TYPE_PLAIN) {
		return;
	}
#endif
	settings_t *st = settings_begin();
	st->vfo_rx_hz = ch.rx_hz;
	st->vfo_tx_hz = ch.tx_hz;
	settings_set_vfo_mode_bw(st, ch.mode == RADIO_MODE_DMR && CONFIG_VFO_DMR ? RADIO_MODE_DMR :
				 CONFIG_VFO_FM ? RADIO_MODE_FM : RADIO_MODE_DMR, ch.bw);
	st->vfo_rx_tone_type = ch.rx_tone.type;
#if CONFIG_S6_CODEPLUG
	st->vfo_rx_tone_type = (uint8_t)(ch.rx_tone.type | ch.s6_squelch << 3);
	settings_set_vfo_talk(st, (ch.contact & 0xFFFu) | (uint32_t)ch.listen_list << 12, false);
#endif
	st->vfo_rx_tone = ch.rx_tone.value;
	st->vfo_tx_tone_type = ch.tx_tone.type;
	st->vfo_tx_tone = ch.tx_tone.value;
	st->vfo_power = ch.power == CODEPLUG_POWER_DEFAULT ? SETTINGS_UNSET8 : ch.power;
	settings_set_vfo_cc_ts(st, ch.color_code, ch.timeslot);
	settings_end(now_ms);
}

// --- R: read ---

#if CONFIG_S6_CODEPLUG
static uint8_t gps_bits(void)
{
	board_gps_found_t f = board_gps_found();

	return f == BOARD_GPS_FOUND ? INFO_GPS_FOUND : f == BOARD_GPS_NONE ? INFO_GPS_NONE : 0;
}
#endif

static void radio_info(void)
{
	uint8_t r[3 + INFO_LEN];
	uint8_t *p = &r[3];

	memset(r, 0, sizeof(r));
	r[0] = 'R';
	r[1] = 0;
	r[2] = INFO_LEN;
#if CONFIG_S6_CODEPLUG
	put32le(&p[0], 5);
#else
	put32le(&p[0], 3);
#endif
	put32le(&p[4], board.cps != NULL && board.cps->radio_type != NULL ? board.cps->radio_type() : 6);
#if CONFIG_S6_CODEPLUG
	// The firmware version as the UV390 gives it to the CPS: "S6-" and the version of the boot screen's line
	strncpy((char *)&p[8], "S6-" S6_FIRMWARE_VERSION, 15);
#else
	strncpy((char *)&p[8], RFOUNDRY_GIT, 15);
#endif
	strncpy((char *)&p[24], RFOUNDRY_GIT_STAMP, 15);
	// Flash part id: 0x40 << 8 | log2(size), as the W25Q JEDEC capacity code
	uint32_t size = flash_size(), code = 0;
	while (code < 31 && (1u << code) < size) {
		code++;
	}
	put32le(&p[40], size != 0 ? 0x4000u | code : 0);
	p[44] = 0;		// features: no inverted display, no voice prompts
	p[45] = 0;
#if CONFIG_S6_CODEPLUG
	// Features: 0x20; 0x10 while the radio is locked after Wipe Radio (it says nothing about a GPS receiver then);
	// 0x40 / 0x80 a GPS receiver was found / there is none, from the search and never from the GPS setting
	p[44] = (uint8_t)((written ? INFO_WRITTEN : 0u) | (s6_wipe_locked() ? INFO_WIPED : gps_bits()));
	// The clock: UTC seconds, 0 while it is not true (no CPS write and no 3D fix since power-on)
	put32le(&p[46], io != NULL && io->clock != NULL ? io->clock() : 0);
	// The Hardware ID: the data flash chip's 16 bytes as the chip gave them at the start, all 00 or all FF too (the
	// CPS reads those as "no Hardware ID"); not read: 16 x 00
	if (board.system == NULL || board.system->hardware_id == NULL || !board.system->hardware_id(&p[50])) {
		memset(&p[50], 0, HAL_HARDWARE_ID_LEN);
	}
#endif
	send(r, sizeof(r));
	stats.reads++;
}

// A read reply's header goes out in the same write as the first data: qdmr takes a reply as soon as part of it is in,
// and a 32-byte block written as header, then data reached it short (the late data was then read as the next reply)
static size_t reply_header(uint8_t *c, uint16_t len)
{
	c[0] = 'R';
	c[1] = (uint8_t)(len >> 8);
	c[2] = (uint8_t)len;
	return 3;
}

// Stream len bytes from the data flash at addr; the VFO overlay when the range touches VFO A
static void read_flash(uint32_t addr, uint16_t len)
{
	uint8_t c[3 + CHUNK];
	uint8_t vfo[CODEPLUG_OPENFW_CHANNEL_SIZE];
	const hal_flash_map_t *m = map();
	uint32_t v = m != NULL ? m->openfw_eeprom + EE_VFO_A : 0;
	bool overlay = m != NULL && addr < v + CODEPLUG_OPENFW_CHANNEL_SIZE && addr + len > v &&
#if CONFIG_S6_CODEPLUG
		       !s6_wipe_locked() &&	// locked after Wipe Radio: there is no VFO to show
#endif
		       vfo_record(vfo);

	// Check the whole range can be read before the header goes out (a failure later can't be a '-' any more)
	if (!board.flash->read(addr, c, 1)) {
		refuse();
		return;
	}
#if CONFIG_S6_CODEPLUG
	// Last Heard (who was heard, when and where) never leaves the radio over the cable: a read that touches its
	// area is refused as a whole
	if (m != NULL && m->s6_heard_size != 0 && addr < m->s6_heard_addr + m->s6_heard_size && addr + len > m->s6_heard_addr) {
		refuse();
		return;
	}
	// The Wipe mark's unit: the radio's alone too, refused the same way
	if (m != NULL && m->s6_wipe_addr != 0 && addr < m->s6_wipe_addr + STORAGE_SECTOR && addr + len > m->s6_wipe_addr) {
		refuse();
		return;
	}
	// The counters of the start numbers, SPDR's and DMR AES-256's, two units each: the radio's alone
	// (spdr/spdr_counter.h). A backup that held them could put a counter back, so they are never read; a write is
	// refused with the rest of the native area (writable)
	for (int i = 0; i < 4; i++) {
		uint32_t a = m == NULL ? 0 : i < 2 ? m->s6_count_addr[i] : m->s6_mi_addr[i - 2];

		if (a != 0 && addr < a + STORAGE_SECTOR && addr + len > a) {
			refuse();
			return;
		}
	}
#endif
#if CONFIG_S6_CODEPLUG
	// A key table that can't be read now must not look like "no keys"
	bool keys = m != NULL && s6_keystore_touches(addr, len);
	if (keys && !s6_keystore_overlay(m->s6_keys_addr, c, 1)) {
		refuse();
		return;
	}
#endif
	size_t h = reply_header(c, len);
	for (uint32_t off = 0; off < len; off += CHUNK) {
		uint32_t n = len - off < CHUNK ? len - off : CHUNK;
		if (!board.flash->read(addr + off, c + h, n)) {
			memset(c + h, 0xFF, n);
		}
#if CONFIG_S6_CODEPLUG
		s6_wipe_read(addr + off, c + h, n);	// locked after Wipe Radio: a wiped block not written since reads blank
#endif
		if (overlay) {
			overlay_vfo(addr + off, c + h, n, vfo);
		}
#if CONFIG_S6_CODEPLUG
		if (keys && !s6_keystore_overlay(addr + off, c + h, n)) {
			memset(c + h, 0xFF, n);
		}
#endif
		send(c, h + n);
		h = 0;
	}
#if CONFIG_S6_CODEPLUG
	if (keys) {
		dmrAesWipe(c, sizeof(c));
	}
#endif
	stats.reads++;
}

#if CONFIG_S6_CODEPLUG
// S6: C C3, which of the CPS's 52 codeplug blocks hold only FF, so that it need not read those. Looked at in the
// flash each time, as a read (R 1) would give the block now: with the live VFO, and as blank what a wipe took. A wrong "empty"
// would be missing in a backup, so everything not sure is "not empty": a block loaded and not yet written, one whose write
// broke off, one that can't be read
static bool block_empty(uint32_t addr, bool overlay, const uint8_t *vfo)
{
	uint8_t c[CHUNK];

	if ((sector != NULL && sector_addr == addr) || storage_unfinished(addr)) {
		return false;
	}
	for (uint32_t off = 0; off < STORAGE_SECTOR; off += CHUNK) {
		if (!board.flash->read(addr + off, c, CHUNK)) {
			return false;
		}
		s6_wipe_read(addr + off, c, CHUNK);
		if (overlay) {
			overlay_vfo(addr + off, c, CHUNK, vfo);
		}
		for (uint32_t i = 0; i < CHUNK; i++) {
			if (c[i] != 0xFF) {
				return false;
			}
		}
	}
	return true;
}

static void empty_blocks(void)
{
	static const struct { uint32_t from; uint8_t n; } part[] = { { 0x000000u, 16 }, { 0x020000u, 16 }, { 0x09B000u, 20 } };
	uint8_t r[4 + 2 * CPS_EMPTY_BYTES] = { 'C', 0xC3, 1, CPS_EMPTY_BLOCKS };
	uint8_t vfo[CODEPLUG_OPENFW_CHANNEL_SIZE];
	const hal_flash_map_t *m = map();
	unsigned at = 0;

	if (!session || m == NULL || board.flash == NULL || !storage_ready()) {
		refuse();
		return;
	}
	bool overlay = !s6_wipe_locked() && vfo_record(vfo);
	for (unsigned p = 0; p < sizeof(part) / sizeof(part[0]); p++) {
		for (uint8_t i = 0; i < part[p].n; i++, at++) {
			if (block_empty(m->openfw_eeprom + part[p].from + i * STORAGE_SECTOR, overlay, vfo)) {
				r[4 + at / 8] |= (uint8_t)(1u << (at % 8));
			}
		}
	}
	// The second copy, inverted: a byte damaged on the line is seen
	for (unsigned i = 0; i < CPS_EMPTY_BYTES; i++) {
		r[4 + CPS_EMPTY_BYTES + i] = (uint8_t)~r[4 + i];
	}
	send(r, sizeof(r));
}
#endif

// A read through a byte reader (MCU ROM, security registers), chunk by chunk
static void read_other(bool rom, uint32_t addr, uint16_t len)
{
	uint8_t c[3 + CHUNK];
	const hal_cps_t *cps = board.cps;

	if (rom) {
		if (cps == NULL || cps->rom_size == 0 || board.system == NULL || board.system->read == NULL ||
		    addr >= cps->rom_size || len > cps->rom_size - addr) {
			refuse();
			return;
		}
	} else if (cps == NULL || cps->security_read == NULL || !cps->security_read(addr, c, len < CHUNK ? len : CHUNK)) {
		refuse();
		return;
	}
	size_t h = reply_header(c, len);
	for (uint32_t off = 0; off < len; off += CHUNK) {
		uint32_t n = len - off < CHUNK ? len - off : CHUNK;
		if (rom) {
			board.system->read(cps->rom_base + addr + off, c + h, n);
		} else if (!cps->security_read(addr + off, c + h, n)) {
			memset(c + h, 0xFF, n);
		}
		send(c, h + n);
		h = 0;
	}
	stats.reads++;
}

static void cmd_read(void)
{
	uint8_t area = req[1];
	uint32_t addr = be32(&req[2]);
	uint16_t len = be16(&req[6]);
	const hal_flash_map_t *m = map();

	if (len > CPS_REPLY_MAX) {
		len = CPS_REPLY_MAX;
	}
	switch (area) {
	case 1:		// flash: physical addresses (the STM32 family's tools add the 128 KB offset themselves)
	case 2:		// EEPROM image: the first 64 KB of the open-firmware layout
		// A chip too small for the board's map has no layout (no area 2), but its bytes still read for a backup
		if ((area == 2 && m == NULL) || board.flash == NULL || len == 0) {
			refuse();
			return;
		}
		if (area == 2) {
			if (addr >= EE_IMAGE_SIZE || len > EE_IMAGE_SIZE - addr) {
				refuse();
				return;
			}
			addr += m->openfw_eeprom;
		}
		if (addr >= flash_size() || len > flash_size() - addr) {
			refuse();
			return;
		}
		read_flash(addr, len);
		return;
	case 5:
		read_other(true, addr, len);
		return;
	case 9:
		radio_info();
		return;
	case 10:
		read_other(false, addr, len);
		return;
	default:	// 6 display, 7 WAV, 8 AMBE compress: not offered (open-firmware-cps.md 3)
		refuse();
		return;
	}
}

// --- W / X: write ---

static bool overlaps(uint32_t a, uint32_t alen, uint32_t b, uint32_t blen)
{
	return blen != 0 && a < b + blen && b < a + alen;
}

// A sector the open-firmware CPS may write: inside the EEPROM image or the open-firmware flash image, never one of the
// radio's own areas; the calibration sector with only its window (sector_cal). S6: the ranges agreed with the
// CPS and no other (the UV390's addresses): the image, 0x020000-0x02FFFF (named blocks) and
// 0x09B000-0x0AEFFF (channels from 129 on, contacts, RX groups). Not the ID database, not the calibration
static bool writable(uint32_t addr, bool *cal)
{
	const hal_flash_map_t *m = map();
	*cal = false;
	if (m == NULL || !storage_ready() || addr >= flash_size()) {
		return false;
	}
	if (overlaps(addr, STORAGE_SECTOR, m->settings_addr, m->settings_size) ||
	    overlaps(addr, STORAGE_SECTOR, m->journal_addr, 2u * STORAGE_SECTOR) ||
	    overlaps(addr, STORAGE_SECTOR, m->native_addr, m->native_size)) {
		return false;
	}
#if CONFIG_S6_CODEPLUG
	uint32_t f = addr - m->openfw_flash;	// openfw_flash is the UV390's 0x020000

	if (addr >= m->openfw_flash && addr < m->openfw_end)
		return f < 0x10000u || (f >= 0x7B000u && f < 0x8F000u);
	if (overlaps(addr, STORAGE_SECTOR, m->calibration_addr, m->calibration_size))
		return false;
#else
	if (m->calibration_size != 0 && overlaps(addr, STORAGE_SECTOR, m->calibration_addr, m->calibration_size)) {
		*cal = true;
		return true;
	}
#endif
	return (addr >= m->openfw_eeprom && addr < m->openfw_eeprom + EE_IMAGE_SIZE) ||
	       (addr >= m->openfw_flash && addr < m->openfw_end);
}

// Whether a byte of the pending sector may take the CPS's value: all of a codeplug sector (the quick-key slots
// included: the side key assignment, core/input/keyassign.h), only the table in the calibration window
static bool byte_ok(uint32_t a)
{
	const hal_flash_map_t *m = map();
	if (sector_cal) {
		return a >= m->calibration_addr && a < m->calibration_addr + m->calibration_size;
	}
	return true;
}

static void ack(void)
{
	uint8_t r[2] = { req[0], req[1] };
	send(r, 2);
}

static void cmd_write(void)
{
	uint8_t sub = req[1];

	if (req[0] == 'W') {
		// The STM32 family's "fake write": acknowledged, nothing done (open-firmware-cps.md 2)
		if (sub >= 1 && sub <= 4) {
			ack();
		} else {
			refuse();
		}
		return;
	}
	switch (sub) {
	case 1: {
		uint32_t addr = (((uint32_t)req[2] << 16) | ((uint32_t)req[3] << 8) | req[4]) * STORAGE_SECTOR;
		bool cal;
#if CONFIG_S6_CODEPLUG
		// S6: the magnetic model too, but not on a locked radio (as the UV390)
		bool model = storage_ready() && s6_wmm_is_block(addr) && !s6_wipe_locked();
#else
		const bool model = false;
#endif
		cal = false;
		if (sector != NULL || (!model && !writable(addr, &cal))) {
			drop_sector();
			refuse();
			return;
		}
		sector = storage_buffer_acquire();
		if (sector == NULL || !board.flash->read(addr, sector, STORAGE_SECTOR)) {
			drop_sector();
			refuse();
			return;
		}
#if CONFIG_S6_CODEPLUG
		s6_wipe_read(addr, sector, STORAGE_SECTOR);	// locked after Wipe Radio: the noise there is not kept
#endif
		sector_addr = addr;
		sector_cal = cal;
#if CONFIG_S6_CODEPLUG
		sector_model = model;
#endif
		stats.pending = true;
		ack();
		return;
	}
	case 2: {
		uint32_t addr = be32(&req[2]);
		uint32_t len = be16(&req[6]);
		if (sector == NULL) {
			refuse();
			return;
		}
		if (len > req_len - 8u) {
			len = (uint32_t)req_len - 8u;	// clipped to what came
		}
		for (uint32_t i = 0; i < len; i++) {
			uint32_t a = addr + i;
			if (a >= sector_addr && a < sector_addr + STORAGE_SECTOR && byte_ok(a)) {
				sector[a - sector_addr] = req[8 + i];
			}
		}
		ack();
		return;
	}
	case 3: {
		if (sector == NULL) {
			refuse();
			return;
		}
#if CONFIG_S6_CODEPLUG
		if (sector_model && !s6_wmm_may_write(sector)) {
			drop_sector();
			refuse();
			return;
		}
		if (!sector_model && !s6_wipe_locked())
#endif
		cps_openfw_vfo_written(sector_addr, sector, last_rx_ms);
		// A settings area sector that would wipe or overwrite the radio's keys against the transfer rule (a tool
		// without the area writes it 0xFF) is acknowledged and left as it is (codeplug-settings.md 6)
		bool ok = codeplug_kv_commit(sector_addr, sector);
		drop_sector();
		if (!ok) {
			refuse();
			return;
		}
		stats.commits++;
		image_written = true;
#if CONFIG_S6_CODEPLUG
		written = true;
		s6_wipe_wrote(sector_addr);
		if (sector_model)
			s6_wmm_load();
		// A block written without C 0 before it opens the session too: the codeplug in the flash is no longer whole,
		// and the restart command is taken, as in a session that began with C 0
		session = true;
		programming = true;
#endif
		ack();
		return;
	}
	case 4:		// EEPROM write: emulated in flash on our radios; the tools write it with 1-3 (2.2)
		ack();
		return;
	default:	// 7 WAV buffer: not offered
		drop_sector();
		refuse();
		return;
	}
}

// --- C: control. Every reply is '-' ("done") ---

static void cmd_control(void)
{
	uint8_t sub = req[1];

	switch (sub) {
#if CONFIG_S6_CODEPLUG
	case 0x87: {	// S6: store a key, or empty its slot
		uint8_t r[5] = { 'C', 0x87, 0, req[2], req[3] };
		r[2] = req_len >= 36 && s6_keystore_store(req[2], req[3], &req[4]);
		memset(&req[4], 0, S6_KEYSTORE_VALUE);
		send(r, sizeof(r));
		return;
	}
	case 0xC0: {	// S6: the battery report, layout version 1; read only, with or without a session
		uint8_t r[3 + CPS_BATTERY_LEN] = { 'C', 0xC0, 1 };

		if (io == NULL || io->battery == NULL || !io->battery(&r[3])) {
			break;
		}
		send(r, sizeof(r));
		return;
	}
	case 0xC3:	// S6: which codeplug blocks are empty; only in a session
		empty_blocks();
		return;
	case 0x80:	// S6: the UV390's older command gives no answer that says "refused": not offered
		memset(&req[3], 0, S6_KEYSTORE_VALUE);
		break;
#endif
	case 5:		// close: the codeplug is re-read if it was written
		end_session();
#if CONFIG_S6_CODEPLUG
		// S6: the session is over: the radio core reads the codeplug and the settings again and goes back into
		// service (the UV390 leaves its CPS screen here)
		session = false;
		shown = 0;
		line_count = 0;
#endif
		break;
#if CONFIG_S6_CODEPLUG
	case 1:		// clear the CPS screen (shown at the next C 3)
		line_count = 0;
		break;
	case 2:		// a line of text: x, y, font, alignment, inverse, up to 16 characters
		if (session && line_count < CPS_LINES) {
			cps_line_t *l = &lines[line_count];
			size_t n = 0, max = req_len > 7 ? req_len - 7 : 0;
			while (n < max && n < CPS_LINE_CHARS && req[7 + n] != 0) {
				n++;
			}
			l->x = req[2];
			l->y = req[3];
			l->align = req[5];
			l->inverse = req[6] != 0;
			memset(l->text, 0, sizeof(l->text));
			memcpy(l->text, &req[7], n);
			line_count++;
		}
		break;
	case 3:		// show it
		if (session) {
			shown = (uint8_t)(shown == 255 ? 1 : shown + 1);
		}
		break;
#endif
	case 6:
		switch (req[2]) {
		case 0:		// save settings and reboot
		case 1:		// reboot
			nak();
#if CONFIG_S6_CODEPLUG
			if (s6_wipe_locked()) {
				// Locked after Wipe Radio: acknowledged at once; the session has ended only when the CPS has
				// then been silent for S6_WIPE_END_QUIET_MS (cps_feed), so a last step after this command
				// still gets its answer. Nothing is saved
				wipe_end = wipe_end || programming;
				return;
			}
#endif
			// Only after C 0: otherwise any three bytes "C 6 1" on a link shared with the debug link reboot
			// the radio (bench 2026-10-15)
			if (!programming) {
				stats.reboots_ignored++;
				return;
			}
			programming = false;
			end_session();
			if (req[2] == 0) {
				settings_flush();
			}
			reboot_req = req[2] == 0 ? 1 : 0;	// after this feed: the engine may be re-initialized
			return;
		case 2:		// save the settings and the VFOs (the image shows the live VFO anyway)
#if CONFIG_S6_CODEPLUG
			if (s6_wipe_locked()) {
				break;	// locked after Wipe Radio: acknowledged, nothing done
			}
#endif
			settings_flush();
			break;
#if CONFIG_S6_CODEPLUG
		case 7:		// S6: the CPS's time, UTC seconds, low byte first, as the UV390 takes it (its usb_com.c)
			if (io != NULL && io->clock_set != NULL) {
				io->clock_set((uint32_t)req[3] | ((uint32_t)req[4] << 8) | ((uint32_t)req[5] << 16) | ((uint32_t)req[6] << 24));
			}
			break;
#endif
		default:	// LEDs, AMBE mode, sound buffers, clock, wait: nothing to do here
			break;
		}
		break;
	case 0:		// programming screen
		programming = true;
#if CONFIG_S6_CODEPLUG
		if (!session) {
			shown = 0;
			line_count = 0;
		}
		session = true;		// S6: out of service from here to C 5 or the restart
#endif
		break;
	default:	// 1-4 screen text and backlight, 7 GPS, 254 ping
		break;
	}
	nak();
}

// --- Request assembly ---

// Bytes the request at req[0..req_len) needs: > 0 the total, 0 more header bytes first, -1 ends at the gap
static int needed(void)
{
	if (req_len == 0) {
		return 0;
	}
	switch (req[0]) {
	case 'R':
		return 8;
	case 'W':
	case 'X':
		if (req_len < 2) {
			return 0;
		}
		switch (req[1]) {
		case 1:
			return 5;
		case 3:
			return 2;
		case 2:
		case 4:
		case 7:
			return req_len < 8 ? 0 : 8 + be16(&req[6]);
		default:
			return 2;
		}
	case 'C':
		if (req_len < 2) {
			return 0;
		}
		if (req[1] == 2) {
			// x, y, font, alignment, inverse, then up to 16 characters ending at a NUL
			for (size_t i = 7; i < req_len; i++) {
				if (req[i] == 0) {
					return (int)i + 1;
				}
			}
			return req_len >= 23 ? 23 : -1;
		}
		if (req[1] == 6) {
			if (req_len < 3) {
				return 0;
			}
			return req[2] == 7 ? 7 : 3;
		}
#if CONFIG_S6_CODEPLUG
		// Load a key: taken whole, so its bytes are never read as requests
		if (req[1] == 0x80) {
			return 35;	// id, 32 key bytes
		}
		if (req[1] == 0x87) {
			return 36;	// id, type, 32 key bytes
		}
#endif
		if (req[1] == 'P') {
			return -1;
		}
		return 2;
	default:	// D (our data service host commands: not on this radio yet), anything else
		return -1;
	}
}

static void count_request(void)
{
	stats.requests++;
	stats.last = req[0];
	stats.session = true;
}

static void handle(size_t n)
{
	count_request();
	switch (req[0]) {
	case 'R':
		cmd_read();
		break;
	case 'W':
	case 'X':
		cmd_write();
		break;
	case 'C':
		cmd_control();
		break;
	case 'D': {
		uint8_t r[3] = { 'D', n > 1 ? req[1] : 0, 0 };	// "failed": no data service on this radio yet
		send(r, sizeof(r));
		break;
	}
	default:
		refuse();
		break;
	}
}

// A data write (W/X 2, 4, 7) whose 8-byte header came whole: its length field can be trusted and clipped
static bool data_header_whole(void)
{
	return (req[0] == 'W' || req[0] == 'X') && (req[1] == 2 || req[1] == 4 || req[1] == 7) && req_len >= 8;
}

// A request whose header is cut short at the stall is refused, never handled: the missing header fields would be
// read as zeros, so a cut C 6 would reboot, a cut X 1 would prepare another sector and a cut X 2 would wrap its length
// check. The pending sector is dropped, as on a refused X 1 or X 3
static void cut_short(void)
{
#if CONFIG_S6_CODEPLUG
	// S6: "PSEARCH", the word the CPS sends once to find Baofeng's firmware, gets no answer. Its
	// P, S, E, A are dropped as noise; R, C, H look like the start of a read and are dropped here, without the '-'.
	// No real read begins this way: its second byte is the area, a small number
	if (req_len >= 3 && memcmp(req, "RCH", 3) == 0) {
		stats.junk += req_len;
		return;
	}
#endif
	count_request();
	if (req[0] == 'X') {
		drop_sector();
	}
	refuse();
}

bool cps_request_start(uint8_t b)
{
	return b == 'R' || b == 'W' || b == 'X' || b == 'C' || b == 'D';
}

// A byte no request starts with. A programming cable on the microphone / speaker jack now and then delivers a
// burst of noise bytes (0xFC, 0xFE) between requests; answered '-', it was read as the reply to the next request
static bool junk(uint8_t b)
{
	return !cps_request_start(b);
}

// Take complete requests off the front of the buffer, dropping noise in front of one (counted, never answered). After
// the gap, a request whose length the header doesn't give is whatever came; one whose header gives its length (or
// isn't whole yet) waits for the stall, so a UART that delivers it in pieces doesn't cut it short. At the stall, a
// data write with its whole header is taken with the data that came, and any other request is refused
static void process(bool gap, bool stall)
{
	while (req_len > 0) {
		size_t skip = 0;
		while (skip < req_len && junk(req[skip])) {
			skip++;
		}
		if (skip > 0) {
			stats.junk += skip;
			memmove(req, req + skip, req_len - skip);
			req_len -= skip;
			memset(req + req_len, 0, skip);
			continue;
		}
		int n = needed();
		if (n > CPS_REQUEST_MAX) {
			overflow = true;	// the header asks for more than fits: wait for the gap, then '-'
			return;
		}
		if (n > 0 && req_len >= (size_t)n) {
			handle((size_t)n);
			memmove(req, req + n, req_len - (size_t)n);
			req_len -= (size_t)n;
			memset(req + req_len, 0, (size_t)n);	// clear behind, as a radio on the aftermarket firmware does
		} else if (n < 0 ? gap : stall) {
			if (n < 0 || data_header_whole()) {
				handle(req_len);	// gap-terminated, or a data write whose data stopped short: whatever came
			} else {
				cut_short();
			}
			memset(req, 0, req_len);
			req_len = 0;
		} else {
			return;
		}
	}
}

void cps_init(const cps_io_t *p)
{
	io = p;
	req_len = 0;
	overflow = false;
	drop_sector();
	image_written = false;
	reboot_req = -1;
	programming = false;
#if CONFIG_S6_CODEPLUG
	wipe_end = wipe_due = false;
	session = false;
	shown = 0;
	line_count = 0;
#endif
	memset(&stats, 0, sizeof(stats));
	memset(req, 0, sizeof(req));
}

// A reboot asked for by C 6 0 / 1, once the bytes at hand are handled (the reboot may re-initialize the engine)
static void reboot_now(void)
{
	if (reboot_req >= 0) {
		bool save = reboot_req == 1;
		reboot_req = -1;
		req_len = 0;
		if (io != NULL && io->reboot != NULL) {
			io->reboot(save);
		}
	}
}

void cps_feed(const uint8_t *buf, size_t len, uint32_t now_ms)
{
	bool gap = (now_ms - last_rx_ms) >= CPS_GAP_MS;
	bool stall = (now_ms - last_rx_ms) >= CPS_STALL_MS;

#if CONFIG_S6_CODEPLUG
	if (wipe_due) {
		return;		// the session on a wiped radio has ended: nothing more is taken or answered
	}
#endif

	// After a quiet gap, what waited is a whole request (or an overlong one, answered '-')
	if (gap && overflow) {
		overflow = false;
		req_len = 0;
		memset(req, 0, sizeof(req));
		stats.overflows++;
		refuse();
	} else if (gap && req_len > 0) {
		process(true, stall);
	}
	if (len == 0) {
#if CONFIG_S6_CODEPLUG
		if (wipe_end && req_len == 0 && (now_ms - last_rx_ms) >= S6_WIPE_END_QUIET_MS) {
			wipe_end = false;
			wipe_due = true;
			drop_sector();
			return;
		}
#endif
		// Tick: a long quiet ends the session
		if (stats.session && (now_ms - last_rx_ms) > CPS_SESSION_MS) {
#if CONFIG_S6_CODEPLUG
			if (session) {
				// S6: a session the CPS gave up (C 0 or a written block, then quiet) is not ended by time: the
				// block that waited is dropped, the codeplug is not read again and the radio stays out of
				// service until C 5 or a restart (the UV390 has no time-out either)
				drop_sector();
				stats.session = false;
			} else
#endif
			end_session();
		}
		reboot_now();
		return;
	}
	if ((now_ms - last_rx_ms) > CPS_SESSION_MS
#if CONFIG_S6_CODEPLUG
	    && !session		// S6: an open session has no time-out: its restart command is taken however late it comes
#endif
	    ) {
		programming = false;
	}
	last_rx_ms = now_ms;
	if (overflow) {
		return;			// discard until the gap
	}
	if (req_len + len > CPS_REQUEST_MAX) {
		overflow = true;
		return;
	}
	memcpy(req + req_len, buf, len);
	req_len += len;
	process(false, false);
	reboot_now();
}

#if CONFIG_S6_CODEPLUG
bool cps_wipe_end_due(void)
{
	return wipe_due;
}

bool cps_session_open(void)
{
	return session;
}

uint8_t cps_screen(cps_line_t out[CPS_LINES], uint8_t *count)
{
	uint8_t n = shown;

	if (out != NULL && count != NULL) {
		uint8_t c = line_count;
		*count = c > CPS_LINES ? CPS_LINES : c;
		memcpy(out, lines, sizeof(lines));
		for (int i = 0; i < CPS_LINES; i++) {
			out[i].text[CPS_LINE_CHARS] = 0;
		}
	}
	return session ? n : 0;
}
#endif

void cps_get_stats(cps_stats_t *s)
{
	*s = stats;
}

bool cps_mid_request(void)
{
	return req_len > 0 || overflow;
}
