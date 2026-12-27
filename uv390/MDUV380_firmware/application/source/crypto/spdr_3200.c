/*
 * Sentinel6 SPDR at 3200 in both time slots. See include/crypto/spdr_3200.h.
 */
#if defined(ENABLE_SPDR)

#include <string.h>
#include "crypto/spdr_3200.h"
#include "crypto/dmr_aes.h"

const uint8_t spdr32_silence[SPDR32_FRAME] = { 0x01, 0x00, 0x09, 0x43, 0x9C, 0xE4, 0x21, 0x08 };

static void wipe(void *p, size_t n)
{
	volatile uint8_t *b = (volatile uint8_t *)p;

	while (n--)
	{
		*b++ = 0U;
	}
}

static inline uint8_t bitAt(const uint8_t *b, unsigned i)
{
	return (uint8_t)((b[i >> 3] >> (7U - (i & 7U))) & 1U);
}

static inline void bitSet(uint8_t *b, unsigned i, uint8_t v)
{
	if (v != 0U)
	{
		b[i >> 3] |= (uint8_t)(0x80U >> (i & 7U));
	}
}

static inline unsigned place(uint8_t slot, unsigned j)
{
	return (((77U * j) + ((slot == 1U) ? 31U : 0U)) % SPDR32_BURST_BITS);
}

/* ---------------------------------------------------------------- the format */

bool spdr32_countdown_read(uint8_t cd, uint32_t *msToVoice, uint8_t *slot)
{
	static const struct { uint8_t cd, slot; uint16_t ms; } t[] =
	{
		{ SPDR32_CD_60MS, 2, 60 }, { SPDR32_CD_180MS, 2, 180 }, { SPDR32_CD_300MS, 2, 300 },
		{ SPDR32_CD_120MS, 1, 120 }, { SPDR32_CD_240MS, 1, 240 }, { SPDR32_CD_360MS, 1, 360 }, { SPDR32_CD_480MS, 1, 480 }
	};

	for (unsigned i = 0; i < (sizeof(t) / sizeof(t[0])); i++)
	{
		if (t[i].cd == cd)
		{
			*msToVoice = t[i].ms;
			*slot = t[i].slot;
			return true;
		}
	}
	return false;
}

spdr32What_t spdr32_start_plan(unsigned period, uint8_t slot, bool gps, uint8_t *info)
{
	*info = 0U;
	if (slot == 1U)
	{
		if (gps && (period >= 3U) && (period <= 5U))
		{
			*info = (uint8_t)(period - 3U);
			return SPDR32_LOCATION;
		}
		switch (period)
		{
			case 2U: *info = SPDR32_CD_480MS; return SPDR32_KEY;
			case 4U: *info = SPDR32_CD_360MS; return SPDR32_KEY;
			case 6U: *info = SPDR32_CD_240MS; return SPDR32_KEY;
			case 8U: *info = SPDR32_CD_120MS; return SPDR32_KEY;
			default: return SPDR32_HEADER;
		}
	}
	switch (period)
	{
		case 5U: *info = SPDR32_CD_300MS; return SPDR32_KEY;
		case 7U: *info = SPDR32_CD_180MS; return SPDR32_KEY;
		case 9U: *info = SPDR32_CD_60MS; return SPDR32_KEY;
		default: return SPDR32_HEADER;
	}
}

void spdr32_keystream(const uint8_t key[32], const uint8_t c0[8], uint16_t round, uint8_t ks[SPDR32_KS_BYTES])
{
	uint8_t iv[16], out[16 + SPDR32_KS_BYTES];

	memset(iv, 0, sizeof(iv));
	iv[0] = SPDR32_DOMAIN_VOICE;
	memcpy(&iv[1], c0, 8);
	iv[9] = (uint8_t)(round >> 8);
	iv[10] = (uint8_t)round;
	aes256_ofb_keystream(iv, key, out, 10);
	memcpy(ks, &out[16], SPDR32_KS_BYTES); // O1 is not used
	wipe(out, sizeof(out));
	wipe(iv, sizeof(iv));
}

uint8_t spdr32_crc6(const uint8_t enc48[48])
{
	uint8_t r = 0x3FU;

	for (unsigned i = 0; i < 384U; i++)
	{
		uint8_t top = (uint8_t)(((r >> 5) & 1U) ^ bitAt(enc48, i));
		r = (uint8_t)((r << 1) & 0x3FU);
		if (top != 0U)
		{
			r ^= 0x03U;
		}
	}
	return r;
}

uint32_t spdr32_crc24(const uint8_t *bits, unsigned n)
{
	uint32_t r = 0xB704CEU;

	for (unsigned i = 0; i < n; i++)
	{
		uint32_t top = ((r >> 23) & 1U) ^ bits[i];
		r = (r << 1) & 0xFFFFFFU;
		if (top != 0U)
		{
			r ^= 0x864CFBU;
		}
	}
	return r;
}

