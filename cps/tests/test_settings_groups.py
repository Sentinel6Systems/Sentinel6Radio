# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The 7 groups of the settings, each a view in the tree."""

import os
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps.devices import tyt_og_settings as st                            # noqa: E402

GROUPS = {
    "Display": ["Display Mode", "Auto Night Display", "Day Brightness", "Night Brightness", "Timeout Brightness",
                "Backlight Mode", "Backlight Timeout", "Screen", "Text Size", "Main Screen", "Volume Indicator",
                "Volume Indicator Color", "LED Indicator", "Contact Display Order", "Last Talker Time",
                "Welcome Text, Line 1", "Welcome Text, Line 2"],
    "Sound": ["Key Beep", "Beep Volume", "TOT Beep", "TX Beep", "RX Beep", "Talker Beep", "Talk Permit Delay",
              "DMR Mic Gain", "Analog Mic Gain", "DMR RX AGC"],
    "Transmit and Receive": ["TX Inhibit", "PTT Latch", "Private Calls", "VHF Squelch", "UHF Squelch", "CC Filter",
                             "TS Filter", "Analog Filter", "DMR Filter Time", "DMR CRC Check"],
    "Scan": ["Scan Mode", "Scan Delay", "Scan Dwell Time", "Scan at Power-On"],
    "Time and Location": ["Time in Header", "Time Zone", "Local Time", "GPS", "Units", "Coordinate Format", "Bearing",
                          "Send Position on DMR"],
    "Power and Battery": ["Auto Power Off", "Auto Power Off, RX Resets Time", "Battery Saver Level",
                          "Battery Voltage Correction", "Temperature Correction"],
    "Buttons and Keypad": ["Side Button 1, Short Press", "Side Button 1, Long Press", "Side Button 1, Hold + Knob",
                           "Side Button 2, Short Press", "Side Button 2, Long Press", "Side Button 2, Hold + Knob",
                           "* Key, Long Press", "# Key, Long Press", "Up/Down Keys, Short Press",
                           "Up/Down Keys, Long Press", "Keypad Auto Lock", "Channel Knob When Locked",
                           "Key Long Press Time", "Key Repeat Time", "Channels Read Only"],
}


class Groups(unittest.TestCase):
    def test_the_table(self):
        self.assertEqual({g: [f[2] for f in st.FIELDS if f[1] == g] for g in st.GROUPS}, GROUPS)
        self.assertEqual(list(st.GROUPS), list(GROUPS))
        self.assertEqual(len(st.FIELDS), sum(map(len, GROUPS.values())))       # every setting is in a group

    def test_each_view_shows_its_group(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui.app import TREE, VIEWS
            from s6cps.ui.template_page import TemplatePage
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        from test_channel_order import Host
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.assertEqual(TREE, (("radio", ()), ("Settings", tuple(GROUPS)),
                                ("Codeplug", ("channels", "zones", "contacts", "rx_group_lists", "keys")), ("fleet", ())))
        self.assertFalse({"General Settings", "Buttons"} & {name for _, name in VIEWS})
        page = TemplatePage(Host())
        self.assertFalse(page.settings_area.isAncestorOf(page.radio_id))        # they are in the Radio view
        self.assertFalse(page.settings_area.isAncestorOf(page.display_name))
        for group, parts in st.PARTS.items():                                   # each setting once, in one part
            self.assertEqual(sorted(n for _, names in parts for n in names),
                             sorted(f[0] for f in st.FIELDS if f[1] == group))
        page.template["settings"] = {"write": False, "volume_indicator": False, "volume_color": True}
        page.refresh()
        page.set_option("settings", True)                                       # as set in the Write window
        self.assertTrue(page.settings_write.isChecked())                        # the one in the views follows
        page.settings_write.click()
        self.assertFalse(page.template["settings"]["write"])
        page.settings_write.click()
        self.assertTrue(page.template["settings"]["write"])
        page.written()
        self.assertFalse(page.template["settings"]["write"])                    # off after the Write
        self.assertFalse(page.settings_write.isChecked())
        box = page.setting_boxes["volume_indicator"]                            # Off: the color has no effect
        for on in (False, True):
            box.setCurrentIndex(box.findData(on))
            self.assertEqual(page.setting_boxes["volume_color"].isEnabled(), on)
        self.addCleanup(page.deleteLater)
        for number, group in enumerate(GROUPS):
            page.show_settings(group)
            self.assertEqual(page.title.text(), group.upper())
            self.assertEqual([not frame.isHidden() for frame in page.setting_groups], [n == number for n in range(7)])
            self.assertEqual(page.buttons_note.isHidden(), group != "Buttons and Keypad")
            page.refresh()                                                      # a refresh keeps the view
            self.assertFalse(page.setting_groups[number].isHidden())


if __name__ == "__main__":
    unittest.main()
