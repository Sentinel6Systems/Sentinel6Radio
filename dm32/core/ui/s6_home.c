// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the home screens, drawn (s6_home.h)
#include "config.h"
#if CONFIG_S6_HOME
#include <string.h>
#include "ui/s6_home.h"
#include "ui/gfx.h"
#include "ui/font.h"
#include "ui/fmt.h"
#include "ui/s6_icons.h"
#include "ui/s6_brand.h"
#include "ui/s6_brand_tall.h"
#include "ui/s6_menu.h"

// --- Colors: day, night ---
enum { BG, CARD, TEXT, DIM, GREEN, BLUE, AMBER, RED, VIOLET, GREY, TRACK, NOISE, MAGENTA, SELECT, VALUE, DECOR, BOX, COLORS };
#define C24(x)	RGB565((x) >> 16 & 0xFFu, (x) >> 8 & 0xFFu, (x) & 0xFFu)
static const color_t colors[COLORS][2] = {
	[BG] = { C24(0x0A0E13u), C24(0x000000u) },	[CARD] = { C24(0x161D27u), C24(0x160000u) },
	[TEXT] = { C24(0xF2F5F8u), C24(0xE00000u) },	[DIM] = { C24(0x8492A3u), C24(0x780000u) },
	[GREEN] = { C24(0x35D07Fu), C24(0xC00000u) },	[BLUE] = { C24(0x3BA7FFu), C24(0x903000u) },
	[AMBER] = { C24(0xFFB020u), C24(0xD00000u) },	[RED] = { C24(0xFF4D4Du), C24(0xFF5000u) },
	[VIOLET] = { C24(0xC040FFu), C24(0xB00040u) },	[GREY] = { C24(0x3A4656u), C24(0x400000u) },
	[TRACK] = { C24(0x232D3Au), C24(0x240000u) },	[NOISE] = { C24(0x55657Au), C24(0x580000u) },
	[MAGENTA] = { C24(0xF25CD9u), C24(0xE0187Eu) },
	// The menus (the UV390's theme: the selected row, a value, the lines). A menu page uses nine colors
	[SELECT] = { C24(0x2B7FD0u), C24(0x500000u) },	[VALUE] = { C24(0xFFB000u), C24(0xFF5000u) },
	[DECOR] = { C24(0x2A8FAAu), C24(0x700000u) },
	[BOX] = { C24(0x0C2A3Au), C24(0x200000u) },	// a box's inside
};
static bool night;
static color_t col(uint8_t c) { return colors[c][night]; }

// --- Layouts ---
typedef struct { int16_t x, y, w, h; } box_t;
typedef struct {
	const font_t *small, *medium, *reduced, *big;
	bool tall;
	int16_t w;
	uint8_t scale;				// of the UV390's status bar and its icons
	int16_t badge_h, row2_y;		// row2_y 0: one row; what has no room in it is left out, as on the UV390
	box_t card;
	uint8_t radius, edge;
	int16_t left, room;			// names
	int16_t col_x, col_y0, col_step, col_top, col_end;
	int16_t top_y, name_y, line1_y, line2_y, freq_y, mhz_dy, key_x, key_y, no_key_step;
	int16_t vfo_freq_y, vfo_key_y, vfo_line, detail_y;
	int16_t caller_y, caller_id_y, call_line1_y, call_line2_y;
	int16_t zone_y, place_y;
	box_t sig, tot, mic;
	int16_t time_y, hold_h;
} layout_t;

static const layout_t wide = {
	.small = &font_aa_6x12, .medium = &font_aa_8x16, .reduced = &font_aa_12x24, .big = FONT_AA_LARGEST,
	.w = 160, .scale = 1, .badge_h = 12,
	.card = { 3, 17, 154, 68 }, .radius = 5, .edge = 4, .left = 13, .room = 110,
	.col_x = 127, .col_y0 = 68, .col_step = 14, .col_top = 23, .col_end = 78,
	.top_y = 19, .name_y = 24, .line1_y = 25, .line2_y = 42, .freq_y = 63, .mhz_dy = 3, .key_x = 139, .key_y = 21, .no_key_step = 9,
	.vfo_freq_y = 31, .vfo_key_y = 37, .vfo_line = 33, .detail_y = 64, .caller_y = 31, .caller_id_y = 47, .call_line1_y = 59, .call_line2_y = 71,
	.zone_y = 94, .place_y = 97, .sig = { 4, 113, 152, 8 }, .tot = { 4, 93, 152, 4 }, .mic = { 4, 101, 152, 4 },
	.time_y = 109, .hold_h = 2,
};
static const layout_t tall = {
	.small = &font_aa_8x16, .medium = &font_aa_12x24, .reduced = FONT_AA_LARGEST, .big = &font_aa_26x52,
	.tall = true, .w = 220, .scale = 2, .badge_h = 24, .row2_y = 28,
	.card = { 4, 54, 212, 158 }, .radius = 7, .edge = 6, .left = 18, .room = 156,
	.col_x = 178, .col_y0 = 188, .col_step = 24, .col_top = 96, .col_end = 206,
	.top_y = 62, .name_y = 88, .line1_y = 94, .line2_y = 122, .freq_y = 164, .mhz_dy = 7, .key_x = 180, .key_y = 62, .no_key_step = 18,
	.vfo_freq_y = 102, .vfo_key_y = 92, .vfo_line = 84, .detail_y = 164,
	.caller_y = 86, .caller_id_y = 116, .call_line1_y = 142, .call_line2_y = 164,
	.zone_y = 230, .place_y = 237, .sig = { 4, 272, 212, 18 }, .tot = { 4, 228, 212, 5 }, .mic = { 4, 240, 212, 10 },
	.time_y = 258, .hold_h = 5,
};

// Text of up to three parts: before, a number, after (no printf: its stack is larger than the UI task's)
static const char *text(char *s, size_t len, const char *before, uint32_t n, const char *after)
{
	sbuf_t b;

	sb_init(&b, s, len);
	sb_str(&b, before);
	sb_u32(&b, n, 1);
	sb_str(&b, after);
	return s;
}

// An icon of the shared set at this screen's size, never a smaller one enlarged. Returns its width
static int icon(const layout_t *l, int which, int x, int y, color_t c)
{
	const s6_icon_t *i = &s6_icons[l->scale - 1][which];

	for (int r = 0; r < i->h; r++)
		for (int k = 0; k < i->w; k++)
			if (i->row[r] & (0x80000000u >> k))
				gfx_pixel(x + k, y + r, c);
	return i->w;
}

static int icon_w(const layout_t *l, int which)
{
	return s6_icons[l->scale - 1][which].w;
}

// A filled box with corners of radius r
static void round_box(int x, int y, int w, int h, int r, color_t c)
{
	for (int i = 0; i < r; i++) {
		int cut = r;

		// The circle's edge at this row, from the middle of the pixels
		while (cut > 0 && (2 * (r - cut) + 1) * (2 * (r - cut) + 1) + (2 * (r - i) - 1) * (2 * (r - i) - 1) <= 4 * r * r)
			cut--;
		gfx_hline(x + cut, y + i, w - 2 * cut, c);
		gfx_hline(x + cut, y + h - 1 - i, w - 2 * cut, c);
	}
	gfx_fill(x, y + r, w, h - 2 * r, c);
}

