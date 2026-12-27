# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for Set Up This Computer (Windows). The calls to Windows are not tested here:
only the sizes of the structures, and what the program says for each result."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import sys
import unittest
from ctypes import sizeof
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps.core import usbscan, windows_setup as setup                     # noqa: E402


class SetUpThisComputer(unittest.TestCase):
    def test_the_structures(self):
        """The sizes of 64-bit Windows (setupapi.h, shellapi.h)."""
        for structure, size in ((setup.DevInfo, 32), (setup.InstallParams, 584), (setup.DriverInfo, 1568),
                                (setup.DriverDetail, 1584), (setup.PropertyChange, 20), (setup.ExecuteInfo, 112)):
            self.assertEqual(sizeof(structure), size, structure.__name__)

    def test_the_device(self):
        self.assertEqual(setup.HARDWARE_ID, r"USB\VID_%04X&PID_%04X" % usbscan.TYT_ID)

    def test_the_results(self):
        no, yes = (lambda: False), (lambda: True)
        self.assertEqual(setup.run(lambda: setup.OK, no), setup.DONE)
        self.assertEqual(setup.run(lambda: setup.RESTART, yes), setup.DONE_RESTART)
        self.assertEqual(setup.run(lambda: None, yes), setup.CANCELED)
        for code, text in ((setup.NO_RADIO, "No radio in Firmware Update mode is connected."),
                           (setup.NO_DRIVER, "was not found"), (0xE0000203, "Windows error 0xE0000203"),
                           (setup.OK, "Windows did not use the WinUSB driver")):
            with self.assertRaises(setup.SetupError) as e:
                setup.run(lambda: code, yes)
            self.assertIn(text, str(e.exception))

    @unittest.skipIf(setup.applies(), "not for Windows")
    def test_not_on_another_system(self):
        self.assertFalse(setup.needed())


if __name__ == "__main__":
    unittest.main()
