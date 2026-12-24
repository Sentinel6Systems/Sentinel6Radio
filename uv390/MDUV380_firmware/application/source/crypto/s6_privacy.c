/*
 * S6 1.3.44: MOTOTRBO Basic and Vertex Enhanced Privacy (see crypto/s6_privacy.h).
 *
 * Everything in this file is written new for S6 except the Basic Privacy table below, which is third-party data used
 * under its ISC licence. Its notice:
 *
 *   Basic Privacy table: DSD-FME (github.com/lwvmobile/dsd-fme), include/bp.h
 *   Copyright (C) 2010 DSD Author
 *
 *   Permission to use, copy, modify, and/or distribute this software for any purpose with or without fee is hereby
 *   granted, provided that the above copyright notice and this permission notice appear in all copies.
 *
 *   THE SOFTWARE IS PROVIDED "AS IS" AND ISC DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED
 *   WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL ISC BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR
 *   CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION
 *   OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF
 *   THIS SOFTWARE.
 */
#include "crypto/s6_privacy.h"

// ---- Third-party data (ISC, notice above): the Basic Privacy table, key index -> 16-bit value ----
static const uint16_t S6_PRIV_BASIC_TABLE[256] = {
	0x0000, 0x1F00, 0xE300, 0xFC00, 0x2503, 0x3A03, 0xC603, 0xD903,
	0x4A05, 0x5505, 0xA905, 0xB605, 0x6F06, 0x7006, 0x8C06, 0x9306,
	0x2618, 0x3918, 0xC518, 0xDA18, 0x031B, 0x1C1B, 0xE01B, 0xFF1B,
	0x6C1D, 0x731D, 0x8F1D, 0x901D, 0x491E, 0x561E, 0xAA1E, 0xB51E,
	0x4B28, 0x5428, 0xA828, 0xB728, 0x6E2B, 0x712B, 0x8D2B, 0x922B,
	0x012D, 0x1E2D, 0xE22D, 0xFD2D, 0x242E, 0x3B2E, 0xC72E, 0xD82E,
	0x6D30, 0x7230, 0x8E30, 0x9130, 0x4833, 0x5733, 0xAB33, 0xB433,
	0x2735, 0x3835, 0xC435, 0xDB35, 0x0236, 0x1D36, 0xE136, 0xFE36,
	0x2B49, 0x3449, 0xC849, 0xD749, 0x0E4A, 0x114A, 0xED4A, 0xF24A,
	0x614C, 0x7E4C, 0x824C, 0x9D4C, 0x444F, 0x5B4F, 0xA74F, 0xB84F,
	0x0D51, 0x1251, 0xEE51, 0xF151, 0x2852, 0x3752, 0xCB52, 0xD452,
	0x4754, 0x5854, 0xA454, 0xBB54, 0x6257, 0x7D57, 0x8157, 0x9E57,
	0x6061, 0x7F61, 0x8361, 0x9C61, 0x4562, 0x5A62, 0xA662, 0xB962,
	0x2A64, 0x3564, 0xC964, 0xD664, 0x0F67, 0x1067, 0xEC67, 0xF367,
	0x4679, 0x5979, 0xA579, 0xBA79, 0x637A, 0x7C7A, 0x807A, 0x9F7A,
	0x0C7C, 0x137C, 0xEF7C, 0xF07C, 0x297F, 0x367F, 0xCA7F, 0xD57F,
	0x4D89, 0x5289, 0xAE89, 0xB189, 0x688A, 0x778A, 0x8B8A, 0x948A,
	0x078C, 0x188C, 0xE48C, 0xFB8C, 0x228F, 0x3D8F, 0xC18F, 0xDE8F,
	0x6B91, 0x7491, 0x8891, 0x9791, 0x4E92, 0x5192, 0xAD92, 0xB292,
	0x2194, 0x3E94, 0xC294, 0xDD94, 0x0497, 0x1B97, 0xE797, 0xF897,
	0x06A1, 0x19A1, 0xE5A1, 0xFAA1, 0x23A2, 0x3CA2, 0xC0A2, 0xDFA2,
	0x4CA4, 0x53A4, 0xAFA4, 0xB0A4, 0x69A7, 0x76A7, 0x8AA7, 0x95A7,
	0x20B9, 0x3FB9, 0xC3B9, 0xDCB9, 0x05BA, 0x1ABA, 0xE6BA, 0xF9BA,
	0x6ABC, 0x75BC, 0x89BC, 0x96BC, 0x4FBF, 0x50BF, 0xACBF, 0xB3BF,
	0x66C0, 0x79C0, 0x85C0, 0x9AC0, 0x43C3, 0x5CC3, 0xA0C3, 0xBFC3,
	0x2CC5, 0x33C5, 0xCFC5, 0xD0C5, 0x09C6, 0x16C6, 0xEAC6, 0xF5C6,
	0x84D0, 0x85DF, 0x8AD3, 0x8BDC, 0xB6D5, 0xB7DA, 0xB8D6, 0xB9D9,
	0xD0DA, 0xD1D5, 0xDED9, 0xDFD6, 0xE2DF, 0xE3D0, 0xECDC, 0xEDD3,
	0x2DE8, 0x32E8, 0xCEE8, 0xD1E8, 0x08EB, 0x17EB, 0xEBEB, 0xF4EB,
	0x67ED, 0x78ED, 0x84ED, 0x9BED, 0x42EE, 0x5DEE, 0xA1EE, 0xBEEE,
	0x0BF0, 0x14F0, 0xE8F0, 0xF7F0, 0x2EF3, 0x31F3, 0xCDF3, 0xD2F3,
	0x41F5, 0x5EF5, 0xA2F5, 0xBDF5, 0x64F6, 0x7BF6, 0x87F6, 0x98F6,
};
// ---- End of the third-party data ----

