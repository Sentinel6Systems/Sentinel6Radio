// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Sentinel6 Systems
// S6: the radio's one menu (s6_menu.h): the pages as data, and the UV390's rules for the keys (its menuMain.c)
#include "config.h"
#if CONFIG_S6_HOME
#include <string.h>
#include "ui/s6_menu.h"
#include "ui/fmt.h"

// --- The pages: every line's name, in the UV390's order (its lineText, vfoLineText, chLineText) ---
static const char *const top_names[S6_TOP_LINES] = {
	"Last Heard", "Channel Setup", "Radio Setup", "Display Setup", "Contact Setup", "Location Setup", "Zone Setup", "About",
};
static const char *const display_names[S6_DISPLAY_LINES] = {
	"Mode", "Day Bright", "Nite Bright", "Light Time", "Timeout Brt", "Units",
};
static const char *const radio_names[S6_RADIO_LINES] = {
	"Scan", "Auto Lock", "LEDs", "Batt Saver", "VFO", "VFO Setup", "Wipe Radio",
};
static const char *const ch_names[S6_CH_LINES] = {
	"Type", "RX", "TX", "BW", "RX Tone", "TX Tone", "Color Code", "Time Slot", "Contact", "", "RX Group", "", "TX Power",
	"Talkaround", "RX Only", "Zone Skip",
};
static const char *const vfo_names[S6_VFO_LINES] = {
	"Type", "RX", "TX", "Step", "BW", "RX Tone", "TX Tone", "Color Code", "Time Slot", "Contact", "", "RX Group", "",
	"TX Power",
};
static const char *const location_names[S6_LOCATION_LINES] = { "GPS", "Location Info", "Mag" };
static const char *const titles[S6_PAGES] = { "Menu", "Display Setup", "Radio Setup", "Location Setup", "VFO Setup", "" };
static const char *const power_names[] = { "V-LO", "LO", "MED", "HI", "V-HI" };
static const uint16_t vfo_steps[8] = { 250, 500, 625, 1000, 1250, 2500, 3000, 5000 };	// 10 Hz units
#define CH_KNOB_STEP	1250u	// 12.5 kHz in 10 Hz units

// VFO Setup's line for a line of Channel Setup with the same value (the UV390's chLineText hands them over), -1 none
static int8_t vfo_of_ch(uint8_t id)
{
	static const int8_t map[S6_CH_LINES] = {
		S6_VFO_TYPE, S6_VFO_RX, S6_VFO_TX, S6_VFO_BANDWIDTH, S6_VFO_RX_TONE, S6_VFO_TX_TONE, S6_VFO_COLOUR_CODE,
		S6_VFO_TIME_SLOT, S6_VFO_CONTACT, S6_VFO_CONTACT_NAME, S6_VFO_RX_GROUP, S6_VFO_RX_GROUP_NAME, S6_VFO_POWER,
		-1, -1, -1,
	};

	return map[id];
}

const char *s6_menu_power_name(uint8_t power)
{
	return power_names[power < 5 ? power : 4];
}

int s6_menu_bright_step(int value, bool up, int low)
{
	int v;

	if (up)
		v = value < 10 ? value + 1 : (value / 10) * 10 + 10;
	else
		v = value <= 10 ? value - 1 : ((value + 9) / 10) * 10 - 10;
	return v < low ? low : v > 100 ? 100 : v;
}

int s6_menu_bright_timeout_max(int day, int night)
{
	return s6_menu_bright_step(day < night ? day : night, false, 0);
}

