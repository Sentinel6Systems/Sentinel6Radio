// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the radio's magnetic model (s6_wmm.h) in RAM: the one in use, and a second one to check the next in. The start-up
// task and then only the cable's task change them; the UI reads through one pointer, set when a model is complete.
#include "config.h"
#if CONFIG_S6_HOME || CONFIG_S6_CODEPLUG
#include <stddef.h>
#include "position/s6_wmm.h"
#include "board.h"
#include "storage/storage.h"

static s6_wmm_t models[2];
static s6_wmm_work_t work;
static const s6_wmm_t *volatile in_use;

static uint32_t place(unsigned i)
{
	const hal_flash_map_t *m = storage_map();

	return m != NULL ? m->s6_model_addr[i] : 0;
}

static s6_wmm_t *spare(void)
{
	return in_use == &models[0] ? &models[1] : &models[0];
}

bool s6_wmm_is_block(uint32_t addr)
{
	return addr != 0 && (addr == place(0) || addr == place(1));
}

// The block at place i, checked into the spare model
static bool look(unsigned i, uint8_t *buf)
{
	return place(i) != 0 && board.flash->read(place(i), buf, S6_WMM_USED) && s6_wmm_check(buf, spare(), &work) == S6_WMM_OK;
}

void s6_wmm_load(void)
{
	uint8_t *buf = storage_buffer_acquire();
	uint32_t sequence[2] = { 0, 0 };
	bool good[2] = { false, false };

	if (buf == NULL)
		return;
	for (unsigned i = 0; i < 2; i++) {
		good[i] = look(i, buf);
		sequence[i] = spare()->sequence;
	}
	unsigned best = good[1] && (!good[0] || (int32_t)(sequence[1] - sequence[0]) > 0) ? 1 : 0;
	if (!good[best])
		in_use = NULL;
	else if (look(best, buf))
		in_use = spare();
	storage_buffer_release();
}

bool s6_wmm_may_write(const uint8_t *block)
{
	return s6_wmm_check(block, spare(), &work) == S6_WMM_OK;
}

const s6_wmm_t *s6_wmm_model(void)
{
	return in_use;
}
#endif