static void right_text(const font_t *f, int x, int y, const char *s, color_t c)
{
	gfx_text(f, x - gfx_text_width(f, s), y, s, c);
}

static void centre(const font_t *f, int x, int w, int y, const char *s, color_t c)
{
	gfx_text(f, x + (w - gfx_text_width(f, s)) / 2, y, s, c);
}

static color_t mode_color(const s6_home_view_t *v)
{
	return col(v->mode == S6_MODE_SPDR ? VIOLET : v->mode == S6_MODE_DMR ? BLUE : GREEN);
}

// A pill of the badge's height; returns its width
static int pill(const layout_t *l, int x, int y, const char *s, color_t c)
{
	int pad = 4 * l->scale, w = gfx_text_width(l->small, s) + 2 * pad;

	round_box(x, y, w, l->badge_h, 3 * l->scale, c);
	gfx_text(l->small, x + pad, y + (l->badge_h - l->small->h) / 2, s, col(BG));
	return w;
}

// The room right of the Direct / Duplex icon, and on a tall screen a second row. The order stays: after an item that went
// to the second row no later one goes back to the first
typedef struct {
	int x[2], end[2], y[2], rows, row;
} bar_t;

static bool bar_place(bar_t *b, int w, int gap, int *x, int *y)
{
	for (int r = b->row; r < b->rows; r++)
		if (b->x[r] + w <= b->end[r]) {
			b->row = r;
			*x = b->x[r];
			*y = b->y[r];
			b->x[r] += w + (r == 0 ? gap : gap / 2);	// closer in the second row: all of them fit there at once
			return true;
		}
	return false;
}

// The UV390's status bar, every position times the scale
static void status_bar(const layout_t *l, const s6_home_view_t *v)
{
	static const char *const badge[] = { "FM", "DMR", "SPDR" };
	const char *mode = v->mode == S6_MODE_SPDR && v->both_slots ? "SPDR+" : badge[v->mode <= S6_MODE_SPDR ? v->mode : 0];
	int s = l->scale, x = 2 * s, ix, iy, right = l->w - 2 * s, text_y = (14 * s - l->small->h) / 2;
	char pct[8];

	if (!v->no_battery) {
		uint8_t p = v->battery_pct > 100 ? 100 : v->battery_pct;
		int bx = l->w - 10 * s, full = 9 * s * p / 100;

		icon(l, ICON_BATTERY, bx, s, col(p <= 10 ? RED : TEXT));
		full = full < 1 ? 1 : full;
		gfx_fill(bx + s, 12 * s - full, 5 * s, full, col(p <= 15 ? RED : p <= 35 ? AMBER : GREEN));
		text(pct, sizeof(pct), "", p, "%");
		right = bx - 3 * s;
		right_text(l->small, right, text_y, pct, col(TEXT));
		right -= gfx_text_width(l->small, pct) + 5 * s;
	}
	color_t ant = col(v->tx ? RED : v->rx ? GREEN : DIM);
	x += icon(l, ICON_ANTENNA, x, s, ant);
	if (v->tx)
		icon(l, ICON_ARROW_UP, x + s, 2 * s, ant);
	else if (v->rx)
		icon(l, ICON_ARROW_DOWN, x + s, 4 * s, ant);
	x += 8 * s;
	x += pill(l, x, s, mode, mode_color(v)) + 4 * s;
	x += icon(l, v->duplex ? ICON_DUPLEX : ICON_DIRECT, x, 2 * s, col(DIM)) + 4 * s;

	bar_t b = { .x = { x, 2 * s }, .end = { right, l->w - 2 * s }, .y = { 0, l->row2_y }, .rows = l->row2_y != 0 ? 2 : 1 };
	if (v->scan && bar_place(&b, 15 * s, 4 * s, &ix, &iy)) {
		icon(l, ICON_SCAN, ix, iy + s, col(TEXT));
		if (v->scan_dot)
			icon(l, ICON_SCAN_DOT, ix + 12 * s, iy + 10 * s, col(BLUE));
	}
	if (v->monitor && bar_place(&b, icon_w(l, ICON_MONITOR), 4 * s, &ix, &iy))
		icon(l, ICON_MONITOR, ix, iy + 2 * s, col(TEXT));
	if (v->locked && bar_place(&b, icon_w(l, ICON_LOCK), 4 * s, &ix, &iy))
		icon(l, ICON_LOCK, ix, iy + 2 * s, col(TEXT));
	if (v->gps != S6_GPS_NONE && bar_place(&b, icon_w(l, ICON_GPS), 4 * s, &ix, &iy))
		icon(l, ICON_GPS, ix, iy + s, col(v->gps == S6_GPS_FIX ? GREEN : NOISE));
	if (v->tg_override != NULL && bar_place(&b, gfx_text_width(l->small, v->tg_override) + 8 * s, 4 * s, &ix, &iy))
		pill(l, ix, iy + s, v->tg_override, col(AMBER));
	if (v->letters != NULL && v->letters[0] != 0 && bar_place(&b, gfx_text_width(l->small, v->letters), 0, &ix, &iy))
		gfx_text(l->small, ix, iy + text_y, v->letters, col(AMBER));
}

s6_size_t s6_name_size(const char *name, int room, const uint8_t w[3], uint8_t *chars)
{
	int n = (int)strlen(name);

	while (n > 0 && name[n - 1] == ' ')
		n--;
	*chars = 0;
	for (int i = 0; i < 3; i++)
		if (n * w[i] <= room)
			return (s6_size_t)i;
	int most = room / w[2];

	// The last space that leaves both lines short enough, else as many as fit
	for (int i = most; i > 0; i--)
		if (name[i] == ' ' && n - i - 1 <= most) {
			*chars = (uint8_t)i;
			return S6_SIZE_TWO_LINES;
		}
	*chars = (uint8_t)most;
	return S6_SIZE_TWO_LINES;
}

static void name_text(const layout_t *l, const char *name, color_t c)
{
	const uint8_t w[3] = { l->big->w, l->reduced->w, l->medium->w };
	const font_t *const f[3] = { l->big, l->reduced, l->medium };
	char one[S6_NAME_MAX + 1], *two;
	uint8_t n;

	str_copy(one, sizeof(one), name);
	s6_size_t size = s6_name_size(one, l->room, w, &n);
	if (size != S6_SIZE_TWO_LINES) {
		gfx_text(f[size], l->left, l->name_y + (l->big->h - f[size]->h) / 2, one, c);
		return;
	}
	two = &one[n];
	while (*two == ' ')
		two++;
	gfx_text(l->medium, l->left, l->line2_y, two, c);
	one[n] = 0;
	gfx_text(l->medium, l->left, l->line1_y, one, c);
}

static void freq_text(char *s, size_t len, uint32_t hz, bool fine)
{
	sbuf_t b;

	sb_init(&b, s, len);
	sb_u32(&b, hz / 1000000u, 1);
	sb_chr(&b, '.');
	sb_u32(&b, hz % 1000000u / (fine ? 10u : 100u), fine ? 5 : 4);
}

