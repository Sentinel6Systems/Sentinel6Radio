# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Cancel in the step windows: it is shown only in a step that it can stop at once and with no harm.
In each other step there is no Cancel, and Esc and the X do nothing. No radio, no USB."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import os
import sys
import threading
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps import actions                                                   # noqa: E402
from s6cps.core import backup, oem, oglink, stockbackup                     # noqa: E402
from s6cps.ui import words                                                  # noqa: E402
import test_any_firmware                                                        # noqa: E402

# Each stage of each window, in its order, and if Cancel is shown in it.
STAGES = {
    "write": [("check", 1), ("read", 1), ("compare", 1), ("write", 0), ("reset", 0), ("verify", 0), ("clock", 0)],
    "write, a radio with no codeplug": [("check", 1), ("read", 1), ("compare", 1), ("write", 0), ("reset", 0),
                                        ("verify", 0), ("settings", 0), ("check", 0), ("read", 0), ("compare", 0),
                                        ("write", 0), ("reset", 0), ("verify", 0), ("clock", 0)],
    "update": [("backup", 1), ("mode", 1), ("send", 0), ("normal", 1), ("verify", 0)],
    "install": [("backup", 1), ("mode", 1), ("send", 0), ("normal", 1), ("again", 1), ("verify", 0), ("codeplug", 0)],
    "finish": [("normal", 1), ("again", 1), ("verify", 0), ("codeplug", 0)],
    "recover": [("send", 0), ("normal", 1), ("verify", 0)],
    "restore": [("backup", 1), ("check", 1), ("mode", 1), ("send", 0), ("normal", 1), ("write", 0), ("verify", 0)],
    "resume": [("write", 0), ("verify", 0)],
}


class Qt(unittest.TestCase):
    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtCore, QtWidgets
            from s6cps.ui import theme, update_dialog
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.QtCore, self.QtWidgets, self.update_dialog, self.colours = QtCore, QtWidgets, update_dialog, theme.DAY
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])

    def wait(self, true, seconds=20):
        clock = self.QtCore.QElapsedTimer()
        clock.start()
        while not true():
            self.qt.processEvents()
            self.QtCore.QThread.msleep(2)
            self.assertLess(clock.elapsed(), seconds * 1000)

    def box(self, kind, sequence):
        options = {"recover": {"recover_unit": "x"}, "install": {"install": ("5w", "A", 1)}, "finish": {"finish": True},
                   "restore": {"restore": ("run", Path("x"), mock.Mock(version="1", variant="5w"))},
                   "resume": {"restore": ("resume", "x", False)}}.get(kind, {})
        if kind.startswith("write"):
            options = {"write": (lambda stage, progress, canceled: sequence(stage, progress, canceled), lambda *a: ["Done."])}
        box = self.update_dialog.UpdateDialog(None, None, "radio 1 (A)", self.colours, about="", confirm=("Go?", [], "Go"),
                                              **options)
        box.sequence, box.outcome_text = (box.sequence if kind.startswith("write") else sequence), lambda *a: ["Done."]
        self.addCleanup(box.deleteLater)
        box.show()
        return box


class EachStep(Qt):
    def run_to(self, kind, stop_at):
        """The window, with its steps standing in stage number `stop_at`."""
        go, there, stages = threading.Event(), threading.Event(), STAGES[kind]

        def sequence(stage, progress, canceled):
            for n, (name, _) in enumerate(stages):
                stage(name, None)
                if n == stop_at:
                    there.set()
                    while not go.wait(0.005):
                        progress(1, 2, "Working")
                        if name in ("mode", "normal", "again") and canceled():
                            raise actions.ActionError("Canceled in a wait.")
            return None, None
        box = self.box(kind, sequence)
        self.addCleanup(go.set)
        box.go.click()
        self.wait(lambda: there.is_set() and box.current == stages[stop_at][0])
        self.qt.processEvents()
        return box, go

    def test_cancel_is_shown_only_where_it_stops_the_steps(self):
        for kind, stages in STAGES.items():
            for n, (name, can) in enumerate(stages):
                with self.subTest(window=kind, stage=name, number=n):
                    box, go = self.run_to(kind, n)
                    self.assertEqual(box.button.isVisible(), bool(can))
                    self.assertTrue(box.button.isEnabled())                     # never in gray
                    if can:
                        self.assertEqual(box.button.text(), "Cancel")
                        box.button.click()
                        self.assertFalse(box.button.isVisible())
                        self.wait(lambda: box.worker is None, 3)
                        self.assertFalse(box.successful)
                        self.assertIn("Canceled", box.text.text())
                        self.assertEqual(box.text.styleSheet(), "")             # not in red: it is no fault
                        self.assertNotIn("✗", "".join(s.text() for s in box.steps))
                    else:
                        box.reject()                                            # Esc
                        box.close()                                             # the X, Alt+F4
                        self.assertTrue(box.isVisible())
                        self.assertFalse(box.worker.cancel.is_set())
                        go.set()
                        self.wait(lambda: box.worker is None, 3)
                        self.assertTrue(box.successful)
                    self.assertEqual((box.button.text(), box.button.isVisible()), ("Close", True))
                    box.close()
                    self.assertFalse(box.isVisible())

    def test_esc_and_the_x_are_the_same_as_cancel(self):
        for close in (lambda box: box.reject(), lambda box: box.close()):
            box, _ = self.run_to("write", 1)
            close(box)
            self.wait(lambda: box.worker is None, 3)
            self.assertEqual(box.text.text(), words.CANCELED)

    def test_a_click_at_the_moment_of_the_write(self):
        """The click counts before the stage starts, or not at all: never both a write and "Canceled"."""
        worker = self.update_dialog.UpdateWorker(None, None, "check")
        worker.tell("compare", None)
        self.assertTrue(worker.stop())
        with self.assertRaises(oglink.Canceled):
            worker.tell("write", None)
        worker = self.update_dialog.UpdateWorker(None, None, "check")
        worker.tell("write", None)
        self.assertFalse(worker.stop())
        worker.on_step(1, 2, "")                                                # goes on

    def test_a_click_when_the_radio_is_found_already(self):
        worker = self.update_dialog.UpdateWorker(None, None, "send")
        worker.tell("normal", None)
        self.assertTrue(worker.stop())
        worker.nap(60)                                                          # ends at once
        worker.tell("verify", None)
        self.assertFalse(worker.cancel.is_set())                                # the verification has its full pauses


