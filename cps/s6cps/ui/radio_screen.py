# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The Radio Screen Preview: the home screen of the radio for one channel, drawn as the radio draws it, on the
screen of a UV390 (160 x 128 pixels) or of a DM32 (220 x 310). The letters are Sentinel6 Mono (devices/radio_fonts.py),
the icons are the ones of the radios (devices/radio_icons.py) and the places are in devices/radio_layout.py. No Qt: the
result is a list of 24-bit colours, row by row; the window (template_page.py) shows it.

Only what the codeplug holds is drawn. The rest is at rest: no signal, no call, not sending, the antenna idle, the
battery full, and the GPS icon without a fix.
"""

import functools
import math

from ..devices import radio_fonts, radio_icons, radio_layout, tyt_og_codeplug as cp
from . import template_form as form

L = radio_layout.LAYOUT


def model_of(variant):
    """The screen of a Radio Type: "dm32", else "uv390" (also with no radio)."""
    return variant if variant in radio_layout.SCREENS else "uv390"


def size_of(variant):
    return radio_layout.SCREENS[model_of(variant)]["size"]


def panel(rgb):
    """The three parts of a colour as the panel has them: 5, 6 and 5 bits."""
    return rgb >> 19 & 0x1F, rgb >> 10 & 0x3F, rgb >> 3 & 0x1F


def shown(rgb):
    """A 24-bit colour as the panel shows it: cut to RGB565, the top bits repeated."""
    r, g, b = panel(rgb)
    return (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2)


def blend(over, under, level):
    """`level` thirds of the colour `over` on the colour `under`: the soft edges of the largest letters."""
    if level == 3:
        return over
    r, g, b = ((a * level + c * (3 - level) + 1) // 3 for a, c in zip(panel(over), panel(under)))
    return shown(r << 19 | g << 10 | b << 3)


def colours(night):
    return {name[4:]: shown(value[1 if night else 0]) for name, value in L.items() if name.startswith("TYT_")}


def mode_of(c):
    """(badge text, colour name) as the radio: the mode only. FM (also at 12.5 kHz), DMR (clear or encrypted), SPDR or
    SPDR+ (3200). The key icons show only while a call is decoded; the preview draws the idle card, which has none."""
    if c.mode == "SPDR":
        return cp.spdr_badge(c), "VIOLET"
    if c.mode in cp.DIGITAL:
        return "DMR", "BLUE"
    return "FM", "GREEN"


def frequency_text(mhz):
    """'467.3750': 4 decimals, cut (not rounded), as the channel screen."""
    return "%.4f" % (math.floor(round(mhz * 1000000)) // 100 / 10000)


@functools.lru_cache(maxsize=None)
def letter(font, code):
    """[(x, y, level)] of the pixels of a letter. A character that the font does not have is a "?"."""
    width, height, bits, data = radio_fonts.FONTS[font]
    if code == 32:
        return []
    if not radio_fonts.FIRST <= code <= radio_fonts.LAST:
        code = ord("?")
    size = (width * height * bits + 7) // 8
    number = int.from_bytes(data[(code - radio_fonts.FIRST) * size:(code - radio_fonts.FIRST + 1) * size], "big")
    full, dots = (1 << bits) - 1, []
    for i in range(width * height):
        level = number >> (size * 8 - (i + 1) * bits) & full
        if level:
            dots.append((i % width, i // width, level if bits == 2 else 3))
    return dots


def text_width(font, text):
    return len(text) * radio_fonts.FONTS[font][0]


def height_of(font):
    return radio_fonts.FONTS[font][1]


class Screen:
    def __init__(self, model, night):
        self.model, self.at = model, radio_layout.SCREENS[model]
        self.w, self.h = self.at["size"]
        self.k = colours(night)
        self.px = [self.k["BG"]] * (self.w * self.h)

    def fill(self, x, y, w, h, colour):
        for yy in range(max(0, y), min(self.h, y + h)):
            for xx in range(max(0, x), min(self.w, x + w)):
                self.px[yy * self.w + xx] = colour

    def cut(self, row, h, r):
        """How many pixels a round corner takes from each end of this row of a box. Each radio has its own rule."""
        if self.model == "uv390":
            dy = max(r - row, row - (h - 1 - r), 0)
            return next((i for i in range(r) if dy == 0 or (r - i) ** 2 + dy * dy <= r * r + 1), r)
        row = min(row, h - 1 - row)
        if row >= r:
            return 0
        cut = r
        while cut > 0 and (2 * (r - cut) + 1) ** 2 + (2 * (r - row) - 1) ** 2 <= 4 * r * r:
            cut -= 1
        return cut

    def round_box(self, x, y, w, h, r, colour):
        for row in range(h):
            cut = self.cut(row, h, r)
            self.fill(x + cut, y + row, w - 2 * cut, 1, colour)

    def text(self, x, y, text, font, colour):
        """Draws a text and returns where it ends."""
        step = radio_fonts.FONTS[font][0]
        for ch in text:
            for dx, dy, level in letter(font, ord(ch)):
                if 0 <= x + dx < self.w and 0 <= y + dy < self.h:
                    i = (y + dy) * self.w + x + dx
                    self.px[i] = blend(colour, self.px[i], level)
            x += step
        return x

    def right(self, x_end, y, text, font, colour):
        self.text(x_end - text_width(font, text), y, text, font, colour)

    def icon(self, name, x, y, colour):
        """Draws an icon and returns its width."""
        rows = radio_icons.ICONS[self.at["u"]][name]
        for yy, row in enumerate(rows):
            for xx, dot in enumerate(row):
                if dot == "#":
                    self.fill(x + xx, y + yy, 1, 1, colour)
        return len(rows[0])


def name_lines(name, model="uv390"):
    """[(text, font, y)]: the largest of big, reduced and medium that fits on one line, else medium on two lines. The
    split is at the last space that lets both lines fit, else where the first line is full; the spaces at the split
    are dropped. A name is never cut. A name that is not big is in the middle of the height that a big name has."""
    at = radio_layout.SCREENS[model]
    fonts, room = at["fonts"], at["name_room"]
    name = name.rstrip()
    for role in ("big", "reduced", "medium"):
        if text_width(fonts[role], name) <= room:
            return [(name, fonts[role], at["name_y"] + (height_of(fonts["big"]) - height_of(fonts[role])) // 2)]
    line = room // radio_fonts.FONTS[fonts["medium"]][0]
    first, second = name[:line], name[line:]
    for i in range(len(name) - 1, 0, -1):
        if name[i] == " ":
            a, b = name[:i].rstrip(), name[i:].lstrip()
            if len(a) <= line and len(b) <= line:
                first, second = a, b
                break
    return [(first, fonts["medium"], at["line_ys"][0]), (second, fonts["medium"], at["line_ys"][1])]


def zone_of(lists, number):
    """(zone name, place, count) of the first zone that holds the channel, or None."""
    for z in lists.get("zones", []):
        if number in z["channels"]:
            return z["name"], z["channels"].index(number) + 1, len(z["channels"])
    return None


def status_bar(s, c, gps):
    k, u, fonts = s.k, s.at["u"], s.at["fonts"]
    small, bold = fonts["small"], fonts["bold"]
    text_y = (14 * u - height_of(small)) // 2

    battery = s.w - 10 * u                                      # full
    s.icon("battery", battery, u, k["TEXT"])
    s.fill(battery + u, 3 * u, 5 * u, 9 * u, k["GREEN"])
    percent = "100%"
    s.right(battery - 3 * u, text_y, percent, small, k["TEXT"])
    room_end = battery - 3 * u - text_width(small, percent) - 5 * u

    s.icon("antenna", 2 * u, u, k["DIM"])
    badge, mode = mode_of(c)
    x, width = 17 * u, text_width(bold, badge) + 8 * u
    s.round_box(x, u, width, 12 * u, 3 * u, k[mode])
    s.text(x + 4 * u, u + (12 * u - height_of(bold)) // 2, badge, bold, k["BG"])
    x += width + 4 * u
    direct = c.rx_mhz is not None and c.tx_mhz is not None and round(c.rx_mhz * 1e5) == round(c.tx_mhz * 1e5)
    x += s.icon("direct" if direct else "duplex", x, 2 * u, k["DIM"]) + 4 * u
    if gps:                         # an item that has no room in the first row goes to the second row, if there is one
        width = len(radio_icons.ICONS[u]["gps"][0])
        for row, (start, end) in zip(s.at["rows"], ((x, room_end), (2 * u, s.w - 2 * u))):
            if start + width <= end:
                s.icon("gps", start, row + u, k["NOISE"])
                break


def draw(entry, lists, variant="5w", night=False, gps=False):
    """The colours of the radio's channel screen for channel `entry` (the idle card). `variant`: the Radio Type, for
    the screen and the power names. `gps`: GPS is on in the codeplug."""
    c = form.as_channel(entry) if isinstance(entry, dict) else entry
    s = Screen(model_of(variant), night)
    k, at, fonts = s.k, s.at, s.at["fonts"]
    small, bold, medium = fonts["small"], fonts["bold"], fonts["medium"]
    mode = mode_of(c)[1]
    status_bar(s, c, gps)

    # the card
    x, y, w, h = at["card"]
    edge, r = at["edge"], at["radius"]
    s.round_box(x, y, w, h, r, k[mode])
    s.fill(x + edge, y, r, h, k["CARD"])
    s.round_box(x + edge, y, w - edge, h, r, k["CARD"])
    line, top, end = at["column"]
    s.fill(line, top, 1, end - top, k["TRACK"])
    middle, room = at["column_room"]
    power = cp.power_level_of(c.power_level, variant)[0]
    s.text(middle + (room - text_width(bold, power)) // 2, at["power_y"], power, bold, k["DIM"])
    if c.zone_skip:
        s.text(middle + (room - text_width(bold, "SKIP")) // 2, at["skip_y"], "SKIP", bold, k["AMBER"])
    for text, font, y in name_lines(c.name, s.model):
        s.text(at["left"], y, text, font, k["TEXT"])
    if c.rx_mhz is not None:
        x = s.text(at["left"], at["freq_y"], frequency_text(c.rx_mhz), medium, k["DIM"])
        s.text(x + 3, at["freq_y"] + 7, "MHz", small, k["DIM"])

    # bottom strip: the zone in the medium letters if it fits beside "CH n/m"
    zone = zone_of(lists, c.number)
    if zone:
        name, place = zone[0], "CH %d/%d" % zone[1:]
        if text_width(medium, name) <= s.w - 8 - text_width(small, place) - 4:
            s.text(4, at["zone_y"], name, medium, k["TEXT"])
        else:
            s.text(4, at["place_y"], name, bold, k["TEXT"])
        s.right(s.w - 4, at["place_y"], place, small, k["DIM"])
    x, y, w, h = at["signal"]
    s.round_box(x, y, w, h, 2, k["TRACK"])
    low, high = L["SIG_DBM"]
    u = at["u"]
    for unit in (1, 3, 5, 7, 9):                                # S1 to S9, 6 dB each; S9 = -73 dBm
        dbm = -73 - 6 * (9 - unit)
        s.fill(x + (dbm - low) * w // (high - low), y + h + 2, u, (3 if unit == 9 else 2) * u, k["DIM"])
    return s.px