static void key_icon(const layout_t *l, uint8_t key, int y)
{
	if (key == S6_KEY_ICON_KEY)
		icon(l, ICON_KEY, l->key_x, y, col(TEXT));
	else if (key == S6_KEY_ICON_CROSSED)
		icon(l, ICON_KEY_CROSSED, l->key_x, y, col(RED));
}

static void column(const layout_t *l, const s6_home_view_t *v, int top, int key_y)
{
	int x = l->col_x + 1, w = l->card.x + l->card.w - x;

	gfx_vline(l->col_x, top, l->col_end - top, col(TRACK));
	if (v->power != NULL)
		centre(l->small, x, w, l->col_y0, v->power, col(DIM));
	if (v->skip && !v->vfo)
		centre(l->small, x, w, l->col_y0 - l->col_step, "SKIP", col(AMBER));
	if (v->no_key && !v->tx) {	// under the key icon's place, in two lines: the column is four characters wide
		int y = key_y + 10 * l->scale + 3 * l->scale;

		centre(l->small, x, w, y, "No", col(RED));
		centre(l->small, x, w, y + l->no_key_step, "Key", col(RED));
	}
}

static void channel_card(const layout_t *l, const s6_home_view_t *v)
{
	char f[16];

	if (v->zone_empty) {
		centre(l->medium, l->card.x + l->edge, l->card.w - l->edge, l->card.y + (l->card.h - l->medium->h) / 2, "! Zone empty !", col(TEXT));
		return;
	}
	name_text(l, v->name != NULL ? v->name : "", col(TEXT));
	freq_text(f, sizeof(f), v->hz, false);
	int x = gfx_text(l->medium, l->left, l->freq_y, f, col(v->tx ? RED : DIM));
	gfx_text(l->small, x + 3, l->freq_y + l->mhz_dy, "MHz", col(DIM));
	key_icon(l, v->key, l->key_y);
	column(l, v, l->col_top, l->key_y);
}

// Twelve digits, LOW and HIGH, the amber bar under the next one (the UV390's SCAN LIMITS card)
static void scan_limits(const layout_t *l, const s6_home_view_t *v)
{
	int x = l->left + 5 * l->small->w, y = l->name_y + 10 * l->scale, step = 22 * l->scale;

	for (int r = 0; r < 2; r++, y += step) {
		const char *t = v->limit[r] != NULL ? v->limit[r] : "";

		gfx_text(l->small, l->left, y + (l->medium->h - l->small->h) / 2, r == 0 ? "LOW" : "HIGH", col(DIM));
		gfx_text(l->medium, x, y, t, col(TEXT));
		if (v->limit_at / 6 == r) {
			int at = v->limit_at % 6;

			at += at > 2;		// the dot
			gfx_fill(x + at * l->medium->w + 1, y + l->medium->h, l->medium->w - 2, 2, col(AMBER));
		}
	}
}

static void vfo_card(const layout_t *l, const s6_home_view_t *v)
{
	static const char *const label[] = { "VFO", "SCAN", "SCAN LIMITS", "TX FREQUENCY" };
	uint8_t n = v->label <= S6_LABEL_TX ? v->label : 0;
	char s[24];

	int x = gfx_text(l->small, l->left, l->top_y, label[n],
			 v->tx ? col(RED) : n == S6_LABEL_VFO ? mode_color(v) : col(n == S6_LABEL_TX ? AMBER : GREEN));
	if (v->corner != NULL) {
		str_copy(s, sizeof(s), v->corner);
	} else if (v->offset_hz == 0) {
		str_copy(s, sizeof(s), "DIRECT");
	} else {
		uint32_t o = (uint32_t)(v->offset_hz < 0 ? -v->offset_hz : v->offset_hz);

		sbuf_t b;

		sb_init(&b, s, sizeof(s));
		sb_str(&b, v->offset_hz < 0 ? "DUPLEX -" : "DUPLEX +");
		sb_u32(&b, o / 1000000u, 1);
		sb_chr(&b, '.');
		sb_u32(&b, o % 1000000u / 1000u, 3);
	}
	if (x + 4 + gfx_text_width(l->small, s) <= l->card.x + l->card.w - 5)
		right_text(l->small, l->card.x + l->card.w - 5, l->top_y, s, col(DIM));
	else if (l->tall)	// beside a long label there is no room: under it, never left out
		gfx_text(l->small, l->left, l->top_y + l->small->h + 2, s, col(DIM));
	key_icon(l, v->key, l->vfo_key_y);
	if (n == S6_LABEL_LIMITS) {
		scan_limits(l, v);
		column(l, v, l->vfo_line, l->vfo_key_y);
		return;
	}
	if (v->entry != NULL)
		str_copy(s, sizeof(s), v->entry);
	else
		freq_text(s, sizeof(s), v->hz, v->fine);
	// The size of the whole frequency, so the digits stay where they are while they are typed
	const font_t *f = (v->fine ? 9 : 8) * l->big->w <= l->room ? l->big : l->reduced;
	int y = l->vfo_freq_y + (l->big->h - f->h) / 2;

	x = gfx_text(f, l->left, y, s, col(v->tx ? RED : TEXT));
	if (v->entry != NULL)
		gfx_fill(x + 1, y + f->h - 2, f->w - 2, 2, col(AMBER));
	if (v->detail != NULL) {
		f = gfx_text_width(l->medium, v->detail) <= l->room ? l->medium : l->small;
		gfx_text(f, l->left, l->detail_y + (l->medium->h - f->h) / 2, v->detail, col(DIM));
	}
	column(l, v, l->vfo_line, l->vfo_key_y);
}

// The UV390's CALL card: the caller in the medium font, the ID and the two location lines small
static void call_card(const layout_t *l, const s6_home_view_t *v)
{
	int x = l->card.x + l->edge, room = l->card.w - l->edge - 4;
	char id[16], name[S6_NAME_MAX + 1];

	gfx_text(l->small, l->left, l->top_y, "CALL", col(GREEN));
	if (v->call_private)
		right_text(l->small, l->key_x - 4, l->top_y, "PRIVATE", col(AMBER));
	key_icon(l, v->key, l->key_y);
	if (v->caller == NULL || v->caller[0] == 0) {
		text(id, sizeof(id), "", v->caller_id, "");
		centre(l->medium, x, room, l->caller_y, id, col(TEXT));
	} else {
		size_t n;

		str_copy(name, sizeof(name), v->caller);
		for (n = strlen(name); n > 0 && name[n - 1] == ' '; n--)
			name[n - 1] = 0;
		centre(l->medium, x, room, l->caller_y, name, col(TEXT));
		text(id, sizeof(id), "ID ", v->caller_id, "");
		centre(l->small, x, room, l->caller_id_y, id, col(DIM));
	}
	if (v->call_line1 != NULL)
		centre(l->small, x, room, l->call_line1_y, v->call_line1, col(TEXT));
	if (v->call_line2 != NULL)
		centre(l->small, x, room, l->call_line2_y, v->call_line2, col(TEXT));
}

