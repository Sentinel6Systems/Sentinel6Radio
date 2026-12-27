// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// SPDR: drawing the start number from the hardware random generator (spdr_rng.h)

#include <stddef.h>
#include "spdr/spdr_rng.h"

void spdr_rng_init(spdr_rng_t *r, bool (*word)(uint32_t *w, void *ctx), void *ctx)
{
	r->word = word;
	r->c0 = NULL;
	r->ctx = ctx;
	r->have_last = false;
	r->last = 0;
}

void spdr_rng_init_c0(spdr_rng_t *r, bool (*c0)(uint64_t *c0, void *ctx), void *ctx)
{
	spdr_rng_init(r, NULL, ctx);
	r->c0 = c0;
}

static bool draw(spdr_rng_t *r, uint32_t *w)
{
	if (r->word == NULL || !r->word(w, r->ctx))
		return false;
	bool stuck = r->have_last && *w == r->last;

	r->have_last = true;
	r->last = *w;
	return !stuck;
}

bool spdr_rng_c0(spdr_rng_t *r, uint64_t *c0)
{
	uint32_t hi = 0, lo = 0;

	*c0 = 0;
	if (r != NULL && r->c0 != NULL) {
		if (r->c0(c0, r->ctx))
			return true;
		*c0 = 0;
		return false;
	}
	if (r == NULL || !draw(r, &hi) || !draw(r, &lo))
		return false;
	*c0 = ((uint64_t)hi << 32) | lo;
	return true;
}