void spdr32_late_bits(uint16_t round, const uint8_t v0[8], uint8_t flagsEnc, uint8_t b[108])
{
	for (unsigned i = 0; i < 12U; i++)
	{
		b[i] = (uint8_t)(((round & 0xFFFU) >> (11U - i)) & 1U);
	}
	for (unsigned i = 0; i < 64U; i++)
	{
		b[12U + i] = bitAt(v0, i);
	}
	for (unsigned i = 0; i < 8U; i++)
	{
		b[76U + i] = (uint8_t)((flagsEnc >> (7U - i)) & 1U);
	}
	uint32_t c = spdr32_crc24(b, 84U);
	for (unsigned i = 0; i < 24U; i++)
	{
		b[84U + i] = (uint8_t)((c >> (23U - i)) & 1U);
	}
}

// The repair code. State: bit 0 is the newest bit (a1), bit 5 the oldest (a6).
static inline uint8_t back(uint8_t s)
{
	return (uint8_t)(((s >> 1) ^ (s >> 2) ^ (s >> 4) ^ (s >> 5)) & 1U); // a2 + a3 + a5 + a6
}

static inline uint8_t repairBit(uint8_t s, uint8_t a)
{
	return (uint8_t)((a ^ s ^ (s >> 1) ^ (s >> 2) ^ (s >> 5)) & 1U);   // a + a1 + a2 + a3 + a6
}

// What a burst of slot 2 has at place j < 213, by the block's step i = 2j + burst
static uint8_t blockBit(const uint8_t enc48[48], const uint8_t late36[36], uint8_t crc, unsigned i)
{
	unsigned j = i >> 1, b = i & 1U;

	if (j < 192U)
	{
		return bitAt(enc48, (192U * b) + j);
	}
	if (j < 210U)
	{
		return late36[(18U * b) + (j - 192U)];
	}
	return (uint8_t)((crc >> (5U - ((3U * b) + (j - 210U)))) & 1U);
}

void spdr32_block_make(const uint8_t enc48[48], const uint8_t late36[36], uint8_t voice[2][27], uint8_t repair[2][27])
{
	uint8_t s = 0U, crc = spdr32_crc6(enc48);

	memset(voice, 0, 2U * 27U);
	memset(repair, 0, 2U * 27U);
	for (unsigned i = 0; i < SPDR32_STEPS; i++)
	{
		uint8_t x = ((i < 426U) ? blockBit(enc48, late36, crc, i) : back(s));
		uint8_t a = (uint8_t)(x ^ back(s));

		bitSet(voice[i & 1U], place(2U, i >> 1), x);
		bitSet(repair[i & 1U], place(1U, i >> 1), repairBit(s, a));
		s = (uint8_t)(((s << 1) | a) & 63U);
	}
}

/* ---------------------------------------------------------------- the sender */

spdrSetup_t spdr32_tx_setup(spdr32Tx_t *tx, const uint8_t *key, spdrDraw_t draw, void *ctx, uint32_t dst, uint32_t src, bool privateCall)
{
	spdr32_tx_end(tx);
	if ((key == NULL) || (draw == NULL))
	{
		return SPDR_SETUP_NO_RANDOM;
	}
	spdrSetup_t r = spdr_call_setup_draw(key, draw, ctx, SPDR_DRAW_MAX, dst & 0xFFFFFFU, src & 0xFFFFFFU, &tx->call);
	if (r != SPDR_SETUP_OK)
	{
		return r;
	}
	uint8_t flags = spdr_flags_make(SPDR_RATE_3200, privateCall, false);
	tx->key = key;
	tx->flagsEnc = (uint8_t)(flags ^ tx->call.e[6]);
	spdr_pi_build(tx->call.e, tx->call.v0, flags, tx->pi10);
	tx->active = true;
	return SPDR_SETUP_OK;
}

void spdr32_tx_pi(const spdr32Tx_t *tx, uint8_t countdown, uint8_t pi10[10])
{
	memcpy(pi10, tx->pi10, 10);
	pi10[1] = countdown;
}

bool spdr32_tx_push(spdr32Tx_t *tx, const uint8_t c2[SPDR32_FRAME])
{
	if ((tx->active == false) || ((uint8_t)(tx->qIn - tx->qOut) >= SPDR32_TXQ))
	{
		tx->framesDropped++;
		return false;
	}
	memcpy(tx->q[tx->qIn & (SPDR32_TXQ - 1U)], c2, SPDR32_FRAME);
	__asm__ volatile ("" ::: "memory");
	tx->qIn++;
	return true;
}