int16_t s6_noise_floor(s6_noise_t *n, uint32_t hz, int16_t rssi_dbm, bool busy, uint32_t now_ms)
{
	int32_t x = rssi_dbm * 16;

	if (n->hz == 0)
		n->x16 = n->before = -125 * 16;
	if (n->hz != hz) {
		if (!n->fresh)		// not one that is only passed by
			n->before = n->x16;
		n->hz = hz;
		n->since = now_ms;
		n->fresh = true;
	}
	if (n->fresh) {			// the new channel's first half second
		if (busy)
			n->x16 = n->before;
		else if (rssi_dbm != S6_NO_RSSI)
			n->x16 = x;
		if (busy || now_ms - n->since >= 500u)
			n->fresh = false;
		n->step = now_ms;
	} else if (now_ms - n->step >= 100u) {
		n->step = now_ms;
		if (!busy && rssi_dbm != S6_NO_RSSI)
			n->x16 += (x - n->x16) / (x < n->x16 ? 2 : 32);	// up: 3 s, or a call moves it before the squelch opens
	}
	return (int16_t)(n->x16 / 16);
}

static int dbm_x(const box_t *b, int dbm)
{
	int x = b->w * (dbm + 139) / 84;	// -139 dBm at the left end, -55 at the right

	return x < 0 ? 0 : x > b->w ? b->w : x;
}

static void idle_strip(const layout_t *l, const s6_home_view_t *v)
{
	const box_t *b = &l->sig;
	const char *zone = v->zone != NULL ? v->zone : "";
	int place = v->place != NULL ? gfx_text_width(l->small, v->place) : 0;
	int room = l->w - 8 - place - 4;
	const font_t *f = gfx_text_width(l->medium, zone) <= room ? l->medium : l->small;

	gfx_text(f, 4, f == l->small ? l->place_y : l->zone_y, zone, col(TEXT));
	if (v->place != NULL)
		right_text(l->small, l->w - 4, l->place_y, v->place, col(DIM));
	round_box(b->x, b->y, b->w, b->h, 2, col(TRACK));
	if (v->rssi_dbm != S6_NO_RSSI) {
		// Grey up to 6 dB over the channel's noise, whatever is read; green only for what is clearly over that
		int x = dbm_x(b, v->rssi_dbm), n = v->noise_dbm != S6_NO_RSSI ? dbm_x(b, v->noise_dbm + 6) : 0;

		n = n > 3 ? n : 0;
		if (x > n + 2)
			round_box(b->x, b->y, x, b->h, 2, col(GREEN));
		if (n != 0) {
			round_box(b->x, b->y, n, b->h, 2, col(NOISE));
			if (x > n + 2)
				gfx_fill(b->x + n - 2, b->y, 2, b->h, col(NOISE));
		}
	}
	for (int s = 1; s <= 9; s += 2) {	// the UV390's marks: -121 to -73 dBm, 12 dB apart
		int h = (s == 9 ? 3 : 2) * (l->tall ? 2 : 1), w = l->tall ? 2 : 1;
		int x = b->x + dbm_x(b, -73 - 6 * (9 - s));

		gfx_fill(x, b->y + b->h + 2, w, h, col(DIM));
	}
}

static void tx_strip(const layout_t *l, const s6_home_view_t *v)
{
	char s[16];
	uint32_t tot = v->tot_s * 1000u, time = v->tx_ms / 1000u;
	sbuf_t b;

	// With a time-out the time counts down and the bar shrinks; without one there is no bar and the time counts up
	//
	if (tot != 0) {
		uint32_t left = v->tx_ms > tot ? 0 : tot - v->tx_ms;

		gfx_fill(l->tot.x, l->tot.y, l->tot.w, l->tot.h, col(GREY));
		gfx_fill(l->tot.x, l->tot.y, (int)((uint64_t)l->tot.w * left / tot), l->tot.h, col(left <= 10000u ? RED : AMBER));
		time = (left + 999u) / 1000u;
	}
	gfx_fill(l->mic.x, l->mic.y, l->mic.w, l->mic.h, col(GREY));
	gfx_fill(l->mic.x, l->mic.y, l->mic.w * (v->mic > 100 ? 100 : v->mic) / 100, l->mic.h, col(GREEN));
	sb_init(&b, s, sizeof(s));
	sb_mmss(&b, time);
	gfx_text(l->medium, l->tot.x, l->time_y, s, col(TEXT));
}

static const layout_t *layout(void)
{
	return gfx_width() >= 200 && gfx_height() >= 280 ? &tall : &wide;
}

// A box with an edge, and its shadow down and to the right, as the UV390's notes have them
static void shadow_box(int x, int y, int w, int h, int r, int s)
{
	round_box(x + 2 * s, y + 2 * s, w, h, r, col(DECOR));
	round_box(x, y, w, h, r, col(DECOR));
	round_box(x + s, y + s, w - 2 * s, h - 2 * s, r - s, col(BOX));
}

// A box over the whole screen: Powering Down, the locked keypad, a refused PTT
static void full_box(const layout_t *l)
{
	int s = l->scale;

	gfx_clear(col(BG));
	shadow_box(4 * s, 2 * s, l->w - 8 * s, gfx_height() - 6 * s, l->radius, s);
}

// As the UV390's uiLockScreen.c. On its 128 rows the lines are at 16, 32, 72 and 92 and the bar at 114. The first two
// lines hang on the upper edge, the others and the bar on the lower one, with the gaps in line heights: a taller screen has
// more room in the middle and nowhere else. The bar is the UV390's without its edge line
static void lock_screen(const layout_t *l, const s6_home_view_t *v)
{
	char hold[8] = "Hold  ";
	int s = l->scale, line = l->medium->h, last = gfx_height() - 20 * s - line;

	hold[5] = v->unlock_key;
	full_box(l);
	centre(l->medium, 0, l->w, 16 * s, v->ptt_locked ? "Keypad & PTT" : "Keypad", col(RED));
	centre(l->medium, 0, l->w, 16 * s + line, "Locked", col(RED));
	centre(l->medium, 0, l->w, last - line * 5 / 4, hold, col(RED));
	centre(l->medium, 0, l->w, last, "to unlock", col(RED));
	if (v->unlock != 0)
		gfx_fill(22 * s, gfx_height() - 14 * s, (l->w - 44 * s) * (v->unlock > 1000 ? 1000 : v->unlock) / 1000, 4 * s, col(VALUE));
}

// The word alone in the full box
static void unlocked_screen(const layout_t *l)
{
	full_box(l);
	centre(l->medium, 0, l->w, (gfx_height() - l->medium->h) / 2, "Unlocked", col(VALUE));
}

// The UV390's menuTxScreenHandleTxTermination: big, two words on two lines where one line has no room
static void refusal_screen(const layout_t *l, const char *text, bool timeout)
{
	const font_t *f = l->big;
	color_t c = col(timeout && !night ? AMBER : RED);
	const char *space = strchr(text, ' ');
	int mid = gfx_height() / 2;
	char first[12];

	full_box(l);
	if (space == NULL || strlen(text) <= 7) {
		centre(f, 0, l->w, mid - f->h / 2, text, c);
		return;
	}
	str_copy(first, (size_t)(space - text) + 1 < sizeof(first) ? (size_t)(space - text) + 1 : sizeof(first), text);
	if (gfx_text_width(f, space + 1) > l->w - 12 * l->scale)
		f = l->reduced;		// "Repeater" on the narrow screen: the big font is as wide as the box, as for "Powering"
	centre(f, 0, l->w, mid - f->h, first, c);
	centre(f, 0, l->w, mid, space + 1, c);
}