_Static_assert((sizeof(S6_PRIV_BASIC_TABLE) / sizeof(S6_PRIV_BASIC_TABLE[0])) == 256, "the Basic Privacy table has 256 entries");

uint16_t s6PrivBasicTable(uint8_t index)
{
	return S6_PRIV_BASIC_TABLE[index];
}

bool s6PrivTypeIs(uint8_t type)
{
	return ((type == S6_KEY_TYPE_MOTOTRBO_BASIC) || (type == S6_KEY_TYPE_VERTEX_EP) || (type == S6_KEY_TYPE_TYT_BASIC));
}

static bool zeroFrom(const uint8_t *value32, int from)
{
	for (int i = from; i < 32; i++)
	{
		if (value32[i] != 0)
		{
			return false;
		}
	}
	return true;
}

bool s6PrivKeyValid(uint8_t type, const uint8_t *value32)
{
	if (type == S6_KEY_TYPE_MOTOTRBO_BASIC)
	{
		return ((value32[0] != 0) && zeroFrom(value32, 1)); // 1..255
	}
	if (type == S6_KEY_TYPE_VERTEX_EP)
	{
		bool allZero = true;
		bool allOnes = true;

		for (int i = 0; i < 5; i++)
		{
			allZero = allZero && (value32[i] == 0x00);
			allOnes = allOnes && (value32[i] == 0xFF);
		}
		return ((allZero == false) && (allOnes == false) && zeroFrom(value32, 5)); // 1..FFFFFFFFFE
	}
	if (type == S6_KEY_TYPE_TYT_BASIC)
	{
		return (((value32[0] != 0) || (value32[1] != 0)) && zeroFrom(value32, 2)); // 0001..FFFF (0000 would be clear)
	}
	return false;
}

void s6PrivRc4(const uint8_t *key, int keyLen, uint8_t *out, int n)
{
	uint8_t s[256];
	uint8_t j = 0;

	for (int i = 0; i < 256; i++)
	{
		s[i] = (uint8_t)i;
	}
	for (int i = 0; i < 256; i++) // key scheduling
	{
		j = (uint8_t)(j + s[i] + key[i % keyLen]);
#if !defined(S6_PRIV_NEG_RC4)
		uint8_t t = s[i];
		s[i] = s[j];
		s[j] = t;
#endif
	}

	uint8_t a = 0;
	j = 0;
	for (int k = 0; k < n; k++) // output
	{
		a = (uint8_t)(a + 1);
		j = (uint8_t)(j + s[a]);
		uint8_t t = s[a];
		s[a] = s[j];
		s[j] = t;
		out[k] = s[(uint8_t)(s[a] + s[j])];
	}
}

