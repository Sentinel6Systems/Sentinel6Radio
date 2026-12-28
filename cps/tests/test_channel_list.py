# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The Channels list (CPS 1.3.40): short column titles with the full name as the
hover text, the badge alone in the Type column, each column as wide as its
content, and No., Name and Type fixed at the left. No radio."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import os
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps.devices import tyt_og_template as tp          # noqa: E402
from s6cps.ui import template_form as form                # noqa: E402
from s6cps.ui import theme                                # noqa: E402
from test_backup import made_up_image                      # noqa: E402

APPROVED = ["No.", "Name", "Type", "RX (MHz)", "TX (MHz)", "CC", "TS", "Contact", "Key", "Rate", "RX Tone",
            "TX Tone", "BW (kHz)", "RX Only", "Talkaround", "Admit", "Power", "Squelch", "TOT", "Zone Skip"]


class Titles(unittest.TestCase):
    def test_titles(self):
        # the short titles
        self.assertEqual([form.CHANNEL_TITLES[c][0] for c in form.CHANNEL_COLUMNS], APPROVED)
        # the hover text is the full name
        for column in form.CHANNEL_COLUMNS[1:]:
            self.assertTrue(form.CHANNEL_TITLES[column][1].startswith(column.split(" (")[0]), column)
        self.assertEqual(form.CHANNEL_TITLES["No."], ("No.", "Channel Number"))
        self.assertEqual(form.CHANNEL_TITLES["Zone Scan Skip"], ("Zone Skip", "Zone Scan Skip"))
        self.assertEqual(form.CHANNEL_TITLES["Encryption"], ("Key", "Encryption"))
        # the first three columns stay
        self.assertEqual(form.CHANNEL_COLUMNS[:form.CHANNEL_FROZEN], ["No.", "Channel Name", "Channel Type"])


class Table(unittest.TestCase):
    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets, Qt
            from s6cps.ui import theme, widgets
            from s6cps.ui.template_page import ModeDelegate
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.Qt, self.widgets, self.ModeDelegate, self.theme = Qt, widgets, ModeDelegate, theme
        entries = tp.from_image(made_up_image())["channels"]
        self.t = widgets.table(form.CHANNEL_COLUMNS, form.channel_rows(entries), None)
        for row, entry in enumerate(entries):
            self.t.item(row, 0).setData(Qt.ItemDataRole.UserRole, form.mode_badge(entry))
        self.delegate = ModeDelegate(self.t, lambda: theme.DAY, form.CHANNEL_COLUMNS.index("Channel Type"))
        self.t.setItemDelegate(self.delegate)
        self.frozen = widgets.FrozenColumns(self.t, form.CHANNEL_FROZEN)
        self.t.resize(500, 300)
        self.t.show()
        self.addCleanup(self.t.deleteLater)

    def test_the_frozen_columns(self):
        # the frozen columns share the list
        f, t = self.frozen, self.t
        self.assertIs(t.frozen, f)
        self.assertIs(f.model(), t.model())
        self.assertIs(f.selectionModel(), t.selectionModel())      # one selection: a row selected in one is in both
        self.assertIs(f.itemDelegate(), t.itemDelegate())          # the same badge and strip
        self.assertEqual([f.isColumnHidden(c) for c in range(t.columnCount())],
                         [False] * 3 + [True] * (t.columnCount() - 3))
        t.selectRow(1)
        self.assertEqual(f.selectionModel().selectedRows()[0].row(), 1)
        # the widths follow the list
        self.frozen.fit()
        self.assertEqual([self.frozen.columnWidth(c) for c in range(3)], [self.t.columnWidth(c) for c in range(3)])
        self.assertEqual(self.frozen.width(), sum(self.t.columnWidth(c) for c in range(3)) + 1)

    def test_the_widths(self):
        # no column takes the spare width
        head = self.t.horizontalHeader()
        modes = {head.sectionResizeMode(c) for c in range(self.t.columnCount())}
        self.assertEqual(modes, {self.widgets.QtWidgets.QHeaderView.ResizeMode.ResizeToContents})
        # the type column is the badge only
        column = form.CHANNEL_COLUMNS.index("Channel Type")
        option = self.widgets.QtWidgets.QStyleOptionViewItem()
        option.font = self.t.font()
        hint = self.delegate.sizeHint(option, self.t.model().index(0, column))
        self.assertEqual(hint.width(), self.delegate.badge_width(option.font) + 2 * self.delegate.PAD)


class Page(unittest.TestCase):
    def test_the_page_uses_them(self):
        source = (Path(form.__file__).parent / "template_page.py").read_text(encoding="utf-8")
        self.assertIn('rows(entries), None)', source)                           # no stretch column, any list
        self.assertIn("form.LIST_TITLES[kind][full]", source)
        self.assertIn("ModesDelegate(t, lambda: self.host.colours, modes)", source)
        self.assertIn("FrozenColumns(t, form.CHANNEL_FROZEN)", source)
        self.assertIn("self.place_editor(t, row, column, box)", source)         # an editor in a fixed column shows


class ChannelWindowEdge(unittest.TestCase):
    """The Channel window has a left edge in the mode colour."""

    def test_edge(self):
        source = (Path(form.__file__).parent / "template_page.py").read_text(encoding="utf-8")
        self.assertIn('self.setObjectName("channelWindow")', source)
        self.assertIn("theme.mode_colour(self.colours, self.type.currentText())", source)
        for t in form.CHANNEL_TYPES:
            self.assertTrue(theme.mode_colour(theme.DAY, t), t)
            self.assertTrue(theme.mode_colour(theme.NIGHT, t), t)


