# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests: a text on the Radio page that names a command has a button for it. No radio."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from cable_sim import CableRadio                                            # noqa: E402
from s6cps import detect                                                    # noqa: E402
from s6cps.core import model                                                # noqa: E402
from s6cps.devices import cable_radio                                       # noqa: E402

CABLE = model.Detected(model.CABLE, "COM7", 0x0403, 0x6001, port="COM7", usb_port="1-2")


def usb(kind):
    return model.Detected(kind, "USB", 0x0483, 0xDF11, usb_port="1-3")


class PageCommand(unittest.TestCase):
    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui import app
            from s6cps.ui.qt import QtWidgets
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.app, self.QtWidgets = app, QtWidgets
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        for patch in (mock.patch.dict(os.environ, {"S6CPS_HOME": folder.name}), mock.patch.object(app.usbscan, "CABLES", True),
                      mock.patch.object(app.Watcher, "start"), mock.patch.object(app.actions, "setup_needed", lambda: False),
                      mock.patch.object(app.actions.pc_setup, "applies", lambda: True),
                      mock.patch.object(app.Window, "ask_cable"), mock.patch.object(app.Window, "ask_profile")):
            patch.start()
            self.addCleanup(patch.stop)

    def window(self, *devices, radio=None, radios=None):
        started = []
        with mock.patch.object(self.app.Window, "run_command", lambda _, action, slot: started.append(action.text())):
            window = self.app.Window()
            self.addCleanup(window.deleteLater)
            window.show_status(detect.describe(model.ScanResult(devices=list(devices)), radios=radios,
                                               open_cable=lambda port: cable_radio.CableMemory(port, connection=radio)))
            shown = [b for b in [window.page_command, *window.notes_card.findChildren(self.QtWidgets.QPushButton)]
                     if not b.isHidden()]
            for button in shown:
                button.click()
        return window, [b.text() for b in shown], started

    def test_each_state(self):
        for devices, radio, name in (
                ([CABLE], CableRadio(mode="maker"), "Install Sentinel6 Firmware…"),
                ([usb(model.TYT_OEM)], None, "Install Sentinel6 Firmware…"),
                ([usb(model.TYT_DOWNLOAD)], None, "Recover…"),
                ([usb(model.UNREADABLE)], None, "Set Up This Computer…"),
                ([CABLE, model.Detected(model.CABLE, "COM8", 1, 1, port="COM8", usb_port="1-4")], None,
                 "Select Programming Cable…"),
                ([CABLE], CableRadio(mode="off"), None), ([CABLE], CableRadio(mode="update"), None), ([], None, None)):
            window, names, started = self.window(*devices, radio=radio)
            self.assertEqual(names, [name] if name else [])
            self.assertEqual(started, names)                    # the same command as in the menu, one time

    def test_no_radio_profile(self):
        radio = CableRadio(hardware_id=bytes(range(16)))
        _, names, started = self.window(CABLE, radio=radio, radios={})
        self.assertEqual((names, started), (["Save Radio Profile…"],) * 2)

    def test_wrong_firmware(self):
        radio = CableRadio(hardware_id=bytes(range(16)))
        unit = self.app.cablelink.unit_of(bytes(range(16)))
        window, names, _ = self.window(CABLE, radio=radio, radios={unit: {"variant": "5w", "radio_id": 1, "label": "T"}})
        self.assertIn("Wrong firmware.", window.advice.text())
        self.assertEqual(names, ["Update Firmware…"])

    def test_the_setup_button_is_not_there_two_times(self):
        with mock.patch.object(self.app.actions, "setup_needed", lambda: True):
            window, names, _ = self.window(usb(model.UNREADABLE))
        self.assertEqual(names, [])
        self.assertFalse(window.setup_row.isHidden())

    def test_the_button_goes_with_its_state_and_while_a_command_runs(self):
        window, names, _ = self.window(usb(model.TYT_OEM))
        self.assertEqual(len(names), 1)
        window.worker = object()
        window.update_commands()
        self.assertTrue(window.page_command.isHidden())
        window.worker = None
        window.update_commands()
        self.assertFalse(window.page_command.isHidden())
        window.show_status(detect.Status())
        self.assertTrue(window.page_command.isHidden())


if __name__ == "__main__":
    unittest.main()
