# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for Radio > Debug > USB PTT and Battery (CPS 1.3.41, firmware 1.3.43).
No radio, no USB."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import os
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from s6cps import actions                                                  # noqa: E402
from s6cps.core import gate, oglink, usbptt                                # noqa: E402
from s6cps.ui import words                                                 # noqa: E402
from test_gate import FakeRadio, FakeSerial, image_with_leftovers          # noqa: E402
from test_template import Home                                             # noqa: E402

REPORT = (b"C\xc0" + struct.pack("<BHHHBBBBLH", 1, 2345, 7950, 7920, 88, 7, 0b011, 1, 3723500, 79))


class UsbRadio(FakeRadio):
    """The test radio with the 1.3.43 commands. `knows` False: an older firmware."""
    knows = True
    allowed = False

    def answer(self, req):
        if req[0:1] == b"C" and len(req) > 1 and req[1] in (0xC0, 0xC1, 0xC2):
            self.requests.append(("C", req[1]))
            if self.locked:
                return b"-"
            if not self.knows:
                return b"-"
            if req[1] == 0xC0:
                return REPORT
            if req[1] == 0xC2:
                if req[2] in (0, 1):
                    self.allowed = bool(req[2])
                return bytes([ord("C"), 0xC2, int(self.allowed), 1])
        return super().answer(req)


class Replies(unittest.TestCase):
    def test_battery_report(self):
        b = usbptt.parse_battery(REPORT)
        self.assertEqual(len(REPORT), usbptt.BATTERY_SIZE)
        self.assertEqual((b.version, b.raw, b.now_mv, b.average_mv, b.percent, b.calibration),
                         (1, 2345, 7950, 7920, 88, 7))
        self.assertEqual((b.transmitting, b.usb_ptt_allowed, b.usb_ptt_held, b.low, b.uptime_ms, b.tenths),
                         (True, True, False, 1, 3723500, 79))
        self.assertEqual(usbptt.parse_battery(REPORT + b"\x00\x00").percent, 88)    # later versions add bytes
        for wrong in (REPORT[:10], b"C\xc2" + REPORT[2:]):
            with self.assertRaises(usbptt.NeedsNewFirmware):
                usbptt.parse_battery(wrong)

    def test_setting_reply(self):
        self.assertEqual(usbptt.parse_setting(b"C\xc2\x01\x01"), (True, True))
        self.assertEqual(usbptt.parse_setting(b"C\xc2\x00\x01"), (False, True))
        with self.assertRaises(ValueError):
            usbptt.setting(None, 2)

    def test_no_ptt_command(self):
        # The CPS turns the setting on and off; it never makes the radio transmit (no 'C' 0xC1).
        code = (Path(usbptt.__file__)).read_text(encoding="utf-8").split('"""', 2)[2]
        self.assertNotIn("0xc1", code.lower())


class Texts(unittest.TestCase):
    def test_texts(self):
        self.assertEqual((words.DEBUG_MENU, words.DEBUG_COMMAND, words.DEBUG_TITLE),
                         ("Debug", "USB PTT and Battery…", "USB PTT and Battery"))
        self.assertEqual((words.usb_ptt_line(True), words.usb_ptt_line(False)), ("USB PTT: On", "USB PTT: Off"))
        self.assertEqual(words.USB_PTT_QUESTION,
                         "Turn on USB PTT? A program on the computer can then make the radio transmit.")
        self.assertEqual(words.USB_PTT_HINT,
                         "When USB PTT is on, a program on the computer can make the radio transmit through the "
                         "programming cable. The radio shows an amber U while it is on. It stays on after the radio "
                         "is turned off, until you turn it off.")
        self.assertEqual(actions.USB_PTT_LOCKED, "The radio does not take this command now. Wipe Radio has locked it.")
        self.assertEqual(actions.USB_PTT_OLD, "This command needs firmware 1.3.43 or later.")
        self.assertEqual(words.BATTERY_LINES, ("Voltage", "Battery", "Low Battery", "Transmitting", "Calibration",
                                               "Time Since Power-Up"))

    def test_battery_values(self):
        values, hover = words.battery_values(usbptt.parse_battery(REPORT))
        self.assertEqual(values, ("7.92 V", "88 %", "10 %", "Yes", "+0.2 V", "1:02:03"))
        self.assertEqual(hover, "Raw ADC reading: 2345. Voltage now: 7.95 V.")
        none = usbptt.parse_battery(REPORT[:10] + bytes([5]) + REPORT[11:])
        self.assertEqual(words.battery_values(none)[0][4], "None")


