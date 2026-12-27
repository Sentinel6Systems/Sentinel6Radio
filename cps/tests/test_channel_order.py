# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The Channels list in CPS 1.3.44: Duplicate, a sort by a column heading (only the
view), Move Up / Move Down, a drag, and Renumber in This Order. Every move keeps
each zone and each P1 on the same channels. No radio."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import copy
import os
import random
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps.devices import tyt_og_codeplug as cp, tyt_og_template as tp   # noqa: E402
from s6cps.ui import template_form as form                                # noqa: E402
from test_backup import made_up_image                                      # noqa: E402

# number, name, RX MHz; the modes come from the channels of the made-up image, in turn
CHANNELS = [(1, "Bravo", 446.1), (2, "alpha", 440.5), (3, "Rptr 1", 446.1), (4, "Delta", 145.2),
            (5, "Charlie", 440.5), (7, "Echo", 462.6)]


def lists_with_zones():
    """Six channels (1 to 5 and 7: a gap at 6) and two zones; zone 1 has P1 on channel 5."""
    base = tp.from_image(made_up_image())
    models = base["channels"]
    channels = []
    for i, (n, name, rx) in enumerate(CHANNELS):
        c = copy.deepcopy(models[i % len(models)])
        c.update(number=n, name=name, rx_mhz=rx, tx_mhz=rx)
        channels.append(c)
    zone = copy.deepcopy(base["zones"][0]) if base["zones"] else {"name": "Zone"}
    zones = [dict(zone, number=1, name="Bench", channels=[3, 1, 5], p1=5),
             dict(zone, number=2, name="Hills", channels=[2, 7], p1=cp.SCAN_SELECTED)]
    return dict(base, channels=channels, zones=zones)


def names(lists):
    """What each zone holds and what its P1 is, by channel name: this must not change on a move."""
    by_number = {c["number"]: c["name"] for c in lists["channels"]}
    return [([by_number[n] for n in z["channels"]], by_number.get(z["p1"], z["p1"])) for z in lists["zones"]]


class Names(unittest.TestCase):
    def test_the_name_of_a_copy(self):
        self.assertEqual(form.duplicate_name("Rptr 1", {"Rptr 1"}), "Rptr 2")
        self.assertEqual(form.duplicate_name("Rptr 1", {"Rptr 1", "Rptr 2"}), "Rptr 3")
        self.assertEqual(form.duplicate_name("ISR2", {"ISR2"}), "ISR3")
        self.assertEqual(form.duplicate_name("Ch 07", {"Ch 07"}), "Ch 08")
        self.assertEqual(form.duplicate_name("Ch 9", set()), "Ch 10")
        self.assertEqual(form.duplicate_name("Bench", {"Bench"}), "Bench 2")
        self.assertEqual(form.duplicate_name("Bench", {"Bench", "Bench 2"}), "Bench 3")

    def test_a_long_name_keeps_its_number(self):
        new = form.duplicate_name("ABCDEFGHIJKLMN99", set())
        self.assertEqual(new, "ABCDEFGHIJKLM100")
        self.assertEqual(len(new), tp.NAME_SIZE)
        self.assertEqual(form.duplicate_name("ABCDEFGHIJKLMNOP", set()), "ABCDEFGHIJKLMNO2")


class Duplicate(unittest.TestCase):
    def test_copies_at_the_next_free_numbers(self):
        lists = lists_with_zones()
        new, added = form.duplicate_channels(lists, [3, 1])
        self.assertEqual(added, [6, 8])                          # the gap first, then after the last
        by_number = {c["number"]: c for c in new["channels"]}
        self.assertEqual((by_number[6]["name"], by_number[8]["name"]), ("Rptr 2", "Bravo 2"))
        for copy_, source in ((6, 3), (8, 1)):
            a, b = dict(by_number[copy_]), dict(by_number[source])
            for one in (a, b):
                one.pop("number"), one.pop("name")
            self.assertEqual(a, b)                               # all else is the same
        self.assertEqual(new["zones"], lists["zones"])           # copies are in no zone
        self.assertEqual(len(lists["channels"]), 6)              # the lists given are not changed

    def test_copies_of_copies(self):
        lists, first = form.duplicate_channels(lists_with_zones(), [3])
        lists, second = form.duplicate_channels(lists, first)
        self.assertEqual([c["name"] for c in lists["channels"] if c["number"] in first + second],
                         ["Rptr 2", "Rptr 3"])

    def test_no_room(self):
        lists = lists_with_zones()
        with mock.patch.dict(form.HIGHEST, {"channels": 7}):
            with self.assertRaises(form.FormError) as e:
                form.duplicate_channels(lists, [1, 2])
        self.assertTrue(str(e.exception).startswith("The codeplug has space for 1 "), str(e.exception))
        self.assertTrue(str(e.exception).endswith("The selection has 2."))


