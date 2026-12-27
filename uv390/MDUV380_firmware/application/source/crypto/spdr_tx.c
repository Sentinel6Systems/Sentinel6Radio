/*
 * Sentinel6 SPDR stage 3, points 4-6: one SPDR call on the send side. See crypto/spdr_tx.h.
 */
#if defined(ENABLE_SPDR)

#include <string.h>
#include "crypto/spdr_tx.h"

#if defined(SPDR_TX_LEAK_TEST)
// The negative control of the host leak test: frame 7 of every superframe goes
// out with a zero keystream (in clear). The leak test must then fail. Never in a radio image.
#if defined(__arm__)
#error SPDR_TX_LEAK_TEST is for the host test only
#endif
static const uint8_t leakZeroKs[SPDR_KEYSTREAM_BYTES];
#endif

#define SPDR_TAG_ANY  0xFFU  // 2400: fits any frame
#define SPDR_TAG_F1   0U     // 1600 / 1200: the even frame of a pair
#define SPDR_TAG_F2   1U     // the odd frame

static inline void barrier(void)
{
	__asm__ volatile ("" ::: "memory");
}

static void wipe(void *p, size_t n)
{
	volatile uint8_t *b = (volatile uint8_t *)p;
	while (n--)
	{
		*b++ = 0;
	}
}

static spdrTxSetup_t txStart(spdrTx_t *tx, const uint8_t *key, uint8_t rate, bool privateCall)
{
	tx->key = key;
	tx->rate = rate;
	uint8_t flags = spdr_flags_make(rate, privateCall, false); // emergency always 0 (R47)
	tx->flagsEnc = (uint8_t)(flags ^ tx->call.e[6]);
	spdr_pi_build(tx->call.e, tx->call.v0, flags, tx->pi10);
	tx->l = 0;
	tx->voiceSent = false;
	tx->qIn = 0;
	tx->qOut = 0;
	tx->framesVoice = tx->framesSilence = tx->framesDropped = 0;
	barrier();
	tx->active = true;
	return SPDR_TX_OK;
}

static bool txArgsBad(const uint8_t *key, uint8_t rate)
{
	return ((key == NULL) || (spdr_rate_ok(rate) == false));
}

spdrTxSetup_t spdr_tx_setup(spdrTx_t *tx, const uint8_t *key, uint32_t radioId, uint32_t t, uint8_t noise,
		uint32_t dst, uint32_t src, uint8_t rate, bool privateCall)
{
	uint32_t tUsed;

	spdr_tx_end(tx);
	if (txArgsBad(key, rate))
	{
		return SPDR_TX_BAD;
	}
	// The old form: one step only, a reserved value is answered by the caller with the next t
	if (spdr_call_setup(key, radioId & 0xFFFFFFU, t, noise, dst & 0xFFFFFFU, src & 0xFFFFFFU, 1, &tx->call, &tUsed) == false)
	{
		return SPDR_TX_RESERVED;
	}
	return txStart(tx, key, rate, privateCall);
}

spdrTxSetup_t spdr_tx_setup_draw(spdrTx_t *tx, const uint8_t *key, spdrDraw_t draw, void *ctx,
		uint32_t dst, uint32_t src, uint8_t rate, bool privateCall)
{
	spdr_tx_end(tx);
	if (txArgsBad(key, rate) || (draw == NULL))
	{
		return SPDR_TX_BAD;
	}
	switch (spdr_call_setup_draw(key, draw, ctx, SPDR_DRAW_MAX, dst & 0xFFFFFFU, src & 0xFFFFFFU, &tx->call))
	{
		case SPDR_SETUP_OK:
			return txStart(tx, key, rate, privateCall);
		case SPDR_SETUP_RESERVED:
			return SPDR_TX_RESERVED;
		default:
			return SPDR_TX_NO_RANDOM;
	}
}

static bool qPut(spdrTx_t *tx, const uint8_t p[SPDR_PLACES], uint8_t tag, uint8_t at)
{
	uint8_t *e = tx->q[(uint8_t)(tx->qIn + at) & (SPDR_TXQ_FRAMES - 1U)];
	spdr_places_pack(p, e);
	e[7] = tag;
	return true;
}