uint8_t s6_menu_lines(uint8_t page, const s6_menu_vals_t *v, uint8_t ids[S6_MENU_LINES_MAX])
{
	uint8_t n = 0;

	switch (page) {
	case S6_PAGE_TOP:
		for (uint8_t i = 0; i < S6_TOP_LINES; i++)
			// Channel Setup: on the channel screen only; Location Setup: with a GPS receiver only
			if (!(v->vfo && i == S6_TOP_CHANNEL) && !(v->no_gps && i == S6_TOP_LOCATION))
				ids[n++] = i;
		break;
	case S6_PAGE_DISPLAY:
		for (uint8_t i = 0; i < S6_DISPLAY_LINES; i++)
			ids[n++] = i;
		break;
	case S6_PAGE_RADIO:
		for (uint8_t i = 0; i < S6_RADIO_LINES; i++)
			if (v->vfo || i != S6_RADIO_VFO_SETUP)	// VFO Setup: on the VFO screen only
				ids[n++] = i;
		break;
	case S6_PAGE_LOCATION:
		for (uint8_t i = 0; i < S6_LOCATION_LINES; i++)
			ids[n++] = i;
		break;
	case S6_PAGE_CHANNEL:
		ids[n++] = S6_CH_TYPE;
		ids[n++] = S6_CH_RX;
		ids[n++] = S6_CH_TX;
		if (v->ch.digital)
			for (uint8_t i = S6_CH_COLOUR_CODE; i <= S6_CH_RX_GROUP_NAME; i++)
				ids[n++] = i;
		else
			for (uint8_t i = S6_CH_BANDWIDTH; i <= S6_CH_TX_TONE; i++)
				ids[n++] = i;
		for (uint8_t i = S6_CH_POWER; i <= S6_CH_ZONE_SKIP; i++)
			ids[n++] = i;
		break;
	default:
		for (uint8_t i = S6_VFO_TYPE; i <= S6_VFO_STEP; i++)
			ids[n++] = i;
		if (v->ch.digital)
			for (uint8_t i = S6_VFO_COLOUR_CODE; i <= S6_VFO_RX_GROUP_NAME; i++)
				ids[n++] = i;
		else
			for (uint8_t i = S6_VFO_BANDWIDTH; i <= S6_VFO_TX_TONE; i++)
				ids[n++] = i;
		ids[n++] = S6_VFO_POWER;
		break;
	}
	return n;
}

static void put(char value[S6_MENU_TEXT], const char *s)
{
	str_copy(value, S6_MENU_TEXT, s);
}

static void on_off(char value[S6_MENU_TEXT], bool on)
{
	put(value, on ? "On" : "Off");
}

static void percent(char value[S6_MENU_TEXT], unsigned n)
{
	sbuf_t b;

	sb_init(&b, value, S6_MENU_TEXT);
	sb_u32(&b, n, 1);
	sb_chr(&b, '%');
}

// xxx.xxxxx
static void freq_text(char value[S6_MENU_TEXT], uint32_t f10)
{
	sbuf_t b;

	sb_init(&b, value, S6_MENU_TEXT);
	sb_u32(&b, f10 / 100000u, 1);
	sb_chr(&b, '.');
	sb_u32(&b, f10 % 100000u, 5);
}

// The frequency as typed so far, the missing digits as '_'
static void typed_text(const s6_menu_t *m, char value[S6_MENU_TEXT])
{
	sbuf_t b;

	sb_init(&b, value, S6_MENU_TEXT);
	for (uint8_t i = 0; i < 8; i++) {
		if (i == 3)
			sb_chr(&b, '.');
		sb_chr(&b, i < m->typed_n ? m->typed[i] : '_');
	}
}

void s6_menu_tone_text(char value[S6_MENU_TEXT], const subtone_t *t)
{
	sbuf_t b;

	sb_init(&b, value, S6_MENU_TEXT);
	if (t->type == TONE_CTCSS) {
		sb_u32(&b, t->value / 10u, 1);
		sb_chr(&b, '.');
		sb_u32(&b, t->value % 10u, 1);
		sb_str(&b, "Hz");
	} else if (t->type == TONE_DCS || t->type == TONE_DCS_INV) {
		sb_chr(&b, 'D');
		sb_chr(&b, (char)('0' + (t->value >> 6 & 7u)));
		sb_chr(&b, (char)('0' + (t->value >> 3 & 7u)));
		sb_chr(&b, (char)('0' + (t->value & 7u)));
		sb_chr(&b, t->type == TONE_DCS_INV ? 'I' : 'N');
	} else {
		sb_str(&b, "None");
	}
}