// The UV390's level bar: eight steps from blue to magenta, here in the home screens' own colors, so that the 16-color
// frame buffer holds them all. By night one color, as on the UV390
static const uint8_t volume_color[8] = { BLUE, GREEN, GREEN, AMBER, AMBER, RED, RED, MAGENTA };

// mono: one color whatever the mode (the CPS's "monochrome volume bar", UV390 uiNotification.c:248)
static void volume_box(const layout_t *l, const char *name, uint8_t level, bool mono)
{
	int s = l->scale, xbar = l->tall ? 92 : 69, total = l->w - xbar - 8 * s, step = total / 8;
	int yc = gfx_height() / 2, ybar = yc - 8 * s, bar_h = 9 * s;
	int filled = total * (level > S6_VOLUME_MAX ? S6_VOLUME_MAX : level) / S6_VOLUME_MAX;

	shadow_box(s, yc - 13 * s, l->w - 4 * s, 22 * s, 3 * s, s);
	gfx_text(l->medium, 2 * s + (xbar - 2 * s - gfx_text_width(l->medium, name)) / 2, l->tall ? ybar + 1 : ybar - 2, name, col(TEXT));
	for (int i = 0; i < s; i++)
		gfx_rect(xbar - 2 * s + i, ybar + i, total + 4 * s - 2 * i, bar_h + 4 * s - 2 * i, col(DECOR));
	for (int i = 0; i < 8 && filled > i * step; i++) {
		int w = i == 7 ? total - 7 * step : step, in = filled - i * step;

		gfx_fill(xbar + i * step, ybar + 2 * s, in < w ? in : w, bar_h, col(night || mono ? GREEN : volume_color[i]));
	}
}

void s6_volume_draw(bool is_night, bool mono, const char *name, uint8_t level)
{
	night = is_night;
	volume_box(layout(), name, level, mono);
}

// The UV390's displayMessage, one line: the full width, in the middle of the screen
static void note_box(const layout_t *l, const char *text)
{
	int s = l->scale, y = gfx_height() / 2 - 11 * s;

	shadow_box(s, y - s, l->w - 4 * s, 22 * s, 3 * s, s);
	centre(l->medium, s, l->w - 4 * s, y + 10 * s - l->medium->h / 2, text, col(TEXT));
}

void s6_note_draw(bool is_night, const char *text)
{
	night = is_night;
	note_box(layout(), text);
}

void s6_power_down_draw(bool is_night)
{
	const layout_t *l = layout();
	int mid = gfx_height() / 2;
	color_t c;

	night = is_night;
	c = col(night ? RED : AMBER);
	full_box(l);
	if (l->tall) {	// the narrow screen: two lines, larger (the big font is as wide as the box)
		centre(l->reduced, 0, l->w, mid - l->reduced->h, "Powering", c);
		centre(l->reduced, 0, l->w, mid, "Down", c);
	} else
		centre(l->medium, 0, l->w, mid - l->medium->h / 2, "Powering Down", c);
}

void s6_low_battery_draw(bool is_night)
{
	const layout_t *l = layout();
	const font_t *f = l->medium;

	night = is_night;
	gfx_clear(col(BG));
	centre(f, 0, l->w, (gfx_height() - f->h) / 2, "LOW BATTERY", col(RED));
}

// Wipe Radio at power-on and the locked radio: white on black, no setting or theme is read (the UV390's s6Screen)
void s6_wipe_draw(const char *line1, const char *line2)
{
	const layout_t *l = layout();
	int h = gfx_height(), fh = l->medium->h;
	color_t white = C24(0xFFFFFFu);

	gfx_clear(0);
	if (line2 == NULL) {
		centre(l->medium, 0, l->w, (h - fh) / 2, line1, white);
		return;
	}
	centre(l->medium, 0, l->w, h / 2 - fh - fh * 3 / 8, line1, white);
	centre(l->medium, 0, l->w, h / 2 + fh * 3 / 8, line2, white);
}

// "Wipe Radio?" (the UV390's menuAESKeys.c holdScreen): its four lines, the first in red. secs 0:
// not holding
void s6_wipe_ask_draw(bool is_night, uint8_t secs)
{
	const layout_t *l = layout();
	const font_t *f = l->medium;
	// The UV390 says "Hold Green"; this radio's left key is named Menu in every shown text
	char hold[16] = "Hold Menu";
	int h = gfx_height();

	night = is_night;
	if (secs > 0 && secs < 10) {
		hold[9] = ':';
		hold[10] = ' ';
		hold[11] = (char)('0' + secs);
		hold[12] = 0;
	}
	gfx_clear(col(BG));
	// The UV390's places: 16, 44, 68 and 100 of 128
	centre(f, 0, l->w, h * 16 / 128, "Wipe Radio?", col(RED));
	centre(f, 0, l->w, h * 44 / 128, "Erases all data", col(TEXT));
	centre(f, 0, l->w, h * 68 / 128, "Use CPS to Reload", col(TEXT));
	centre(f, 0, l->w, h * 100 / 128, hold, col(TEXT));
}

static int menu_title(const layout_t *l, const char *title);

// The "Pin Code" box (the UV390's uiMessageBox.c, MESSAGEBOX_TYPE_PIN_CODE): the title bar, the places in the
// middle, the cursor's line under the next place, "OK" at the bottom left
void s6_pin_draw(bool is_night, const char *places, int8_t cursor, bool cursor_on)
{
	const layout_t *l = layout();
	const font_t *f = l->medium;
	int h = gfx_height(), s = l->scale, n = (int)strlen(places), x, y = h * 80 / 128;

	night = is_night;
	menu_title(l, "Pin Code");
	x = (l->w - n * f->w) / 2;
	gfx_text(f, x, y, places, col(VALUE));
	if (cursor >= 0 && cursor < n && cursor_on)
		gfx_fill(x + cursor * f->w + s, y + f->h, f->w - 2 * s, s, col(VALUE));
	gfx_text(f, 4 * s, h * 113 / 128, "OK", col(TEXT));
}

void s6_welcome_draw(bool is_night, const char *line1, const char *line2)
{
	const layout_t *l = layout();
	int h = gfx_height(), fh = l->medium->h;

	night = is_night;
	gfx_clear(col(BG));
	centre(l->medium, 0, l->w, h / 2 - fh - fh * 3 / 8, line1, col(TEXT));
	centre(l->medium, 0, l->w, h / 2 + fh * 3 / 8, line2, col(TEXT));
}

