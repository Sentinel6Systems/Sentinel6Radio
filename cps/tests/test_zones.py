# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Zones: the limits (32 channels in a zone, 16 zones), the zone picker and
Add to Zone. No radio and no file."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import copy
import os
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from s6cps.devices import tyt_og_template as tp                            # noqa: E402
from s6cps.ui import template_form as form                                 # noqa: E402
from test_backup import made_up_image                                      # noqa: E402


def channel(number, name="Channel %d", mhz=446.0):
    return {"number": number, "name": name % number if "%" in name else name, "rx_mhz": mhz}


class Limits(unittest.TestCase):
    def setUp(self):
        self.lists = tp.from_image(made_up_image())

    def test_the_limits(self):
        self.assertEqual((tp.ZONE_CHANNELS_MAX, tp.ZONES_MAX, tp.ZONE_RECORD_CHANNELS), (32, 16, 80))
        self.assertEqual(form.HIGHEST["zones"], 16)

    def test_a_long_zone_is_shown_and_cannot_be_written(self):
        lists = copy.deepcopy(self.lists)
        first = lists["channels"][0]["number"]
        lists["zones"] = [{"number": 1, "name": "Long", "channels": [first] * 33}]
        self.assertIn("Zone 1: A zone can have 32 channels at most.", tp.problems(lists))

    def test_a_zone_number_above_16(self):
        lists = copy.deepcopy(self.lists)
        lists["zones"] = [{"number": 17, "name": "High", "channels": []}]
        self.assertIn("Zone 17: The number must be from 1 to 16.", tp.problems(lists))

    def test_a_zone_of_32_fits_the_record(self):
        lists = copy.deepcopy(self.lists)
        numbers = [c["number"] for c in lists["channels"]]
        zone = {"number": 1, "name": "Full", "channels": (numbers * 32)[:32]}
        record = tp.zone_record(zone)
        self.assertEqual(len(record), 16 + 80 * 2)

    def test_an_import_that_needs_too_many_zones(self):
        lists = copy.deepcopy(self.lists)
        lists["zones"] = [{"number": n, "name": "Z%d" % n, "channels": []} for n in range(1, 16)]
        rows = [{"name": "R%d" % n, "mode": "FM", "rx_mhz": 446.0 + n / 1000, "tx_mhz": 446.0 + n / 1000,
                 "rx_only": False, "rx_tone": None, "tx_tone": None, "wide": False, "colour_code": None}
                for n in range(33)]                  # 33 channels need 2 zones; there is room for 1
        with self.assertRaises(form.FormError) as e:
            form.add_channels(lists, rows, None, "Many")
        self.assertEqual(str(e.exception), "There is only room for 1 more zone.")
        form.add_channels(lists, rows[:32], None, "Many")       # 1 zone: it fits


class Joining(unittest.TestCase):
    def test_added_at_the_end_in_the_given_order(self):
        self.assertEqual(form.joined([5, 2], [9, 1]), ([5, 2, 9, 1], 0))

    def test_channels_in_the_zone_already_are_skipped(self):
        self.assertEqual(form.joined([5, 2], [2, 7, 7]), ([5, 2, 7], 2))

    def test_a_full_zone(self):
        with self.assertRaises(form.FormError) as e:
            form.joined(list(range(1, 33)), [40])
        self.assertEqual(str(e.exception), "The zone is full.")

    def test_never_a_part_of_a_selection(self):
        with self.assertRaises(form.FormError) as e:
            form.joined(list(range(1, 28)), list(range(40, 48)))
        self.assertEqual(str(e.exception), "There is only room for 5 channels.")
        self.assertEqual(form.joined(list(range(1, 28)), list(range(40, 45)))[0][-5:], list(range(40, 45)))

    def test_only_channels_in_the_zone_on_a_full_zone(self):
        self.assertEqual(form.joined(list(range(1, 33)), [3]), (list(range(1, 33)), 1))

    def test_move(self):
        self.assertEqual(form.moved([1, 2, 3, 4], {3}, -1), [1, 3, 2, 4])
        self.assertEqual(form.moved([1, 2, 3, 4], {2, 3}, -1), [2, 3, 1, 4])
        self.assertEqual(form.moved([1, 2, 3, 4], {1, 2}, -1), [1, 2, 3, 4])     # at the top: stays
        self.assertEqual(form.moved([1, 2, 3, 4], {2, 4}, 1), [1, 3, 2, 4])
        self.assertEqual(form.moved([1, 2, 3, 4], {1, 3}, 1), [2, 1, 4, 3])

    def test_search(self):
        c = channel(3, "Hill Town", 446.00625)
        for text in ("", "hill", "TOWN", "l T", "446", "446.006"):
            self.assertTrue(form.channel_matches(c, text), text)
        for text in ("Valley", "446.1", "00625"):
            self.assertFalse(form.channel_matches(c, text), text)
        self.assertEqual(form.channel_choice(c), "3  Hill Town   446.00625")