static const char *record_line(const s6_menu_t *m, const s6_menu_vals_t *v, uint8_t id, char value[S6_MENU_TEXT], bool *ro)
{
	const s6_menu_ch_t *c = &v->ch;
	bool vfo_page = m->page == S6_PAGE_VFO;
	uint8_t line = vfo_page ? id : (uint8_t)(S6_VFO_LINES + id);	// the line as the typing knows it
	sbuf_t b;

	sb_init(&b, value, S6_MENU_TEXT);
	switch (id) {
	case S6_VFO_TYPE:
		put(value, c->spdr ? "SPDR" : c->digital ? "Digital" : "Analog");
		*ro = !vfo_page || c->spdr;	// a channel's type is set in the CPS only; an SPDR VFO stays SPDR
		break;
	case S6_VFO_RX:
	case S6_VFO_TX:
		if (m->typing == (int8_t)line)
			typed_text(m, value);
		else
			freq_text(value, id == S6_VFO_RX ? c->rx : c->tx);
		break;
	case S6_VFO_STEP:
		sb_u32(&b, vfo_steps[c->step & 7u] / 100u, 1);
		sb_chr(&b, '.');
		sb_u32(&b, vfo_steps[c->step & 7u] % 100u, 2);
		sb_str(&b, "kHz");
		break;
	case S6_VFO_BANDWIDTH:
		put(value, c->bw25 ? "25kHz" : "12.5kHz");
		break;
	case S6_VFO_RX_TONE:
		s6_menu_tone_text(value, &c->rx_tone);
		break;
	case S6_VFO_TX_TONE:
		s6_menu_tone_text(value, &c->tx_tone);
		break;
	case S6_VFO_COLOUR_CODE:
		sb_u32(&b, c->cc, 1);
		break;
	case S6_VFO_TIME_SLOT:
		sb_u32(&b, c->ts == 2 ? 2 : 1, 1);
		break;
	case S6_VFO_CONTACT_NAME:
		put(value, c->contact != 0 && c->contact_name[0] != 0 ? c->contact_name : "None");
		break;
	case S6_VFO_RX_GROUP_NAME:
		put(value, c->group != 0 && c->group_name[0] != 0 ? c->group_name : "None");
		break;
	case S6_VFO_POWER:
		put(value, s6_menu_power_name(c->power));
		break;
	default:
		break;
	}
	return vfo_names[id];
}

const char *s6_menu_line(const s6_menu_t *m, const s6_menu_vals_t *v, uint8_t id, char value[S6_MENU_TEXT], bool *read_only)
{
	sbuf_t b;
	bool ro = false;
	const char *name = "";

	value[0] = 0;
	sb_init(&b, value, S6_MENU_TEXT);
	switch (m->page) {
	case S6_PAGE_TOP:
		name = top_names[id];
		break;
	case S6_PAGE_DISPLAY:
		name = display_names[id];
		switch (id) {
		case S6_DISPLAY_MODE:
			put(value, v->night ? "Night" : "Day");
			break;
		case S6_DISPLAY_DAY_BRIGHT:
			percent(value, v->bright[0]);
			break;
		case S6_DISPLAY_NIGHT_BRIGHT:
			percent(value, v->bright[1]);
			break;
		case S6_DISPLAY_TIMEOUT_BRIGHT:
			percent(value, v->bright_off);
			break;
		case S6_DISPLAY_LIGHT_TIME:
			sb_u32(&b, v->light_s, 1);
			sb_chr(&b, 's');
			break;
		default:
			put(value, v->metric ? "m km/h" : "ft mph");
			break;
		}
		break;
	case S6_PAGE_RADIO:
		name = radio_names[id];
		switch (id) {
		case S6_RADIO_SCAN:
			on_off(value, v->scan);
			break;
		case S6_RADIO_AUTO_LOCK:
			if (v->auto_lock == 0) {
				put(value, "Off");
			} else {
				sb_u32(&b, v->auto_lock / 2u, 1);
				sb_str(&b, v->auto_lock & 1u ? ".5" : "");
				sb_str(&b, "min");
			}
			break;
		case S6_RADIO_LEDS:
			on_off(value, !v->leds_off);
			break;
		case S6_RADIO_BATT_SAVER:
			on_off(value, v->eco != 0);
			break;
		case S6_RADIO_VFO:
			name = v->vfo ? "Channel" : "VFO";
			break;
		default:
			break;
		}
		break;
	case S6_PAGE_LOCATION:
		name = location_names[id];
		if (id == S6_LOCATION_GPS) {
			put(value, v->gps == S6_GPS_MODE_NONE ? "None" : v->gps == S6_GPS_MODE_OFF ? "Off" : "On");
		} else if (id == S6_LOCATION_MAG) {
			sb_chr(&b, ' ');	// "Mag: " and the model's name
			sb_str(&b, v->mag[0] != 0 ? v->mag : "None");
			ro = true;
		}
		break;
	case S6_PAGE_VFO:
		name = record_line(m, v, id, value, &ro);
		break;
	default:
		if (vfo_of_ch(id) >= 0) {
			name = record_line(m, v, (uint8_t)vfo_of_ch(id), value, &ro);
			ro = ro || (id >= S6_CH_CONTACT && id <= S6_CH_RX_GROUP_NAME);	// the CPS's
		} else {
			name = ch_names[id];
			if (id == S6_CH_TALKAROUND)
				put(value, v->ch.tx != v->ch.rx ? (v->ch.talkaround ? "On" : "Off") : "N/A");
			else
				on_off(value, id == S6_CH_RX_ONLY ? v->ch.rx_only : v->ch.zone_skip);
		}
		break;
	}
	if (read_only != NULL)
		*read_only = ro;
	return name;
}