void s6_picture_draw(bool is_night, uint8_t band, const uint8_t cols[128])
{
	int w = gfx_width() * 4 / 5, left = (gfx_width() - w) / 2, top = (gfx_height() - w / 2) / 2;

	night = is_night;
	if (band == 0)
		gfx_clear(col(BG));
	for (int r = 0; r < 8; r++) {
		int y = top + (band * 8 + r) * w / 128, h = top + (band * 8 + r + 1) * w / 128 - y;

		for (int x = 0; x < 128;) {
			int from = x;

			while (x < 128 && (cols[x] >> r & 1u) == 0)
				x++;
			if (x > from)
				gfx_fill(left + from * w / 128, y, x * w / 128 - from * w / 128, h, col(TEXT));
			else
				x++;
		}
	}
}

void s6_private_draw(bool is_night, const char *name)
{
	const layout_t *l = layout();
	const font_t *f = l->medium;
	int h = gfx_height(), y = (h - f->h - 3 * f->h) / 2;	// three lines in the middle above the choices' row

	night = is_night;
	gfx_clear(col(BG));
	centre(f, 0, l->w, y, "Private Call", col(TEXT));
	centre(f, 0, l->w, y + f->h, "Return call to", col(TEXT));
	centre(f, 0, l->w, y + 2 * f->h, name, col(TEXT));
	gfx_text(f, 4 * l->scale, h * 113 / 128, "YES", col(TEXT));
	gfx_text(f, l->w - 4 * l->scale - gfx_text_width(f, "NO"), h * 113 / 128, "NO", col(TEXT));
}

// The CPS's screen (the UV390's uiCPS.c): the lines the CPS sent, where it put them. x is of the UV390's 160 columns,
// y of its 64 rows (doubled on its color screen); every line in the medium font
void s6_cps_draw(bool is_night, const s6_cps_line_t *lines, uint8_t count)
{
	const layout_t *l = layout();
	const font_t *f = l->medium;
	int h = gfx_height();

	night = is_night;
	gfx_clear(col(BG));
	for (uint8_t i = 0; i < count; i++) {
		int y = lines[i].y * h / 64, w = gfx_text_width(f, lines[i].text);
		int x = lines[i].align == 1 ? (l->w - w) / 2 : lines[i].align == 2 ? l->w - w : lines[i].x * l->w / 160;

		if (y > h - f->h)
			y = h - f->h;
		if (lines[i].inverse)
			gfx_fill(0, y, l->w, f->h, col(TEXT));
		gfx_text(f, x, y, lines[i].text, col(lines[i].inverse ? BG : TEXT));
	}
}

// --- Last Heard ---

static int menu_title(const layout_t *l, const char *title);

void s6_heard_list_draw(bool is_night, uint8_t count, uint8_t focus, s6_heard_row_fn row)
{
	const layout_t *l = layout();
	const font_t *f = l->medium;
	int y, step = f->h + 4 * l->scale, rows, first = 0;

	night = is_night;
	y = menu_title(l, "Last Heard") + 2 * l->scale;
	rows = (gfx_height() - y) / step;
	if (rows < 1)
		rows = 1;
	if (focus >= rows)
		first = focus - rows + 1;	// the focus is the last row shown
	for (int i = first; i < count && i < first + rows; i++, y += step) {
		const char *t = "", *age = "";
		static char name[S6_NAME_MAX + 1];
		int room = l->w - 8 * l->scale, chars;

		row((uint8_t)i, &t, &age);
		if (i == focus)
			round_box(2 * l->scale, y, l->w - 4 * l->scale, step - l->scale, l->radius - 2, col(GREY));
		if (age[0] != 0) {
			right_text(f, l->w - 4 * l->scale, y + 2 * l->scale, age, col(i == focus ? TEXT : DIM));
			room -= gfx_text_width(f, age) + f->w;
		}
		// The name as far as it has room (an age takes its part of the row, as on the UV390)
		chars = room / f->w;
		if (chars > S6_NAME_MAX)
			chars = S6_NAME_MAX;
		str_copy(name, (size_t)chars + 1, t);
		gfx_text(f, 4 * l->scale, y + 2 * l->scale, name, col(TEXT));
	}
}

void s6_heard_card_draw(bool is_night, const char *name, uint32_t id, const char *heard, const char *on, const char *position,
			const char *strip)
{
	const layout_t *l = layout();
	char t[16];
	int y, gap = l->tall ? 8 : 2;

	night = is_night;
	y = menu_title(l, "LAST HEARD") + gap;
	centre(l->medium, 0, l->w, y, name, col(TEXT));
	y += l->medium->h + gap;
	centre(l->medium, 0, l->w, y, text(t, sizeof(t), "ID ", id, ""), col(TEXT));
	y += l->medium->h + 2 * gap;
	centre(l->small, 0, l->w, y, heard, col(TEXT));
	y += l->small->h + gap;
	centre(l->small, 0, l->w, y, on, col(TEXT));
	y += l->small->h + 2 * gap;
	centre(l->small, 0, l->w, y, position, col(TEXT));
	y += l->small->h + gap;
	centre(l->small, 0, l->w, y, strip, col(TEXT));
}

void s6_heard_clear_draw(bool is_night)
{
	const layout_t *l = layout();
	int y, h = gfx_height();

	night = is_night;
	y = menu_title(l, "Last Heard");
	centre(l->medium, 0, l->w, y + (h - y) / 4, "Clear List?", col(TEXT));
	centre(l->medium, 0, l->w, y + (h - y) / 2, "Hold Menu", col(night ? RED : AMBER));
}

static char shown(uint8_t c)
{
	return c >= 0x20 && c <= 0x7E ? (char)c : '?';
}

void s6_id_line(const char *radio_name, uint32_t radio_id, char line[S6_LINE_MAX + 1])
{
	bool has_id = radio_id != 0 && radio_id <= 16777215u;
	char name[9];
	int n = 0;
	sbuf_t b;

	for (; radio_name != NULL && radio_name[n] != 0 && n < 8; n++)
		name[n] = shown((uint8_t)radio_name[n]);
	while (n > 0 && name[n - 1] == ' ')
		n--;
	name[n] = 0;
	sb_init(&b, line, S6_LINE_MAX + 1);
	sb_str(&b, name);
	if (n > 0 && has_id)
		sb_str(&b, "  ");
	if (has_id)
		sb_u32(&b, radio_id, 1);
}

void s6_info_line(const uint8_t *block, bool present, char line[S6_LINE_MAX + 1])
{
	char name[S6_LINE_MAX + 1], rev[16];
	int n = 0;
	sbuf_t b;

	if (!present || block == NULL) {
		str_copy(line, S6_LINE_MAX + 1, "No codeplug name");
		return;
	}
	sb_init(&b, rev, sizeof(rev));
	sb_str(&b, "  R");
	sb_u32(&b, block[40] | (uint32_t)block[41] << 8 | (uint32_t)block[42] << 16 | (uint32_t)block[43] << 24, 1);
	for (int room = S6_LINE_MAX - (int)strlen(rev); n < 40 && n < room && block[n] != 0; n++)
		name[n] = shown(block[n]);
	name[n] = 0;
	sb_init(&b, line, S6_LINE_MAX + 1);
	sb_str(&b, n == 0 ? "No codeplug name" : name);
	sb_str(&b, rev);
}