class Order(unittest.TestCase):
    def test_a_sort_is_only_the_view(self):
        channels = lists_with_zones()["channels"]
        by = lambda column, down=False: [c["number"] for c in form.sorted_channels(channels, column, down)]
        self.assertEqual(by(None), [1, 2, 3, 4, 5, 7])
        self.assertEqual(by("Channel Name"), [2, 1, 5, 4, 7, 3])          # upper and lower case alike
        self.assertEqual(by("Channel Name", True), [3, 7, 4, 5, 1, 2])
        self.assertEqual(by("RX Frequency (MHz)"), [4, 2, 5, 1, 3, 7])    # a tie stays in number order
        self.assertEqual(sorted(by("Channel Type")), [1, 2, 3, 4, 5, 7])
        self.assertEqual([c["number"] for c in channels], [1, 2, 3, 4, 5, 7])

    def test_a_move_keeps_the_zones_on_the_same_channels(self):
        lists = lists_with_zones()
        before = names(lists)
        new, new_of = form.renumber_channels(lists, [7, 1, 2, 3, 4, 5])
        self.assertEqual([c["number"] for c in new["channels"]], [1, 2, 3, 4, 5, 7])   # the gap stays
        self.assertEqual([c["name"] for c in new["channels"]], ["Echo", "Bravo", "alpha", "Rptr 1", "Delta", "Charlie"])
        self.assertEqual(new_of[7], 1)
        self.assertEqual(names(new), before)
        self.assertEqual(new["zones"][0]["p1"], 7)               # Charlie (5) is number 7 now
        self.assertEqual(new["zones"][1]["p1"], cp.SCAN_SELECTED)

    def test_random_moves(self):
        lists = lists_with_zones()
        before = names(lists)
        rng = random.Random(144)
        for _ in range(50):
            order = [c["number"] for c in lists["channels"]]
            rng.shuffle(order)
            lists, _ = form.renumber_channels(lists, order)
            self.assertEqual(names(lists), before)
        with self.assertRaises(ValueError):
            form.renumber_channels(lists, [1, 2, 3])

    def test_move_up_down_and_drop(self):
        order = [1, 2, 3, 4, 5, 7]
        self.assertEqual(form.moved(order, {3, 4}, -1), [1, 3, 4, 2, 5, 7])
        self.assertEqual(form.moved(order, {1}, -1), order)                  # the first one stays
        self.assertEqual(form.dropped(order, {4, 5}, 2), [1, 4, 5, 2, 3, 7])
        self.assertEqual(form.dropped(order, {1, 3}, None), [2, 4, 5, 7, 1, 3])
        self.assertEqual(form.dropped(order, {3}, 3), order)                  # onto itself
        self.assertEqual(form.dropped(order, {7}, 1), [7, 1, 2, 3, 4, 5])


class Host:
    """What the Codeplug page needs from the window."""

    def __init__(self):
        from s6cps.ui import theme
        self.colours, self.view, self.night, self.said = theme.DAY, "channels", False, []

    def show_progress(self, text):
        self.said.append(text)

    def confirm(self, *_args, **_kw):
        return True

    def update_commands(self, *_):
        pass

    def template_saved(self, *_):
        pass

    def show_view(self, *_):
        pass


