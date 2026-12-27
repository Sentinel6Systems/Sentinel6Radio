// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// SPDR: the position packet's content (spdr_gps.h)

#include <string.h>
#include "spdr/spdr_gps.h"
#include "dmr/call/dmr_lc.h"	// the data header CRC
#include "dmr/dmrData.h"	// the packet CRC-32 (ETSI TS 102 361-1 B.3.9)

void spdr_gps_build(const spdr_key_t *k, uint64_t c0, uint64_t v0, const uint8_t pos[SPDR_GPS_POS_BYTES],
		    uint8_t out[SPDR_GPS_BYTES])
{
	uint8_t x[16], mac[16];

	spdr_gps_x(k, c0, x);
	spdr_gps_mac(k, c0, pos, mac);
	for (int i = 0; i < 8; i++)
		out[i] = (uint8_t)(v0 >> (56 - 8 * i));
	for (int i = 0; i < SPDR_GPS_POS_BYTES; i++)
		out[8 + i] = pos[i] ^ x[i];
	for (int i = 0; i < SPDR_GPS_MAC_BYTES; i++)
		out[8 + SPDR_GPS_POS_BYTES + i] = mac[i] ^ x[SPDR_GPS_POS_BYTES + i];
	dmrAesWipe(x, sizeof(x));
	dmrAesWipe(mac, sizeof(mac));
}

bool spdr_gps_open(const spdr_key_t *k, const uint8_t in[SPDR_GPS_BYTES], uint64_t *c0, uint64_t *v0,
		   uint8_t pos[SPDR_GPS_POS_BYTES])
{
	uint8_t x[16], mac[16], p[SPDR_GPS_POS_BYTES];
	uint64_t v = 0, c;
	uint8_t diff = 0;

	for (int i = 0; i < 8; i++)
		v = (v << 8) | in[i];
	c = spdr_p_inv(k, v);
	spdr_gps_x(k, c, x);
	for (int i = 0; i < SPDR_GPS_POS_BYTES; i++)
		p[i] = in[8 + i] ^ x[i];
	spdr_gps_mac(k, c, p, mac);
	// Every byte is compared whatever the earlier ones gave: the time taken says nothing about where it failed
	for (int i = 0; i < SPDR_GPS_MAC_BYTES; i++)
		diff |= (uint8_t)(in[8 + SPDR_GPS_POS_BYTES + i] ^ x[SPDR_GPS_POS_BYTES + i] ^ mac[i]);
	if (diff == 0) {
		*c0 = c;
		*v0 = v;
		memcpy(pos, p, SPDR_GPS_POS_BYTES);
	}
	dmrAesWipe(x, sizeof(x));
	dmrAesWipe(mac, sizeof(mac));
	dmrAesWipe(p, sizeof(p));
	return diff == 0;
}

#define POS_SPAN_E7	1800000000LL	// 180 degrees: one unit of both fields is 180 / 2^24 degrees

// e7 degrees to a field of bits bits, rounded half away from zero, clamped
static int32_t pos_to_field(int32_t e7, int bits)
{
	int64_t num = (int64_t)e7 * ((int64_t)1 << 24);
	int64_t v = num >= 0 ? (num + POS_SPAN_E7 / 2) / POS_SPAN_E7 : -((-num + POS_SPAN_E7 / 2) / POS_SPAN_E7);
	int64_t max = ((int64_t)1 << (bits - 1)) - 1;

	if (v > max)
		v = max;
	if (v < -max - 1)
		v = -max - 1;
	return (int32_t)v;
}

static int32_t pos_from_field(uint32_t raw, int bits)
{
	int64_t v = (int64_t)(raw & (((uint32_t)1 << bits) - 1u));
	int64_t num;

	if (v & ((int64_t)1 << (bits - 1)))
		v -= (int64_t)1 << bits;
	num = v * POS_SPAN_E7;
	return (int32_t)(num / ((int64_t)1 << 24));	// cut toward zero, as the UV390 1.5.0 shows it
}

void spdr_pos_encode(const spdr_pos_t *p, uint8_t out[SPDR_GPS_POS_BYTES])
{
	uint64_t v;

	memset(out, 0, SPDR_GPS_POS_BYTES);
	if (!p->fix || p->age >= SPDR_POS_AGE_TOO_OLD)
		return;
	v = ((uint64_t)((uint32_t)pos_to_field(p->lat_e7, 24) & 0xFFFFFFu) << 32) |
	    ((uint64_t)((uint32_t)pos_to_field(p->lon_e7, 25) & 0x1FFFFFFu) << 7) | 0x40u |
	    ((uint64_t)(p->accuracy & 7u) << 3) | (p->age & 7u);
	for (int i = 0; i < SPDR_GPS_POS_BYTES; i++)
		out[i] = (uint8_t)(v >> (48 - 8 * i));
}

