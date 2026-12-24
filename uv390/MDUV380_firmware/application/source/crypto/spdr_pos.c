/*
 * Sentinel6 1.3.63: the SPDR position packet on the air. See include/crypto/spdr_pos.h and the SPDR protocol, section 9.
 */
#if defined(ENABLE_SPDR)

#include <string.h>
#include "crypto/spdr_pos.h"
#include "crypto/dmr_aes.h"

// The checks of the host test must fail with these, never on the radio
#if defined(S6_SPDR_POS_NEG_NO_MAC) || defined(S6_SPDR_POS_NEG_NO_GAP) || defined(S6_SPDR_POS_NEG_NO_AGE)
#if defined(__arm__)
#error S6_SPDR_POS_NEG_* is for the host test only
#endif
#endif

static void wipe(void *p, size_t n)
{
	volatile uint8_t *v = (volatile uint8_t *)p;
	while (n--)
	{
		*v++ = 0;
	}
}

static int32_t degE7(double deg)
{
	double v = deg * 10000000.0;
	if (v > 1800000000.0)
	{
		v = 1800000000.0;
	}
	if (v < -1800000000.0)
	{
		v = -1800000000.0;
	}
	return (int32_t)((v < 0.0) ? (v - 0.5) : (v + 0.5));
}

void spdr_pos_own_feed(spdrPosOwn_t *o, uint32_t now, double latDeg, double lonDeg, bool hasHdop, uint16_t hdop100)
{
	o->latE7 = degE7(latDeg);
	o->lonE7 = degE7(lonDeg);
	o->hasHdop = hasHdop;
	o->hdop100 = hdop100;
	o->ms = now;
	o->have = true;
}

void spdr_pos_own_clear(spdrPosOwn_t *o)
{
	wipe(o, sizeof(*o));
}

uint8_t spdr_pos_accuracy(bool hasHdop, uint16_t hdop100)
{
	static const uint32_t limitCm[6] = { 200U, 2000U, 20000U, 200000U, 2000000U, 20000000U }; // 2 m ... 200 km
	if (hasHdop == false)
	{
		return 7U;
	}
	uint32_t errCm = (uint32_t)hdop100 * SPDR_POS_UERE_M; // HDOP x 5 m, in cm
	for (uint8_t i = 0; i < 5U; i++)
	{
		if (errCm < limitCm[i])
		{
			return i;
		}
	}
	return (errCm <= limitCm[5]) ? 5U : 6U;
}

uint8_t spdr_pos_age(uint32_t ageMs)
{
	static const uint32_t limitMs[6] = { 5000U, 15000U, 30000U, 60000U, 120000U, 300000U };
	for (uint8_t i = 0; i < 6U; i++)
	{
		if (ageMs < limitMs[i])
		{
			return i;
		}
	}
#if defined(S6_SPDR_POS_NEG_NO_AGE)
	return 5U; // negative control: an old fix sent as a fresh one
#else
	return 6U;
#endif
}

void spdr_pos_latch(const spdrPosOwn_t *o, uint32_t now, uint8_t pos7[7])
{
	if ((o == NULL) || (o->have == false))
	{
		memset(pos7, 0, 7);
		return;
	}
	// spdr_position_encode sends age 6 (older than 5 min) as "no fix"
	spdr_position_encode(o->latE7, o->lonE7, spdr_pos_accuracy(o->hasHdop, o->hdop100), spdr_pos_age((uint32_t)(now - o->ms)), pos7);
}

void spdr_pos_packet(const uint8_t key[32], const spdrCall_t *call, const uint8_t pos7[7], uint8_t out[SPDR_POS_PACKET_BYTES])
{
	uint8_t content[20];

	spdr_data_header(call->lc9, &out[0]);
	spdr_position_content(key, call->c0, call->v0, pos7, content);
	spdr_position_blocks(content, &out[12]);
	wipe(content, sizeof(content));
}

void spdr_pos_asm_wipe(spdrPosAsm_t *a)
{
	wipe(a, sizeof(*a));
}

// The data header of the position form (9.1): 82 90 | dst | src | 82 00 | CRC (the chip checked the CRC)
static bool headerForm(const uint8_t h[12])
{
	return ((h[0] == 0x82U) && (h[1] == 0x90U) && (h[8] == 0x82U) && (h[9] == 0x00U) &&
			(spdr_crc_ccitt(h, 10, 0xCCCCU) == (uint16_t)(((uint16_t)h[10] << 8) | h[11])));
}