static void txBlock(spdr32Tx_t *tx, uint32_t block)
{
	uint8_t enc[48];
	unsigned k = block % 3U;
	uint16_t round = (uint16_t)(block / 3U);

	if (k == 0U)
	{
		spdr32_keystream(tx->key, tx->call.c0, round, tx->ks);
		spdr32_late_bits(round, tx->call.v0, tx->flagsEnc, tx->late);
	}
	tx->blockVoice[k] = false;
	// A block needs the sound of its whole 120 ms before its first burst. While PTT is held, one frame stays behind (the
	// encoder can be a little late), and where sound is missing the silence comes first: the words that follow have no hole
	unsigned n = (uint8_t)(tx->qIn - tx->qOut), quiet = 0U;

	if (tx->closing == false)
	{
		unsigned take = ((n > SPDR32_FRAMES_BLOCK) ? SPDR32_FRAMES_BLOCK : (((n == SPDR32_FRAMES_BLOCK) && tx->runs) ? n : ((n > 0U) ? (n - 1U) : 0U)));
		quiet = SPDR32_FRAMES_BLOCK - take;
		tx->runs = (quiet == 0U);
	}
	for (unsigned f = 0; f < SPDR32_FRAMES_BLOCK; f++)
	{
		const uint8_t *in = spdr32_silence;
		uint8_t *line = NULL;

		if ((f >= quiet) && (tx->qIn != tx->qOut))
		{
			line = tx->q[tx->qOut & (SPDR32_TXQ - 1U)];
			in = line;
			tx->blockVoice[k] = true;
			tx->framesVoice++;
		}
		else
		{
			tx->framesSilence++;
		}
		for (unsigned i = 0; i < SPDR32_FRAME; i++)
		{
#if defined(SPDR32_NEG_CLEAR) && !defined(__arm__)
			enc[(8U * f) + i] = in[i]; // a host-test control only
#else
			enc[(8U * f) + i] = (uint8_t)(in[i] ^ tx->ks[(48U * k) + (8U * f) + i]);
#endif
		}
		if (line != NULL)
		{
			wipe(line, SPDR32_FRAME);
			__asm__ volatile ("" ::: "memory");
			tx->qOut++;
		}
	}
	spdr32_block_make(enc, &tx->late[36U * k], tx->voice, tx->repair[block % (SPDR32_LATER + 1U)]);
}

void spdr32_tx_burst(spdr32Tx_t *tx, uint8_t slot, uint8_t out27[27], uint8_t *letter)
{
	memset(out27, 0, 27);
	*letter = 0U;
	if ((tx->active == false) || ((slot - 1U) != (tx->half & 1U)))
	{
		return; // never on the radio: out of order, nothing of the call is given
	}
	uint32_t period = tx->half >> 1, block = period >> 1;

	*letter = (uint8_t)(period % 6U);
	if ((slot == 1U) && ((period & 1U) == 0U))
	{
		txBlock(tx, block);
		tx->voiceSent = true;
	}
	if (slot == 1U)
	{
		uint32_t of = ((block >= SPDR32_LATER) ? (block - SPDR32_LATER) : block);
		memcpy(out27, tx->repair[of % (SPDR32_LATER + 1U)][period & 1U], 27);
	}
	else
	{
		memcpy(out27, tx->voice[period & 1U], 27);
	}
	tx->half++;
}

void spdr32_tx_closing(spdr32Tx_t *tx, bool closing)
{
	tx->closing = closing;
}

bool spdr32_tx_may_end(const spdr32Tx_t *tx)
{
	return ((tx->active == false) || (((tx->half % 12U) == 0U) && (tx->qIn == tx->qOut) &&
			(tx->blockVoice[1] == false) && (tx->blockVoice[2] == false)));
}

void spdr32_tx_end(spdr32Tx_t *tx)
{
	tx->active = false;
	wipe(tx, sizeof(*tx));
}

/* ---------------------------------------------------------------- the receiver */

static bool sameId(const spdr32Rx_t *rx, uint32_t dst)
{
	if ((dst == rx->ownId) || (dst == rx->contactId))
	{
		return true;
	}
	for (int i = 0; i < rx->numGroups; i++)
	{
		if ((rx->groups[i] & 0xFFFFFFU) == dst)
		{
			return true;
		}
	}
	return false;
}

static void ringClear(spdr32Rx_t *rx)
{
	for (unsigned i = 0; i < SPDR32_RX_RING; i++)
	{
		rx->ring[i].at = -1;
	}
}

static const spdr32Heard_t *heardAt(const spdr32Rx_t *rx, int32_t at)
{
	const spdr32Heard_t *h = &rx->ring[(uint32_t)at & (SPDR32_RX_RING - 1U)];

	return (((at >= 0) && (h->at == at) && (h->bad == false)) ? h : NULL);
}

void spdr32_rx_end(spdr32Rx_t *rx)
{
	rx->playing = false;
	wipe(&rx->call, sizeof(rx->call));
	wipe(rx->ks, sizeof(rx->ks));
	wipe(rx->q, sizeof(rx->q));
	wipe(rx->last, sizeof(rx->last));
	wipe(rx->path, sizeof(rx->path));
	rx->dst = rx->src = 0U;
	rx->ksValid = false;
	rx->haveLast = false;
	rx->qIn = rx->qOut = rx->qCount = 0U;
	rx->open.have = false;
	rx->haveGrid = false;
	ringClear(rx);
}