spdr_pos_result_t spdr_pos_decode(const uint8_t in[SPDR_GPS_POS_BYTES], spdr_pos_t *p)
{
	uint64_t v = 0;

	for (int i = 0; i < SPDR_GPS_POS_BYTES; i++)
		v = (v << 8) | in[i];
	memset(p, 0, sizeof(*p));
	if (!(v & 0x40u))
		return v == 0 ? SPDR_POS_NO_FIX : SPDR_POS_REFUSED;	// no fix is all zero, nothing else
	if ((v & 7u) >= SPDR_POS_AGE_TOO_OLD)
		return SPDR_POS_REFUSED;
	p->fix = true;
	p->lat_e7 = pos_from_field((uint32_t)(v >> 32), 24);
	p->lon_e7 = pos_from_field((uint32_t)(v >> 7), 25);
	p->accuracy = (uint8_t)((v >> 3) & 7u);
	p->age = (uint8_t)(v & 7u);
	return SPDR_POS_FIX;
}

uint8_t spdr_pos_age_code(uint32_t age_s)
{
	static const uint16_t below[] = { 5, 15, 30, 60, 120, 300 };

	for (uint8_t i = 0; i < sizeof(below) / sizeof(below[0]); i++)
		if (age_s < below[i])
			return i;
	return SPDR_POS_AGE_TOO_OLD;
}

uint8_t spdr_pos_accuracy_code(uint32_t meters)
{
	uint32_t limit = 2;

	if (meters == 0)
		return SPDR_POS_ACC_UNKNOWN;
	for (uint8_t code = 0; code < 5; code++, limit *= 10)
		if (meters < limit)
			return code;
	return meters <= limit ? 5 : 6;	// up to 200 km, more
}

void spdr_gps_tx(spdr_gps_tx_t *tx, const spdr_key_t *k, uint64_t c0, uint64_t v0,
		 const uint8_t pos[SPDR_GPS_POS_BYTES], uint8_t out[SPDR_GPS_BYTES])
{
	if (!tx->have || tx->c0 != c0) {
		spdr_gps_build(k, c0, v0, pos, tx->content);
		tx->c0 = c0;
		tx->have = true;
	}
	memcpy(out, tx->content, SPDR_GPS_BYTES);
}

void spdr_gps_tx_wipe(spdr_gps_tx_t *tx)
{
	dmrAesWipe(tx, sizeof(*tx));
}

void spdr_gps_header(const uint8_t lc[SPDR_LC_BYTES], uint8_t out[SPDR_GPS_HEADER_BYTES])
{
	out[0] = 0x82;		// group form, no response asked, DPF 0010 (unconfirmed)
	out[1] = 0x90;		// SAP 1001 (proprietary), no padding
	memcpy(&out[2], &lc[3], 6);
	out[8] = 0x82;		// full message, 2 blocks to follow
	out[9] = 0x00;
	dmr_crc16_append(out, DMR_CRC_MASK_DATA_HEADER);
}

static void put_crc32(const uint8_t content[SPDR_GPS_BYTES], uint8_t out[4])
{
	uint32_t crc = dmrDataCRC32(content, SPDR_GPS_BYTES);

	for (int i = 0; i < 4; i++)
		out[i] = (uint8_t)(crc >> (8 * i));
}

void spdr_gps_blocks(const uint8_t content[SPDR_GPS_BYTES], uint8_t out[2 * SPDR_GPS_BLOCK_BYTES])
{
	memcpy(out, content, SPDR_GPS_BYTES);
	put_crc32(content, &out[SPDR_GPS_BYTES]);
}

bool spdr_gps_unblock(const uint8_t in[2 * SPDR_GPS_BLOCK_BYTES], uint8_t content[SPDR_GPS_BYTES])
{
	uint8_t crc[4];

	put_crc32(in, crc);
	if (memcmp(crc, &in[SPDR_GPS_BYTES], 4) != 0)
		return false;
	memcpy(content, in, SPDR_GPS_BYTES);
	return true;
}

// --- The packet on the air ---

uint8_t spdr_pos_accuracy_hdop(bool has_hdop, uint16_t hdop100)
{
	uint32_t cm = (uint32_t)hdop100 * 5u, limit = 200;	// HDOP x 5 m, in cm; 2 m

	if (!has_hdop)
		return SPDR_POS_ACC_UNKNOWN;
	for (uint8_t code = 0; code < 5; code++, limit *= 10)
		if (cm < limit)
			return code;
	return cm <= limit ? 5 : 6;
}

