// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
/*
 * S6: Last Heard in the app, as the UV390 1.5.0 has it (its menuLastHeard.c and the hooks of s6_lastheard_radio.c).
 *
 * The list is fed from what the radio core shows: a DMR call whose caller is decoded (clear, or decrypted with the
 * channel's key), and an SPDR caller's card. A call the radio cannot decrypt is not listed. Never FM.
 *
 * The screens: the list (newest first, the name left, the age right; the last row "Clear List"; empty: "List empty"),
 * a caller's card, and "Clear List?" / "Hold Menu" (Green held 2 s erases the list and its flash). Up / Down move,
 * Green opens, Red goes back. Drawn again once a second, so the ages and the distance stay current.
 */
#include "config.h"
#if CONFIG_S6_HOME && CONFIG_S6_KEYS
#include <string.h>
#include "app/s6_lastheard_radio.h"
#include "codeplug/codeplug.h"
#include "codeplug/dmr_iddb.h"
#include "input/input.h"
#include "position/s6_geo.h"
#include "radio/beep.h"
#include "ui/fmt.h"
#include "ui/s6_home.h"
#include "ui/s6_settings.h"
#include "ui/ui_nav.h"
#include "ui/ui_s6.h"
#include "ui/ui_svc.h"

#define CLEAR_HOLD_MS	2000u

enum { HEARD_NONE, HEARD_LIST, HEARD_CARD, HEARD_CLEAR };
static uint8_t mode, focus, card;
static uint32_t now, drawn_at, hold_start;
static bool holding;

// --- The feed ---

static uint32_t fed_id, fed_at;
#if CONFIG_SPDR
static uint32_t card_seen;
static uint8_t lone_seen;
static char card_chan[S6_LH_CHAN_LEN + 1];	// the channel of the last pass, not a look at P1
#endif
static uint8_t fed_kind;
static uint32_t found_id, found_serial;	// the caller looked up last, and the codeplug it was looked up in
static char found[2][S6_LH_NAME_LEN + 1];	// ... its name in the radio's contacts and in the DMR ID database

// Every contact and the database are read for it: once a caller
static void look_up(uint32_t id)
{
	char text[DMR_IDDB_TEXT_MAX + 1];
	contact_t c;

	if (id == found_id && found_serial == codeplug_serial())
		return;
	found_id = id;
	found_serial = codeplug_serial();
	found[0][0] = found[1][0] = 0;
	if (codeplug_contact_find(id, false, &c))
		str_copy(found[0], sizeof(found[0]), c.name);
	if (dmr_iddb_lookup(id, text, sizeof(text)))
		str_copy(found[1], sizeof(found[1]), text);
}

bool ui_s6_caller(uint32_t id, const char *alias, char out[S6_NAME_MAX + 1])
{
	uint8_t order = ui_s6_settings()->contact_order;
	bool alias_first = order >= 2u && alias[0] != 0;

	look_up(id);
	// The two books in their order, the alias before or after them
	const char *book = found[order & 1u][0] != 0 ? found[order & 1u] : found[(order & 1u) ^ 1u];
	const char *name = alias_first ? alias : book[0] != 0 ? book : alias;
	bool contact = name == found[0];

	// A contact's name whole; a database entry or an alias its first word; the ID when there is none
	s6_lh_radio_name(id, name, contact, out);
	return name[0] != 0;
}

// "On" what: the channel's name, or "VFO"
static void channel_name(const radio_view_t *v, char out[S6_LH_CHAN_LEN + 1])
{
	if (v->vfo)
		str_copy(out, S6_LH_CHAN_LEN + 1, "VFO");
	else
		str_copy(out, S6_LH_CHAN_LEN + 1, v->ch.name);
}

#if CONFIG_SPDR
// A position that came without its voice and that no card shows (another caller or another channel came): its caller goes
// into the list all the same, on the channel it was heard on, which may be the last pass's
static void lone_feed(const radio_view_t *v, const char *chan)
{
	const spdr_card_lone_t *lone = &v->dmr.card_lone;
	char name[S6_LH_NAME_LEN + 1];

	if (lone->n == lone_seen)
		return;
	lone_seen = lone->n;
	if (lone->src == 0)
		return;
	ui_s6_caller(lone->src, "", name);
	s6_lh_radio_heard(now, lone->src, S6_LH_KIND_SPDR, false, name, card_chan[0] != 0 ? card_chan : chan);
	if (lone->pos == SPDR_CARD_POS_FIX)
		s6_lh_radio_position(now, lone->src, lone->lat_e7, lone->lon_e7);
}
#endif

