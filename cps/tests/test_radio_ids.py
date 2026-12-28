# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for the Radio IDs of the Fleet: the random pick, what it
avoids, the checks and the question of a Write. Made-up Radio IDs and
Hardware IDs only. No radio, no USB."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import copy
import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps import actions                                                  # noqa: E402
from s6cps.core import model, paths, radio_ids as ri, roster, template     # noqa: E402
from s6cps.devices import tyt_og_codeplug as cp                            # noqa: E402
from s6cps.ui import words                                                 # noqa: E402
from test_backup import UNIT                                               # noqa: E402
from test_template import Home                                             # noqa: E402

OTHER = "made-up-unit"


def contact(number, name, kind="private", place=1):
    return {"number": place, "name": name, "call_id": number, "call_type": kind}


def fixed(*values):
    """A random source that gives these offsets in turn (then the last one)."""
    left = list(values)
    return lambda n: left.pop(0) if len(left) > 1 else left[0]


class Pick(unittest.TestCase):
    def test_the_pick(self):
        # the pick is in the range and skips what is taken
        radios = {"u1": {"radio_id": ri.PICK_FIRST}, "u2": {"radio_id": 1234, "new_radio_id": ri.PICK_FIRST + 1}}
        found = ri.Known()
        found.add_contact(ri.PICK_FIRST + 2, "made-up contact")
        found.radio_ids.add(ri.PICK_FIRST + 3)
        self.assertEqual(ri.pick(radios, found, fixed(0, 1, 2, 3, 4)), ri.PICK_FIRST + 4)
        number = ri.pick({}, ri.Known())                                      # the real random source
        self.assertTrue(ri.PICK_FIRST <= number <= ri.PICK_LAST)
        self.assertLessEqual(len(str(number)), 7)
        # a nearly full range takes the first free number
        found = ri.Known()
        found.radio_ids.update(range(ri.PICK_FIRST, ri.PICK_FIRST + 10))
        self.assertEqual(ri.pick({}, found, lambda n: 0), ri.PICK_FIRST + 10)

    def test_which_radios_need_a_new_radio_id(self):
        radios = {"u1": {"radio_id": 4440001}, "u2": {"radio_id": 4440002}}
        self.assertTrue(ri.needs_new(None, radios, "u3"))
        self.assertFalse(ri.needs_new(4440001, radios, "u3"))                 # another profile has it: permitted
        self.assertFalse(ri.needs_new(4440001, radios, "u1"))                 # its own
        self.assertFalse(ri.needs_new(4440009, radios, "u3"))

    def test_the_new_radio_id_is_kept_in_the_profile_until_a_write(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "roster.json"
            roster.save({"u1": {"radio_id": None, "label": "made-up"}}, path)
            number = roster.set_new_radio_id("u1", lambda radios: ri.pick(radios, ri.Known(), lambda n: 7), path)
            self.assertEqual((number, roster.load(path)["u1"]["new_radio_id"]), (ri.PICK_FIRST + 7, ri.PICK_FIRST + 7))
            self.assertIsNone(roster.set_new_radio_id("no such radio", lambda radios: 1, path))
            roster.note_radio_id("u1", number, path)
            self.assertEqual(roster.load(path)["u1"]["radio_id"], number)
            self.assertNotIn("new_radio_id", roster.load(path)["u1"])


class Change(unittest.TestCase):
    def setUp(self):
        self.radios = {"u1": {"label": "ONE", "radio_id": 4440001},
                       "u2": {"label": "TWO", "radio_id": 4440002, "new_radio_id": 8000077}}
        self.tpl = {"radio": {"radio_id": 4440005, "alias": "ONE", "write": True}}

    def change(self, tpl=None, unit="u1", present=4440001, found=None):
        return ri.change_of(self.tpl if tpl is None else tpl, unit, present, self.radios, found or ri.Known())

    def test_no_change(self):
        # no change no question
        self.assertIsNone(self.change({"radio": {"radio_id": 4440001, "alias": "ONE", "write": True}}))
        self.assertIsNone(self.change({"radio": {"radio_id": 4440005, "alias": "ONE", "write": False}}))
        self.assertIsNone(self.change({}))
        # no factory data no change
        with self.assertRaises(ri.RadioIdError) as e:
            self.change(unit=None)
        self.assertEqual(str(e.exception), "This radio's factory data can't be read, so its Radio ID can't be "
                                           "changed. No data was written to the radio.")

    def test_the_question(self):
        # the question
        change = self.change()
        self.assertEqual(change.question(), "Change the Radio ID of radio ONE from 4440001 to 4440005?")
        self.assertEqual((change.lines, change.alias), ([], True))
        change = self.change(present=None)
        self.assertEqual(change.question(), "Give radio ONE the Radio ID 4440005?")
        # a radio id of another profile is permitted
        # One person can have more than one radio with the same Radio ID.
        for number in (4440002, 8000077):                                    # its present ID and its new one
            tpl = {"radio": {"radio_id": number, "alias": "ONE", "write": True}}
            self.assertEqual(self.change(tpl).new, number)
        # the new radio id of the profile
        change = ri.change_of({}, "u2", 4440002, self.radios, ri.Known())
        self.assertEqual((change.old, change.new, change.alias), (4440002, 8000077, False))
        self.assertEqual(change.question(), "Change the Radio ID of radio TWO from 4440002 to 8000077?")

    def test_the_lines_of_the_question(self):
        found = ri.Known()
        for n in range(7):
            found.add_contact(4440005, "MADE UP %d" % n)
        found.add_contact(4440005, "MADE UP 0")                              # one name, found again: one line
        lines = self.change(found=found).lines
        self.assertEqual(lines[0], "Radio ID 4440005 is also the number of contact MADE UP 0. Confirm the duplication.")
        self.assertEqual(len(lines), ri.CONTACT_LINES + 1)
        self.assertEqual(lines[-1], "Radio ID 4440005 is also the number of 2 more contacts.")
        tpl = {"radio": {"radio_id": 12345678, "alias": "ONE", "write": True}}
        self.assertEqual(self.change(tpl).lines, ["Radio ID 12345678 has more than 7 digits. May fail on P25."])

    def test_two_profiles_with_one_radio_id(self):
        self.radios["u3"] = {"label": "THREE", "radio_id": 4440001}
        ident = model.Identity(unit="u3", radio_id=4440001)
        roster.check(ident, self.radios)                                      # permitted: no notice
        self.assertFalse([n for n in ident.notes if "Radio ID" in n])
        ident = model.Identity(unit="u2", radio_id=4440002)
        roster.check(ident, self.radios)
        self.assertEqual(ident.new_radio_id, 8000077)
        self.assertEqual(words.fleet_radio_id(self.radios["u2"]), "4440002, 8000077 (not written)")
        self.assertEqual(words.fleet_radio_id(self.radios["u1"]), 4440001)
        self.assertEqual(words.not_written(8000077), "Radio ID 8000077 (not written)")


class KnownOnThisComputer(Home):
    def test_contacts_of_the_window_the_templates_and_the_backups(self):
        folder = self.backup_folder()                                         # a backup of the bench radio
        tpl = actions.template_new(folder)
        tpl["contacts"].append(contact(4440011, "SAVED ONE", place=len(tpl["contacts"]) + 1))
        actions.template_save(tpl)
        paths.make_private_dir(template.folder())
        (template.folder() / ("Other" + template.EXT)).write_text(
            json.dumps({"contacts": [contact(4440012, "NAMED ONE")]}), encoding="utf-8")
        (template.folder() / ("Broken" + template.EXT)).write_text("not json", encoding="utf-8")
        found = ri.known({"contacts": [contact(4440013, "WINDOW ONE")]})
        for number, name in ((4440011, "SAVED ONE"), (4440012, "NAMED ONE"), (4440013, "WINDOW ONE")):
            self.assertEqual(found.contacts[number], [name])
        backup_contacts = [c.call_id for c in cp.contacts(bytes(self.radio.flash))]
        self.assertTrue(backup_contacts and set(backup_contacts) <= set(found.contacts))
        self.assertIn(cp.listing(bytes(self.radio.flash)).radio_id, found.radio_ids)


class WriteWithRadioId(Home):
    def setUp(self):
        super().setUp()
        self.template = actions.template_new(self.backup_folder())
        self.present = cp.listing(bytes(self.radio.flash)).radio_id
        roster.save({UNIT: dict(self.radios[UNIT], radio_id=self.present),
                     OTHER: {"variant": "5w", "label": "TWO", "radio_id": 4440002}})

    def ident(self):
        return model.Identity(unit=UNIT, radio_id=self.present)

    def test_a_change_without_the_yes_is_not_written(self):
        # a change without the yes is not written
        tpl = dict(copy.deepcopy(self.template), radio={"radio_id": 4440005, "alias": "A", "write": True})
        with self.assertRaises(actions.ActionError) as e:
            actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        self.assertEqual(str(e.exception), ri.NOT_CHANGED)
        self.assertEqual(self.writes_sent(), [])
        # the radio id of another radio is permitted
        tpl = dict(copy.deepcopy(self.template), radio={"radio_id": 4440002, "alias": "A", "write": True})
        self.assertEqual(actions.radio_id_change(tpl, self.ident()).new, 4440002)     # permitted

    def test_the_confirmed_change_is_written(self):
        tpl = dict(copy.deepcopy(self.template), radio={"radio_id": 4440005, "alias": "A5", "write": True})
        change = actions.radio_id_change(tpl, self.ident())
        report, _ = actions.write_connected(True, tpl=tpl, radio_change=change, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        lst = cp.listing(bytes(self.radio.flash))
        self.assertEqual((lst.radio_id, lst.radio_name), (4440005, "A5"))
        self.assertEqual(roster.load()[UNIT]["radio_id"], 4440005)

    def test_a_uv390_with_settings_and_no_radio_id_is_refused_as_before(self):
        """Only a radio on a cable (DM32) gets a Radio ID in this state."""
        self.radio.flash[cp.ADDR_RADIO_NAME:cp.ADDR_RADIO_NAME + 12] = b"\xff" * 12
        tpl = dict(copy.deepcopy(self.template), radio={"radio_id": 4440005, "alias": "A5", "write": True})
        change = actions.radio_id_change(tpl, model.Identity(unit=UNIT, radio_id=None))
        with self.assertRaises(actions.ActionError) as e:
            actions.write_connected(True, tpl=tpl, radio_change=change, radios=self.radios, **self.options())
        self.assertIn("The radio has no Radio ID (the radio holds ffffffff).", str(e.exception))
        self.assertEqual(self.writes_sent(), [])

    def test_a_radio_id_that_is_not_correct_is_refused(self):
        # the reserved radio ids are refused
        from s6cps.devices import tyt_og_template as tp
        for number in (0, 16776416, 16777215):                               # 0, and the all-call and system addresses
            radio = {"radio_id": number, "alias": "A", "write": True}
            self.assertEqual(tp.radio_problems(radio), ["The Radio ID must be a number from 1 to 16776415."])
            tpl = dict(copy.deepcopy(self.template), radio=radio)
            with self.assertRaises(actions.ActionError):
                actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        self.assertEqual(self.writes_sent(), [])
        self.assertEqual(tp.radio_problems({"radio_id": 16776415, "alias": "A", "write": True}), [])
        # an empty radio id field
        for empty in (None, ""):
            radio = {"radio_id": empty, "alias": "A", "write": True}
            self.assertEqual(tp.radio_problems(radio), ["Enter a Radio ID."])
            tpl = dict(copy.deepcopy(self.template), radio=radio)
            with self.assertRaises(actions.ActionError) as e:
                actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
            self.assertEqual(str(e.exception), "The codeplug cannot be written. Enter a Radio ID.")
        self.assertEqual(self.writes_sent(), [])
        self.assertEqual(tp.radio_problems({"radio_id": None, "alias": "A", "write": False}), [])   # the option is off
        self.assertEqual(tp.radio_problems({"radio_id": "x", "alias": "A", "write": True}),
                         ["The Radio ID must be a number from 1 to 16776415."])

    def test_another_radio_connected_after_the_yes(self):
        tpl = dict(copy.deepcopy(self.template), radio={"radio_id": 4440005, "alias": "A", "write": True})
        change = actions.radio_id_change(tpl, model.Identity(unit=UNIT, radio_id=4440099))     # it had another ID
        with self.assertRaises(actions.ActionError) as e:
            actions.write_connected(True, tpl=tpl, radio_change=change, radios=self.radios, **self.options())
        self.assertEqual(str(e.exception), ri.OTHER_RADIO)
        self.assertEqual(self.writes_sent(), [])
        change = actions.radio_id_change(tpl, self.ident())
        change.unit = OTHER                                                   # the question was for another radio
        with self.assertRaises(actions.ActionError):
            actions.write_connected(True, tpl=tpl, radio_change=change, radios=self.radios, **self.options())
        self.assertEqual(self.writes_sent(), [])

    def test_the_new_radio_id_of_the_profile_keeps_the_radio_alias(self):
        radios = roster.load()
        radios[UNIT]["new_radio_id"] = 8000123
        roster.save(radios)
        alias = cp.listing(bytes(self.radio.flash)).radio_name
        report, _ = actions.write_connected(True, tpl=self.template, radios=self.radios, **self.options())
        self.assertEqual(cp.listing(bytes(self.radio.flash)).radio_id, self.present)     # no Yes: not written
        change = actions.radio_id_change(self.template, self.ident())
        self.assertEqual((change.new, change.alias), (8000123, False))
        report, _ = actions.write_connected(True, tpl=self.template, radio_change=change,
                                            radios=self.radios, **self.options())
        lst = cp.listing(bytes(self.radio.flash))
        self.assertEqual((lst.radio_id, lst.radio_name), (8000123, alias))
        entry = roster.load()[UNIT]
        self.assertEqual((entry["radio_id"], "new_radio_id" in entry), (8000123, False))


class Question(unittest.TestCase):
    def test_the_question_is_left_aligned_and_no_line_wraps(self):
        import os
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:                                    # the same Qt as the window: PySide6, else PyQt6
            from s6cps.ui.qt import BINDING, QtCore, QtWidgets
            QTest = __import__(BINDING + ".QtTest", fromlist=["QTest"]).QTest
            from s6cps.ui.widgets import question_box
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        Qt = QtCore.Qt
        qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        change = ri.Change("u1", 4440001, 12345678, "ONE", True,
                           [ri.CONTACT % (12345678, "A CONTACT OF 16 C"), ri.LONG % 12345678])
        box, yes, no = question_box(None, "Write", change.question(), change.lines, "Write")
        labels = box.findChildren(QtWidgets.QLabel)
        self.assertEqual([one.text() for one in labels], [change.question()] + change.lines)
        for one in labels:
            self.assertFalse(one.wordWrap())
            self.assertTrue(one.alignment() & Qt.AlignmentFlag.AlignLeft)
            self.assertFalse(one.alignment() & Qt.AlignmentFlag.AlignHCenter)
            self.assertGreaterEqual(box.sizeHint().width(), one.sizeHint().width() + 64)   # each line fits on one line
        margins = box.layout().contentsMargins()
        self.assertEqual(margins.left(), margins.right())
        self.assertTrue(no.isDefault())
        self.assertFalse(yes.isDefault() or yes.autoDefault())             # Enter never writes
        self.assertEqual((yes.text(), no.text()), ("Write", "Cancel"))
        self.assertEqual((no.objectName(), yes.objectName()), ("primary", ""))   # Cancel has the highlighted look
        buttons = [b.text() for b in box.findChildren(QtWidgets.QPushButton)]
        self.assertEqual(buttons, ["Cancel", "Write"])                        # Cancel on the left
        row = box.layout().itemAt(box.layout().count() - 1).layout()
        self.assertIsNotNone(row.itemAt(0).spacerItem())                     # the buttons at the right
        self.assertIsNotNone(row.itemAt(row.count() - 1).widget())           # nothing after them
        box.show()
        box.setResult(1)                                                      # accepted, so that only a Cancel gives 0
        yes.setFocus()
        QTest.keyClick(yes, Qt.Key.Key_Return)                                # Enter, even with Write in focus
        self.assertEqual(box.result(), 0)                                     # rejected: no Write
        self.assertFalse(box.isVisible())
        box.deleteLater()
        del qt


if __name__ == "__main__":
    unittest.main()