class AddToZone(unittest.TestCase):
    def setUp(self):
        self.lists = tp.from_image(made_up_image())
        self.numbers = [c["number"] for c in self.lists["channels"]]
        self.lists["zones"] = [{"number": 1, "name": "Local", "channels": self.numbers[:1]},
                               {"number": 3, "name": "Hills", "channels": []}]

    def test_to_the_end_of_the_zone(self):
        lists = form.add_to_zone(self.lists, 1, self.numbers[1:3] + self.numbers[:1])
        self.assertEqual(lists["zones"][0]["channels"], self.numbers[:3])
        self.assertEqual(self.lists["zones"][0]["channels"], self.numbers[:1])      # the given lists stay
        self.assertEqual(tp.problems(lists), [])

    def test_a_full_zone_gets_nothing(self):
        self.lists["zones"][1]["channels"] = (self.numbers * 32)[:32]
        with self.assertRaises(form.FormError) as e:
            form.add_to_zone(self.lists, 3, [n for n in self.numbers][:1] + [9999])
        self.assertEqual(str(e.exception), "The zone is full.")

    def test_new_zone_takes_the_next_free_number(self):
        lists, number = form.new_zone_with(self.lists, "Repeaters", self.numbers[:2])
        self.assertEqual(number, 2)
        self.assertEqual(next(z for z in lists["zones"] if z["number"] == 2),
                         {"number": 2, "name": "Repeaters", "channels": self.numbers[:2],
                          "p1": 0, "sample": 8})                            # zone scan: the defaults

    def test_new_zone_needs_a_name(self):
        with self.assertRaises(form.FormError) as e:
            form.new_zone_with(self.lists, "  ", self.numbers[:1])
        self.assertEqual(str(e.exception), "The Zone Name must have 1 to 16 characters.")

    def test_16_zones(self):
        self.lists["zones"] = [{"number": n, "name": "Z%d" % n, "channels": []} for n in range(1, 17)]
        self.assertTrue(form.zones_full(self.lists))
        with self.assertRaises(form.FormError):
            form.new_zone_with(self.lists, "One More", self.numbers[:1])
        self.assertEqual(form.ZONES_FULL_TIP, "There are 16 zones. This is the most that the radio can have.")


