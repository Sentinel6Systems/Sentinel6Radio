// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Gestures from key masks (docs/ux/information-architecture.md section 2): PRESS on release before the long-press
// threshold, LONG once at the threshold, REPEAT while held after LONG for repeating keys, DOWN / UP for raw-edge keys,
// ENC_STEP (DOWN, value = detents) for the encoder. Several keys may be held at once; each is tracked on its own.
// A DTMF key (input_dtmf_digit) goes to the DTMF callback first; a hold it takes gives no gestures (radio-features.md
// 3.7).
#include <string.h>
#include "config.h"
#include "input/input_engine.h"

void input_engine_init(input_engine_t *e, const keymap_entry_t *keymap, uint8_t keymap_len, uint32_t now_ms)
{
	memset(e, 0, sizeof(*e));
	e->keymap = keymap;
	e->keymap_len = keymap_len > INPUT_KEYS_MAX ? INPUT_KEYS_MAX : keymap_len;
	e->last_activity_ms = now_ms;
}

void input_engine_set_timing(input_engine_t *e, uint16_t long_ms, uint16_t repeat_ms)
{
	e->long_ms = long_ms;
	e->repeat_ms = repeat_ms;
}

void input_engine_set_dtmf(input_engine_t *e, input_dtmf_t cb, void *ctx)
{
	e->dtmf = cb;
	e->dtmf_ctx = ctx;
}

static void send_with(input_emit_t emit, void *ctx, uint8_t action, uint8_t gesture, int8_t value, uint8_t with)
{
	if (action == ACT_NONE) {
		return;
	}
	input_event_t ev = { .action = action, .gesture = gesture, .value = value, .with = with };
	emit(&ev, ctx);
}

static void send(input_emit_t emit, void *ctx, uint8_t action, uint8_t gesture, int8_t value)
{
	send_with(emit, ctx, action, gesture, value, 0);
}

#if CONFIG_S6_KEYS
static uint8_t side_bit(const keymap_entry_t *m)
{
	return m->short_action == ACT_S6_SIDE_1 ? INPUT_WITH_SIDE_1 : m->short_action == ACT_S6_SIDE_2 ? INPUT_WITH_SIDE_2 : 0;
}

// The side buttons (s6_keys.h), before the other keys of a scan: one that goes down in the same scan is pressed with them
static void step_sides(input_engine_t *e, uint32_t held, uint32_t long_ms, uint32_t now_ms, input_emit_t emit, void *ctx)
{
	for (uint8_t i = 0; i < e->keymap_len; i++) {
		const keymap_entry_t *m = &e->keymap[i];
		input_key_t *k = &e->keys[i];
		uint8_t bit = side_bit(m);
		bool down = m->bit < 32 && (held & (1u << m->bit)) != 0;

		if (bit == 0) {
			continue;
		}
		if (down && !k->down) {
			k->down = true;
			k->long_done = false;
			k->t_down = now_ms;
			e->side_used &= (uint8_t)~bit;
			for (uint8_t j = 0; j < e->keymap_len; j++) {
				if (j != i && e->keys[j].down) {
					e->side_used |= bit | e->side;	// not alone, and a side button held is not either
				}
			}
			e->side |= bit;
			send(emit, ctx, m->short_action, GESTURE_DOWN, 0);
		} else if (!down && k->down) {
			bool alone = (e->side_used & bit) == 0;

			k->down = false;
			e->side &= (uint8_t)~bit;
			if (alone && !k->long_done) {
				send(emit, ctx, m->short_action, GESTURE_PRESS, 0);
			}
			send(emit, ctx, m->short_action, GESTURE_UP, alone && k->long_done ? 1 : 0);
		} else if (down && !k->long_done && (e->side_used & bit) == 0 && now_ms - k->t_down >= long_ms) {
			k->long_done = true;
			send(emit, ctx, m->short_action, GESTURE_LONG, 0);
		}
	}
}
#endif

