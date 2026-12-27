# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for 1.3.55: Fleet Edit and Delete of a Radio Profile, and the shown texts
of the Save Radio Profile window. No radio, no USB, no window."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps.core import model, roster        # noqa: E402
from s6cps.ui import words                   # noqa: E402

UNIT = "0123456789ab"


def identity(unit=UNIT, radio_id=1002):
    return model.Identity(unit=unit, radio_id=radio_id, variant_firmware="5w")


class EditAndDelete(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.file = Path(self.tmp.name) / "radios.json"
        roster.add(identity(), "5w", "A", path=self.file)
        roster.add(identity("aaaaaaaaaaaa", 1101), "10w", "C", path=self.file)

    def tearDown(self):
        self.tmp.cleanup()

    def test_edit_changes_the_name_only(self):
        roster.note_template(UNIT, 4, path=self.file, name="ISRTest1")
        before = roster.load(self.file)[UNIT]
        roster.set_label(UNIT, "B", path=self.file)
        after = roster.load(self.file)[UNIT]
        self.assertEqual(after["label"], "B")
        self.assertEqual({k: v for k, v in after.items() if k != "label"},
                         {k: v for k, v in before.items() if k != "label"})

    def test_an_empty_name_is_no_name(self):
        roster.set_label(UNIT, "", path=self.file)
        self.assertIsNone(roster.load(self.file)[UNIT]["label"])

    def test_edit_of_a_radio_with_no_profile(self):
        with self.assertRaises(ValueError):
            roster.set_label("bbbbbbbbbbbb", "X", path=self.file)

    def test_delete_removes_that_profile_only(self):
        roster.remove(UNIT, path=self.file)
        radios = roster.load(self.file)
        self.assertNotIn(UNIT, radios)
        self.assertEqual(radios["aaaaaaaaaaaa"]["label"], "C")
        self.assertFalse(roster.check(identity(), radios).in_roster)
        roster.remove(UNIT, path=self.file)         # again: nothing to do, no error


class Texts(unittest.TestCase):
    def test_the_window(self):
        self.assertEqual(words.profile_missing(1002), "Radio 1002 has no Radio Profile on this computer.")
        self.assertEqual(words.profile_firmware("5w"), "The firmware is for a UV390 5W.")
        self.assertEqual(words.profile_firmware(None), "")

    def test_delete_question(self):
        self.assertEqual(words.profile_delete(1002, "A"), "Delete the Radio Profile of radio 1002 (A)?")
        self.assertEqual(words.profile_delete(1002, None), "Delete the Radio Profile of radio 1002?")

    def test_no_banned_word(self):
        shown = [v for k, v in vars(words).items() if k.startswith(("PROFILE_", "OFF_")) and isinstance(v, str)]
        self.assertGreater(len(shown), 15)
        for text in shown:
            self.assertNotIn("download", text.lower())


if __name__ == "__main__":
    unittest.main()