const char *s6_menu_title(const s6_menu_t *m, const s6_menu_vals_t *v)
{
	return m->page == S6_PAGE_CHANNEL ? v->ch.name : titles[m->page];	// the channel's name: which one is edited
}

// --- The keys ---

static uint8_t count(const s6_menu_t *m, const s6_menu_vals_t *v)
{
	uint8_t ids[S6_MENU_LINES_MAX];

	return s6_menu_lines(m->page, v, ids);
}

static uint8_t line_at(const s6_menu_t *m, const s6_menu_vals_t *v)
{
	uint8_t ids[S6_MENU_LINES_MAX], n = s6_menu_lines(m->page, v, ids);

	return ids[m->index < n ? m->index : n - 1u];
}

static void open_page(s6_menu_t *m, uint8_t page, uint8_t index)
{
	m->typing = -1;		// typing never carries over to another page
	m->typed_n = 0;
	m->page = page;
	m->index = index;
}

// Where a line of the top list is now (Channel Setup is not there on the VFO screen)
static uint8_t top_pos(const s6_menu_vals_t *v, uint8_t id)
{
	return (uint8_t)(v->vfo && id > S6_TOP_CHANNEL ? id - 1u : id);
}

void s6_menu_open(s6_menu_t *m, const s6_menu_vals_t *v, uint8_t last_index)
{
	memset(m, 0, sizeof(*m));
	open_page(m, S6_PAGE_TOP, 0);
	m->top_index = m->index = last_index < count(m, v) ? last_index : 0;
	if (v->vfo) {		// "Menu in VFO opens right to VFO setup"
		m->top_index = top_pos(v, S6_TOP_RADIO);
		open_page(m, S6_PAGE_VFO, 0);
	}
}

void s6_menu_channel_opened(s6_menu_t *m, bool ok)
{
	if (!ok)
		return;
	m->top_index = m->index;
	open_page(m, S6_PAGE_CHANNEL, 0);
	m->ch_open = true;
}

static bool tunes(const s6_menu_ops_t *ops, uint32_t f)
{
	return f != 0 && (ops == NULL || ops->can_tune == NULL || ops->can_tune(f));
}

// Channel Setup: RX moves and TX keeps its offset (a repeater pair moves together); a TX the radio cannot tune becomes
// RX. Refused if the radio cannot tune the new RX
static bool ch_set_rx(s6_menu_ch_t *c, const s6_menu_ops_t *ops, uint32_t rx)
{
	int64_t tx = (int64_t)rx + ((int64_t)c->tx - (int64_t)c->rx);

	if (!tunes(ops, rx))
		return false;
	c->tx = tx > 0 && tx <= (int64_t)UINT32_MAX && tunes(ops, (uint32_t)tx) ? (uint32_t)tx : rx;
	c->rx = rx;
	return true;
}

// VFO Setup sets RX and TX each on its own; Channel Setup's TX too
static bool set_freq(s6_menu_t *m, s6_menu_ch_t *c, const s6_menu_ops_t *ops, bool tx, uint32_t f)
{
	if (m->page == S6_PAGE_CHANNEL && !tx)
		return ch_set_rx(c, ops, f);
	if (!tunes(ops, f))
		return false;
	*(tx ? &c->tx : &c->rx) = f;
	return true;
}

