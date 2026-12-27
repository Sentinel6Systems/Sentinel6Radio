// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR: where the start number c0 of an over comes from. Two ways, fixed
 * per radio type:
 *
 *   - a chip with a hardware random generator gives 64 bits of it for every over (the word function);
 *   - a chip that has none, the HR_C7000 of the DM-32 and the DB25, makes c0 from the serial number and a saved
 *     call counter (the c0 function; spdr_start.h, protocol 7.4.1).
 *
 * There is no fallback behind either: no timer, clock or software generator. A source that fails gives no number and
 * the over is refused ("SPDR Error").
 */
#ifndef S6_SPDR_RNG_H
#define S6_SPDR_RNG_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	// 32 bits from the hardware generator. False: not ready in time, or it reports an error
	bool (*word)(uint32_t *w, void *ctx);
	void *ctx;
	// The radio's own way to a whole start number, in place of the word function. False: none now
	bool (*c0)(uint64_t *c0, void *ctx);
	bool have_last;
	uint32_t last;		// the word before: the same one again means a stuck generator
} spdr_rng_t;

// word NULL: this radio has no generator
void spdr_rng_init(spdr_rng_t *r, bool (*word)(uint32_t *w, void *ctx), void *ctx);
// A radio that makes whole start numbers itself (7.4.1)
void spdr_rng_init_c0(spdr_rng_t *r, bool (*c0)(uint64_t *c0, void *ctx), void *ctx);
// A start number. False: *c0 is 0 and must not be used
bool spdr_rng_c0(spdr_rng_t *r, uint64_t *c0);

#endif