void spdr32_rx_channel(spdr32Rx_t *rx, const uint8_t *key, uint32_t ownId, uint32_t contactId, const uint32_t *groups, int numGroups)
{
	wipe(rx, sizeof(*rx));
	rx->key = key;
	rx->ownId = ownId & 0xFFFFFFU;
	rx->contactId = contactId & 0xFFFFFFU;
	rx->groups = groups;
	rx->numGroups = ((groups != NULL) ? numGroups : 0);
	ringClear(rx);
}

// The key check (8b.11) of the waiting start number with the call headers of the reception
static void tryOpen(spdr32Rx_t *rx, uint32_t ms)
{
	spdrCall_t c;
	const spdr32Open_t o = rx->open;

	if ((o.have == false) || (rx->key == NULL))
	{
		return;
	}
	if ((int32_t)(ms - o.aMs) > (int32_t)SPDR32_RX_KEYBLOCK_MS)
	{
		rx->open.have = false;
		return;
	}
	if (rx->playing && (memcmp(o.v0, rx->call.v0, 8) == 0))
	{
		return; // the playing call's own
	}
	memcpy(c.v0, o.v0, 8);
	spdr_p_inverse(rx->key, c.v0, c.c0);
	spdr_lc_block(rx->key, c.c0, c.e);
	uint8_t flags = (uint8_t)(o.flagsEnc ^ c.e[6]);

	if ((flags & 0xF7U) == SPDR_RATE_3200)
	{
		memcpy(rx->v0Seen, o.v0, 8); // a call at 3200, if the key is right
	}
	// The rate must be 3200 and all bits without a meaning 0. The emergency bit is not used
	for (unsigned i = 0; ((flags & 0xF7U) == SPDR_RATE_3200) && (i < rx->numLc); i++)
	{
		uint32_t dst, src;

		if ((spdr_lc_open(c.e, rx->lc[i], &dst, &src) == false) || (sameId(rx, dst) == false))
		{
			continue;
		}
		// Which half periods the ring holds is counted from the new call's round
		spdr32Heard_t *h;
		int32_t shift = ((int32_t)(o.aMs - rx->gridMs) + 15 + (30 * 1200)) / 30 - 1200;
		bool keep = rx->haveGrid;

		memcpy(c.lc9, rx->lc[i], 9);
		rx->qIn = rx->qOut = rx->qCount = 0U;
		rx->haveLast = false;
		rx->erasures = 0U;
		rx->call = c;
		rx->flagsEnc = o.flagsEnc;
		rx->dst = dst;
		rx->src = src;
		rx->privateCall = ((flags & 0x08U) != 0U);
		rx->lBase = o.round;
		rx->ksValid = false;
		rx->callNo++;
		for (unsigned k = 0; k < SPDR32_RX_RING; k++)
		{
			h = &rx->ring[k];
			h->at = ((keep && (h->at >= shift)) ? (h->at - shift) : -1);
		}
		// Sort the ring: an entry's place is its half period modulo 16
		if (keep && ((shift & (int32_t)(SPDR32_RX_RING - 1U)) != 0))
		{
			for (unsigned k = 0; k < SPDR32_RX_RING; k++)
			{
				while ((rx->ring[k].at >= 0) && (((uint32_t)rx->ring[k].at & (SPDR32_RX_RING - 1U)) != k))
				{
					unsigned to = (uint32_t)rx->ring[k].at & (SPDR32_RX_RING - 1U);
					spdr32Heard_t t = rx->ring[to];
					rx->ring[to] = rx->ring[k];
					rx->ring[k] = t;
				}
			}
		}
		rx->lastAt = (keep ? (rx->lastAt - shift) : -1);
		rx->gridMs = o.aMs;
		rx->haveGrid = true;
		rx->fitMs = (((int32_t)(ms - o.aMs) > 0) ? ms : o.aMs);
		// The first block whose repair bits are still to come: the delay of the sound is then the same as for all others
		int32_t now = (int32_t)(ms - o.aMs) / 30;
		rx->block = (((int32_t)(ms - o.aMs) < 270) ? 0U : (uint32_t)((now - 6) / 4));
		rx->playing = true;
		rx->open.have = false;
		break;
	}
	wipe(&c, sizeof(c));
}

static void lcKeep(spdr32Rx_t *rx, const uint8_t lc9[9])
{
	if ((lc9[0] != SPDR_LC_BYTE0) || (lc9[1] != SPDR_FID) || (lc9[2] != SPDR_LC_BYTE2))
	{
		return;
	}
	for (unsigned i = 0; i < rx->numLc; i++)
	{
		if (memcmp(rx->lc[i], lc9, 9) == 0)
		{
			return;
		}
	}
	memcpy(rx->lc[rx->nextLc], lc9, 9);
	rx->nextLc = (uint8_t)((rx->nextLc + 1U) % SPDR32_RX_CANDS);
	if (rx->numLc < SPDR32_RX_CANDS)
	{
		rx->numLc++;
	}
}

void spdr32_rx_lc(spdr32Rx_t *rx, const uint8_t lc9[9], uint32_t ms)
{
	lcKeep(rx, lc9);
	tryOpen(rx, ms);
}