void spdr_pos_latch(const spdr_pos_own_t *o, uint32_t now_ms, uint8_t pos[SPDR_GPS_POS_BYTES])
{
	spdr_pos_t p = { 0 };

	if (o != NULL && o->have) {
		p.fix = true;
		p.lat_e7 = o->lat_e7;
		p.lon_e7 = o->lon_e7;
		p.accuracy = spdr_pos_accuracy_hdop(o->has_hdop, o->hdop100);
		p.age = spdr_pos_age_code((uint32_t)(now_ms - o->ms) / 1000u);
	}
	spdr_pos_encode(&p, pos);
	dmrAesWipe(&p, sizeof(p));
}

void spdr_gps_packet(const spdr_key_t *k, const spdr_over_t *o, const uint8_t pos[SPDR_GPS_POS_BYTES],
		     uint8_t out[SPDR_GPS_PACKET_BYTES])
{
	uint8_t content[SPDR_GPS_BYTES];

	spdr_gps_header(o->lc, out);
	spdr_gps_build(k, o->c0, o->v0, pos, content);
	spdr_gps_blocks(content, &out[SPDR_GPS_HEADER_BYTES]);
	dmrAesWipe(content, sizeof(content));
}

static bool header_form(const uint8_t h[SPDR_GPS_HEADER_BYTES])
{
	uint16_t crc = (uint16_t)(dmr_crc_ccitt(h, 10) ^ DMR_CRC_MASK_DATA_HEADER);

	return h[0] == 0x82 && h[1] == 0x90 && h[8] == 0x82 && h[9] == 0x00 && h[10] == (uint8_t)(crc >> 8) && h[11] == (uint8_t)crc;
}

void spdr_gps_asm_wipe(spdr_gps_asm_t *a)
{
	dmrAesWipe(a, sizeof(*a));
}

bool spdr_gps_asm_feed(spdr_gps_asm_t *a, bool header, const uint8_t in[12], uint32_t now_ms,
		       uint8_t out[SPDR_GPS_PACKET_BYTES])
{
	if (header) {
		spdr_gps_asm_wipe(a);
		if (header_form(in)) {
			memcpy(a->buf, in, 12);
			a->n = 12;
			a->last_ms = now_ms;
		}
		return false;
	}
	if (a->n == 0 || (uint32_t)(now_ms - a->last_ms) > SPDR_GPS_GAP_MS) {
		spdr_gps_asm_wipe(a);
		return false;
	}
	memcpy(&a->buf[a->n], in, 12);
	a->n = (uint8_t)(a->n + 12);
	a->last_ms = now_ms;
	if (a->n < SPDR_GPS_PACKET_BYTES)
		return false;
	memcpy(out, a->buf, SPDR_GPS_PACKET_BYTES);
	spdr_gps_asm_wipe(a);
	return true;
}

spdr_pos_result_t spdr_gps_packet_open(const spdr_key_t *k, const uint8_t pkt[SPDR_GPS_PACKET_BYTES], uint64_t *v0,
				       uint32_t *dst, uint32_t *src, spdr_pos_t *pos)
{
	uint8_t content[SPDR_GPS_BYTES], p7[SPDR_GPS_POS_BYTES], e[16], lc[SPDR_LC_BYTES] = { SPDR_LC_FLCO, SPDR_FID, SPDR_LC_SVC };
	spdr_pos_result_t r = SPDR_POS_REFUSED;
	uint64_t c0 = 0;

	*v0 = 0;
	*dst = *src = 0;
	memset(pos, 0, sizeof(*pos));
	if (k == NULL || !header_form(pkt) || !spdr_gps_unblock(&pkt[SPDR_GPS_HEADER_BYTES], content))
		return SPDR_POS_REFUSED;
	if (spdr_gps_open(k, content, &c0, v0, p7))
		r = spdr_pos_decode(p7, pos);
	if (r != SPDR_POS_REFUSED) {
		// The IDs as in the LC: under the call's E
		spdr_e(k, c0, e);
		memcpy(&lc[3], &pkt[2], 6);
		spdr_lc_open(e, lc, dst, src);
	} else {
		*v0 = 0;
		memset(pos, 0, sizeof(*pos));
	}
	c0 = 0;
	dmrAesWipe(e, sizeof(e));
	dmrAesWipe(content, sizeof(content));
	dmrAesWipe(p7, sizeof(p7));
	return r;
}
