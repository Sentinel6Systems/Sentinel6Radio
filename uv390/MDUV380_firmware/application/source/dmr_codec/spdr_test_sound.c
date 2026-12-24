/*
 * Sentinel6 SPDR: a fixed test sound for Codec 2 (8 kHz, 16 bit), made with integer arithmetic
 * only, so the PC (host tests) and the radio (the timing test image) feed the coder exactly the
 * same samples. Not speech: two vowel-like parts (a pulse train through three formant
 * resonators, pitch moving), a hiss part (noise through one resonator), and near-silence.
 * Our own code. See include/dmr_codec/spdr_test_sound.h.
 */
#if defined(ENABLE_SPDR) || defined(SPDR_HOST_TEST)

#include "dmr_codec/spdr_test_sound.h"

static int32_t res_step(spdrTestRes_t *r, int32_t x)
{
	int64_t acc = ((int64_t)r->g * x) + ((int64_t)r->a1 * r->y1) - ((int64_t)r->a2 * r->y2);
	int32_t y = (int32_t)(acc >> 14);
	r->y2 = r->y1;
	r->y1 = y;
	return y;
}

static int16_t clip16(int32_t v)
{
	return (int16_t)((v > 32767) ? 32767 : ((v < -32768) ? -32768 : v));
}

void spdrTestSoundInit(spdrTestSound_t *s)
{
	*s = (spdrTestSound_t){ 0 };
	s->noise = 0x12345678U;
}

// Next sample. Parts (samples at 8 kHz): 0-7999 vowel "a", pitch period 64 to 88;
// 8000-11999 hiss; 12000-15999 near-silence; 16000-23999 vowel "i", pitch period 80 down to 56.
// After SPDR_TEST_SOUND_SAMPLES it starts again from the beginning (filters keep their state).
int16_t spdrTestSoundNext(spdrTestSound_t *s)
{
	static const int32_t A[3][3] = { { 26677, 15386, 507 }, { 20730, 15266, 569 }, { -10589, 14910, 754 } };
	static const int32_t I[3][3] = { { 31288, 15630, 382 }, { -7114, 15146, 631 }, { -22277, 14910, 754 } };
	static const int32_t S[3] = { -23919, 10227, 3439 };
	uint32_t n = s->n;
	int32_t out = 0;

	s->noise = (s->noise * 1664525U) + 1013904223U;
	int32_t nz = (int32_t)(s->noise >> 16) - 32768; // -32768..32767

	if ((n < 8000U) || ((n >= 16000U) && (n < 24000U)))
	{
		bool vowelA = (n < 8000U);
		uint32_t pos = vowelA ? n : (n - 16000U);
		uint32_t period = vowelA ? (64U + ((pos * 24U) / 8000U)) : (80U - ((pos * 24U) / 8000U));
		if ((s->phase == 0U) || (s->phase >= period))
		{
			s->phase = 0U;
		}
		int32_t x = (s->phase == 0U) ? 40000 : 0;
		x += (nz >> 9); // a little breath
		s->phase++;
		const int32_t (*F)[3] = vowelA ? A : I;
		for (int i = 0; i < 3; i++)
		{
			s->res[i].a1 = F[i][0];
			s->res[i].a2 = F[i][1];
			s->res[i].g = F[i][2];
			out += res_step(&s->res[i], x);
		}
		out = out * 3;
	}
	else if (n < 12000U)
	{
		s->res[3].a1 = S[0];
		s->res[3].a2 = S[1];
		s->res[3].g = S[2];
		out = res_step(&s->res[3], nz >> 2);
	}
	else
	{
		out = nz >> 10; // near-silence
		s->phase = 0U;
	}

	s->n = (n + 1U >= SPDR_TEST_SOUND_SAMPLES) ? 0U : (n + 1U);
	return clip16(out);
}

#endif