bool spdr_tx_push(spdrTx_t *tx, const uint8_t *c2)
{
	uint8_t f1[SPDR_PLACES], f2[SPDR_PLACES];
	uint8_t need = spdr_frames_per_c2(tx->rate);

	if ((tx->active == false) || ((SPDR_TXQ_FRAMES - spdr_tx_queued(tx)) < need))
	{
		tx->framesDropped += need;
		return false;
	}
	if (tx->rate == SPDR_RATE_2400)
	{
		spdr_places_2400(c2, f1);
		qPut(tx, f1, SPDR_TAG_ANY, 0);
	}
	else
	{
		spdr_places_pair(tx->rate, c2, f1, f2);
		qPut(tx, f1, SPDR_TAG_F1, 0);
		qPut(tx, f2, SPDR_TAG_F2, 1);
	}
	wipe(f1, sizeof(f1));
	wipe(f2, sizeof(f2));
	barrier();
	tx->qIn = (uint8_t)(tx->qIn + need); // both frames of a pair appear at once
	return true;
}

// The clear places for air frame f (0-17), or NULL for silence. A pair's F1 waits for an even frame; an F2 left
// without its F1 (cannot happen: a pair goes in at once and F1 is only taken at an even frame) is dropped.
static const uint8_t *takeFrame(spdrTx_t *tx, int f, uint8_t p[SPDR_PLACES])
{
	for (int tries = 0; tries < 2; tries++)
	{
		if (spdr_tx_queued(tx) == 0U)
		{
			return NULL;
		}
		const uint8_t *e = tx->q[tx->qOut & (SPDR_TXQ_FRAMES - 1U)];
		uint8_t tag = e[7];
		if ((tag == SPDR_TAG_ANY) || (tag == (uint8_t)(f & 1)))
		{
			spdr_places_unpack(e, p);
			barrier();
			tx->qOut++;
			return p;
		}
		if (tag == SPDR_TAG_F1)
		{
			return NULL; // F1 at an odd frame: silence now, the pair starts at the next frame
		}
		barrier();
		tx->qOut++; // an F2 at an even frame
		tx->framesDropped++;
	}
	return NULL;
}

void spdr_tx_burst(spdrTx_t *tx, int burst, uint8_t out27[27])
{
	uint8_t p[SPDR_PLACES];

	if (tx->active == false)
	{
		// Never reached on the radio (the burst side asks only during an SPDR call). Nothing clear is sent
		// from here: the bytes are zero, and the caller sends nothing on a call that is not active.
		memset(out27, 0, 27);
		return;
	}
	tx->voiceSent = true;
	if (burst == 0)
	{
		uint16_t w12[SPDR_LE_WORDS];
		spdr_voice_keystream(tx->key, tx->call.c0, tx->l, tx->ks);
		spdr_le_words(tx->call.v0, tx->flagsEnc, tx->l, w12);
		for (unsigned j = 0; j < SPDR_LE_WORDS; j++)
		{
			tx->w24[j] = spdr_golay24(w12[j]);
		}
	}
	for (int j = 0; j < 3; j++)
	{
		int f = (burst * 3) + j;
		uint8_t nibble = spdr_le_nibble(tx->w24, burst, j);
		const uint8_t *clr = takeFrame(tx, f, p);
		if (clr != NULL)
		{
#if defined(SPDR_TX_LEAK_TEST)
			spdr_frame_air(((f == 7) ? leakZeroKs : tx->ks), f, clr, nibble, &out27[9 * j]);
#else
			spdr_frame_air(tx->ks, f, clr, nibble, &out27[9 * j]);
#endif
			tx->framesVoice++;
		}
		else
		{
			spdr_silence_air(tx->ks, f, nibble, &out27[9 * j]);
			tx->framesSilence++;
		}
	}
	wipe(p, sizeof(p));
	if (burst == 5)
	{
		tx->l++;
	}
}

void spdr_tx_end(spdrTx_t *tx)
{
	tx->active = false;
	barrier();
	wipe(tx, sizeof(*tx));
}

#endif /* ENABLE_SPDR */