void input_engine_step(input_engine_t *e, uint32_t raw, int8_t enc, uint32_t now_ms, input_emit_t emit, void *ctx)
{
	if (!e->started) {
		e->started = true;
		e->raw_prev = raw;
		e->held = 0;
		e->ignore = raw;
	}
	uint32_t stable = ~(raw ^ e->raw_prev);
	e->raw_prev = raw;
	uint32_t held = (e->held & ~stable) | (raw & stable);
	e->ignore &= held;		// a start-up key counts again once it has been released
	if (held != e->held || held != 0 || enc != 0) {
		e->last_activity_ms = now_ms;
	}
	e->held = held;
	held &= ~e->ignore;
	uint32_t long_ms = e->long_ms != 0 ? e->long_ms : INPUT_LONG_MS;
	uint32_t repeat_ms = e->repeat_ms != 0 ? e->repeat_ms : INPUT_REPEAT_MS;

#if CONFIG_S6_KEYS
	step_sides(e, held, long_ms, now_ms, emit, ctx);
#endif
	for (uint8_t i = 0; i < e->keymap_len; i++) {
		const keymap_entry_t *m = &e->keymap[i];
		input_key_t *k = &e->keys[i];
		bool down = m->bit < 32 && (held & (1u << m->bit)) != 0;

#if CONFIG_S6_KEYS
		if (side_bit(m) != 0) {
			continue;
		}
#endif
		if (down && !k->down) {
			k->down = true;
			k->long_done = false;
			k->t_down = now_ms;
			k->with = e->side;
			e->side_used |= e->side;
			char digit = e->dtmf != NULL ? input_dtmf_digit(m) : 0;
			k->dtmf = digit != 0 && e->dtmf(digit, true, e->dtmf_ctx);
			if (m->raw_edges) {
				send(emit, ctx, m->short_action, GESTURE_DOWN, 0);
			}
		} else if (k->dtmf) {
			// A DTMF hold: only its end, to the same callback (it took the down, so it is still set)
			if (!down) {
				k->down = false;
				k->dtmf = false;
				if (e->dtmf != NULL) {
					e->dtmf(input_dtmf_digit(m), false, e->dtmf_ctx);
				}
			}
		} else if (!down && k->down) {
			k->down = false;
			if (m->raw_edges) {
				// value 1: the key's long press ran before this release (a monitor key with a hold function)
				send(emit, ctx, m->short_action, GESTURE_UP, k->long_done ? 1 : 0);
			} else if (!k->long_done) {
				send_with(emit, ctx, m->short_action, GESTURE_PRESS, 0, k->with);
			} else if (CONFIG_S6_KEYS) {
				send_with(emit, ctx, m->long_action, GESTURE_UP, 1, k->with);
			}
		} else if (down && (!m->raw_edges || m->long_action != m->short_action)) {
			// A raw-edge key whose long action differs (a monitor key with a hold function, keyassign.c) gets its
			// long press too, marked with value 1, never repeated
			if (!k->long_done) {
				if (now_ms - k->t_down >= input_long_threshold(m->long_action, long_ms)) {
					k->long_done = true;
					k->t_next = now_ms + repeat_ms;
					send_with(emit, ctx, m->long_action, GESTURE_LONG, m->raw_edges ? 1 : 0, k->with);
				}
			} else if (m->repeat && !m->raw_edges && (int32_t)(now_ms - k->t_next) >= 0) {
				k->t_next += repeat_ms;
				if ((int32_t)(now_ms - k->t_next) >= 0) {	// fell behind: no burst of repeats
					k->t_next = now_ms + repeat_ms;
				}
				send_with(emit, ctx, m->long_action, GESTURE_REPEAT, 0, k->with);
			}
		}
	}

	if (enc != 0) {
		send_with(emit, ctx, ACT_ENC_STEP, GESTURE_DOWN, enc, e->side);
		e->side_used |= e->side;
	}
}
