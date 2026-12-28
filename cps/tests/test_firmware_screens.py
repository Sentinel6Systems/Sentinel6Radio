# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The Radio Screen Preview against the radio, pixel by pixel. The pictures in tests/screens are drawn by the drawing
code of the UV390 and the DM32 firmware itself, for the channels of cases.json. All names and numbers are made up."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import json
import os
import unittest
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from s6cps.devices import radio_layout                                   # noqa: E402
from s6cps.ui import radio_screen as rs                                   # noqa: E402
from s6cps.ui.qt import QtGui                                             # noqa: E402

HERE = Path(__file__).resolve().parent / "screens"
CASES = json.loads((HERE / "cases.json").read_text(encoding="utf-8"))


def preview(case, variant, night):
    entry = dict(number=500, name=case["name"], rx_mhz=case["rx"], tx_mhz=case["tx"], mode=case["mode"].rstrip("+"),
                 encryption=None if case["mode"] == "FM" else "clear", power_level=case["power"],
                 zone_skip=case.get("skip", False), wide=False, rx_only=False)
    if case["mode"].startswith("SPDR"):
        entry["spdr_rate"] = 4 if case["mode"] == "SPDR+" else 3
    channels = list(range(1, case["count"] + 1))
    channels[case["place"] - 1] = 500
    zones = {"zones": [{"number": 1, "name": case["zone"], "channels": channels}]}
    return rs.draw(entry, zones, variant, night, case.get("gps", False))


class AsTheRadio(unittest.TestCase):
    def compare(self, variant, night):
        model = rs.model_of(variant)
        sheet = QtGui.QImage(str(HERE / ("%s-%s.png" % (model, "night" if night else "day"))))
        w, h = rs.size_of(variant)
        self.assertEqual((sheet.width(), sheet.height()), (w, h * len(CASES)))
        k, (x0, y0, bw, bh) = rs.colours(night), radio_layout.SCREENS[model]["signal"]
        for i, case in enumerate(CASES):
            px, wrong = preview(case, variant, night), []
            for y in range(h):
                for x in range(w):
                    radio = rs.panel(sheet.pixel(x, i * h + y) & 0xFFFFFF)
                    # The radio measures the noise of its place and shows it in grey. The preview has no signal.
                    if radio == rs.panel(k["NOISE"]) and x0 <= x < x0 + bw and y0 <= y < y0 + bh:
                        radio = rs.panel(k["TRACK"])
                    if radio != rs.panel(px[y * w + x]):
                        wrong.append((x, y))
            self.assertEqual(wrong[:8], [], "%s, %s: %d pixels differ" % (variant, case, len(wrong)))

    def test_uv390(self):
        self.compare("5w", False)
        self.compare("5w", True)

    def test_dm32(self):
        self.compare("dm32", False)
        self.compare("dm32", True)

    def test_what_is_compared(self):
        """Each mode, and names of 6, 9, 13 and 16 characters."""
        self.assertEqual({c["mode"] for c in CASES}, {"FM", "DMR", "SPDR", "SPDR+"})
        self.assertLessEqual({6, 9, 13, 16}, {len(c["name"]) for c in CASES})
        # a wrong pixel is found
        self.assertNotEqual(preview(CASES[0], "5w", False), preview(dict(CASES[0], name="Base l"), "5w", False))


if __name__ == "__main__":
    unittest.main()