void spdr32_rx_pi(spdr32Rx_t *rx, const uint8_t pi10[10], uint32_t ms)
{
	uint32_t toVoice;
	uint8_t slot;

	if (spdr32_countdown_read(pi10[1], &toVoice, &slot) == false)
	{
		return;
	}
	if (rx->playing && (memcmp(&pi10[2], rx->call.v0, 8) == 0))
	{
		return;
	}
	memcpy(rx->open.v0, &pi10[2], 8);
	rx->open.flagsEnc = pi10[0];
	rx->open.aMs = ms + toVoice - ((slot == 2U) ? 30U : 0U);
	rx->open.round = 0U;
	rx->open.have = true;
	tryOpen(rx, ms);
}

/* The way of least cost through the 432 steps. lu, lp: above 0 a 1, below a 0, 0 unknown. The state is 0 at both ends. */
static void bestPath(spdr32Rx_t *rx, uint8_t u[54])
{
	int32_t *m = rx->metric[0], *n = rx->metric[1];

	for (unsigned s = 0; s < 64U; s++)
	{
		m[s] = ((s == 0U) ? 0 : -100000000);
	}
	for (unsigned i = 0; i < SPDR32_STEPS; i++)
	{
		int32_t v[4]; // by input bit and repair bit

		v[0] = -(int32_t)rx->lu[i] - rx->lp[i];
		v[1] = -(int32_t)rx->lu[i] + rx->lp[i];
		v[2] = (int32_t)rx->lu[i] - rx->lp[i];
		v[3] = (int32_t)rx->lu[i] + rx->lp[i];
		memset(rx->path[i], 0, 8);
		for (uint8_t t = 0; t < 64U; t++)
		{
			uint8_t a = (t & 1U), s0 = (uint8_t)(t >> 1), s1 = (uint8_t)(s0 | 32U);
			int32_t c0 = m[s0] + v[(((a ^ back(s0)) & 1U) << 1) | repairBit(s0, a)];
			int32_t c1 = m[s1] + v[(((a ^ back(s1)) & 1U) << 1) | repairBit(s1, a)];

			if (c1 > c0)
			{
				n[t] = c1;
				rx->path[i][t >> 3] |= (uint8_t)(1U << (t & 7U));
			}
			else
			{
				n[t] = c0;
			}
		}
		int32_t *x = m;
		m = n;
		n = x;
	}
	uint8_t t = 0U;
	memset(u, 0, 54);
	for (unsigned i = SPDR32_STEPS; i-- > 0U;)
	{
		uint8_t s = (uint8_t)((t >> 1) | (((rx->path[i][t >> 3] >> (t & 7U)) & 1U) << 5));
		bitSet(u, i, (uint8_t)((t & 1U) ^ back(s)));
		t = s;
	}
}

/* The certainty of a burst's bits, from the chip's values. The two bits of a symbol: the first is its sign, the second its level.
 * In a fade the values stay large but scatter. So each value is divided by the scatter of the symbols near it. The chip cuts
 * its values at 31, only a little above a clean bit (24): a value above 24 counts three times as far away.
 * The numbers here come from a model on the PC. */
#define CLEAN 24
#define NEAR  8
static void weigh(const spdr32Heard_t *h, uint8_t slot, unsigned burst, int16_t *to, bool add)
{
	int16_t e[SPDR32_BURST_BITS / 2U], w[SPDR32_BURST_BITS / 2U];

	for (unsigned y = 0; y < 108U; y++)
	{
		int32_t v = h->soft[(2U * y) + 1U], d = ((v < 0) ? -v : v) - CLEAN;
		e[y] = (int16_t)((d > 0) ? (9 * d * d) : (d * d));
	}
	for (int y = 0; y < 108; y++)
	{
		int from = ((y < 54) ? 0 : 54), end = from + 54, a = y - NEAR, b = y + NEAR + 1;
		int32_t v = 0;

		a = ((a < from) ? from : a);
		b = ((b > end) ? end : b);
		for (int z = a; z < b; z++)
		{
			v += e[z];
		}
		w[y] = (int16_t)((CLEAN * CLEAN * 64) / ((v / (b - a)) + 13)); // 13: the floor for a perfect signal
	}
	for (unsigned j = 0; j < SPDR32_BURST_BITS; j++)
	{
		unsigned q = place(slot, j);
		int32_t v = ((int32_t)h->soft[q] * w[q >> 1]) / (CLEAN * 4);

		v += (add ? to[(2U * j) + burst] : 0);
		to[(2U * j) + burst] = (int16_t)((v > 3000) ? 3000 : ((v < -3000) ? -3000 : v));
	}
}