static bool step_freq(s6_menu_t *m, s6_menu_ch_t *c, const s6_menu_ops_t *ops, bool tx, bool up)
{
	uint32_t f = tx ? c->tx : c->rx, step = m->page == S6_PAGE_VFO ? vfo_steps[c->step & 7u] : CH_KNOB_STEP;

	if (up ? UINT32_MAX - f > step : f > step)
		return set_freq(m, c, ops, tx, up ? f + step : f - step);
	return true;
}

// A value of the channel's or the VFO's record. False: refused, the error tone
static bool change_record(s6_menu_t *m, s6_menu_vals_t *v, const s6_menu_ops_t *ops, uint8_t id, bool up)
{
	s6_menu_ch_t *c = &v->ch;
	bool vfo_page = m->page == S6_PAGE_VFO;

	switch (id) {
	case S6_VFO_TYPE:
		if (!vfo_page || c->spdr)
			return false;	// fixed: set in the CPS only
		c->digital = up;
		break;
	case S6_VFO_RX:
	case S6_VFO_TX:
		return step_freq(m, c, ops, id == S6_VFO_TX, up);
	case S6_VFO_STEP:
		if (up ? c->step < 7 : c->step > 0)
			c->step = (uint8_t)(c->step + (up ? 1 : -1));
		break;
	case S6_VFO_BANDWIDTH:
		c->bw25 = up;
		break;
	case S6_VFO_RX_TONE:
	case S6_VFO_TX_TONE:
		if (ops != NULL && ops->tone_step != NULL)
			ops->tone_step(id == S6_VFO_RX_TONE ? &c->rx_tone : &c->tx_tone, up);
		break;
	case S6_VFO_COLOUR_CODE:
		if (up ? c->cc < 15 : c->cc > 0)
			c->cc = (uint8_t)(c->cc + (up ? 1 : -1));
		break;
	case S6_VFO_TIME_SLOT:
		c->ts = up ? 2 : 1;
		break;
	case S6_VFO_CONTACT:
	case S6_VFO_CONTACT_NAME:
	case S6_VFO_RX_GROUP:
	case S6_VFO_RX_GROUP_NAME: {
		bool contact = id == S6_VFO_CONTACT || id == S6_VFO_CONTACT_NAME;

		if (ops != NULL && ops->list_step != NULL)
			ops->list_step(c, contact, up);
		// In the VFO choosing one clears the other; a channel keeps both, as the CPS does
		if (vfo_page && (contact ? c->contact : c->group) != 0) {
			if (contact) {
				c->group = 0;
				c->group_name[0] = 0;
			} else {
				c->contact = 0;
				c->contact_name[0] = 0;
			}
		}
		break;
	}
	case S6_VFO_POWER:
		if (up ? c->power + 1u < v->power_count : c->power > 0)
			c->power = (uint8_t)(c->power + (up ? 1 : -1));
		break;
	default:
		break;
	}
	return true;
}