class OnTheRadio(Home):
    def setUp(self):
        super().setUp()
        self.radio = UsbRadio(image_with_leftovers())

    def ask(self, command):
        return actions.debug_connected(command, radios=self.radios, scan=self.scan,
                                       open_link=lambda port: gate._WriteLink(port, connection=FakeSerial(self.radio)))

    def test_read_turn_on_turn_off(self):
        ident, state = self.ask("read")
        self.assertEqual(state, (False, True))
        self.assertTrue(ident.unit)
        self.assertEqual(self.ask("on")[1], (True, True))
        self.assertEqual(self.ask("read")[1], (True, True))
        self.assertEqual(self.ask("off")[1], (False, True))
        self.assertEqual(self.ask("battery")[1].percent, 88)
        self.assertNotIn(("C", 0xC1), self.radio.requests)
        self.assertFalse([r for r in self.radio.requests if r[0] == "X"])          # nothing written, no backup

    def test_locked_radio(self):
        self.radio.locked = True
        with self.assertRaises(actions.ActionError) as e:
            self.ask("on")
        self.assertEqual(str(e.exception), actions.USB_PTT_LOCKED)
        self.assertFalse(self.radio.allowed)

    def test_older_firmware(self):
        self.radio.knows = False
        for command in ("read", "battery"):
            with self.assertRaises(actions.ActionError) as e:
                self.ask(command)
            self.assertEqual(str(e.exception), actions.USB_PTT_OLD)

    def test_no_answer(self):
        class Quiet(UsbRadio):
            def answer(self, req):
                return b"" if req[0:1] == b"C" else super().answer(req)
        self.radio = Quiet(image_with_leftovers())
        with self.assertRaises(actions.ActionError):
            self.ask("read")


    def test_buttons(self):
        from s6cps.ui import theme
        from s6cps.ui.debug_window import DebugWindow
        from s6cps.ui.qt import QtWidgets
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])   # kept: Qt needs it alive
        w = DebugWindow(None, theme.DAY, ask=self.ask, start=False)
        self.assertFalse(w.turn_on.isEnabled() or w.turn_off.isEnabled())      # the state is not known yet
        w.on_done("read", *self.ask("read"))
        self.assertEqual(w.ptt.text(), "USB PTT: Off")
        w.show_buttons()
        self.assertEqual((w.turn_on.isEnabled(), w.turn_off.isEnabled()), (True, False))
        w.on_done("on", *self.ask("on"))
        w.show_buttons()
        self.assertEqual((w.turn_on.isEnabled(), w.turn_off.isEnabled()), (False, True))
        w.on_done("battery", *self.ask("battery"))
        self.assertEqual(w.battery_values["Battery"].text(), "88 %")
        self.assertIn("Raw ADC", w.battery_values["Voltage"].toolTip())
        w.on_failed("read", actions.USB_PTT_LOCKED)
        w.show_buttons()
        self.assertFalse(w.turn_on.isEnabled() or w.turn_off.isEnabled() or w.read_battery.isEnabled())
        source = (Path(words.__file__).parent / "debug_window.py").read_text(encoding="utf-8")
        self.assertIn("question_box(", source)                                 # Turn On asks first
        self.assertIn('self.turn_off.clicked.connect(lambda: self.run("off"))', source)   # Turn Off does not
        app = (Path(words.__file__).parent / "app.py").read_text(encoding="utf-8")
        self.assertIn('if title == "Radio":', app)
        self.assertIn("menu.addMenu(words.DEBUG_MENU)", app)
        w.deleteLater()


if __name__ == "__main__":
    unittest.main()