class OnTheList(unittest.TestCase):
    """The Channels list of the Codeplug page, on Qt's offscreen screen."""

    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets, Qt
            from s6cps.ui.template_page import TemplatePage
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.Qt = Qt
        self.host = Host()
        self.page = TemplatePage(self.host)
        self.page.take(lists_with_zones(), "test")
        self.addCleanup(self.page.deleteLater)

    def rows(self):
        t = self.page.tables["channels"]
        return [int(t.item(r, 0).text()) for r in range(t.rowCount())]

    def test_heading_clicks(self):
        p = self.page
        name = form.CHANNEL_COLUMNS.index("Channel Name")
        p.sort_click(name)
        self.assertEqual(self.rows(), [2, 1, 5, 4, 7, 3])
        head = p.tables["channels"].horizontalHeader()
        self.assertTrue(head.isSortIndicatorShown())
        self.assertEqual(head.sortIndicatorSection(), name)
        p.sort_click(name)
        self.assertEqual(self.rows(), [3, 7, 4, 5, 1, 2])
        p.sort_click(name)                                        # the third click: number order
        self.assertEqual(self.rows(), [1, 2, 3, 4, 5, 7])
        self.assertFalse(p.tables["channels"].horizontalHeader().isSortIndicatorShown())
        p.sort_click(name)
        p.sort_click(0)                                           # No.: number order
        self.assertIsNone(p.channel_sort)
        p.sort_click(form.CHANNEL_COLUMNS.index("Color Code"))     # not a sort column
        self.assertIsNone(p.channel_sort)

    def cell(self, column):
        """The editor of a cell of the FM channel in the list."""
        p, t, at = self.page, self.page.tables["channels"], form.CHANNEL_COLUMNS.index(column)
        row = next(i for i, e in enumerate(p.shown("channels")) if e["mode"] == "FM")
        t.selectRow(row)                                    # a click selects the row first
        p.edit_cell(t, row, at)
        return t.frozen.indexWidget(t.model().index(row, at)) if at < t.frozen.count else t.cellWidget(row, at)

    def test_a_wrong_value_in_a_cell(self):
        """The message opens after the event of the editor is done. Inside it, the program crashed
        (CPS 1.5.0): the event loop of the message deletes the editor that Qt still works in."""
        from s6cps.ui import template_page
        p, said = self.page, []
        p.show()
        self.addCleanup(p.hide)

        def warning(parent, title, text):
            self.assertFalse(self.inside, "the message opened inside the event of the editor")
            self.assertIsNone(p.tables["channels"].editing)
            said.append(text)

        def end(send, times):
            self.inside = True
            for one in send:
                one()
            self.inside = False
            self.assertEqual(said, [])
            self.qt.processEvents()
            self.assertEqual(len(said), times)
            said.clear()

        with mock.patch.object(template_page.QtWidgets.QMessageBox, "warning", warning):
            before = copy.deepcopy(p.template["channels"])
            for column, text in (("Channel Name", ""), ("RX Frequency (MHz)", "abc"), ("TX Frequency (MHz)", "9999")):
                box = self.cell(column)
                box.setText(text)
                end([box.editingFinished.emit, box.editingFinished.emit], 1)    # a line gives it more than one time
                self.assertEqual(p.template["channels"], before)
            for c in p.template["channels"]:            # a list: the channel has something else that is wrong
                c["name"] = "BAD\u00e9"
            before = copy.deepcopy(p.template["channels"])
            for column, text in (("Channel Type", "DMR"), ("RX Tone", "DCS 023I"), ("TX Tone", "CTCSS 67.0 Hz"),
                                 ("RX Only", "Yes"), ("Channel Power", "LO (500 mW)")):
                box = self.cell(column)
                end([lambda: box.activated.emit(box.findText(text))], 1)
                self.assertEqual(p.template["channels"], before)

    def names(self):
        return {c["number"]: c["name"] for c in self.page.template["channels"]}

    def test_a_command_ends_an_open_cell(self):
        """A value that is typed and not entered counts for the command, in the right channel. CPS 1.5.0
        saved it later with the old channel number: Ctrl+Up then lost the channel next to it."""
        p = self.page
        p.show()
        self.addCleanup(p.hide)
        number = next(c["number"] for c in p.template["channels"] if c["mode"] == "FM")
        before = self.names()
        self.cell("Channel Name").setText("NEWNAME")
        p.move_channels(-1)
        self.qt.processEvents()
        self.assertEqual(self.names(), {**before, number - 1: "NEWNAME", number: before[number - 1]})
        self.cell("Channel Name").setText("AGAIN")          # the list is drawn again: a radio is connected
        p.refresh()
        self.qt.processEvents()
        self.assertEqual(self.names()[number - 1], "AGAIN")
        self.cell("Channel Name").setText("LOST")           # a Read ends: not into the codeplug that was read
        read = lists_with_zones()
        p.take(copy.deepcopy(read), "test")
        for c in read["channels"]:                          # (the same channel is not in it)
            c["name"] = "READ %d" % c["number"]
        self.qt.processEvents()
        self.cell("Channel Name").setText("LOST")
        p.take(copy.deepcopy(read), "test")
        self.qt.processEvents()
        self.assertEqual(p.template["channels"], read["channels"])

    def test_a_command_does_not_start_with_a_wrong_value(self):
        from s6cps.ui import template_page
        p, before = self.page, self.names()
        self.assertTrue(p.end_edit())                       # no cell is open
        with mock.patch.object(template_page.QtWidgets.QMessageBox, "warning") as warning:
            self.cell("RX Frequency (MHz)").setText("abc")
            p.move_channels(-1)
            self.assertFalse(warning.called)
            self.qt.processEvents()
            self.assertEqual(warning.call_count, 1)
        self.assertEqual(self.names(), before)
        self.assertTrue(p.end_edit())

    def test_a_double_click_opens_the_window_after_its_event(self):
        """Inside the event of the list, the program crashed when a radio that was connected, or a Read
        that ended, replaced the list while the window was open."""
        p, opened = self.page, []
        with mock.patch.object(p, "open_form", lambda kind, *a, **k: opened.append(kind)):
            for kind in ("channels", "zones", "contacts", "rx_group_lists"):
                t = p.tables[kind]
                if not t.rowCount():
                    continue
                t.selectRow(0)
                t.itemDoubleClicked.emit(t.item(0, 1))
                self.assertEqual(opened, [])
                self.qt.processEvents()
                self.assertEqual(opened, [kind])
                opened.clear()

    def test_a_tone_in_a_cell(self):
        p = self.page
        channel = lambda: next(c for c in p.template["channels"] if c["mode"] == "FM")
        channel()["rx_tone"] = "150.0 Hz"                         # not in the list: shown and kept
        box = self.cell("RX Tone")
        self.assertEqual((box.currentText(), box.count()), ("CTCSS 150.0 Hz", len(form.TONES) + 1))
        box.activated.emit(box.currentIndex())
        self.qt.processEvents()
        self.assertEqual(channel()["rx_tone"], "150.0 Hz")
        box = self.cell("RX Tone")
        box.activated.emit(box.findText("DCS 023I"))
        self.assertEqual(channel()["rx_tone"], "DCS 023I")

    def test_a_sorted_row_is_the_right_channel(self):
        p = self.page
        p.sort_click(form.CHANNEL_COLUMNS.index("Channel Name"))
        p.tables["channels"].selectRow(0)
        self.assertEqual(p.selected("channels")["name"], "alpha")
        self.assertEqual(p.selected_numbers(), [2])

    def test_duplicate_selects_the_copies(self):
        p = self.page
        p.select_numbers([3, 1])
        p.duplicate()
        self.assertEqual(p.selected_numbers(), [6, 8])
        p.duplicate()                                             # Ctrl+D again: copies of the copies
        names_now = {c["number"]: c["name"] for c in p.template["channels"]}
        self.assertEqual([names_now[n] for n in p.selected_numbers()], ["Bravo 3", "Rptr 3"])   # list order

    def test_moves(self):
        p = self.page
        before = names(p.template)
        p.select_numbers([7])
        p.move_channels(-1)
        self.assertEqual(p.selected_numbers(), [5])
        self.assertEqual([c["name"] for c in p.template["channels"]][-2:], ["Echo", "Charlie"])
        p.drop_channels([1], None)                                # a drag to the end
        self.assertEqual(p.template["channels"][-1]["name"], "Bravo")
        self.assertEqual(names(p.template), before)

    def test_a_closed_cell_editor_in_the_frozen_columns_is_gone_from_the_view(self):
        """A crash of an older version: the editor of a frozen column was deleted while
        the frozen view still listed it; the next layout of the view showed a deleted widget."""
        from s6cps.ui.qt import QtCore
        t = self.page.tables["channels"]
        column = form.CHANNEL_COLUMNS.index("Channel Name")
        self.assertLess(column, t.frozen.count)                    # a frozen column
        self.page.edit_cell(t, 0, column)
        index = t.model().index(0, column)
        self.assertIsNotNone(t.frozen.indexWidget(index))
        self.page.close_cell(t)
        QtCore.QCoreApplication.sendPostedEvents(None, QtCore.QEvent.Type.DeferredDelete)
        self.assertIsNone(t.frozen.indexWidget(index))
        t.frozen.doItemsLayout()                                    # crashed before the fix
        self.qt.processEvents()

    def test_no_move_while_sorted(self):
        p = self.page
        p.sort_click(form.CHANNEL_COLUMNS.index("Channel Name"))
        was = copy.deepcopy(p.template["channels"])
        p.select_numbers([7])
        p.move_channels(1)
        p.drop_channels([7], 1)
        self.assertEqual(p.template["channels"], was)
        self.assertEqual(self.host.said[-1], form.MOVE_ONLY_IN_ORDER)

    def test_renumber_in_this_order(self):
        p = self.page
        before = names(p.template)
        p.sort_click(form.CHANNEL_COLUMNS.index("Channel Name"))
        p.renumber_in_view()
        self.assertIsNone(p.channel_sort)
        self.assertEqual([c["name"] for c in p.template["channels"]],
                         ["alpha", "Bravo", "Charlie", "Delta", "Echo", "Rptr 1"])
        self.assertEqual([c["number"] for c in p.template["channels"]], [1, 2, 3, 4, 5, 7])
        self.assertEqual(names(p.template), before)


class Texts(unittest.TestCase):
    def test_texts(self):
        self.assertEqual((form.DUPLICATE, form.DUPLICATE_TIP),
                         ("Duplicate", "Makes a copy of each selected channel, at the next free number."))
        self.assertEqual((form.MOVE_UP, form.MOVE_DOWN, form.RENUMBER),
                         ("Move Up", "Move Down", "Renumber in This Order"))
        self.assertEqual(form.MOVE_ONLY_IN_ORDER,
                         "To move channels, show them in channel number order. Click the No. heading.")


if __name__ == "__main__":
    unittest.main()