static void putBlock(spdr32Rx_t *rx, const uint8_t clear48[48], bool good)
{
	for (unsigned f = 0; f < SPDR32_FRAMES_BLOCK; f++)
	{
		if (rx->qCount >= SPDR32_RXQ)
		{
			rx->qOut = (uint8_t)((rx->qOut + 1U) % SPDR32_RXQ); // the oldest goes: the delay stays the same
			rx->qCount--;
			rx->framesDropped++;
		}
		uint8_t *e = rx->q[rx->qIn];
		memcpy(e, &clear48[8U * f], SPDR32_FRAME);
		e[SPDR32_FRAME] = (good ? 1U : 0U);
		rx->qIn = (uint8_t)((rx->qIn + 1U) % SPDR32_RXQ);
		rx->qCount++;
	}
}

static void fits(spdr32Rx_t *rx, int32_t at)
{
	uint32_t t = rx->gridMs + (uint32_t)(30 * at);

	if ((int32_t)(t - rx->fitMs) > 0)
	{
		rx->fitMs = t;
	}
}

#define USE_VOICE(i)  (1U << (i))
#define USE_REPAIR    4U

// Puts the bursts of block b in place. use: which of them. Returns those that were heard
static unsigned load(spdr32Rx_t *rx, uint32_t b, unsigned use)
{
	int32_t v0 = (int32_t)(4U * b) + 1, r0 = (int32_t)(4U * (b + SPDR32_LATER));
	unsigned have = 0U;

	memset(rx->lu, 0, sizeof(rx->lu));
	memset(rx->lp, 0, sizeof(rx->lp));
	for (unsigned i = 0; i < 2U; i++)
	{
		const spdr32Heard_t *h = heardAt(rx, v0 + (int32_t)(2U * i));

		if ((h != NULL) && ((use & USE_VOICE(i)) != 0U))
		{
			weigh(h, 2U, i, rx->lu, false);
			have |= USE_VOICE(i);
		}
		if ((use & USE_REPAIR) == 0U)
		{
			continue;
		}
		if ((h = heardAt(rx, r0 + (int32_t)(2U * i))) != NULL)
		{
			weigh(h, 1U, i, rx->lp, false);
			have |= USE_REPAIR;
		}
		if ((rx->lBase == 0U) && (b < SPDR32_LATER) && ((h = heardAt(rx, (int32_t)((4U * b) + (2U * i)))) != NULL))
		{
			weigh(h, 1U, i, rx->lp, true); // blocks 0 and 1: the early copy too
			have |= USE_REPAIR;
		}
	}
	return have;
}

/* Repairs what load() has put in place. Good (spec 8b.16): the CRC-6 is right, not more than 1/4 of the repair bits heard are
 * wrong, and the late join bits are this call's */
static bool repair(spdr32Rx_t *rx, const uint8_t late36[36], uint8_t enc[48])
{
	uint8_t u[54], s = 0U, crc = 0U;
	unsigned bad = 0U, known = 0U;
	bool ours = true;

	bestPath(rx, u);
	memset(enc, 0, 48);
	for (unsigned i = 0; i < SPDR32_STEPS; i++)
	{
		unsigned j = (i >> 1), burst = (i & 1U);
		uint8_t x = bitAt(u, i), a = (uint8_t)(x ^ back(s));

		if (rx->lp[i] != 0)
		{
			known++;
			bad += (((rx->lp[i] > 0) ? 1U : 0U) != repairBit(s, a));
		}
		s = (uint8_t)(((s << 1) | a) & 63U);
		if (j < 192U)
		{
			bitSet(enc, (192U * burst) + j, x);
		}
		else if (j < 210U)
		{
			ours = (ours && (x == ((late36[(18U * burst) + (j - 192U)] != 0U) ? 1U : 0U)));
		}
		else if (j < 213U)
		{
			crc |= (uint8_t)(x << (5U - ((3U * burst) + (j - 210U))));
		}
	}
	return ((crc == spdr32_crc6(enc)) && ((SPDR32_RX_WRONG_ONE_IN * bad) <= known) && ours);
}

