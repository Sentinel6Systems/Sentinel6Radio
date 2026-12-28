# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests of the Radio Screen (ui/radio_screen.py): the drawing, and the copy of
the layout values against the firmware's note. No Qt, no radio."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps.devices import radio_fonts, radio_layout                       # noqa: E402
from s6cps.ui import radio_screen as rs                                   # noqa: E402

ZONES = {"zones": [{"number": 1, "name": "Zone 1", "channels": [1, 2, 3, 4, 5]}]}


def entry(**change):
    e = dict(number=5, name="SPDR5", rx_mhz=467.375, tx_mhz=467.375, mode="SPDR", encryption="key 3",
             power_level=8, zone_skip=False, wide=False, rx_only=False)
    e.update(change)
    return e


def at(px, x, y):
    return px[y * 160 + x]


class Layout(unittest.TestCase):
    def test_values(self):
        self.assertEqual(radio_layout.LAYOUT["DISPLAY"], (160, 128))
        self.assertEqual(radio_layout.LAYOUT["TYT_VIOLET"], (0xC040FF, 0xB00040))
        self.assertEqual(radio_layout.LAYOUT["SIG"], (4, 113, 152, 8))


class Letters(unittest.TestCase):
    def test_sizes_and_licence(self):
        for name, (w, h, bits, data) in radio_fonts.FONTS.items():
            self.assertTrue(name.startswith("%dx%d-" % (w, h)))
            self.assertEqual(len(data), (radio_fonts.LAST - radio_fonts.FIRST + 1) * ((w * h * bits + 7) // 8), name)
        text = Path(radio_fonts.__file__).read_text(encoding="utf-8")
        self.assertIn("Copyright (C) 2020 Dimitar Toshkov Zhekov, with Reserved Font Name", text)
        self.assertIn("Copyright (C) 2026 Sentinel6 Systems", text)
        self.assertTrue((Path(__file__).resolve().parent.parent / "licenses" / "firmware" / "Sentinel6-Mono-OFL.txt").is_file())

    def test_each_size_is_its_own_drawing(self):
        """The reduced size is not the big one with pixels left out."""
        used = {font for at in radio_layout.SCREENS.values() for font in at["fonts"].values()}
        self.assertEqual(used, set(radio_fonts.FONTS))
        self.assertEqual({level for _, _, level in rs.letter("26x52-bold", ord("S"))}, {1, 2, 3})   # soft edges
        self.assertEqual({level for _, _, level in rs.letter("16x32-bold", ord("S"))}, {3})
        self.assertEqual(rs.letter("8x16-bold", ord("?")), rs.letter("8x16-bold", 0xE9))            # not in the font


class Drawing(unittest.TestCase):
    def test_size_and_colours(self):
        # size and colours
        px = rs.draw(entry(), ZONES)
        self.assertEqual(len(px), 160 * 128)
        k = rs.colours(False)
        self.assertEqual(at(px, 0, 0), k["BG"])
        self.assertEqual(at(px, 4, 50), k["VIOLET"])            # the left edge in the mode colour
        self.assertEqual(at(px, 110, 45), k["CARD"])        # between the name and the column
        # shown colour
        self.assertEqual(rs.shown(0xC040FF), 0xC641FF)          # the note's "Shown" column
        self.assertEqual(rs.shown(0x0A0E13), 0x080C10)
        # night
        px = rs.draw(entry(), ZONES, night=True)
        self.assertEqual(at(px, 0, 0), 0)
        self.assertEqual(at(px, 4, 50), rs.shown(0xB00040))

    def test_modes(self):
        # modes
        self.assertEqual(rs.mode_of(rs.form.as_channel(entry())), ("SPDR", "VIOLET"))
        self.assertEqual(rs.mode_of(rs.form.as_channel(entry(mode="DMR", encryption="clear"))), ("DMR", "BLUE"))
        self.assertEqual(rs.mode_of(rs.form.as_channel(entry(mode="DMR"))), ("DMR", "BLUE"))    # encrypted: DMR
        self.assertEqual(rs.mode_of(rs.form.as_channel(entry(mode="FM", encryption=None))), ("FM", "GREEN"))
        self.assertEqual({rs.mode_of(rs.form.as_channel(entry(mode=m, spdr_rate=rate)))[0]
                          for m, rate in (("FM", None), ("DMR", None), ("SPDR", 2), ("SPDR", 4))},
                         set(rs.L["BADGES"]))                              # exactly the note's badges, no KEY?
        self.assertNotIn("KEY?", rs.L["BADGES"])
        self.assertEqual(rs.L["VFO_KEY_Y"], 37)
        # spdr at 3200
        self.assertEqual(rs.mode_of(rs.form.as_channel(entry(spdr_rate=4))), ("SPDR+", "VIOLET"))
        for rate in (1, 2, 3, None):
            self.assertEqual(rs.mode_of(rs.form.as_channel(entry(spdr_rate=rate))), ("SPDR", "VIOLET"))
        self.assertNotEqual(rs.draw(entry(spdr_rate=4), ZONES), rs.draw(entry(spdr_rate=2), ZONES))

    def test_no_red_for_a_key(self):
        k = rs.colours(False)
        for m in ("DMR", "SPDR"):                                           # an encrypted channel, idle card
            px = rs.draw(entry(mode=m), ZONES)
            self.assertNotEqual(at(px, 4, 50), k["RED"], m)

    def test_names(self):
        # name rule
        y = rs.L["NAME_Y"]
        self.assertEqual(rs.name_lines("SPDR5  "), [("SPDR5", "16x32-bold", y)])
        self.assertEqual(rs.name_lines("DMR Clear"), [("DMR Clear", "12x24-bold", y + 4)])
        self.assertEqual(rs.name_lines("ABCDEFGHIJKLM"), [("ABCDEFGHIJKLM", "8x16-bold", y + 8)])
        for n, fonts in ((6, ["26x52-bold"]), (7, ["16x32-bold"]), (9, ["16x32-bold"]), (10, ["12x24-bold"]),
                         (13, ["12x24-bold"]), (14, ["12x24-bold"] * 2), (16, ["12x24-bold"] * 2)):
            self.assertEqual([line[1] for line in rs.name_lines("ABCDEFGHIJKLMNOP"[:n], "dm32")], fonts, n)
        # two line names
        one, two = rs.L["NAME_LINE1_Y"], rs.L["NAME_LINE2_Y"]
        texts = lambda name: [line[0] for line in rs.name_lines(name)]
        self.assertEqual(texts("ABCDEFGHIJKLMNOP"), ["ABCDEFGHIJKLM", "NOP"])         # no space: at 13
        self.assertEqual(texts("Fire Dept North"), ["Fire Dept", "North"])            # the last fitting space
        self.assertEqual(texts("A BCDEFGHIJKLMNO"), ["A BCDEFGHIJKL", "MNO"])         # "BCDEFGHIJKLMNO" is 14: at 13
        self.assertEqual([line[2] for line in rs.name_lines("Fire Dept North")], [one, two])
        for name in ("ABCDEFGHIJKLMNOP", "Fire Dept North", "GMRS RPT 15 X"):
            self.assertTrue(all(len(line[0]) <= 13 for line in rs.name_lines(name)), name)
            self.assertEqual("".join(t for t, *_ in rs.name_lines(name)).replace(" ", ""), name.replace(" ", ""))

    def test_frequency_and_zone(self):
        # frequency
        self.assertEqual(rs.frequency_text(467.375), "467.3750")
        self.assertEqual(rs.frequency_text(146.52125), "146.5212")
        # zone
        self.assertEqual(rs.zone_of(ZONES, 5), ("Zone 1", 5, 5))
        self.assertIsNone(rs.zone_of(ZONES, 9))
        rs.draw(entry(number=9, zone_skip=True, name="A long channel name", rx_mhz=None), {"zones": []}, "10w")

    def test_a_long_zone_name(self):
        """The medium letters if the name fits beside the place in the zone, else the small bold ones."""
        for variant, size, medium_top, small_top in (("5w", 14, 94, 99), ("dm32", 13, 230, 237)):
            w, _ = rs.size_of(variant)
            for n, top in ((size, medium_top), (size + 1, small_top)):
                zones = {"zones": [{"number": 1, "name": "HHHHHHHHHHHHHHHH"[:n], "channels": [1, 2, 3, 4, 5]}]}
                px, k = rs.draw(entry(), zones, variant), rs.colours(False)
                rows = [y for y in range(medium_top, medium_top + 24) if k["TEXT"] in px[y * w:y * w + w]]
                self.assertGreaterEqual(rows[0], top)
                self.assertEqual(rows[0] >= small_top, top == small_top, (variant, n))

    def test_the_screen_of_each_radio(self):
        for variant, size in (("5w", (160, 128)), ("10w", (160, 128)), ("dm32", (220, 310)), (None, (160, 128))):
            self.assertEqual(rs.size_of(variant), size)
        self.assertEqual(len(rs.draw(entry(), ZONES, "dm32")), 220 * 310)

    def test_the_gps_icon(self):
        """In the color for no fix, and only if GPS is on."""
        for variant in ("5w", "dm32"):
            off, on = rs.draw(entry(), ZONES, variant), rs.draw(entry(), ZONES, variant, gps=True)
            changed = [i for i in range(len(on)) if on[i] != off[i]]
            self.assertTrue(changed)
            self.assertEqual({on[i] for i in changed}, {rs.colours(False)["NOISE"]})

    def test_skip_drawn_in_amber(self):
        k = rs.colours(False)
        with_skip = rs.draw(entry(zone_skip=True), ZONES)
        without = rs.draw(entry(), ZONES)
        changed = [i for i in range(len(with_skip)) if with_skip[i] != without[i]]
        self.assertTrue(changed)
        self.assertTrue(all(with_skip[i] == k["AMBER"] for i in changed))


if __name__ == "__main__":
    unittest.main()