class Links(unittest.TestCase):
    def test_a_stop_is_not_a_read_error(self):
        """The backups give the stop to the caller as it is, and the link has its end."""
        def stop(*a):
            raise oglink.Canceled(words.CANCELED)
        link = mock.Mock()
        link.read.side_effect = stop
        with self.assertRaises(oglink.Canceled):
            oem.take("A", open_link=lambda port: link)
        link.end.assert_called_once()
        link.close.assert_called_once()
        with self.assertRaises(oglink.Canceled):
            stockbackup.take("A", "dm32", mock.Mock(read=stop))


class ARealWrite(test_any_firmware.InTheWindow):
    """Click Cancel while the simulated radio is read: nothing is written, the radio is in service."""
    test_write_keys_has_no_question = None

    def write(self, stage_wanted):
        seen = {}
        real_take = actions.write_connected

        def write(*a, **k):
            progress, told = a[1], k["stage"]

            def slow(*args):
                if seen.get("at") == stage_wanted and not seen.get("clicked"):
                    seen["now"] = True
                    self.release.wait(20)
                progress(*args)

            def stage(name):
                told(name)
                seen["at"] = name
            return real_take(a[0], slow, **dict(k, stage=stage, radios=self.radios, **self.options()))
        self.release = threading.Event()
        return seen, write

    def test_cancel_during_the_read(self):
        from types import SimpleNamespace
        from s6cps import detect
        from s6cps.core import roster
        seen, write = self.write("read")
        with mock.patch.object(self.app.Watcher, "start"):
            window = self.app.Window()
        self.addCleanup(window.deleteLater)
        page, codeplug = window.template_page, self.codeplug()
        page.take_read(SimpleNamespace(folder=None, empty=False, identity=None,
                                       data={"flash-first-1mb.bin": bytes(self.radio.flash[:0x100000])},
                                       manifest={"taken": "2026-12-26T12:00:00",
                                                 "radio": {"radio_id": 1102, "unit": test_any_firmware.UNIT, "label": "A"}}))
        page.template["channels"], page.template["settings"] = codeplug["channels"], codeplug["settings"]
        has = page.radio_has
        window.show_status(detect.describe(self.scan(), radios=roster.load(), open_link=self.options()["open_link"]))
        self.radio.requests.clear()
        before, sessions = bytes(self.radio.flash), []

        class Box(self.app.UpdateDialog):
            def exec(box):
                box.go.click()
                self.wait(lambda: seen.get("now") and box.current == "read")
                self.assertTrue(box.button.isVisibleTo(box))
                box.button.click()
                seen["clicked"] = True
                self.release.set()
                self.wait(lambda: box.worker is None)
                sessions.append(box.text.text())
        with mock.patch.object(self.app, "UpdateDialog", Box), mock.patch.object(actions, "write_connected", write):
            window.start_write()
        self.assertEqual(sessions, [words.CANCELED])                            # and not "does not operate now"
        self.assertEqual((bytes(self.radio.flash), self.writes_sent(), self.radio.restarts), (before, [], 0))
        self.assertIs(page.radio_has, has)
        self.assertEqual(backup.find(), [])


if __name__ == "__main__":
    unittest.main()