static void rxBlock(spdr32Rx_t *rx)
{
	const unsigned all = (USE_VOICE(0) | USE_VOICE(1) | USE_REPAIR);
	uint32_t b = rx->block++;
	uint16_t round = (uint16_t)(rx->lBase + (b / 3U));
	unsigned k = b % 3U, have;
	uint8_t late[108], enc[48], clr[48];
	bool good = false;

	spdr32_late_bits(round, rx->call.v0, rx->flagsEnc, late);
	have = load(rx, b, all);
	if (have != 0U)
	{
		good = repair(rx, &late[36U * k], enc);
	}
	if ((good == false) && ((have & USE_REPAIR) != 0U))
	{
		// A burst of another call in slot 2? The repair bends towards it, so few of its bits look wrong afterwards; its
		// late join bits tell more. Once again without each burst that has some of them wrong
		unsigned use = all;

		for (unsigned i = 0; i < 2U; i++)
		{
			const spdr32Heard_t *h = heardAt(rx, (int32_t)(4U * b) + 1 + (int32_t)(2U * i));
			use &= (((h != NULL) && (h->miss > SPDR32_RX_CLEAN_MISS)) ? ~USE_VOICE(i) : ~0U);
		}
		if (use != all)
		{
			have = load(rx, b, use);
			good = repair(rx, &late[36U * k], enc);
		}
	}
	if ((good == false) && ((have & USE_REPAIR) != 0U))
	{
		// Another call in slot 1? Slot 2 alone, both bursts of it (spec 8b.16)
		have = load(rx, b, (all & ~USE_REPAIR));
		if (have == (USE_VOICE(0) | USE_VOICE(1)))
		{
			good = repair(rx, &late[36U * k], enc);
			rx->slot1Foreign += (good ? 1U : 0U);
		}
	}
	memset(clr, 0, sizeof(clr));
	if (good)
	{
		if ((have & USE_REPAIR) != 0U)
		{
			// The newest slot 1 burst of the block that was heard: not the early copy, and not one that is missing
			int32_t r1 = (int32_t)(4U * (b + SPDR32_LATER)) + 2;

			r1 -= ((heardAt(rx, r1) == NULL) ? 2 : 0);
			if (heardAt(rx, r1) != NULL)
			{
				fits(rx, r1);
			}
		}
		else
		{
			rx->blocksNoSlot1++;
		}
		rx->blocksOnlySlot1 += ((have == USE_REPAIR) ? 1U : 0U);
		if ((rx->ksValid == false) || (rx->ksRound != round))
		{
			spdr32_keystream(rx->key, rx->call.c0, round, rx->ks);
			rx->ksRound = round;
			rx->ksValid = true;
		}
		for (unsigned i = 0; i < 48U; i++)
		{
			clr[i] = (uint8_t)(enc[i] ^ rx->ks[(48U * k) + i]);
		}
		rx->blocksGood++;
	}
	else
	{
		rx->blocksBad++;
	}
	putBlock(rx, clr, good);
	wipe(clr, sizeof(clr));
}

// Half period of the last burst that block b waits for
static inline int32_t lastOf(uint32_t b)
{
	return (int32_t)(4U * (b + SPDR32_LATER)) + 2;
}

static void runBlocks(spdr32Rx_t *rx, uint32_t ms)
{
	while (rx->playing)
	{
		int32_t at = lastOf(rx->block);
		if ((rx->lastAt < at) && ((int32_t)(ms - rx->gridMs) < ((30 * at) + 25)))
		{
			break;
		}
		rxBlock(rx);
	}
}

void spdr32_rx_run(spdr32Rx_t *rx, uint32_t ms)
{
	if (rx->playing == false)
	{
		return;
	}
	runBlocks(rx, ms);
	int32_t silent = (int32_t)(ms - rx->fitMs);
	// A burst of slot 1 shows only in the repair of its block whether it fits: such a one may still wait, for one block at most
	int32_t r0 = lastOf(rx->block) - 2;
	bool waits = ((heardAt(rx, r0) != NULL) || (heardAt(rx, r0 + 2) != NULL));

	if ((silent > (int32_t)SPDR32_RX_LOST_MS) && ((waits == false) || (silent > (int32_t)(SPDR32_RX_LOST_MS + SPDR32_RX_HOLD_MS))))
	{
		rx->timeouts++;
		spdr32_rx_end(rx); // the call headers stay: a late join opens the call again
	}
}

bool spdr32_rx_terminator(spdr32Rx_t *rx, const uint8_t lc9[9], uint32_t ms)
{
	if ((rx->playing == false) || (memcmp(lc9, rx->call.lc9, 9) != 0))
	{
		return false;
	}
	runBlocks(rx, ms); // the last two blocks are silence: they are thrown away
	// What waits for the voice task stays: the task takes it, and only then calls spdr32_rx_end()
	rx->playing = false;
	rx->open.have = false;
	rx->haveGrid = false;
	rx->numLc = rx->nextLc = 0U;
	wipe(&rx->call, sizeof(rx->call));
	wipe(rx->ks, sizeof(rx->ks));
	rx->ksValid = false;
	ringClear(rx);
	return true;
}

static void lateJoin(spdr32Rx_t *rx, int32_t atF, uint32_t ms)
{
	uint8_t b[108];

	for (unsigned n = 0; n < 6U; n++)
	{
		int32_t at = atF - 10 + (int32_t)(2U * n);
		const spdr32Heard_t *h = &rx->ring[(uint32_t)at & (SPDR32_RX_RING - 1U)];

		if ((h->at != at) || (h->letter != n))
		{
			return;
		}
		for (unsigned i = 0; i < 18U; i++)
		{
			b[(18U * n) + i] = ((h->soft[place(2U, 192U + i)] > 0) ? 1U : 0U);
		}
	}
	uint32_t c = 0U;
	for (unsigned i = 0; i < 24U; i++)
	{
		c = (c << 1) | b[84U + i];
	}
	if (c != spdr32_crc24(b, 84U))
	{
		return;
	}
	memset(rx->open.v0, 0, 8);
	rx->open.round = 0U;
	rx->open.flagsEnc = 0U;
	for (unsigned i = 0; i < 12U; i++)
	{
		rx->open.round = (uint16_t)((rx->open.round << 1) | b[i]);
	}
	for (unsigned i = 0; i < 64U; i++)
	{
		bitSet(rx->open.v0, i, b[12U + i]);
	}
	for (unsigned i = 0; i < 8U; i++)
	{
		rx->open.flagsEnc = (uint8_t)((rx->open.flagsEnc << 1) | b[76U + i]);
	}
	rx->open.aMs = rx->gridMs + (uint32_t)(30 * (atF - 11)); // slot 1, burst A of this round
	rx->open.have = true;
	bool was = rx->playing;
	tryOpen(rx, ms);
	rx->joinsLate += (((was == false) && rx->playing) ? 1U : 0U);
}