void ui_s6_heard_feed(const radio_view_t *v, uint32_t now_ms)
{
	char name[S6_LH_NAME_LEN + 1], chan[S6_LH_CHAN_LEN + 1];

	now = now_ms;
	s6_lh_radio_tick(now_ms, v->state == RS_IDLE);
#if CONFIG_SPDR
	channel_name(v, chan);
	lone_feed(v, chan);
#if CONFIG_S6_SCAN
	if (!v->s6scan.sample)
#endif
		str_copy(card_chan, sizeof(card_chan), chan);
#endif
	if (v->ch.mode != RADIO_MODE_DMR)
		return;
#if CONFIG_SPDR
	if (v->ch.s6_type == S6_TYPE_SPDR) {
		// On an SPDR channel only the card's caller is recorded: at every change of the card
		const spdr_card_view_t *cd = &v->dmr.card;
		uint32_t n = cd->shown ? cd->seq | 0x80000000u : 0;

		if (n == card_seen)
			return;
		card_seen = n;
		if (n == 0 || cd->src == 0)
			return;
		ui_s6_caller(cd->src, "", name);
		s6_lh_radio_heard(now_ms, cd->src, S6_LH_KIND_SPDR, cd->private_call, name, chan);
		if (cd->pos == SPDR_CARD_POS_FIX)
			s6_lh_radio_position(now_ms, cd->src, cd->lat_e7, cd->lon_e7);	// the position that came with this call
		return;
	}
#endif
	const radio_dmr_call_t *c = &v->dmr.call;

	if (v->dmr.state != RDMR_RX || c->src == 0) {
		fed_id = 0;
		return;
	}
	if (c->encrypted && !c->crypt_ok) {
		// An encrypted call the radio cannot decrypt: not in Last Heard; taken in before that was known, it goes again.
		// A clear call that a channel with a key mutes is listed
		s6_lh_radio_drop(now_ms, c->src);
		fed_id = 0;
		return;
	}
	uint8_t kind = c->encrypted ? S6_LH_KIND_DMR_KEY : S6_LH_KIND_DMR;

	// While the call plays: at its start and once a second, so a position that comes later is still this call's
	if (c->src == fed_id && kind == fed_kind && (uint32_t)(now_ms - fed_at) < 1000u)
		return;
	fed_id = c->src;
	fed_kind = kind;
	fed_at = now_ms;
	ui_s6_caller(c->src, v->dmr.alias, name);
	channel_name(v, chan);
	s6_lh_radio_heard(now_ms, c->src, (s6_lh_kind_t)kind, !c->group, name, chan);
	if (c->gps_valid)
		s6_lh_radio_position(now_ms, c->src, c->gps_lat, c->gps_lon);
}

// --- The screens ---

void ui_s6_heard_open(void)
{
	mode = HEARD_LIST;
	focus = card = 0;
	holding = false;
	ui_dirty();
}

bool ui_s6_heard_is_open(void)
{
	return mode != HEARD_NONE;
}

void ui_s6_heard_close(void)
{
	if (mode != HEARD_NONE)
		ui_dirty();
	mode = HEARD_NONE;
	holding = false;
}

void ui_s6_heard_let_go(void)
{
	holding = false;
}

static uint8_t rows(void)
{
	uint8_t n = s6_lh_radio_list()->count;

	return (uint8_t)(n > 0 ? n + 1 : 1);
}

bool ui_s6_heard_key(const input_event_t *ev)
{
	const s6_lh_t *lh = s6_lh_radio_list();
	uint8_t a = ev->action, g = ev->gesture;
	bool step = g == GESTURE_PRESS || g == GESTURE_REPEAT || (a == ACT_ENC_STEP && g == GESTURE_DOWN);
	int dir = a == ACT_NAV_DOWN ? 1 : a == ACT_NAV_UP ? -1 : a == ACT_ENC_STEP ? (ev->value > 0 ? 1 : -1) : 0;

	if (mode == HEARD_NONE)
		return false;
	if (a == ACT_PTT || a == ACT_MONITOR || a == ACT_TONE_BURST)
		return false;		// the radio's; the list is there again after the over
	ui_dirty();
	if (mode == HEARD_CLEAR) {
		if (a == ACT_BACK && g == GESTURE_PRESS) {
			holding = false;
			mode = HEARD_LIST;
			ui_s6_list_tone(false);
		} else if (a == ACT_SELECT && g == GESTURE_LONG) {
			holding = true;		// held since the long press time ago
			hold_start = now - input_long_ms();
		} else if (a == ACT_SELECT && g == GESTURE_UP) {
			holding = false;	// let go before the end: nothing is erased
		} else if (a != ACT_SELECT) {
			ui_s6_dead_key(ev);
		}
		return true;
	}
	// The keys' tones as on the UV390 (menuLastHeard.c): every key press has the key's tone, Up and Down that leave the
	// list's mark on the first line that line's tone, "List empty" the error tone. The knob is a key like the others
	bool tone = a == ACT_ENC_STEP ? step : g == GESTURE_PRESS || g == GESTURE_REPEAT;

	if (mode == HEARD_CARD) {
		if (a == ACT_BACK && g == GESTURE_PRESS) {
			mode = HEARD_LIST;
		} else if (dir != 0 && step && lh->count > 0) {
			if (dir < 0 ? card > 0 : card + 1 < lh->count)	// stops at both ends
				card = (uint8_t)(card + dir);
			focus = card;
		} else {
			if (lh->count == 0 || (a != ACT_NAV_UP && a != ACT_NAV_DOWN))	// (held, these two have their tones)
				ui_s6_dead_key(ev);
			return true;
		}
		if (tone)
			ui_s6_list_tone(false);
		return true;
	}
	if (dir != 0 && step) {
		// The list stops at its ends (the UV390's menuSystemMenuIncrement); the cards go round
		if (dir > 0 ? focus + 1u < rows() : focus > 0)
			focus = (uint8_t)(focus + dir);
		if (tone)
			ui_s6_list_tone(focus == 0);
		return true;
	}
	bool green = a == ACT_SELECT && (g == GESTURE_PRESS || g == GESTURE_LONG);

	if (!(green && lh->count != 0) && !(a == ACT_BACK && g == GESTURE_PRESS)) {
		if (a != ACT_NAV_UP && a != ACT_NAV_DOWN)
			ui_s6_dead_key(ev);	// Green on "List empty" too: nothing to open
		return true;
	}
	ui_s6_list_tone(false);
	if (green) {
		if (focus >= lh->count) {
			mode = HEARD_CLEAR;	// opened on Green's release: the hold starts with the next press
			holding = false;
		} else {
			mode = HEARD_CARD;
			card = focus;
		}
	} else if (a == ACT_BACK && g == GESTURE_PRESS) {
		ui_s6_heard_close();
	}
	return true;
}

