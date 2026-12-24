# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The Radio Screen: the home screen of the radio for one channel, drawn as the radio
draws it (160 x 128 pixels), with the radio's fonts (devices/radio_fonts.py) and layout
(devices/radio_layout.py, from the firmware's layout note). No Qt: the result is
a list of 24-bit colours, row by row; the window (template_page.py) shows it.

Only what the codeplug holds is drawn. The rest is at rest: no signal, no call, not
sending, the antenna idle, the battery full. The icons (antenna, Direct / Duplex, battery)
are drawn from their sizes in the note, not copied from the firmware.
"""

import math

from ..devices import radio_fonts, radio_layout, tyt_og_codeplug as cp
from . import template_form as form

L = radio_layout.LAYOUT
W, H = L["DISPLAY"]
SMALL, BOLD, MEDIUM, BIG = "font_6x8", "font_6x8_bold", "font_8x16", "font_16x32"


def shown(rgb):
    """A 24-bit colour as the panel shows it: cut to RGB565, the top bits repeated (SCREEN-LAYOUT 5)."""
    r, g, b = rgb >> 19 & 0x1F, rgb >> 10 & 0x3F, rgb >> 3 & 0x1F
    return (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2)


def colours(night):
    return {name[4:]: shown(value[1 if night else 0]) for name, value in L.items() if name.startswith("TYT_")}


def mode_of(c):
    """(badge text, colour name) as the radio (firmware 1.3.42, SCREEN-LAYOUT 5): the mode
    only. FM (also at 12.5 kHz), DMR (clear or encrypted) or SPDR. There is no KEY? badge and
    no red edge for a missing key. The key icons show only while a call is decoded; the
    preview draws the idle card, which has no icon."""
    if c.mode == "SPDR":
        return "SPDR", "VIOLET"
    if c.mode in cp.DIGITAL:
        return "DMR", "BLUE"
    return "FM", "GREEN"


def frequency_text(mhz):
    """'467.3750': 4 decimals, cut (not rounded), as the channel screen."""
    return "%.4f" % (math.floor(round(mhz * 1000000)) // 100 / 10000)


class Screen:
    def __init__(self, background):
        self.px = [background] * (W * H)

    def fill(self, x, y, w, h, colour):
        for yy in range(max(0, y), min(H, y + h)):
            for xx in range(max(0, x), min(W, x + w)):
                self.px[yy * W + xx] = colour

    @staticmethod
    def in_round(xx, yy, w, h, r):
        dx = r - xx if xx < r else (xx - (w - 1 - r) if xx > w - 1 - r else 0)
        dy = r - yy if yy < r else (yy - (h - 1 - r) if yy > h - 1 - r else 0)
        return dx * dx + dy * dy <= r * r + 1

    def round_rect(self, x, y, w, h, r, colour, left=None, edge=0):
        """Filled, the corners cut; the first `edge` columns in `left`."""
        for yy in range(h):
            for xx in range(w):
                if self.in_round(xx, yy, w, h, r) and 0 <= x + xx < W and 0 <= y + yy < H:
                    self.px[(y + yy) * W + x + xx] = left if xx < edge else colour

    def text(self, x, y, s, font, colour, reduced=False):
        w, h, data = radio_fonts.FONTS[font]
        per = w * h // 8
        advance = w * 3 // 4 if reduced else w
        for i, ch in enumerate(s):
            code = ord(ch)
            if code == 32:
                continue
            if not radio_fonts.FIRST <= code <= radio_fonts.LAST:
                code = ord("?")
            glyph = data[(code - radio_fonts.FIRST) * per:(code - radio_fonts.FIRST + 1) * per]
            bits = [[glyph[cx + (cy // 8) * w] >> (cy % 8) & 1 for cx in range(w)] for cy in range(h)]
            if reduced:                         # 3 pixels out of 4; a dropped pixel merges into its neighbour
                cw, ch_ = w * 3 // 4, h * 3 // 4
                small = [[0] * cw for _ in range(ch_)]
                for dy in range(ch_):
                    sy = dy * 4 // 3
                    sy2 = sy + 1 if dy % 3 == 2 else sy
                    for dx in range(cw):
                        sx = dx * 4 // 3
                        sx2 = sx + 1 if dx % 3 == 2 else sx
                        small[dy][dx] = bits[sy][sx] | bits[sy][sx2] | bits[sy2][sx] | bits[sy2][sx2]
                bits = small
            for cy, row in enumerate(bits):
                for cx, on in enumerate(row):
                    X, Y = x + i * advance + cx, y + cy
                    if on and 0 <= X < W and 0 <= Y < H:
                        self.px[Y * W + X] = colour

    @staticmethod
    def width(s, font, reduced=False):
        w = radio_fonts.FONTS[font][0]
        return len(s) * (w * 3 // 4 if reduced else w)

    def right(self, x_end, y, s, font, colour):
        self.text(x_end - self.width(s, font), y, s, font, colour)


LINE = 13           # medium characters on one line of the name (13 x 8 = 104 px)


def name_lines(name):
    """[(text, font, reduced, y)] by the name rule (SCREEN-LAYOUT 4, firmware 1.3.41): 1-6
    characters big, 7-9 reduced, 10-13 medium on one line, 14-16 medium on two lines. The
    split is at the last space that keeps both lines within 13 characters, else at 13; the
    spaces at the split are dropped. A name is never cut."""
    name = name.rstrip()
    if len(name) <= 6:
        return [(name, BIG, False, L["NAME_Y"])]
    if len(name) <= 9:
        return [(name, BIG, True, L["NAME_Y"] + 4)]
    if len(name) <= LINE:
        return [(name, MEDIUM, False, L["NAME_Y"] + 8)]
    first, second = name[:LINE], name[LINE:]
    for at in range(len(name) - 1, 0, -1):
        if name[at] == " ":
            a, b = name[:at].rstrip(), name[at:].lstrip()
            if len(a) <= LINE and len(b) <= LINE:
                first, second = a, b
                break
    return [(first, MEDIUM, False, L["NAME_LINE1_Y"]), (second, MEDIUM, False, L["NAME_LINE2_Y"])]


def zone_of(lists, number):
    """(zone name, place, count) of the first zone that holds the channel, or None."""
    for z in lists.get("zones", []):
        if number in z["channels"]:
            return z["name"], z["channels"].index(number) + 1, len(z["channels"])
    return None


def draw(entry, lists, variant="5w", night=False):
    """The 160 x 128 colours of the radio's channel screen for channel `entry` (the idle card)."""
    c = form.as_channel(entry) if isinstance(entry, dict) else entry
    k = colours(night)
    s = Screen(k["BG"])
    badge, mode = mode_of(c)

    # status bar
    s.fill(0, 0, W, L["STATUS_BAR_H"], k["BG"])
    s.fill(5, 1, 1, 11, k["DIM"])                       # antenna, idle: a mast with a V on top (7 x 11)
    for i in range(4):
        s.fill(2 + i, 1 + i, 1, 1, k["DIM"])
        s.fill(8 - i, 1 + i, 1, 1, k["DIM"])
    width = 6 * len(badge) + 8
    s.round_rect(17, 1, width, 12, 3, k[mode])
    s.text(17 + 4, 3, badge, BOLD, k["BG"])
    x = 17 + width + 4                                  # Direct (one arrow) or Duplex (arrows both ways), 13 x 9
    direct = c.rx_mhz is not None and c.tx_mhz is not None and round(c.rx_mhz * 1e5) == round(c.tx_mhz * 1e5)
    s.fill(x, 2 + 2, 13, 1, k["DIM"])
    for i in range(3):
        s.fill(x + 12 - i, 2 + 2 - i, 1, 1 + 2 * i, k["DIM"])
    if not direct:
        s.fill(x, 2 + 6, 13, 1, k["DIM"])
        for i in range(3):
            s.fill(x + i, 2 + 6 - i, 1, 1 + 2 * i, k["DIM"])
    s.fill(152, 1, 3, 1, k["TEXT"])                     # battery, full
    s.fill(150, 2, 7, 11, k["TEXT"])
    s.fill(151, 3, 5, 9, k["GREEN"])
    s.right(147, 3, "100%", SMALL, k["TEXT"])

    # the card
    s.round_rect(L["CARD_X"], L["CARD_Y"], L["CARD_W"], L["CARD_H"], L["CARD_R"], k["CARD"], k[mode], L["ACCENT_W"])
    column = L["COLUMN_X"]
    s.fill(column, 23, 1, 78 - 23 + 1, k["TRACK"])
    power = cp.power_level_of(c.power_level, variant)[0]
    s.text(column + 1 + (155 - column - 1 - s.width(power, BOLD)) // 2, 70, power, BOLD, k["DIM"])
    if c.zone_skip:
        s.text(column + 1 + (155 - column - 1 - s.width("SKIP", BOLD)) // 2, 56, "SKIP", BOLD, k["AMBER"])
    for text, font, reduced, y in name_lines(c.name):
        s.text(L["LEFT_X"], y, text, font, k["TEXT"], reduced)
    if c.rx_mhz is not None:
        freq = frequency_text(c.rx_mhz)
        s.text(L["LEFT_X"], L["FREQ_Y"], freq, MEDIUM, k["DIM"])
        s.text(L["LEFT_X"] + s.width(freq, MEDIUM) + 3, 70, "MHz", SMALL, k["DIM"])

    # bottom strip
    zone = zone_of(lists, c.number)
    if zone:
        name, place, count = zone
        if len(name) <= 12:
            s.text(4, 94, name, MEDIUM, k["TEXT"])
        else:
            s.text(4, 99, name[:16], BOLD, k["TEXT"])
        s.right(156, 99, "CH %d/%d" % (place, count), SMALL, k["DIM"])
    x, y, w, h = L["SIG"]
    s.round_rect(x, y, w, h, 2, k["TRACK"])
    low, high = L["SIG_DBM"]
    for unit, tall in ((1, 2), (3, 2), (5, 2), (7, 2), (9, 3)):   # S1..S9, 6 dB each; S9 = -73 dBm
        dbm = -73 - 6 * (9 - unit)
        s.fill(x + round((dbm - low) * w / (high - low)), 123, 1, tall, k["DIM"])
    return s.px
