# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The step window: step 1 is Confirm, and Write has the
same window, with the steps of the write gate. No radio, no USB."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import inspect
import os
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps.core import gate                             # noqa: E402
from s6cps.devices import tyt_og_codeplug as cp         # noqa: E402
from s6cps.ui import words                              # noqa: E402
from test_gate import Bench                             # noqa: E402

RADIO = SimpleNamespace(radio_id=1102, label="A")


class GateSteps(Bench):
    """The gate names each step as it starts, for the step list."""

    def run_steps(self, clock=None, write=True):
        seen = []
        options = self.options()
        try:
            return gate.run(cp.without_leftovers, self.rules, self.radios, write=write, pause=lambda s: None,
                            clock=clock, stage=seen.append, **options), seen
        except gate.GateError:
            return None, seen

    def test_a_write(self):
        report, seen = self.run_steps()
        self.assertTrue(report.done)
        self.assertEqual(seen, ["check", "read", "compare", "write", "reset", "verify"])

    def test_a_write_with_the_clock(self):
        _, seen = self.run_steps(clock=lambda: 1797256800)
        self.assertEqual(seen, ["check", "read", "compare", "write", "reset", "verify", "clock"])

    def test_nothing_to_write(self):
        self.run_steps()
        _, seen = self.run_steps(clock=lambda: 1797256800)
        self.assertEqual(seen, ["check", "read", "compare", "clock"])      # Write, Reset, Verification: skipped
        _, seen = self.run_steps()
        self.assertEqual(seen, ["check", "read", "compare"])

    def test_a_write_that_fails(self):
        self.radio.corrupt_block = 0xAA000
        report, seen = self.run_steps()
        self.assertIsNone(report)
        self.assertEqual(seen[-1], "write")                                 # the failed step is the last one told

    def test_every_step_has_a_text(self):
        for stage in words.WRITE_STEP_OF:
            self.assertTrue(words.write_stage_text(stage))


class Texts(unittest.TestCase):
    def test_the_write_question(self):
        headline, lines, go = words.write_question(RADIO, save=(13, "Fleet"), set_clock=True)
        self.assertEqual((headline, go), ("Write the codeplug to radio 1102 (A)?", "Write"))
        self.assertIn("The changes are saved first, as revision 13 of Fleet.", lines)
        self.assertIn("The radio's clock is set from this computer's clock.", lines)
        self.assertEqual(lines[-1], words.WRITE_CARE)
        _, lines, _ = words.write_question(RADIO, save=None, set_clock=False)
        self.assertEqual(len(lines), 2)

    def test_a_radio_id_change_is_in_the_confirm_step(self):
        change = SimpleNamespace(question=lambda: "Change the Radio ID?", lines=["Line one.", "Line two."])
        headline, lines, go = words.write_question(RADIO, False, False, change)
        self.assertEqual((headline, lines[:2], go), ("Change the Radio ID?", ["Line one.", "Line two."], "Write"))

    def test_the_codeplug_line(self):
        self.assertEqual(words.codeplug_line("SPDRTest2", 3), "Codeplug: SPDRTest2, revision 3")
        self.assertEqual(words.codeplug_line("SPDRTest2", None), "Codeplug: SPDRTest2, with changes that are not saved")
        self.assertEqual(words.codeplug_line(None, None), "Codeplug: not saved")

    def test_paragraphs(self):
        self.assertEqual(words.paragraphs("One. Two.\n\nThree."), ["One. Two.", "Three."])


