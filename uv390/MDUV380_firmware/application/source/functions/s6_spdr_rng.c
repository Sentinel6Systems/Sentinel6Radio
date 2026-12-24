/*
 * Sentinel6 1.3.55: the radio's side of the SPDR random start number (include/functions/s6_spdr_rng.h).
 * The RNG runs from the 48 MHz PLL output in both clock settings of this firmware, so its clock-error rule (RNG
 * clock at least HCLK/16) is met; a clock error is still checked on every word.
 */
#if defined(ENABLE_SPDR)

#include "main.h"
#include "functions/s6_spdr_rng.h"

static s6Rng_t s6Rng;

static uint32_t rngReadSr(void)
{
	return RNG->SR;
}

static uint32_t rngReadDr(void)
{
	return RNG->DR;
}

static void rngClearErrors(void)
{
	RNG->SR = 0U; // SEIS and CEIS are cleared by writing 0; the other bits are read only
}

static void rngEnable(bool on)
{
	if (on)
	{
		RNG->CR |= RNG_CR_RNGEN;
	}
	else
	{
		RNG->CR &= ~RNG_CR_RNGEN;
	}
}

static const s6RngIo_t s6RngIo = { rngReadSr, rngReadDr, rngClearErrors, rngEnable };

void s6SpdrRngInit(void)
{
	RCC->AHB2ENR |= RCC_AHB2ENR_RNGEN;
	(void)RCC->AHB2ENR;
	(void)s6RngStart(&s6RngIo, &s6Rng); // a failure here is retried at the first draw
}

// 1.3.58: the next draw restarts the generator (the clock change latched CEIS); see s6RngClockChanged
void s6SpdrRngClockChanged(void)
{
	s6RngClockChanged(&s6Rng);
}

bool s6SpdrRandom64(void *ctx, uint8_t c0[8])
{
	(void)ctx;
	RCC->AHB2ENR |= RCC_AHB2ENR_RNGEN;
	return s6RngDraw64Retry(&s6RngIo, &s6Rng, c0, NULL); // 1.3.56: up to S6_RNG_REFUSALS_MAX refusals, each after a reset
}

#if defined(S6_RNG_DIAG)
// TEST-ONLY (the random generator test image): one draw without the PTT's retry, so that
// each refusal is seen with its reason (S6_RNG_R_*) and the status bits; a refused c0 is zero and never used.
bool s6SpdrRngDiagDraw(uint8_t c0[8], uint8_t *reason, uint8_t *sr)
{
	bool ok;

	RCC->AHB2ENR |= RCC_AHB2ENR_RNGEN;
	s6Rng.reason = S6_RNG_R_NONE;
	s6Rng.sr = 0U;
	ok = s6RngDraw64(&s6RngIo, &s6Rng, c0);
	*reason = (ok ? S6_RNG_R_NONE : ((s6Rng.reason != S6_RNG_R_NONE) ? s6Rng.reason : 0x7FU));
	*sr = (ok ? 0U : s6Rng.sr);
	return ok;
}
#endif

#endif