class DamagedKey(unittest.TestCase):
    """The Channel window of a channel whose key byte means nothing: it shows Damaged, and only the
    user's choice changes that."""

    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui.template_page import ChannelDialog
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        lists = tp.from_image(made_up_image())
        entry = next(c for c in lists["channels"] if c["mode"] == "DMR")
        entry["encryption"] = tp.cp.DAMAGED
        self.window = ChannelDialog(None, entry, lists, lambda e: None, theme.DAY)
        self.addCleanup(self.window.deleteLater)

    def test_it_stays_until_the_operator_selects(self):
        box = self.window.encryption
        self.assertEqual(box.currentText(), "Damaged")
        self.assertEqual(self.window.read()["encryption"], tp.cp.DAMAGED)
        self.window.type.setCurrentText("SPDR")                     # an SPDR channel has no Off: no key by itself
        self.assertEqual(box.currentText(), "Damaged")
        self.assertEqual(self.window.read()["encryption"], tp.cp.DAMAGED)
        self.window.type.setCurrentText("DMR")
        self.assertEqual(self.window.read()["encryption"], tp.cp.DAMAGED)
        box.setCurrentText("Off")
        self.assertEqual(self.window.read()["encryption"], "clear")
        box.setCurrentText("Key 4")
        self.assertEqual(self.window.read()["encryption"], "key 4")


class ToneLists(unittest.TestCase):
    """RX Tone and TX Tone are lists, in the Channel window and in the cells of the Channels list."""

    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui.template_page import ChannelDialog
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.combo_class, self.dialog = QtWidgets.QComboBox, ChannelDialog
        self.lists = tp.from_image(made_up_image())
        self.entry = next(c for c in self.lists["channels"] if c["mode"] == "FM")

    def window(self, entry):
        window = self.dialog(None, entry, self.lists, lambda e: None, theme.DAY)
        self.addCleanup(window.deleteLater)
        return window

    def test_the_window_and_the_cells(self):
        # the channel window
        window = self.window(self.entry)
        for box, field in ((window.rx_tone, "rx_tone"), (window.tx_tone, "tx_tone")):
            self.assertIsInstance(box, self.combo_class)
            self.assertFalse(box.isEditable())
            self.assertEqual([box.itemText(i) for i in range(box.count())], form.TONES)
            self.assertEqual(window.read(), self.entry)
            box.setCurrentText("DCS 023I")
            self.assertEqual(window.read()[field], "DCS 023I")
            box.setCurrentText("None")
            self.assertIsNone(window.read()[field])
            box.setCurrentText(tp.cp.squelch_text(self.entry[field]))
        # the cells
        for column in ("RX Tone", "TX Tone"):
            self.assertEqual(form.cell_choices(self.lists, self.entry, column), form.TONES)

    def test_a_tone_that_is_not_in_the_list(self):
        window = self.window(dict(self.entry, rx_tone="150.0 Hz", tx_tone="DCS 345N"))
        self.assertEqual((window.rx_tone.currentText(), window.tx_tone.currentText()), ("CTCSS 150.0 Hz", "DCS 345N"))
        self.assertEqual(window.rx_tone.count(), len(form.TONES) + 1)
        window.type.setCurrentText("DMR")
        window.type.setCurrentText("FM")
        self.assertEqual((window.read()["rx_tone"], window.read()["tx_tone"]), ("150.0 Hz", "DCS 345N"))


class OtherLists(unittest.TestCase):
    """Zones, Contacts and RX Group Lists follow the Channels list."""

    def test_titles(self):
        for kind, columns in (("zones", form.ZONE_COLUMNS), ("contacts", form.CONTACT_COLUMNS),
                              ("rx_group_lists", form.GROUP_COLUMNS), ("channels", form.CHANNEL_COLUMNS)):
            self.assertEqual(set(form.LIST_TITLES[kind]), set(columns), kind)
        self.assertEqual([form.ZONE_TITLES[c][0] for c in form.ZONE_COLUMNS],
                         ["No.", "Name", "Modes", "Count", "Channels", "P1"])
        self.assertEqual([form.GROUP_TITLES[c][0] for c in form.GROUP_COLUMNS], ["No.", "Name", "Count", "Contacts"])
        self.assertEqual([form.CONTACT_TITLES[c][0] for c in form.CONTACT_COLUMNS],
                         ["No.", "Name", "Call Type", "Call ID"])
        self.assertIn("32", form.ZONE_TITLES["Number of Channels"][1])

    def test_ranges(self):
        self.assertEqual(form.ranges(list(range(1, 31))), "1-30")
        self.assertEqual(form.ranges([1, 2, 3, 4, 5, 8, 10, 11, 12]), "1-5, 8, 10-12")
        self.assertEqual(form.ranges([7, 8]), "7, 8")                       # two numbers stay two numbers
        self.assertEqual(form.ranges([5, 4, 3]), "5, 4, 3")                 # the zone's order is kept
        self.assertEqual(form.ranges([]), form.NONE)

    def test_zone_modes(self):
        base = tp.from_image(made_up_image())["channels"][0]
        channels = [dict(base, number=1, mode="FM"), dict(base, number=2, mode="SPDR"),
                    dict(base, number=3, mode="DMR")]
        modes = form.zone_modes({"channels": [2, 1, 3, 9]}, channels)       # 9: not a channel
        self.assertEqual(modes, [b for b in form.BADGE_ORDER if b in modes])
        self.assertEqual(len(modes), 3)
        self.assertIn("SPDR", modes)
        self.assertIn("DMR", modes)
        plus = channels + [dict(base, number=4, mode="SPDR", spdr_rate=4)]
        self.assertEqual(form.zone_modes({"channels": [4, 2]}, plus), ["SPDR", "SPDR+"])
        self.assertEqual(form.zone_modes({"channels": [1, 1, 1]}, channels), [form.mode_badge(channels[0])])