void spdr32_rx_burst(spdr32Rx_t *rx, uint8_t letter, const int8_t soft216[SPDR32_BURST_BITS], uint32_t ms)
{
	int32_t at, off;

	if ((letter > 5U) || (rx->key == NULL))
	{
		return;
	}
	if (rx->haveGrid == false)
	{
		ringClear(rx);
		rx->gridMs = ms - (30U * 12U); // room below, for the counting back of a late join
		rx->haveGrid = true;
		rx->lastAt = -1;
	}
	int32_t t = (int32_t)(ms - rx->gridMs);

	if (t < -SPDR32_RX_SLIP_MS)
	{
		return; // before the first voice of a call that a key block has opened
	}
	at = (t + 15) / 30;
	off = t - (30 * at);
	if (rx->playing)
	{
		// The letter must be the one of this time
		if ((off > SPDR32_RX_SLIP_MS) || (off < -SPDR32_RX_SLIP_MS) || ((uint32_t)((at >> 1) % 6) != letter))
		{
			return;
		}
	}
	else if ((off > SPDR32_RX_SLIP_MS) || (off < -SPDR32_RX_SLIP_MS) || ((at - rx->lastAt) > 1200))
	{
		rx->haveGrid = false; // another call's time
		spdr32_rx_burst(rx, letter, soft216, ms);
		return;
	}
	spdr32Heard_t *h = &rx->ring[(uint32_t)at & (SPDR32_RX_RING - 1U)];
	h->at = at;
	h->letter = letter;
	h->bad = false;
	h->miss = 0U;
	memcpy(h->soft, soft216, SPDR32_BURST_BITS);
	rx->lastAt = ((at > rx->lastAt) ? at : rx->lastAt);

	if (rx->playing == false)
	{
		rx->gridMs += (uint32_t)(off / 8);
		if (letter == 5U)
		{
			lateJoin(rx, at, ms);
		}
		return;
	}
	if ((at & 1) != 0) // slot 2: its late join bits are known
	{
		uint8_t late[108];
		unsigned miss = 0U;

		spdr32_late_bits((uint16_t)(rx->lBase + (uint32_t)(at / 12)), rx->call.v0, rx->flagsEnc, late);
		for (unsigned i = 0; i < 18U; i++)
		{
			miss += (((soft216[place(2U, 192U + i)] > 0) ? 1U : 0U) != late[(18U * letter) + i]);
		}
		h->miss = (uint8_t)miss;
		if (miss > SPDR32_RX_LATE_MISS)
		{
			h->bad = true;
			rx->slot2Foreign++;
		}
		else if (miss <= SPDR32_RX_FIT_MISS)
		{
			fits(rx, at);
			rx->gridMs += (uint32_t)(off / 8); // the two radios' clocks
		}
	}
}

spdr32Sound_t spdr32_rx_take(spdr32Rx_t *rx, uint8_t c2[SPDR32_FRAME], uint16_t *gainQ8)
{
	memset(c2, 0, SPDR32_FRAME);
	*gainQ8 = 0U;
	if (rx->qCount == 0U)
	{
		return SPDR32_NONE;
	}
	uint8_t *e = rx->q[rx->qOut];
	bool good = (e[SPDR32_FRAME] != 0U);
	spdr32Sound_t r = SPDR32_MUTE;

	rx->qOut = (uint8_t)((rx->qOut + 1U) % SPDR32_RXQ);
	rx->qCount--;
	if (good)
	{
		memcpy(c2, e, SPDR32_FRAME);
		memcpy(rx->last, e, SPDR32_FRAME);
		rx->haveLast = true;
		rx->erasures = 0U;
		*gainQ8 = 256U;
		r = SPDR32_PLAY;
	}
	else
	{
		rx->erasures = (uint8_t)((rx->erasures < 255U) ? (rx->erasures + 1U) : 255U);
		if (rx->haveLast && (rx->erasures <= 3U)) // as at the other rates: a half, a quarter, an eighth, then silence
		{
			memcpy(c2, rx->last, SPDR32_FRAME);
			*gainQ8 = (uint16_t)(256U >> rx->erasures);
			r = SPDR32_REPEAT;
		}
	}
	wipe(e, SPDR32_FRAME + 1U);
	return r;
}

#endif /* ENABLE_SPDR */