static void brand(int x0, int y0, int w, const uint8_t *runs, int n, const uint32_t *shades)
{
	for (int i = 0, x = 0, y = 0; i < n; i++) {
		int len = (runs[i] >> 4) + 1, c = runs[i] & 0x0F;

		if (c != 0)
			gfx_fill(x0 + x, y0 + y, len, 1, C24(shades[c]));
		x += len;
		if (x >= w) {
			x = 0;
			y++;
		}
	}
}

void s6_boot_draw(const char *id_line, const char *info_line, const char *firmware_line)
{
	const layout_t *l = layout();
	int s = l->scale;
	// The UV390's places (picture from y 5, lines at 83, 96 and 109 of 128) times the scale, in the middle of the height
	int y0 = l->tall ? (gfx_height() - 112 * s) / 2 : 5, y = y0 + 78 * s, step = 13 * s;
	color_t white = C24(0xF4F7FBu), grey = C24(0x9FB2C8u);

	gfx_clear(0);
	// The tall screen has a picture at its own size; the UV390's screen size keeps the UV390's
	if (l->tall)
		brand((l->w - S6_BRAND_TALL_W) / 2, y0, S6_BRAND_TALL_W, s6_brand_tall_runs, S6_BRAND_TALL_RUNS, s6_brand_tall_colors);
	else
		brand((l->w - S6_BRAND_W) / 2, y0, S6_BRAND_W, s6_brand_runs, S6_BRAND_RUNS, s6_brand_colors);
	centre(l->small, 0, l->w, y, id_line, white);
	centre(l->small, 0, l->w, y + step, info_line, grey);
	centre(l->small, 0, l->w, y + 2 * step, firmware_line, grey);
}

void s6_home_draw(const s6_home_view_t *v)
{
	const layout_t *l = layout();
	const box_t *c = &l->card;

	night = v->night;
	if (v->refusal != NULL || v->lock_card || v->unlocked) {
		if (v->refusal != NULL)
			refusal_screen(l, v->refusal, v->refusal_timeout);
		else if (v->lock_card)
			lock_screen(l, v);
		else
			unlocked_screen(l);
		if (v->volume_shown)
			volume_box(l, v->volume_name != NULL ? v->volume_name : "Volume", v->volume, v->volume_mono);
		return;
	}
	gfx_clear(col(BG));
	// The colors of a box over the card first, so each has its own place among the frame buffer's 16 whatever else is
	// on the screen
	if (v->volume_shown || v->message != NULL) {
		gfx_pixel(0, 0, col(DECOR));
		gfx_pixel(0, 0, col(BOX));
		gfx_pixel(0, 0, col(BG));
	}
	if (v->volume_shown && !night && !v->volume_mono) {
		for (int i = 0; i < 8; i++)
			gfx_pixel(0, 0, col(volume_color[i]));
		gfx_pixel(0, 0, col(BG));
	}
	status_bar(l, v);
	color_t edge = v->tx ? col(RED) : mode_color(v);	// the VFO's scan too
	round_box(c->x, c->y, c->w, c->h, l->radius, edge);
	gfx_fill(c->x + l->edge, c->y, l->radius, c->h, col(CARD));
	round_box(c->x + l->edge, c->y, c->w - l->edge, c->h, l->radius, col(CARD));
	if (v->call && !v->tx)
		call_card(l, v);
	else if (v->vfo)
		vfo_card(l, v);
	else
		channel_card(l, v);
	if (v->scan_hold != 0) {
		int x = c->x + l->edge, w = c->w - l->edge - l->radius, y = c->y + c->h - l->hold_h;

		gfx_fill(x, y, w, l->hold_h, col(TRACK));
		gfx_fill(x, y, w * (v->scan_hold > 1000 ? 1000 : v->scan_hold) / 1000, l->hold_h, col(MAGENTA));
	}
	if (v->tx)
		tx_strip(l, v);
	else
		idle_strip(l, v);
	if (v->message != NULL)
		note_box(l, v->message);
	if (v->volume_shown)
		volume_box(l, v->volume_name != NULL ? v->volume_name : "Volume", v->volume, v->volume_mono);
}
// --- The menus (the UV390's menuDisplayTitle and menuDisplayEntry, at this screen's scale) ---

static int menu_title(const layout_t *l, const char *title)
{
	int head = 16 * l->scale;

	gfx_clear(col(BG));
	gfx_fill(0, 0, l->w, head, night ? C24(0x200000u) : col(CARD));	// (the UV390's theme at night)
	gfx_hline(0, head - 1, l->w, col(DECOR));
	centre(l->medium, 0, l->w, (head - l->medium->h) / 2, title, col(night ? TEXT : BLUE));
	return head;
}

void s6_menu_draw(bool is_night, const char *title, uint16_t count, uint16_t focus, s6_menu_row_fn row)
{
	static uint16_t top;	// the first row on the screen: the window follows the focus, as the UV390's
	static char name[S6_MENU_ROW + 1];
	const layout_t *l = layout();
	const font_t *f = l->medium;
	int s = l->scale, head, step, x;

	night = is_night;
	head = menu_title(l, title);
	step = (gfx_height() - head) / S6_MENU_ROWS;
	if (focus < top)
		top = focus;
	else if (focus > top + S6_MENU_ROWS - 1)
		top = (uint16_t)(focus - S6_MENU_ROWS + 1);
	if (count <= S6_MENU_ROWS)
		top = 0;
	else if (top > count - S6_MENU_ROWS)
		top = (uint16_t)(count - S6_MENU_ROWS);
	for (int i = top; i < count && i < top + S6_MENU_ROWS; i++) {
		s6_menu_row_t r = { "", 0, false, false, 0 };
		int y = head + (i - top) * step, ty = y + (step - f->h) / 2;

		row((uint16_t)i, &r);
		x = r.figures != 0 ? (l->tall ? 25 : 24) : 8 * s;	// with an icon: 16 letters fit beside it on both screens
		if (i == focus) {
			// The selected row: a bar, the whole text in the background's color
			int edge = r.figures != 0 ? 4 : 4 * s;

			round_box(edge, y + 1, l->w - 2 * edge, step - 2, 2 * s, col(r.wipe ? RED : SELECT));
			gfx_text(f, x, ty, r.text, col(BG));
		} else if (r.wipe) {
			gfx_text(f, x, ty, r.text, col(RED));
		} else if (r.value_at != 0) {
			str_copy(name, (size_t)(r.value_at < S6_MENU_ROW ? r.value_at : S6_MENU_ROW) + 1u, r.text);
			gfx_text(f, x, ty, name, col(TEXT));
			gfx_text(f, x + r.value_at * f->w, ty, r.text + r.value_at, col(r.read_only ? DIM : VALUE));
		} else {
			gfx_text(f, x, ty, r.text, col(TEXT));
		}
		if (r.figures != 0)
			icon(l, r.figures == 1 ? ICON_PERSON : ICON_GROUP, l->tall ? 4 : 8, y + (l->tall ? (step - 18) / 2 : 4), col(i == focus ? BG : DIM));
	}
	if (count > S6_MENU_ROWS) {	// the scroll mark at the right edge
		int h = S6_MENU_ROWS * step, thumb = h * S6_MENU_ROWS / count;

		thumb = thumb < 4 * s ? 4 * s : thumb;	// a long list: still seen
		int pos = (h - thumb) * top / (count - S6_MENU_ROWS);

		gfx_fill(l->w - 2 * s, head + pos, 2 * s, thumb, col(DECOR));
	}
}