bool ui_s6_heard_tick(uint32_t now_ms)
{
	now = now_ms;
	if (mode == HEARD_NONE)
		return false;
	if (mode == HEARD_CLEAR && holding && (uint32_t)(now - hold_start) >= CLEAR_HOLD_MS) {
		holding = false;
		s6_lh_radio_clear();
		focus = 0;
		mode = HEARD_LIST;
		return true;
	}
	return (uint32_t)(now - drawn_at) >= 1000u;	// the ages and the distance, once a second
}

static char age_text[12];

static void list_row(uint8_t i, const char **text, const char **age)
{
	const s6_lh_t *lh = s6_lh_radio_list();
	uint32_t secs;

	*age = "";
	if (lh->count == 0) {
		*text = "List empty";
	} else if (i >= lh->count) {
		*text = "Clear List";
	} else {
		*text = lh->e[i].name;
		if (s6_lh_age(lh, i, now, s6_lh_radio_rtc(now), &secs)) {
			s6_lh_age_text(secs, age_text, sizeof(age_text));
			*age = age_text;
		}
	}
}

static void card_draw(bool night)
{
	static char heard[32], on[S6_LH_CHAN_LEN + 4], strip[S6_GEO_STRIP_SIZE], pos[S6_GEO_LINE_SIZE];
	const s6_lh_t *lh = s6_lh_radio_list();
	const s6_lh_entry_t *e = &lh->e[card];
	uint32_t secs;
	sbuf_t b;

	sb_init(&b, heard, sizeof(heard));
	if (s6_lh_age(lh, card, now, s6_lh_radio_rtc(now), &secs)) {
		s6_lh_age_text(secs, age_text, sizeof(age_text));
		sb_str(&b, "Heard ");
		sb_str(&b, age_text);
		sb_str(&b, " ago");
	} else {
		sb_str(&b, "Heard: time unknown");
	}
	sb_init(&b, on, sizeof(on));
	if (e->chan[0] != 0) {
		sb_str(&b, "On ");
		sb_str(&b, e->chan);
	}
	str_copy(pos, sizeof(pos), "---");
	str_copy(strip, sizeof(strip), "---");
	if (e->flags & S6_LH_F_POS) {
		bool metric;
		uint8_t bearing, coord;

		ui_s6_location_settings(&metric, &bearing, &coord);
		if (!ui_s6_distance_line(e->lat, e->lon, strip))
			str_copy(strip, sizeof(strip), "---");
		s6_geo_format_line(s6_coord_from_byte(coord), (double)e->lat / 1e7, (double)e->lon / 1e7, pos);
	}
	s6_heard_card_draw(night, e->name, e->id, heard, on, pos, strip);
}

bool ui_s6_heard_draw(void)
{
	bool night = ui_theme_get() == UI_THEME_NIGHT;
	const s6_lh_t *lh = s6_lh_radio_list();

	if (mode == HEARD_NONE)
		return false;
	drawn_at = now;
	if (mode == HEARD_CARD && card >= lh->count)
		mode = HEARD_LIST;	// the caller went (30 days, or the list was cleared)
	if (focus >= rows())
		focus = (uint8_t)(rows() - 1);
	if (mode == HEARD_CARD)
		card_draw(night);
	else if (mode == HEARD_CLEAR)
		s6_heard_clear_draw(night);
	else
		s6_heard_list_draw(night, rows(), focus, list_row);
	return true;
}
#endif
