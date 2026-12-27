// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR: the position packet's content. Pure logic: no radio parts. A position that
 * passes the key check and the MAC is shown: no freshness rule, nothing read out of c0.
 *
 * The 20 content bytes: V0 of the call (8, in the clear, as in the PI header), then (position 7 | MAC 5) XOR X bytes
 * 0-11. X = AES-256(key, 4 | c0 | 0...). MAC = the first 5 bytes of AES-256(key, 5 | c0 | position).
 *
 * At most one packet per call: X is made once per c0, so a second position under the same c0 would give away the
 * XOR of the two. A resend is byte for byte the first one.
 */
#ifndef S6_SPDR_GPS_H
#define S6_SPDR_GPS_H

#include "spdr/spdr_core.h"

#define SPDR_GPS_BYTES		20
#define SPDR_GPS_POS_BYTES	7
#define SPDR_GPS_MAC_BYTES	5

void spdr_gps_build(const spdr_key_t *k, uint64_t c0, uint64_t v0, const uint8_t pos[SPDR_GPS_POS_BYTES],
		    uint8_t out[SPDR_GPS_BYTES]);
// The content of a received packet. False: the MAC does not fit (a wrong key, a damaged or changed packet): nothing
// is given out. True: *c0, *v0 and the plain position
bool spdr_gps_open(const spdr_key_t *k, const uint8_t in[SPDR_GPS_BYTES], uint64_t *c0, uint64_t *v0,
		   uint8_t pos[SPDR_GPS_POS_BYTES]);

// --- The 7 position bytes (9.2): latitude 24 bits | longitude 25 bits | fix 1 | accuracy 3 | age 3, byte 0 first ---
// Latitude and longitude are two's complement, one unit = 180 / 2^24 degrees for both, rounded half away from zero
// and clamped. Latitude comes first here; the standard DMR GPS Info has longitude first
#define SPDR_POS_ACC_UNKNOWN	7	// the accuracy codes are the GPS Info error codes: 0 under 2 m ... 6 more, 7 unknown
#define SPDR_POS_AGE_TOO_OLD	6	// 6 and 7 are never sent and are refused: a fix of 5 minutes or more is "no fix"

typedef struct {
	bool fix;
	int32_t lat_e7, lon_e7;	// degrees in units of 1e-7
	uint8_t accuracy;	// 0-7
	uint8_t age;		// 0-5: under 5 s, 15 s, 30 s, 1 min, 2 min, 5 min
} spdr_pos_t;

typedef enum {
	SPDR_POS_REFUSED = 0,	// a form no sender makes: shown nowhere
	SPDR_POS_NO_FIX,
	SPDR_POS_FIX,
} spdr_pos_result_t;

// No fix, or an age past 5: 7 zero bytes
void spdr_pos_encode(const spdr_pos_t *p, uint8_t out[SPDR_GPS_POS_BYTES]);
spdr_pos_result_t spdr_pos_decode(const uint8_t in[SPDR_GPS_POS_BYTES], spdr_pos_t *p);
// The age code for a fix this many seconds old when the packet is built; SPDR_POS_AGE_TOO_OLD from 5 minutes on
uint8_t spdr_pos_age_code(uint32_t age_s);
// The accuracy code for an error in meters (0 = unknown)
uint8_t spdr_pos_accuracy_code(uint32_t meters);

// The sender's side of "one packet per call"
typedef struct {
	bool have;
	uint64_t c0;
	uint8_t content[SPDR_GPS_BYTES];
} spdr_gps_tx_t;
// The packet for the call with this c0. The first request for a c0 makes it from pos; every later one for the same
// c0 gives the same bytes again, whatever pos is by then
void spdr_gps_tx(spdr_gps_tx_t *tx, const spdr_key_t *k, uint64_t c0, uint64_t v0,
		 const uint8_t pos[SPDR_GPS_POS_BYTES], uint8_t out[SPDR_GPS_BYTES]);
void spdr_gps_tx_wipe(spdr_gps_tx_t *tx);

// --- The packet's three bursts (9.1) ---
#define SPDR_GPS_HEADER_BYTES	12
#define SPDR_GPS_BLOCK_BYTES	12
// The unconfirmed data header, its CRC included: the encrypted IDs are the call's (LC bytes 3-8)
void spdr_gps_header(const uint8_t lc[SPDR_LC_BYTES], uint8_t out[SPDR_GPS_HEADER_BYTES]);
// The two rate-1/2 blocks: the 20 content bytes and their CRC-32
void spdr_gps_blocks(const uint8_t content[SPDR_GPS_BYTES], uint8_t out[2 * SPDR_GPS_BLOCK_BYTES]);
// The content of two received blocks. False: the CRC-32 is wrong
bool spdr_gps_unblock(const uint8_t in[2 * SPDR_GPS_BLOCK_BYTES], uint8_t content[SPDR_GPS_BYTES]);

// --- The packet on the air, as the UV390 1.5.0 sends and takes it (its crypto/spdr_pos.c) ---

#define SPDR_GPS_PACKET_BYTES	36	// data header 12 | block 12 | block 12: three bursts
#define SPDR_GPS_BURSTS		3
#define SPDR_GPS_GAP_MS		90u	// the bursts come 60 ms apart; one further apart starts over

// The radio's own fix, kept for the next over. Fed with every fix; cleared when the GPS is switched off
typedef struct {
	bool have;		// a fix was fed since the GPS was switched on
	int32_t lat_e7, lon_e7;
	bool has_hdop;
	uint16_t hdop100;	// HDOP x 100
	uint32_t ms;		// the running time of that fix
} spdr_pos_own_t;
// The accuracy code from the HDOP: HDOP x 5 m; no HDOP: unknown (7)
uint8_t spdr_pos_accuracy_hdop(bool has_hdop, uint16_t hdop100);
// The 7 position bytes for an over that starts now: no fix fed, or a fix of 5 minutes or more: "no fix" (all zero)
void spdr_pos_latch(const spdr_pos_own_t *o, uint32_t now_ms, uint8_t pos[SPDR_GPS_POS_BYTES]);
// The over's packet: the header with the over's encrypted IDs, the content under its c0
void spdr_gps_packet(const spdr_key_t *k, const spdr_over_t *o, const uint8_t pos[SPDR_GPS_POS_BYTES],
		     uint8_t out[SPDR_GPS_PACKET_BYTES]);

// Gathers the three bursts. A data header of the position's form starts a packet; each block must follow the burst
// before within SPDR_GPS_GAP_MS. Anything out of order drops what was held
typedef struct {
	uint8_t n;		// bytes held: 0, 12, 24
	uint8_t buf[SPDR_GPS_PACKET_BYTES];
	uint32_t last_ms;
} spdr_gps_asm_t;
// header: a data header burst, else a rate-1/2 data burst. True: out holds a whole packet
bool spdr_gps_asm_feed(spdr_gps_asm_t *a, bool header, const uint8_t in[12], uint32_t now_ms,
		       uint8_t out[SPDR_GPS_PACKET_BYTES]);
void spdr_gps_asm_wipe(spdr_gps_asm_t *a);
// A whole packet with the channel's key: the header's form, the CRC-32, the MAC and the position's form. Refused:
// nothing is given out. Else the call's public start value, the IDs and (a fix) the position. The destination is
// for the caller to match
spdr_pos_result_t spdr_gps_packet_open(const spdr_key_t *k, const uint8_t pkt[SPDR_GPS_PACKET_BYTES], uint64_t *v0,
				       uint32_t *dst, uint32_t *src, spdr_pos_t *pos);

#endif
