# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The table of Radio Types: the UV390 rows are as before it, and a row that is not finished
is not offered anywhere."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import unittest

from s6cps.core import firmware, model, package, radio_types, roster
from s6cps.devices import tyt_og_codeplug as cp


class Table(unittest.TestCase):
    def test_the_names_and_the_uv390_as_before(self):
        self.assertEqual(model.RADIO_TYPE, {"5w": "UV390 5W", "10w": "UV390 10W", "dm32": "DM32 8W"})
        self.assertEqual(model.TYPE_TEXT, {"tyt-mduv390-5w": "UV390 5W", "tyt-mduv390-10w": "UV390 10W",
                                           "baofeng-dm32uv": "DM32 8W"})
        for key in ("5w", "10w"):
            t = radio_types.TYPES[key]
            self.assertEqual((t.number, t.link, t.offset), (6, radio_types.USB, 0))
        self.assertEqual([cp.power_level_of(b, "5w")[0] for b in (1, 3, 6, 8, 9, 0, 2, 255)],
                         ["V-LO", "LO", "MED", "HI", "HI", "HI", "HI", "HI"])
        self.assertEqual([cp.power_level_of(b, "10w")[0] for b in (1, 3, 6, 8, 9, 0, 2, 255)],
                         ["V-LO", "LO", "MED", "HI", "V-HI", "V-HI", "V-HI", "V-HI"])

    def test_only_finished_types_are_offered(self):
        for offered in (roster.VARIANTS, package.VARIANTS, tuple(model.RADIO_TYPE)):
            self.assertEqual(offered, ("5w", "10w", "dm32"))
        self.assertIsNone(firmware.named("Sentinel6-UV390-1.3.0-dm32.s6fw"))
        self.assertIsNone(firmware.named("Sentinel6-DM32-1.5.0-5w.s6fw"))
        for name, found in (("Sentinel6-UV390-1.3.0-10w.s6fw", ("1.3.0", "10w")),
                            ("Sentinel6-DM32-1.5.0.s6fw", ("1.5.0", "dm32"))):
            self.assertEqual(firmware.named(name), found)
            self.assertEqual(firmware.file_name(*found), name)
        for key in ("db25",):
            with self.assertRaises(ValueError):
                roster.add(model.Identity(unit="0" * 12), key)
            with self.assertRaises(package.PackageError):
                package.manifest_for(b"\0" * 5000, "1.0", key, "r", "20260101000000")

    def test_cable_radios(self):
        dm32, db25 = radio_types.TYPES["dm32"], radio_types.TYPES["db25"]
        self.assertEqual((dm32.number, dm32.link, dm32.offset), (0x5332, radio_types.CABLE, 0x700000))
        self.assertEqual((db25.number, db25.link, db25.offset), (0x5325, radio_types.CABLE, 0))
        self.assertEqual([cp.power_level_of(b, "dm32")[0] for b in (1, 3, 6, 8, 9, 0)],
                         ["V-LO", "LO", "MED", "HI", "V-HI", "V-HI"])
        self.assertEqual([cp.power_level_of(b, "db25")[0] for b in (1, 3, 6, 8, 9, 0)],
                         ["V-LO", "LO", "MED", "HI", "V-HI", "V-HI"])
        # each radio has its own watts for a name; where they are not known, only the name is shown
        self.assertEqual([cp.power_text(b, "dm32") for b in (1, 3, 9)],
                         ["V-LO (500 mW)", "LO (1 W)", "V-HI (8 W UHF / 9 W VHF)"])
        self.assertEqual([cp.power_text(b, "db25") for b in (1, 3, 6, 8, 9)],
                         ["V-LO", "LO", "MED (5 W)", "HI", "V-HI (20 W)"])

    def test_keys_and_names_are_different(self):
        types = radio_types.TYPES.values()
        for field in ("key", "name", "radio_type"):
            self.assertEqual(len({getattr(t, field) for t in types}), len(types))
        for t in types:
            self.assertEqual([b for _, _, b in t.power], sorted(b for _, _, b in t.power))


if __name__ == "__main__":
    unittest.main()
