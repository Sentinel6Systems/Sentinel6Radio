/*
 * Sentinel6 SPDR stage 3, point 5: Codec 2 1.2.0 (LGPL-2.1, unchanged, source/codec2) as the SPDR sender's encoder.
 * One encoder at a time, its allocations in a fixed area in CCM RAM that is emptied when it closes (the same scheme
 * as the timing image: peak 11,768 bytes for any one of the modes). Runs in
 * hrc6000Task only (its stack is sized for Codec 2: HR-C6000.c). See include/functions/s6_spdr_tx.h.
 */
#include "functions/s6_spdr_tx.h"

#if defined(S6_SPDR_SENDER)

#include <string.h>
#include "codec2.h"
#include "functions/s6_spdr_rx.h"

#define SPDR_C2_ARENA_BYTES  (12U * 1024U)
#define SPDR_C2_PF_BETA      0.2f // LPCPF_BETA and LPCPF_GAMMA of codec2/quantise.h, Codec 2's standard (host-tested)
#define SPDR_C2_PF_GAMMA     0.5f

static uint8_t c2Arena[SPDR_C2_ARENA_BYTES] __attribute__((section(".ccmram"), aligned(8)));
// SPDR stage 4: the receiver's decoder uses the same area; whichever side opened it last owns it (never both at once)
enum { C2_OWNER_NONE = 0, C2_OWNER_TX, C2_OWNER_RX };
static uint8_t c2Owner;
static uint32_t c2ArenaUsed;
static uint32_t c2ArenaPeak;
static bool c2ArenaFailed;
static struct CODEC2 *c2;

void *codec2_malloc(size_t size)
{
	uint32_t n = (uint32_t)((size + 7U) & ~7U);
	if ((n < size) || ((c2ArenaUsed + n) > SPDR_C2_ARENA_BYTES))
	{
		c2ArenaFailed = true;
		return NULL;
	}
	void *p = &c2Arena[c2ArenaUsed];
	c2ArenaUsed += n;
	if (c2ArenaUsed > c2ArenaPeak)
	{
		c2ArenaPeak = c2ArenaUsed;
	}
	return p;
}

void *codec2_calloc(size_t nmemb, size_t size)
{
	if ((size != 0U) && (nmemb > (SPDR_C2_ARENA_BYTES / size)))
	{
		c2ArenaFailed = true;
		return NULL;
	}
	void *p = codec2_malloc(nmemb * size);
	if (p != NULL)
	{
		memset(p, 0, nmemb * size);
	}
	return p;
}

void codec2_free(void *ptr)
{
	(void)ptr; // the area is emptied as a whole in spdrC2TxClose()
}

static void c2Close(void)
{
	c2 = NULL; // codec2_destroy() only frees into the area: the area is emptied instead
	c2Owner = C2_OWNER_NONE;
	memset(c2Arena, 0, c2ArenaUsed);
	c2ArenaUsed = 0;
	c2ArenaFailed = false;
}

static bool c2Open(uint8_t spdrRate, uint8_t owner)
{
	int mode = ((spdrRate == SPDR_RATE_3200) ? CODEC2_MODE_3200 : (spdrRate == SPDR_RATE_1600) ? CODEC2_MODE_1600 : ((spdrRate == SPDR_RATE_1200) ? CODEC2_MODE_1200 : CODEC2_MODE_2400));

	c2Close();
	c2 = codec2_create(mode);
	if ((c2 == NULL) || c2ArenaFailed || (codec2_bits_per_frame(c2) > 64) ||
			(codec2_samples_per_frame(c2) != (((spdrRate == SPDR_RATE_2400) || (spdrRate == SPDR_RATE_3200)) ? 160 : 320)))
	{
		c2Close();
		return false;
	}
	c2Owner = owner;
	return true;
}

bool spdrC2TxOpen(uint8_t spdrRate)
{
	return c2Open(spdrRate, C2_OWNER_TX);
}

bool spdrC2TxOwned(void)
{
	return ((c2 != NULL) && (c2Owner == C2_OWNER_TX));
}

int spdrC2TxSamples(void)
{
	return (spdrC2TxOwned() ? codec2_samples_per_frame(c2) : 0);
}

void spdrC2TxEncode(uint8_t *bits, const int16_t *pcm)
{
	memset(bits, 0, 8);
	if (spdrC2TxOwned())
	{
		codec2_encode(c2, bits, (short *)pcm);
	}
}

void spdrC2TxClose(void)
{
	if (c2Owner != C2_OWNER_RX)
	{
		c2Close();
	}
}

bool spdrC2RxOpen(uint8_t spdrRate)
{
	if (c2Open(spdrRate, C2_OWNER_RX) == false)
	{
		return false;
	}
	// S6 1.5.2: Codec 2's post filter stays on (its standard values), its bass boost is off: by default it lifts everything
	// under 1 kHz by 3 dB, so the consonants stay clear without it. Only the sound of this radio changes, nothing on the air.
#if defined(S6_C2_NEG_BASS)
#if defined(__arm__)
#error S6_C2_NEG_BASS is for the host test only
#endif
#else
	codec2_set_lpc_post_filter(c2, 1, 0, SPDR_C2_PF_BETA, SPDR_C2_PF_GAMMA);
#endif
	return true;
}

int spdrC2RxSamples(void)
{
	return (((c2 != NULL) && (c2Owner == C2_OWNER_RX)) ? codec2_samples_per_frame(c2) : 0);
}

void spdrC2RxDecode(int16_t *pcm, const uint8_t *bits)
{
	if ((c2 != NULL) && (c2Owner == C2_OWNER_RX))
	{
		codec2_decode(c2, (short *)pcm, bits);
	}
}

void spdrC2RxClose(void)
{
	if (c2Owner != C2_OWNER_TX)
	{
		c2Close();
	}
}

#endif /* S6_SPDR_SENDER */