uint64_t s6PrivPattern(uint8_t type, const uint8_t *value32)
{
	if (s6PrivKeyValid(type, value32) == false)
	{
		return 0;
	}

	if (type == S6_KEY_TYPE_TYT_BASIC)
	{
		uint16_t v = (uint16_t)((value32[0] << 8) | value32[1]);
		uint16_t w = 0;
		for (int i = 0; i < 16; i++) // bit-reversed: the value's least significant bit goes first on the air
		{
#if !defined(S6_PRIV_NEG_TYT_NOREV)
			w = (uint16_t)((w << 1) | ((v >> i) & 1U));
#else
			w = (uint16_t)((w << 1) | ((v >> (15 - i)) & 1U)); // host-test negative control: not reversed
#endif
		}
		return w;
	}
	if (type == S6_KEY_TYPE_MOTOTRBO_BASIC)
	{
		uint64_t v = S6_PRIV_BASIC_TABLE[value32[0]];
#if !defined(S6_PRIV_NEG_BASIC_TOP)
		uint64_t top = (v & 0xFF0FU); // the first copy without bits 4-7 of its low byte
#else
		uint64_t top = v;             // host-test negative control
#endif
		return (((top << 32) | (v << 16) | v) << 16); // 48 bits, voice bit 0 at bit 63
	}

	uint8_t idx[4];

	s6PrivRc4(value32, 5, idx, 4);
	return (((uint64_t)S6_PRIV_BASIC_TABLE[idx[0]] << 48) | ((uint64_t)S6_PRIV_BASIC_TABLE[idx[1]] << 32) |
			((uint64_t)S6_PRIV_BASIC_TABLE[idx[2]] << 16) | (uint64_t)S6_PRIV_BASIC_TABLE[idx[3]]);
}

static bool frameIsSilence(const uint16_t *b49)
{
	for (int i = 0; i < 49; i++)
	{
		if ((b49[i] & 1U) != (uint16_t)((S6_PRIV_SILENCE56 >> (55 - i)) & 1U))
		{
			return false;
		}
	}
	return true;
}

void s6PrivApplyBurst(uint16_t airWord, uint8_t *burst27)
{
	for (int i = 0; i < 27; i++) // 216 bits = 13.5 copies of the 16: even bytes take its first 8 bits, odd bytes the rest
	{
#if !defined(S6_PRIV_NEG_TYT_NORESTART)
		burst27[i] ^= (uint8_t)(((i & 1) == 0) ? (airWord >> 8) : (airWord & 0xFFU));
#else
		static int carry = 0; // host-test negative control: the 16 run on over the burst's end (half a copy left over)
		burst27[i] ^= (uint8_t)((((i + carry) & 1) == 0) ? (airWord >> 8) : (airWord & 0xFFU));
		if (i == 26) { carry ^= 1; }
#endif
	}
}

void s6PrivApply(uint8_t type, uint64_t pattern, uint16_t *b49)
{
	if (type == S6_KEY_TYPE_MOTOTRBO_BASIC)
	{
		for (int i = 0; i < 48; i++) // bit 48 stays as it is
		{
#if !defined(S6_PRIV_NEG_BASIC_BIT48)
			b49[i] ^= (uint16_t)((pattern >> (63 - i)) & 1U);
#else
			b49[i + 1] ^= (uint16_t)((pattern >> (63 - i)) & 1U); // host-test negative control: one bit late
#endif
		}
	}
	else if (type == S6_KEY_TYPE_VERTEX_EP)
	{
#if !defined(S6_PRIV_NEG_EP_SILENCE)
		if (frameIsSilence(b49))
		{
			return;
		}
#else
		(void)frameIsSilence; // host-test negative control: a silence frame is XORed too
#endif
		for (int i = 0; i < 49; i++)
		{
#if !defined(S6_PRIV_NEG_EP_BITS8_11)
			if ((i >= 8) && (i <= 11))
			{
				continue;
			}
#endif
			b49[i] ^= (uint16_t)((pattern >> (63 - i)) & 1U);
		}
	}
}

#if (defined(S6_PRIV_NEG_RC4) || defined(S6_PRIV_NEG_BASIC_TOP) || defined(S6_PRIV_NEG_BASIC_BIT48) || \
		defined(S6_PRIV_NEG_EP_SILENCE) || defined(S6_PRIV_NEG_EP_BITS8_11)) && defined(__arm__)
#error "S6_PRIV_NEG_* are host-test negative controls only"
#endif