class Window(unittest.TestCase):
    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui import theme
            from s6cps.ui.update_dialog import UpdateDialog
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.QtWidgets, self.UpdateDialog, self.colours = QtWidgets, UpdateDialog, theme.DAY
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.called = []

    def write_window(self, still_ok=None):
        def sequence(stage, progress, canceled):
            self.called.append("sequence")
            return None, None
        box = self.UpdateDialog(None, None, "radio 1102 (A)", self.colours,
                                write=(sequence, lambda report, _: ["Done."]), about="Codeplug: Test, revision 1",
                                confirm=words.write_question(RADIO, False, True), still_ok=still_ok)
        self.addCleanup(box.deleteLater)
        return box

    def steps(self, box):
        return [step.text() for step in box.steps]

    def test_step_1_is_confirm(self):
        box = self.write_window()
        self.assertEqual(box.names, ("Confirm",) + words.WRITE_STEPS)
        self.assertEqual(self.steps(box)[0], "▸  1  Confirm")
        self.assertTrue(all(text.startswith(" ") for text in self.steps(box)[1:]))    # not started
        self.assertIn("Write the codeplug to radio 1102 (A)?", box.text.text())
        self.assertFalse(box.bar.isVisible())
        self.assertIsNone(box.worker)
        self.assertEqual(self.called, [])                                  # nothing goes to the radio yet

    def test_the_window_is_wide_enough_for_its_text(self):
        box = self.write_window()
        self.assertGreaterEqual(box.minimumWidth(), box.minimumSizeHint().width())

    def test_the_buttons_at_the_bottom_right(self):
        box = self.write_window()
        buttons = [b.text() for b in box.findChildren(self.QtWidgets.QPushButton) if b.isVisibleTo(box)]
        self.assertEqual(buttons, ["Cancel", "Write"])                     # Cancel on the left
        self.assertTrue(box.button.isDefault())                            # Enter never writes
        self.assertFalse(box.go.isDefault() or box.go.autoDefault())
        row = box.layout().itemAt(box.layout().count() - 1).layout()
        self.assertIsNotNone(row.itemAt(0).spacerItem())                   # the buttons at the right

    def test_the_options_of_a_write(self):
        """Both options are in the Confirm step."""
        radio = {"radio_id": 1002, "alias": "B", "write": False}
        turned = []

        def turn(on):
            radio["write"] = on
            turned.append(on)
            return words.write_question(RADIO, False, False)
        box = self.UpdateDialog(None, None, "radio 1102 (A)", self.colours, write=(lambda *_: (None, None), None),
                                confirm=words.write_question(RADIO, False, True),
                                options=((words.WRITE_RADIO, False, lambda: (words.write_radio_line(radio), True), turn),
                                         (words.WRITE_SETTINGS, False, lambda: (words.SETTINGS_NONE, False), turn)))
        self.addCleanup(box.deleteLater)
        switch, note, _ = box.switches[0]
        self.assertEqual(note.text(), "Radio ID 1002, Radio Alias B")          # on or off
        switch.click()
        self.assertEqual((turned, note.text()), ([True], "Radio ID 1002, Radio Alias B"))
        self.assertFalse(box.switches[1][0].isEnabled())
        self.assertTrue(box.options.isVisibleTo(box))
        box.begin = lambda: None
        box.go.click()
        self.assertFalse(box.options.isVisibleTo(box))                      # step 1 only

    def test_the_setup_is_offered_while_the_steps_wait(self):
        """The setup is offered in the update window if it is missing."""
        from unittest import mock
        from s6cps.core import usbscan
        from s6cps.ui import update_dialog
        parent = self.QtWidgets.QWidget()
        parent.setup_worker, asked = None, []
        parent.setup_computer = lambda wanted: asked.append(wanted())
        box = self.UpdateDialog(parent, None, "B", self.colours, finish=True, confirm=("Q?", ["Line."], "Complete"))
        self.addCleanup(parent.deleteLater)
        with mock.patch.object(update_dialog.actions, "setup_needed", return_value=True):
            box.on_stage("mode")
            box.look_for_setup()
            self.assertTrue(box.setup_row.isHidden())                       # not at once
            box.look_for_setup()
            box.look_for_setup()
            self.assertFalse(box.setup_row.isHidden())
            box.worker = object()
            box.setup_button.click()
            self.assertEqual(asked, [True])
            box.worker = None
            box.on_stage("send")                                            # the radio was found
            self.assertTrue(box.setup_row.isHidden())
            self.assertFalse(box.setup_timer.isActive())
            box.setup_button.click()
            self.assertEqual(asked, [True, False])                          # no setup during the update
        usbscan.paused.set()                                                # the setup is in progress: no radio
        self.addCleanup(usbscan.paused.clear)
        result = SimpleNamespace(devices=[], problems=[])
        with mock.patch.dict(sys.modules, {"usb": None, "usb.core": None}):
            usbscan._tyt_radios(result)
        self.assertEqual((result.devices, result.problems), ([], []))

    def test_cancel_at_step_1_changes_nothing(self):
        box = self.write_window()
        box.show()
        box.button.click()
        self.assertFalse(box.isVisible())
        self.assertEqual(self.called, [])

    def test_the_command_button_starts_the_steps(self):
        box = self.write_window()
        started = []
        box.begin = lambda: started.append(True)
        box.go.click()
        self.assertEqual(started, [True])
        self.assertFalse(box.go.isVisibleTo(box))
        self.assertIn(0, box.reached)

    def test_a_radio_that_changed_at_step_1(self):
        box = self.write_window(still_ok=lambda: words.RADIO_CHANGED_WRITE)
        box.begin = lambda: self.fail("the steps started")
        box.go.click()
        self.assertEqual(self.steps(box)[0], "✗  1  Confirm")
        self.assertEqual((box.text.text(), box.button.text()), (words.RADIO_CHANGED_WRITE, "Close"))

    def test_steps_that_did_not_run_and_a_failed_step(self):
        box = self.write_window()
        box.reached.add(0)
        for stage in ("check", "read", "compare", "clock"):                 # nothing to write
            box.on_stage(stage)
        box.on_done(["Done."])
        marks = [text[0] for text in self.steps(box)]
        self.assertEqual(marks, ["✓", "✓", "✓", "✓", "–", "–", "–", "✓"])
        box = self.write_window()
        box.reached.add(0)
        for stage in ("check", "read", "compare", "write"):
            box.on_stage(stage)
        box.on_failed("Write failed.")
        marks = [text[0] for text in self.steps(box)]
        self.assertEqual(marks, ["✓", "✓", "✓", "✓", "✗", " ", " ", " "])

    def test_an_install_that_goes_on_shows_the_steps_it_did(self):
        box = self.UpdateDialog(None, None, "B", self.colours, finish=True,
                                confirm=("Complete the install of radio B?", ["Line."], "Complete"))
        self.addCleanup(box.deleteLater)
        marks = [text[0] for text in self.steps(box)]
        self.assertEqual(marks, ["▸", "✓", "✓", "✓", " ", " ", " "])

    def test_recover_keeps_the_red_look(self):
        box = self.UpdateDialog(None, None, "B", self.colours, recover_unit="u1",
                                confirm=("Recover radio B?", ["Line."], "Recover"))
        self.addCleanup(box.deleteLater)
        self.assertEqual(box.go.objectName(), "danger")


class Commands(unittest.TestCase):
    """Each command opens the step window with its question; there is no box before it."""

    def test_no_question_box_before_a_step_window(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui import app
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        for name in ("choose_update", "choose_install", "restore_window", "choose_recover", "start_write"):
            source = inspect.getsource(getattr(app.Window, name))
            self.assertNotIn("self.confirm(", source, name)
            self.assertNotIn("question_box(", source, name)
            self.assertIn("confirm=", source, name)

    def test_the_radio_page_after_a_restore(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui import app
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        for successful in (True, False):
            window, views = mock.Mock(), []
            window.show_view = views.append
            with mock.patch.object(app, "UpdateDialog", lambda *a, **k: mock.Mock(successful=successful)), \
                    mock.patch.object(app.words, "restore_tyt_name", lambda i: "radio 1"):
                app.Window.restore_window(window, None, ("resume", "x", False), ("Headline", "Text.", "Restore"))
            window.watcher.check_again.assert_called_once_with()
            self.assertEqual(views, ["radio"] if successful else [])