bool spdr_pos_asm_feed(spdrPosAsm_t *a, int dt, const uint8_t in12[SPDR_POS_BURST_BYTES], uint32_t now,
		uint8_t out[SPDR_POS_PACKET_BYTES])
{
	if (dt == SPDR_POS_DT_HEADER)
	{
		spdr_pos_asm_wipe(a);
		if (headerForm(in12))
		{
			memcpy(a->buf, in12, 12);
			a->n = 12U;
			a->lastMs = now;
		}
		return false;
	}
	if ((dt != SPDR_POS_DT_RATE12) || (a->n == 0U)
#if !defined(S6_SPDR_POS_NEG_NO_GAP)
			|| ((uint32_t)(now - a->lastMs) > SPDR_POS_GAP_MS)
#endif
			)
	{
		spdr_pos_asm_wipe(a);
		return false;
	}
	memcpy(&a->buf[a->n], in12, 12);
	a->n = (uint8_t)(a->n + 12U);
	a->lastMs = now;
	if (a->n < SPDR_POS_PACKET_BYTES)
	{
		return false;
	}
	memcpy(out, a->buf, SPDR_POS_PACKET_BYTES);
	spdr_pos_asm_wipe(a);
	return true;
}

static uint32_t get24(const uint8_t *p)
{
	return (((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2]);
}

void spdr_pos_decode(const uint8_t pos7[7], int32_t *latE7, int32_t *lonE7)
{
	uint64_t v = 0;
	for (int i = 0; i < 7; i++)
	{
		v = (v << 8) | pos7[i];
	}
	int32_t lat = (int32_t)((v >> 32) & 0xFFFFFFU);
	int32_t lon = (int32_t)((v >> 7) & 0x1FFFFFFU);
	if (lat & 0x800000)
	{
		lat -= 0x1000000;
	}
	if (lon & 0x1000000)
	{
		lon -= 0x2000000;
	}
	// one unit = 180 / 2^24 degree = 1800000000 / 2^24 in 1e-7 degree
	*latE7 = (int32_t)(((int64_t)lat * 1800000000LL) / 16777216LL);
	*lonE7 = (int32_t)(((int64_t)lon * 1800000000LL) / 16777216LL);
}

spdrPosOpen_t spdr_pos_open(const uint8_t *key, const uint8_t pkt[SPDR_POS_PACKET_BYTES], uint32_t *dst, uint32_t *src,
		int32_t *latE7, int32_t *lonE7)
{
	uint8_t c0[8], e[16], x[16], mac[16], pos7[7];
	spdrPosOpen_t result = SPDR_POS_OPEN_BAD;
	uint8_t diff = 0;

	if ((key == NULL) || (headerForm(&pkt[0]) == false) || (spdr_position_blocks_ok(&pkt[12]) == false))
	{
		return SPDR_POS_OPEN_BAD;
	}
	spdr_p_inverse(key, &pkt[12], c0);          // block 1 bytes 0-7: V0 in clear
	spdr_lc_block(key, c0, e);
	*dst = get24(&pkt[2]) ^ get24(&e[0]);       // as the LC: dst XOR E0-E2, src XOR E3-E5
	*src = get24(&pkt[5]) ^ get24(&e[3]);

	memset(x, 0, sizeof(x));
	x[0] = SPDR_DOMAIN_GPS_X;
	memcpy(&x[1], c0, 8);
	aes256_ecb_encrypt(key, x);
	for (int i = 0; i < 7; i++)
	{
		pos7[i] = pkt[12 + 8 + i] ^ x[i];
	}
	memset(mac, 0, sizeof(mac));
	mac[0] = SPDR_DOMAIN_GPS_MAC;
	memcpy(&mac[1], c0, 8);
	memcpy(&mac[9], pos7, 7);
	aes256_ecb_encrypt(key, mac);
	for (int i = 0; i < 5; i++)
	{
		diff |= (uint8_t)(mac[i] ^ pkt[12 + 15 + i] ^ x[7 + i]); // every byte looked at (no early end)
	}
#if defined(S6_SPDR_POS_NEG_NO_MAC)
	diff = 0; // negative control: the MAC not checked
#endif
	if (diff == 0U)
	{
		switch (spdr_position_check(pos7))
		{
			case 1:
				spdr_pos_decode(pos7, latE7, lonE7);
				result = SPDR_POS_OPEN_FIX;
				break;
			case 0:
				result = SPDR_POS_OPEN_NO_FIX;
				break;
			default:
				break;
		}
	}
	if (result == SPDR_POS_OPEN_BAD)
	{
		*dst = 0U;
		*src = 0U;
	}
	wipe(c0, sizeof(c0));
	wipe(e, sizeof(e));
	wipe(x, sizeof(x));
	wipe(mac, sizeof(mac));
	wipe(pos7, sizeof(pos7));
	return result;
}

#endif /* ENABLE_SPDR */