static void change(s6_menu_t *m, s6_menu_vals_t *v, const s6_menu_ops_t *ops, bool up, s6_menu_res_t *r)
{
	uint8_t id = line_at(m, v);

	switch (m->page) {
	case S6_PAGE_VFO:
		r->error = !change_record(m, v, ops, id, up);
		r->ch_changed = !r->error;
		r->line = (int8_t)id;
		return;
	case S6_PAGE_CHANNEL:
		if (id >= S6_CH_CONTACT && id <= S6_CH_RX_GROUP_NAME)
			r->error = true;	// shown only: whom a programmed channel calls and hears is the CPS's
		else if (vfo_of_ch(id) >= 0)
			r->error = !change_record(m, v, ops, (uint8_t)vfo_of_ch(id), up);
		else if (id == S6_CH_TALKAROUND)
			v->ch.talkaround = v->ch.tx != v->ch.rx ? up : v->ch.talkaround, r->error = v->ch.tx == v->ch.rx;
		else if (id == S6_CH_RX_ONLY)
			v->ch.rx_only = up;
		else
			v->ch.zone_skip = up;
		r->ch_changed = !r->error;
		return;
	case S6_PAGE_DISPLAY:
		switch (id) {
		case S6_DISPLAY_MODE:
			v->night = up;
			break;
		case S6_DISPLAY_DAY_BRIGHT:
		case S6_DISPLAY_NIGHT_BRIGHT: {
			uint8_t *p = &v->bright[id == S6_DISPLAY_NIGHT_BRIGHT];
			int max;

			*p = (uint8_t)s6_menu_bright_step(*p, up, 1);
			max = s6_menu_bright_timeout_max(v->bright[0], v->bright[1]);	// the Timeout brightness stays under both
			if (v->bright_off > max)
				v->bright_off = (uint8_t)max;
			break;
		}
		case S6_DISPLAY_TIMEOUT_BRIGHT: {
			int value = s6_menu_bright_step(v->bright_off, up, 0), max = s6_menu_bright_timeout_max(v->bright[0], v->bright[1]);

			v->bright_off = (uint8_t)(value > max ? max : value);
			break;
		}
		case S6_DISPLAY_LIGHT_TIME: {
			int value = (v->light_s / 5) * 5 + (up ? 5 : -5);

			v->light_s = (uint8_t)(value < 0 ? 0 : value > 120 ? 120 : value);	// 0: never off
			break;
		}
		default:
			v->metric = up;
			break;
		}
		break;
	case S6_PAGE_RADIO:
		switch (id) {
		case S6_RADIO_SCAN:
			v->scan = up;	// acts when the menu is left
			return;
		case S6_RADIO_AUTO_LOCK:
			if (up ? v->auto_lock < 30 : v->auto_lock > 0)
				v->auto_lock = (uint8_t)(v->auto_lock + (up ? 1 : -1));
			break;
		case S6_RADIO_LEDS:
			v->leds_off = !up;	// right On, left Off
			break;
		case S6_RADIO_BATT_SAVER:
			v->eco = up;		// right On, left Off
			break;
		default:
			r->dead = true;	// a line without a value
			return;
		}
		break;
	case S6_PAGE_LOCATION:
		if (id != S6_LOCATION_GPS) {
			r->error = id == S6_LOCATION_MAG;	// read only
			r->dead = !r->error;
			return;
		}
		v->gps = up ? S6_GPS_MODE_ON : S6_GPS_MODE_OFF;
		break;
	default:
		r->dead = true;	// the top list
		return;
	}
	r->changed = true;
	r->line = (int8_t)id;
}

// The RX or TX line of the page open, as the typing knows it; -1: not one
static int8_t freq_line(const s6_menu_t *m, uint8_t id)
{
	if (m->page == S6_PAGE_VFO && (id == S6_VFO_RX || id == S6_VFO_TX))
		return (int8_t)id;
	if (m->page == S6_PAGE_CHANNEL && (id == S6_CH_RX || id == S6_CH_TX))
		return (int8_t)(S6_VFO_LINES + id);
	return -1;
}

// A digit on RX or TX starts typing the frequency; then Menu takes it, Back, Up and Down put the old value back, Left
// removes the last digit. True: the key was used
static bool typing_key(s6_menu_t *m, s6_menu_vals_t *v, const s6_menu_ops_t *ops, s6_mkey_t key, s6_menu_res_t *r)
{
	bool digit = key >= S6_MK_DIGIT_0 && key <= S6_MK_DIGIT_9;

	if (m->typing < 0) {
		int8_t line = freq_line(m, line_at(m, v));

		if (line < 0 || !digit)
			return false;
		m->typing = line;
		m->typed_n = 0;
	}
	if (digit) {
		if (m->typed_n < 8)
			m->typed[m->typed_n++] = (char)('0' + (key - S6_MK_DIGIT_0));
		else
			r->error = true;
	} else if (key == S6_MK_LEFT) {
		if (m->typed_n > 0)
			m->typed_n--;
		else
			r->error = true;
	} else if (key == S6_MK_RIGHT) {
		r->error = true;
	} else if (key == S6_MK_MENU) {
		uint32_t f = 0;
		bool tx = m->typing == S6_VFO_TX || m->typing == S6_VFO_LINES + S6_CH_TX;

		for (uint8_t i = 0; i < 8; i++)		// the missing digits count as 0
			f = f * 10u + (uint32_t)(i < m->typed_n ? m->typed[i] - '0' : 0);
		if (set_freq(m, &v->ch, ops, tx, f)) {
			m->typing = -1;
			m->typed_n = 0;
			r->ch_changed = true;
		} else {
			r->error = true;
		}
	} else if (key == S6_MK_BACK || key == S6_MK_BACK_LONG || key == S6_MK_UP || key == S6_MK_DOWN) {
		m->typing = -1;		// the old value stays
		m->typed_n = 0;
	}
	return true;
}