void s6_menu_empty_draw(bool is_night, const char *title, const char *s)
{
	const layout_t *l = layout();
	int head;

	night = is_night;
	head = menu_title(l, title);
	centre(l->medium, 0, l->w, head + (gfx_height() - head - l->medium->h) / 2, s, col(night ? RED : AMBER));
}

void s6_menu_box_draw(bool is_night, const char *title, const char *const lines[4], bool warn)
{
	const layout_t *l = layout();
	const font_t *f = l->medium;
	int head, n = 0, y;

	night = is_night;
	head = menu_title(l, title);
	while (n < 4 && lines[n] != NULL)
		n++;
	y = head + (gfx_height() - head - n * (f->h + 4 * l->scale)) / 2;
	for (int i = 0; i < n; i++, y += f->h + 4 * l->scale)
		centre(f, 0, l->w, y, lines[i], col(warn && i == n - 1 ? RED : TEXT));
}

// --- Location Info ---

// The places on the two pages, from the title's end: the UV390's on the wide screen, the same page larger on the tall one
typedef struct {
	int16_t card_y, card_h, top, line[2], bottom, no_fix, in_view;	// page 1; all but card_y from the card's top
	int16_t bar_y, bar_h, bar_x, bar_w, bar_step, num_y;
	int16_t h1, set, name[2], value[2], col[2], rule;		// page 2, the upper card
	int16_t low_y, low_h, low_name, low_value;			// ... and the lower one
} location_layout_t;
static const location_layout_t location_wide = {
	.card_y = 17, .card_h = 68, .top = 2, .line = { 15, 32 }, .bottom = 53, .no_fix = 24, .in_view = 44,
	.bar_y = 94, .bar_h = 21, .bar_x = 4, .bar_w = 16, .bar_step = 19, .num_y = 116,
	.h1 = 68, .set = 1, .name = { 12, 39 }, .value = { 23, 50 }, .col = { 11, 87 }, .rule = 83,
	.low_y = 89, .low_h = 36, .low_name = 3, .low_value = 16,
};
static const location_layout_t location_tall = {
	.card_y = 40, .card_h = 150, .top = 8, .line = { 40, 74 }, .bottom = 124, .no_fix = 50, .in_view = 92,
	.bar_y = 202, .bar_h = 72, .bar_x = 6, .bar_w = 22, .bar_step = 26, .num_y = 280,
	.h1 = 150, .set = 8, .name = { 34, 90 }, .value = { 52, 108 }, .col = { 14, 117 }, .rule = 112,
	.low_y = 198, .low_h = 78, .low_name = 12, .low_value = 34,
};

static void location_card(const layout_t *l, int y, int h, color_t edge)
{
	const box_t *c = &l->card;

	round_box(c->x, y, c->w, h, l->radius, edge);
	gfx_fill(c->x + l->edge, y, l->radius, h, col(CARD));
	round_box(c->x + l->edge, y, c->w - l->edge, h, l->radius, col(CARD));
}

static void location_position(const layout_t *l, const location_layout_t *p, const s6_location_view_t *v)
{
	int x = l->card.x + l->edge, w = l->card.w - l->edge, left = x + 4 * l->scale, right = x + w - 6 * l->scale, y = p->card_y;
	color_t state = col(v->fix ? GREEN : AMBER);
	char n[5];

	gfx_text(l->small, left, y + p->top, v->format, col(DIM));
	right_text(l->small, right, y + p->top, v->fix_text, state);
	if (v->fix) {
		centre(l->medium, x, w, y + p->line[0], v->line[0], col(TEXT));
		centre(l->medium, x, w, y + p->line[1], v->line[1], col(TEXT));
		gfx_text(l->small, left, y + p->bottom, v->grid, col(TEXT));
		right_text(l->small, right, y + p->bottom, v->note, col(DIM));
	} else {
		centre(l->medium, x, w, y + p->no_fix, v->fix_text, state);
		centre(l->small, x, w, y + p->in_view, v->note, col(DIM));
	}
	for (int i = 0; i < S6_LOC_BARS; i++) {
		int bx = p->bar_x + i * p->bar_step;

		gfx_fill(bx, p->bar_y, p->bar_w, p->bar_h, col(TRACK));
		if (i >= v->bars)
			continue;
		int h = v->bar[i].snr * p->bar_h / 45;

		h = h > p->bar_h ? p->bar_h : h;
		gfx_fill(bx, p->bar_y + p->bar_h - h, p->bar_w, h, col(v->fix ? GREEN : DIM));
		centre(l->small, bx, p->bar_w, p->num_y, text(n, sizeof(n), v->bar[i].num < 10 ? " " : "", v->bar[i].num, ""), col(DIM));
	}
}

static void location_motion(const layout_t *l, const location_layout_t *p, const s6_location_view_t *v, color_t edge)
{
	static const char *const names[2] = { "Course", "Speed" }, *const low[2] = { "Altitude", "Accuracy" };

	gfx_fill(p->rule, p->card_y + 4 * l->scale, 1, p->h1 - 8 * l->scale, col(TRACK));
	location_card(l, p->low_y, p->low_h, edge);
	for (int k = 0; k < 2; k++) {
		gfx_text(l->small, p->col[k], p->card_y + p->set, k == 0 ? "Now" : v->history, col(TEXT));
		for (int i = 0; i < 2; i++) {
			gfx_text(l->small, p->col[k], p->card_y + p->name[i], names[i], col(DIM));
			gfx_text(l->medium, p->col[k], p->card_y + p->value[i], v->value[2 * k + i], col(TEXT));
		}
		gfx_text(l->small, p->col[k], p->low_y + p->low_name, low[k], col(DIM));
		gfx_text(l->medium, p->col[k], p->low_y + p->low_value, v->value[S6_LOC_ALTITUDE + k], col(TEXT));
	}
}

void s6_location_draw(const s6_location_view_t *v)
{
	const layout_t *l = layout();
	const location_layout_t *p = l->tall ? &location_tall : &location_wide;
	color_t edge;
	int head;

	night = v->night;
	edge = col(v->fix && v->off == NULL ? GREEN : AMBER);
	head = menu_title(l, "Location Info");
	right_text(l->small, l->w - 1, (head - l->small->h) / 2, v->page == 0 ? "1/2" : "2/2", col(BLUE));
	location_card(l, p->card_y, v->page == 0 || v->off != NULL ? p->card_h : p->h1, edge);
	if (v->off != NULL)
		centre(l->medium, l->card.x + l->edge, l->card.w - l->edge, p->card_y + (p->card_h - l->medium->h) / 2, v->off, col(v->none ? RED : AMBER));
	else if (v->page == 0)
		location_position(l, p, v);
	else
		location_motion(l, p, v, edge);
}
#endif
