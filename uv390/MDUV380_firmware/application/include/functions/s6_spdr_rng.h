/*
 * Sentinel6 1.3.55: the SPDR random start number c0 from the STM32 hardware random generator (SPDR guide R50, R55,
 * R55a, R55b; protocol 7.1; open point T13).
 *
 * The checks are pure and header only, over a small register interface, so the host test
 * runs them against fake registers. The radio's interface is in source/functions/s6_spdr_rng.c.
 *
 * Rules:
 * - Start (and every reset): the generator is switched off, its two latched error flags are cleared, it is switched
 *   on again, and its first word is read and never used (the STM32 manual: only to compare with the next).
 * - Each word: wait for "data ready", at most S6_RNG_WAIT_LOOPS reads of the status register (well under 1 ms;
 *   a word takes about 1 us). Any of the seed and clock error flags (SECS, CECS, and the latched SEIS, CEIS),
 *   before or after the read, refuses the word. A word equal to the word before it is refused (the manual's
 *   continuous test).
 * - c0 = two words. A third word is drawn after them and kept only for the next comparison, so no part of a
 *   call's c0 stays in RAM after the draw.
 * - Any refusal: nothing is returned (c0 zeroed), the generator is reset, and the caller sends nothing ("SPDR
 *   Error"). There is no timer, counter, clock or software fall-back anywhere.
 * - 1.3.56: a draw
 *   refused by the generator is drawn again after the reset, up to S6_RNG_REFUSALS_MAX refusals; only then the
 *   caller gets the refusal ("SPDR Error"). The refused words are never used. Each refusal's reason and status bits
 *   are kept (for the test image's report; nothing else reads them).
 * - 1.3.58 (in the test run the one refusal was the clock flag CEIS on the first draw):
 *   after every system clock change the next draw restarts the generator, so the flag latched by the change is
 *   cleared without a refusal (s6RngClockChanged).
 */
#ifndef _S6_SPDR_RNG_H_
#define _S6_SPDR_RNG_H_

#include <stdbool.h>
#include <stdint.h>

#define S6_RNG_SR_DRDY    0x01U
#define S6_RNG_SR_CECS    0x02U
#define S6_RNG_SR_SECS    0x04U
#define S6_RNG_SR_CEIS    0x20U
#define S6_RNG_SR_SEIS    0x40U
#define S6_RNG_SR_FAULT   (S6_RNG_SR_CECS | S6_RNG_SR_SECS | S6_RNG_SR_CEIS | S6_RNG_SR_SEIS)
#define S6_RNG_WAIT_LOOPS 4000
#define S6_RNG_REFUSALS_MAX 3   // 1.3.56: refusals in one draw before the caller is refused

// 1.3.56: why a word was refused (s6Rng_t.reason); S6_RNG_R_IN_START is added when it happened while (re)starting
#define S6_RNG_R_NONE         0U
#define S6_RNG_R_NOT_READY    1U   // no "data ready" within S6_RNG_WAIT_LOOPS status reads
#define S6_RNG_R_FAULT_BEFORE 2U   // a seed or clock error flag before the read
#define S6_RNG_R_FAULT_AFTER  3U   // a seed or clock error flag just after the read
#define S6_RNG_R_REPEAT       4U   // the word equals the word before it
#define S6_RNG_R_IN_START     0x80U

typedef struct
{
	uint32_t (*readSr)(void);
	uint32_t (*readDr)(void);
	void (*clearErrors)(void);   // writes 0 to SEIS and CEIS
	void (*enable)(bool on);     // RNGEN
} s6RngIo_t;

typedef struct
{
	uint32_t last;    // the word before (never a c0 word)
	bool started;     // the first word after a start has been read and put aside
	uint8_t reason;   // 1.3.56: the last refusal's reason (S6_RNG_R_*)
	uint8_t sr;       // 1.3.56: the status register at that refusal (low 8 bits)
} s6Rng_t;

// One word, with the error checks before and after the read.
static inline bool s6RngRaw(const s6RngIo_t *io, s6Rng_t *st, uint32_t *w)
{
	uint32_t sr = 0U;
	for (int i = 0; i < S6_RNG_WAIT_LOOPS; i++)
	{
		sr = io->readSr();
#if !defined(S6_RNG_NEG_NO_ERROR_CHECK)
		if ((sr & S6_RNG_SR_FAULT) != 0U)
		{
			st->reason = S6_RNG_R_FAULT_BEFORE;
			st->sr = (uint8_t)sr;
			return false;
		}
#endif
		if ((sr & S6_RNG_SR_DRDY) != 0U)
		{
			*w = io->readDr();
#if !defined(S6_RNG_NEG_NO_ERROR_CHECK)
			sr = io->readSr();
			if ((sr & S6_RNG_SR_FAULT) != 0U)
			{
				*w = 0U;
				st->reason = S6_RNG_R_FAULT_AFTER;
				st->sr = (uint8_t)sr;
				return false;
			}
#endif
			return true;
		}
	}
	st->reason = S6_RNG_R_NOT_READY;
	st->sr = (uint8_t)sr;
	return false; // never ready
}