class Picker(unittest.TestCase):
    """The zone picker in the Zone dialog, on Qt's offscreen screen."""

    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:                                    # the same Qt as the window: PySide6, else PyQt6
            from s6cps.ui.qt import Qt, QtWidgets
            from s6cps.ui import template_page
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.app = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.Qt = Qt
        channels = [channel(n, "Ch %d", 446.0 + n / 1000) for n in range(1, 41)]
        self.template_page = template_page
        self.picker = template_page.Picker(form.PICKS["zones"], channels, [2, 1], {"RED": "#c00"})

    def shown(self, box):
        return [box.item(i).data(self.Qt.ItemDataRole.UserRole) for i in range(box.count())]

    def row(self, box, number):
        return box.item(self.shown(box).index(number))

    def select(self, box, numbers):
        for i in range(box.count()):
            box.item(i).setSelected(box.item(i).data(self.Qt.ItemDataRole.UserRole) in numbers)

    def test_the_lists(self):
        p = self.picker
        self.assertEqual(p.right_title.text(), "In This Zone: 2 of 32")
        self.assertEqual(p.left_title.text(), "Available Channels")
        self.assertEqual(p.search.placeholderText(), "Search name or frequency")
        self.assertEqual((p.add_button.text(), p.remove_button.text()), ("Add →", "← Remove"))
        # 1.3.43: a channel in the zone is not offered.
        self.assertEqual(self.shown(p.left), list(range(3, 41)))

    def test_add_move_remove(self):
        p = self.picker
        self.select(p.left, {7, 5})
        p.add()
        self.assertEqual(p.value(), [2, 1, 5, 7])
        self.select(p.right, {5, 7})
        p.move(-1)
        self.assertEqual(p.value(), [2, 5, 7, 1])
        p.remove()
        self.assertEqual(p.value(), [2, 1])

    def test_too_many_and_full(self):
        p = self.picker
        self.select(p.left, set(range(3, 41)))          # 38 selected, room for 30
        p.add()
        self.assertEqual(p.value(), [2, 1])
        self.assertEqual(p.problem.text(), "There is only room for 30 channels.")
        self.select(p.left, set(range(3, 33)))
        p.add()
        self.assertEqual(len(p.value()), 32)
        self.assertEqual(p.problem.text(), "The zone is full.")
        self.assertFalse(p.add_button.isEnabled())

    def test_search(self):
        p = self.picker
        p.search.setText("Ch 3")
        self.assertEqual([p.left.item(i).text().split()[0] for i in range(p.left.count())],
                         ["3"] + [str(n) for n in range(30, 40)])


    def test_a_click_on_a_channel_enables_add(self):
        """A mouse click on a
        channel turns on Add; a channel that is added leaves Available Channels."""
        from s6cps.ui.qt import BINDING
        QTest = __import__(BINDING + ".QtTest", fromlist=["QTest"]).QTest
        p = self.picker
        p.show()
        self.app.processEvents()
        self.assertFalse(p.add_button.isEnabled())                 # nothing picked yet
        left = self.Qt.MouseButton.LeftButton
        nine = self.row(p.left, 9)
        QTest.mouseClick(p.left.viewport(), left, self.Qt.KeyboardModifier.NoModifier, p.left.visualItemRect(nine).center())
        self.assertTrue(p.add_button.isEnabled())
        QTest.mouseClick(p.add_button, left)
        self.assertEqual(p.value(), [2, 1, 9])
        self.assertNotIn(9, self.shown(p.left))                    # 9 is in now: not offered
        self.assertFalse(p.add_button.isEnabled())
        ten = self.row(p.left, 10)
        at = p.left.visualItemRect(ten).center()
        # A real double click is a click and then the double click on the same row; Qt's list
        # ignores a double click without the press before it.
        QTest.mouseClick(p.left.viewport(), left, self.Qt.KeyboardModifier.NoModifier, at)
        QTest.mouseDClick(p.left.viewport(), left, self.Qt.KeyboardModifier.NoModifier, at)
        self.assertEqual(p.value(), [2, 1, 9, 10])                 # a double click adds that channel
        self.assertEqual(self.shown(p.left)[:8], [3, 4, 5, 6, 7, 8, 11, 12])
        self.assertTrue(p.remove_button.isEnabled())               # the added channel stays selected
        p.right.clearSelection()
        self.assertFalse(p.remove_button.isEnabled())
        self.select(p.right, {10})
        self.assertTrue(p.remove_button.isEnabled())
        p.remove()
        self.assertIn(10, self.shown(p.left))                      # removed: offered again
        p.hide()

    def test_the_rx_group_list_picker(self):
        contacts = [{"number": n, "name": "Group %d" % n, "call_id": 90 + n, "call_type": "group"}
                    for n in range(1, 41)]
        p = self.template_page.Picker(form.PICKS["rx_group_lists"], contacts, [3], {"RED": "#c00"})
        self.assertEqual(p.left_title.text(), "Available Contacts")
        self.assertEqual(p.right_title.text(), "In This List: 1 of 32")
        self.assertEqual(p.search.placeholderText(), "Search name or ID")
        self.assertNotIn(3, self.shown(p.left))                     # in the list: not offered
        self.assertEqual(p.left.item(0).text(), "1  Group 1   ID 91")
        p.search.setText("12")                   # Call ID 12x, and the name "Group 12"
        self.assertEqual([p.left.item(i).text().split()[0] for i in range(p.left.count())],
                         ["12"] + [str(n) for n in range(30, 40)])
        p.search.setText("")
        self.select(p.left, set(range(4, 41)))
        p.add()
        self.assertEqual(p.problem.text(), "There is only room for 31 contacts.")
        self.select(p.left, set(range(4, 35)))
        p.add()
        self.assertEqual(p.problem.text(), "The list is full.")


class Descriptions(unittest.TestCase):
    def test_the_screens_that_have_one(self):
        from s6cps.ui import words
        self.assertEqual(sorted(words.SCREEN_DESCRIPTIONS), ["contacts", "fleet", "rx_group_lists", "zones"])
        self.assertTrue(words.SCREEN_DESCRIPTIONS["rx_group_lists"].startswith("Each digital channel has a Contact"))


if __name__ == "__main__":
    unittest.main()