// Keep what was changed and go to the home screen
static void home(s6_menu_t *m, s6_menu_res_t *r)
{
	r->act = S6_MA_HOME;
	r->save = true;
	r->ch_save = m->ch_open;
	m->ch_open = false;
}

static void menu_key(s6_menu_t *m, s6_menu_vals_t *v, s6_menu_res_t *r)
{
	uint8_t id = line_at(m, v);

	switch (m->page) {
	case S6_PAGE_TOP:
		switch (id) {
		case S6_TOP_CHANNEL:
			r->act = S6_MA_OPEN_CHANNEL;
			break;
		case S6_TOP_LAST_HEARD:
			r->act = S6_MA_LAST_HEARD;
			break;
		case S6_TOP_ZONES:
			r->act = S6_MA_ZONES;
			break;
		case S6_TOP_CONTACTS:
			r->act = S6_MA_CONTACTS;
			break;
		case S6_TOP_ABOUT:
			r->act = S6_MA_ABOUT;
			break;
		default:
			m->top_index = m->index;
			open_page(m, id == S6_TOP_RADIO ? S6_PAGE_RADIO : id == S6_TOP_DISPLAY ? S6_PAGE_DISPLAY : S6_PAGE_LOCATION, 0);
			break;
		}
		break;
	case S6_PAGE_RADIO:
		if (id == S6_RADIO_VFO) {
			r->act = S6_MA_SWITCH_VFO;
			r->save = true;
		} else if (id == S6_RADIO_VFO_SETUP) {
			open_page(m, S6_PAGE_VFO, 0);
		} else if (id == S6_RADIO_WIPE) {
			r->act = S6_MA_WIPE;
		} else {
			home(m, r);
		}
		break;
	case S6_PAGE_LOCATION:
		if (id == S6_LOCATION_INFO)
			r->act = S6_MA_LOCATION_INFO;
		else if (id != S6_LOCATION_MAG)
			home(m, r);
		else
			r->dead = true;
		break;
	default:	// a value: Menu keeps it and leaves the menu
		home(m, r);
		break;
	}
}

s6_menu_res_t s6_menu_key(s6_menu_t *m, s6_menu_vals_t *v, const s6_menu_ops_t *ops, s6_mkey_t key)
{
	s6_menu_res_t r = { .act = S6_MA_NONE, .line = -1 };
	uint8_t n = count(m, v);

	if (m->index >= n)
		m->index = (uint8_t)(n - 1u);
	if (key == S6_MK_BACK_LONG) {	// Back held: the home screen from anywhere
		home(m, &r);
		return r;
	}
	if ((m->page == S6_PAGE_CHANNEL || m->page == S6_PAGE_VFO) && typing_key(m, v, ops, key, &r) &&
	    key != S6_MK_UP && key != S6_MK_DOWN)
		return r;
	switch (key) {
	case S6_MK_DOWN:
		if (m->index + 1u < n)
			m->index++;
		break;
	case S6_MK_UP:
		if (m->index > 0)
			m->index--;
		break;
	case S6_MK_RIGHT:
	case S6_MK_LEFT:
		change(m, v, ops, key == S6_MK_RIGHT, &r);
		n = count(m, v);	// VFO Setup: a change of Type changes the lines
		if (m->index >= n)
			m->index = (uint8_t)(n - 1u);
		break;
	case S6_MK_MENU:
		menu_key(m, v, &r);
		break;
	case S6_MK_BACK:
		r.save = true;
		if (m->page == S6_PAGE_TOP) {
			r.act = S6_MA_CLOSE;
		} else {
			r.ch_save = m->ch_open;		// Channel Setup: the channel is saved, back to the top list
			m->ch_open = false;
			open_page(m, S6_PAGE_TOP, m->top_index);
		}
		break;
	default:
		r.dead = true;		// a digit where nothing is typed
		break;
	}
	return r;
}
#endif