// Start or restart: off, errors cleared, on; the first word is read and put aside (never used).
static inline bool s6RngStart(const s6RngIo_t *io, s6Rng_t *st)
{
	io->enable(false);
	io->clearErrors();
	io->enable(true);
	st->last = 0U;
#if defined(S6_RNG_NEG_USE_FIRST_WORD)
	st->started = true;
#else
	st->started = s6RngRaw(io, st, &st->last);
	if (st->started == false)
	{
		st->reason |= S6_RNG_R_IN_START;
	}
#endif
	return st->started;
}

// 1.3.58: the system clock was changed (Eco <-> normal speed, clockManagerSetRunMode). The generator's 48 MHz clock
// comes from the PLL that the change rebuilds, so it stops for a moment and the latched clock error flag CEIS is set
// (a bench test run: its one refusal in 1,000,000 was CEIS alone, on the first draw). The next draw starts
// the generator again (off, flags cleared, on, the first word put aside) instead of being refused once. A clock error
// that is still there (CECS) is still refused; the start never skips a check.
static inline void s6RngClockChanged(s6Rng_t *st)
{
#if defined(S6_RNG_NEG_NO_CLOCK_RESTART)
	(void)st;
#else
	st->started = false;
#endif
}

// One checked word.
static inline bool s6RngWord(const s6RngIo_t *io, s6Rng_t *st, uint32_t *w)
{
	if ((st->started == false) && (s6RngStart(io, st) == false))
	{
		return false;
	}
	if (s6RngRaw(io, st, w) == false)
	{
		return false;
	}
#if !defined(S6_RNG_NEG_NO_REPEAT_CHECK)
	if (*w == st->last)
	{
		*w = 0U;
		st->reason = S6_RNG_R_REPEAT;
		st->sr = 0U;
		return false;
	}
#endif
	st->last = *w;
	return true;
}

// c0: 8 bytes from two words (high byte first). False: c0 is zero, the generator has been reset.
static inline bool s6RngDraw64(const s6RngIo_t *io, s6Rng_t *st, uint8_t c0[8])
{
	uint32_t w[3] = { 0U, 0U, 0U };
	bool ok = (s6RngWord(io, st, &w[0]) && s6RngWord(io, st, &w[1]) && s6RngWord(io, st, &w[2]));

	for (int i = 0; i < 8; i++)
	{
		c0[i] = (ok ? (uint8_t)(w[i / 4] >> (24 - (8 * (i % 4)))) : 0U);
	}
	((volatile uint32_t *)w)[0] = 0U; // the c0 words are wiped; w[2] is st->last, not part of c0
	((volatile uint32_t *)w)[1] = 0U;
	if (ok == false)
	{
#if !defined(S6_RNG_NEG_NO_RESET)
		uint8_t reason = st->reason, sr = st->sr; // the refusal's own reason, not the restart's
		st->started = false;
		(void)s6RngStart(io, st);
		st->reason = reason;
		st->sr = sr;
#endif
	}
	return ok;
}

// 1.3.56: a draw for a PTT. A refused draw (the generator already reset) is drawn again, up to
// S6_RNG_REFUSALS_MAX refusals; *refusals (may be NULL) gets how many there were. False: refused that many times.
static inline bool s6RngDraw64Retry(const s6RngIo_t *io, s6Rng_t *st, uint8_t c0[8], int *refusals)
{
	int n = 0;
	bool ok = false;
#if defined(S6_RNG_NEG_NO_RETRY)
	const int maxRefusals = 1;
#else
	const int maxRefusals = S6_RNG_REFUSALS_MAX;
#endif
	while ((ok == false) && (n < maxRefusals))
	{
		ok = s6RngDraw64(io, st, c0);
		if (ok == false)
		{
			n++;
		}
	}
	if (refusals != NULL)
	{
		*refusals = n;
	}
	return ok;
}

#if !defined(S6_RNG_HOST_TEST)
void s6SpdrRngInit(void);                 // start-up: clock on, the generator started (R55b)
bool s6SpdrRandom64(void *ctx, uint8_t c0[8]); // the draw for spdr_call_setup_draw(); ctx unused
void s6SpdrRngClockChanged(void);           // 1.3.58: called after every system clock change (clockManager.c)
#if defined(S6_RNG_DIAG)
bool s6SpdrRngDiagDraw(uint8_t c0[8], uint8_t *reason, uint8_t *sr); // TEST-ONLY RNGD2: no retry; 0x7F = no reason kept
#endif
#endif

#endif
