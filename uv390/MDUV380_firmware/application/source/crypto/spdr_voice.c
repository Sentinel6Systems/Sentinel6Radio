/*
 * Sentinel6 SPDR stage 3, point 5: the places of a voice frame and the frame on the air. See crypto/spdr_voice.h.
 */
#if defined(ENABLE_SPDR)

#include <string.h>
#include "crypto/spdr_voice.h"
#include "ambeFec.h" /* RadioFoundry, MIT: source/radiofoundry */

static inline uint8_t bitOf(const uint8_t *c2, unsigned n)
{
	return (uint8_t)((c2[n >> 3] >> (7U - (n & 7U))) & 1U);
}

static inline void setBit(uint8_t *c2, unsigned n, uint8_t v)
{
	if (v & 1U)
	{
		c2[n >> 3] |= (uint8_t)(0x80U >> (n & 7U));
	}
	else
	{
		c2[n >> 3] &= (uint8_t)~(0x80U >> (n & 7U));
	}
}

// Protocol 4.3: the Codec 2 bit in each of places 0-44 at 2400.
static const uint8_t MAP_2400[45] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9,                 // 0-9   v1, v2, WoE
	10, 14,                                       // 10-11 L1.1, L2.1
	18, 22, 26, 30, 34, 38, 41, 44,               // 12-19 L3.1 ... L10.1
	11, 15, 19, 23,                               // 20-23 L1.2 ... L4.2
	27, 31, 35, 39, 42, 45,                       // 24-29 L5.2 ... L10.2
	12, 16, 20, 24, 28, 32, 36, 40, 43,           // 30-38 L1.3 ... L9.3
	13, 17, 21, 25, 29, 33                        // 39-44 L1.4 ... L6.4
};

// Protocol 4.5: 1600, places 0-31 of F1 and of F2.
static const uint8_t MAP_1600_F1[32] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13,
	28, 32, 36, 40, 44, 48, 52, 56, 59, 62,
	30, 34, 38, 42, 46, 50, 54, 58
};
static const uint8_t MAP_1600_F2[32] = {
	14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27,
	29, 33, 37, 41, 45, 49, 53, 57, 60, 63,
	61, 31, 35, 39, 43, 47, 51, 55
};

// Protocol 4.6: 1200, places 0-23 of F1 and of F2 (0xFF = the fixed 0 of F2 place 23).
static const uint8_t MAP_1200_F1[24] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
	24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35
};
static const uint8_t MAP_1200_F2[24] = {
	12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23,
	36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 0xFF
};

void spdr_places_2400(const uint8_t c2[SPDR_C2_BYTES_2400], uint8_t p[SPDR_PLACES])
{
	memset(p, 0, SPDR_PLACES);
	for (unsigned i = 0; i < 45U; i++)
	{
		p[i] = bitOf(c2, MAP_2400[i]);
	}
}

void spdr_places_pair(uint8_t rate, const uint8_t *c2, uint8_t f1[SPDR_PLACES], uint8_t f2[SPDR_PLACES])
{
	memset(f1, 0, SPDR_PLACES);
	memset(f2, 0, SPDR_PLACES);
	if (rate == SPDR_RATE_1600)
	{
		for (unsigned i = 0; i < 32U; i++)
		{
			f1[i] = bitOf(c2, MAP_1600_F1[i]);
			f2[i] = bitOf(c2, MAP_1600_F2[i]);
		}
		uint8_t par1 = 0, par2 = 0;
		for (unsigned i = 0; i < 12U; i++)
		{
			f1[32U + i] = f2[i]; // copy of the other frame's places 0-11
			f2[32U + i] = f1[i];
			par1 ^= f1[32U + i];
			par2 ^= f2[32U + i];
		}
		f1[44] = par1; // even parity over places 32-43 of this frame
		f2[44] = par2;
	}
	else
	{
		for (unsigned i = 0; i < 24U; i++)
		{
			f1[i] = bitOf(c2, MAP_1200_F1[i]);
			f2[i] = (MAP_1200_F2[i] == 0xFFU) ? 0U : bitOf(c2, MAP_1200_F2[i]);
		}
		for (unsigned i = 0; i < 12U; i++)
		{
			f1[24U + i] = f2[i];
			f2[24U + i] = f1[i];
		}
		for (unsigned i = 0; i < 9U; i++)
		{
			f1[36U + i] = bitOf(c2, 20U + i); // copy of Q1 (b20-b28)
			f2[36U + i] = bitOf(c2, 20U + i);
		}
	}
}

void spdr_unplaces_2400(const uint8_t p[SPDR_PLACES], uint8_t c2[SPDR_C2_BYTES_2400])
{
	memset(c2, 0, SPDR_C2_BYTES_2400); // L7.4 (b37) and the spare bits b46-b47 stay 0 (R26)
	for (unsigned i = 0; i < 45U; i++)
	{
		setBit(c2, MAP_2400[i], p[i]);
	}
}

bool spdr_unplaces_pair(uint8_t rate, const uint8_t f1[SPDR_PLACES], bool f1C0ok, const uint8_t f2[SPDR_PLACES], bool f2C0ok,
		uint8_t *c2)
{
	uint8_t a[SPDR_PLACES], b[SPDR_PLACES];
	memcpy(a, f1, SPDR_PLACES);
	memcpy(b, f2, SPDR_PLACES);
	unsigned copyAt = ((rate == SPDR_RATE_1600) ? 32U : 24U);

	if (rate == SPDR_RATE_1600)
	{
		// R27: a copy is used only when its parity bit (place 44 of the frame that carries it) agrees.
		uint8_t par1 = 0, par2 = 0;
		for (unsigned i = 0; i < 12U; i++)
		{
			par1 ^= f1[32U + i];
			par2 ^= f2[32U + i];
		}
		bool copyOfF2ok = (par1 == f1[44]); // F1 carries F2's places 0-11
		bool copyOfF1ok = (par2 == f2[44]);
		if ((f1C0ok == false) && ((f2C0ok == false) || (copyOfF1ok == false)))
		{
			return false;
		}
		if ((f2C0ok == false) && ((f1C0ok == false) || (copyOfF2ok == false)))
		{
			return false;
		}
	}
	else if ((f1C0ok == false) && (f2C0ok == false))
	{
		return false; // 1200: each frame carries the other's copy; with both C0 lost there is none to trust
	}
	if (f1C0ok == false)
	{
		memcpy(a, &f2[copyAt], 12);
	}
	if (f2C0ok == false)
	{
		memcpy(b, &f1[copyAt], 12);
	}

	memset(c2, 0, spdr_c2_bytes(rate));
	if (rate == SPDR_RATE_1600)
	{
		for (unsigned i = 0; i < 32U; i++)
		{
			setBit(c2, MAP_1600_F1[i], a[i]);
			setBit(c2, MAP_1600_F2[i], b[i]);
		}
	}
	else
	{
		for (unsigned i = 0; i < 24U; i++)
		{
			setBit(c2, MAP_1200_F1[i], a[i]);
			if (MAP_1200_F2[i] != 0xFFU)
			{
				setBit(c2, MAP_1200_F2[i], b[i]);
			}
		}
	}
	return true;
}

void spdr_places_pack(const uint8_t p[SPDR_PLACES], uint8_t packed[SPDR_PACKED_PLACES])
{
	memset(packed, 0, SPDR_PACKED_PLACES);
	for (unsigned i = 0; i < SPDR_PLACES; i++)
	{
		setBit(packed, i, p[i]);
	}
}

void spdr_places_unpack(const uint8_t packed[SPDR_PACKED_PLACES], uint8_t p[SPDR_PLACES])
{
	for (unsigned i = 0; i < SPDR_PLACES; i++)
	{
		p[i] = bitOf(packed, i);
	}
}

void spdr_frame_air(const uint8_t ks[SPDR_KEYSTREAM_BYTES], int frame, const uint8_t clear49[SPDR_PLACES], uint8_t nibble,
		uint8_t air9[SPDR_AIR_BYTES])
{
	uint8_t sent[SPDR_PLACES];
	spdr_frame_places(ks, frame, clear49, nibble, sent);
	ambeFecEncode(sent, air9);
	memset(sent, 0, sizeof(sent));
}

void spdr_silence_air(const uint8_t ks[SPDR_KEYSTREAM_BYTES], int frame, uint8_t nibble, uint8_t air9[SPDR_AIR_BYTES])
{
	spdr_frame_air(ks, frame, spdr_silence_places, nibble, air9);
}

#endif /* ENABLE_SPDR */
