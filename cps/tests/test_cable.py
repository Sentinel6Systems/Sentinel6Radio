# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The cable link to the DM32 and the DB25, against a simulated radio (cable_sim.py). No serial
port is opened."""

import os
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from cable_sim import BLOCK, CableRadio                                       # noqa: E402
from s6cps import detect                                                      # noqa: E402
from s6cps.core import cablelink, gate, model, oglink, usbscan                # noqa: E402
from s6cps.devices import cable_radio                                         # noqa: E402

NAME_AND_ID = b"TEST\xff\xff\xff\xff" + bytes.fromhex("00001102")


def link_to(radio):
    return cablelink.CableLink("sim", connection=radio)


def cable(where, socket, serial=None):
    return model.Detected(model.CABLE, where, 0x1A86, 0x7523, port=where, product="USB Serial", serial=serial,
                          usb_port=socket)


def uv390(where="COM4", socket="1-9"):
    return model.Detected(model.OUR_FIRMWARE, where, 0x1FC9, 0x0094, port=where, usb_port=socket)


class WhoAreYou(unittest.TestCase):
    def test_the_question(self):
        """One short read, one time, with no byte before it."""
        radio = CableRadio()
        info = link_to(radio).ask()
        self.assertEqual(radio.requests, [bytes.fromhex("5209000000000040")])
        self.assertEqual((info.radio.key, info.locked, info.written), ("dm32", False, False))
        self.assertEqual(link_to(CableRadio("db25")).ask().radio.key, "db25")

    def test_other_answers_get_no_second_question(self):
        for mode, error in (("off", cablelink.NoAnswer), ("update", cablelink.UpdateMode),
                            ("other", cablelink.NotRecognized)):
            radio = CableRadio(mode=mode)
            with self.assertRaises(error):
                link_to(radio).ask()
            self.assertEqual(len(radio.requests), 1, mode)

    def test_a_radio_without_sentinel6_firmware(self):
        for radio in (CableRadio(number=6), CableRadio(info_version=3)):
            with self.assertRaises(cablelink.NotRecognized):
                link_to(radio).ask()

    def test_nothing_is_read_or_written_before_the_answer(self):
        radio = CableRadio()
        link = link_to(radio)
        with self.assertRaises(oglink.LinkError):
            link.read(oglink.AREA_FLASH, 0, 16)
        with self.assertRaises(oglink.LinkError):
            link.write_block(0, bytes(BLOCK))
        self.assertEqual(radio.requests, [])

    def test_hardware_id(self):
        units = {cablelink.unit_of(bytes([n]) * 16) for n in range(256)}
        self.assertIn(None, units)
        self.assertEqual(len(units), 255)               # all 00 and all FF: no ID; each other one is different
        self.assertEqual(len(cablelink.unit_of(bytes(range(16)))), 12)


class Identify(unittest.TestCase):
    def test_both_radios(self):
        for key, number in (("dm32", 0x5332), ("db25", 0x5325)):
            radio = CableRadio(key)
            radio.put(0xE0, NAME_AND_ID)
            ident = cable_radio.identify(link_to(radio), builds=[])
            self.assertEqual((ident.variant_firmware, ident.platform_code, ident.radio_id, ident.radio_name),
                             (key, number, 1102, "TEST"))
            self.assertEqual((ident.firmware_version, ident.firmware_confirmed), ("1.3.70", False))
            self.assertEqual(ident.problems, [])

    def test_a_release_on_record(self):
        radio = CableRadio()
        radio.put(0xE0, NAME_AND_ID)
        build = {"platform_code": 0x5332, "revision": "S6-1.3.70", "built": "20270110120000"}
        self.assertTrue(cable_radio.identify(link_to(radio), builds=[build]).firmware_confirmed)

    def test_a_wiped_radio_and_one_with_no_hardware_id(self):
        radio = CableRadio(mode="locked", hardware_id=bytes(16))
        ident = cable_radio.identify(link_to(radio), builds=[])
        self.assertTrue(ident.locked)
        self.assertIsNone(ident.unit)
        self.assertEqual(len(radio.requests), 1)        # nothing is read from a wiped radio

    def test_the_status(self):
        scan = model.ScanResult(devices=[cable("COM5", "1-2")])
        for mode, headline, advice in (
                ("off", "The radio does not answer", cablelink.NO_ANSWER[1]),
                ("other", "Radio not recognized", cablelink.NOT_RECOGNIZED[1]),
                ("update", "Radio in Firmware Update mode", cablelink.UPDATE_MODE[1])):
            st = detect.describe(scan, open_cable=lambda port, mode=mode: link_to(CableRadio(mode=mode)))
            self.assertEqual((st.headline, st.advice), (headline, advice))
            self.assertIsNone(st.identity)
        radio = CableRadio()
        radio.put(0xE0, NAME_AND_ID)
        st = detect.describe(scan, open_cable=lambda port: link_to(radio))
        self.assertEqual(st.identity.radio_id, 1102)
        self.assertTrue(radio.closed)


class WriteAndRestart(unittest.TestCase):
    def session(self, key="dm32"):
        radio = CableRadio(key)
        link = link_to(radio)
        link.ask()
        link.show_busy_screen()
        return radio, link

    def test_a_block(self):
        data = bytes(i * 7 % 251 for i in range(BLOCK))
        for key, first in (("dm32", 0x7A0), ("db25", 0xA0)):
            radio, link = self.session(key)
            link.write_block(0xA0000, data)
            self.assertEqual(list(radio.memory), [first])           # in the radio: with its offset
            self.assertEqual(link.read(oglink.AREA_FLASH, 0xA0000, BLOCK), data)
            pieces = [r for r in radio.requests if r[:2] == b"X\x02"]
            self.assertEqual([len(p) for p in pieces], [8 + 1024] * 4)

    def test_a_block_that_the_radio_refuses(self):
        radio, link = self.session()
        with self.assertRaises(oglink.LinkError):
            link.write_block(0x11000, bytes(BLOCK))                 # the radio's own settings
        self.assertEqual(radio.memory, {})

    def test_lost_data_is_found_by_the_read_back(self):
        radio, link = self.session()
        radio.drop_piece = 0x700000 + 5
        link.write_block(0, bytes(BLOCK))
        self.assertNotEqual(link.read(oglink.AREA_FLASH, 0, BLOCK), bytes(BLOCK))

    def test_restart(self):
        radio, link = self.session()
        link.write_block(0, bytes(BLOCK))
        self.assertTrue(radio.written)
        sent = len(radio.requests)
        info = link.restart_and_wait(pause=radio.sleep)
        self.assertEqual((radio.restarts, info.written), (1, False))
        self.assertEqual(len(radio.requests), sent + 2)             # the restart and one question
        self.assertGreaterEqual(radio.now, 3.0)

    def test_a_slow_start(self):
        radio, link = self.session()
        with mock.patch("cable_sim.START_SECONDS", 9.0):
            link.restart_and_wait(pause=radio.sleep)
        self.assertEqual(radio.restarts, 1)

    def test_a_radio_that_did_not_restart(self):
        radio, link = self.session()
        link.write_block(0, bytes(BLOCK))
        radio.does_restart = False
        with self.assertRaises(gate.GateError) as e:
            link.restart_and_wait(pause=radio.sleep)
        self.assertIn("does not answer after the reset", str(e.exception))

    def test_a_different_radio_after_the_restart(self):
        radio, link = self.session()

        def swap(seconds):
            radio.sleep(seconds)
            radio.hardware_id = b"another radio..."
        with self.assertRaises(gate.GateError) as e:
            link.restart_and_wait(pause=swap)
        self.assertIn("a different radio answered", str(e.exception))

    def test_the_cable_is_pulled_or_the_power_fails(self):
        """At each request of a Write of 2 blocks: an error, and each block is old or new, never half."""
        old, new = b"\x11" * BLOCK, b"\x22" * BLOCK
        for how in ("pull", "power"):
            for n in range(3, 15):                      # 1 question, 2 programming screen, then 2 x 6 requests
                radio = CableRadio()
                radio.put(0, old * 2)
                radio.fail_at = (n, how)
                link = link_to(radio)
                link.ask()
                link.show_busy_screen()
                with self.assertRaises(oglink.LinkError, msg="%s at request %d" % (how, n)):
                    link.write_block(0, new)
                    link.write_block(BLOCK, new)
                for block in (radio.get(0, BLOCK), radio.get(BLOCK, BLOCK)):
                    self.assertIn(block, (old, new))


class OneRadio(unittest.TestCase):
    """More than one cable: the operator selects, and the program never guesses."""

    def setUp(self):
        self.choice = usbscan.Choice()
        self.a, self.b = cable("COM5", "1-2"), cable("COM6", "1-3")

    def seen(self, *devices):
        result = model.ScanResult(devices=list(devices))
        self.choice.apply(result)
        return result.devices

    def test_no_choice_no_radio_is_opened(self):
        for devices in ([self.a, self.b], [self.a, uv390()]):
            self.assertEqual(self.seen(*devices), devices)
            st = detect.describe(model.ScanResult(devices=devices), open_link=lambda port: self.fail("opened"),
                                 open_cable=lambda port: self.fail("opened"))
            self.assertEqual((st.headline, st.advice, st.choices),
                             (detect.CABLES_HEADLINE, detect.CABLES_ADVICE, devices))

    def test_the_choice_holds_while_the_same_cables_stay(self):
        self.choice.choose(self.b, [self.a, self.b])
        self.assertEqual(self.seen(self.a, self.b), [self.b])
        self.assertEqual(self.seen(self.b, self.a), [self.b])

    def test_a_change_of_the_cables_ends_the_choice(self):
        new = cable("COM7", "1-4")
        for now in ([self.b], [self.a], [self.a, self.b, new], [self.b, new],
                    [self.b, cable("COM5", "1-2", serial="another")]):
            self.choice.choose(self.b, [self.a, self.b])
            self.assertEqual(self.seen(*now), now)
            self.assertIsNone(self.choice.chosen)

    def test_a_restart_during_a_command(self):
        """A UV390 leaves USB for its restart, and comes back in another mode with the same socket."""
        radio = uv390()
        self.choice.choose(radio, [radio, self.a])
        self.choice.held = True
        self.assertEqual(self.seen(self.a), [])
        update_mode = model.Detected(model.TYT_DOWNLOAD, "bus 1 port 9", 0x0483, 0xDF11, usb_port="1-9")
        self.assertEqual(self.seen(self.a, update_mode), [update_mode])
        self.assertEqual(self.seen(self.a, radio), [radio])
        self.choice.held = False
        self.assertEqual(self.seen(self.a), [self.a])

    def test_serial_adapters_are_not_looked_at_yet(self):
        """No radio with a programming cable is offered: a serial adapter changes nothing for a UV390."""
        self.assertFalse(usbscan.CABLES)
        port = mock.Mock(vid=0x1A86, pid=0x7523, device="COM5", location="1-2", serial_number=None)
        with mock.patch("serial.tools.list_ports.comports", return_value=[port]):
            result = model.ScanResult()
            usbscan._serial_radios(result)
            self.assertEqual(result.devices, [])
            with mock.patch.object(usbscan, "CABLES", True):
                usbscan._serial_radios(result)
        self.assertEqual([(d.kind, d.port) for d in result.devices], [(model.CABLE, "COM5")])


class Window(unittest.TestCase):
    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui.cable_window import CableDialog
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.a, self.b, self.c = cable("COM5", "1-2"), cable("COM6", "1-3"), uv390()
        self.box = CableDialog(None, [self.a, self.b])
        self.addCleanup(self.box.deleteLater)

    def rows(self):
        return [self.box.list.item(n).text() for n in range(self.box.list.count())]

    def test_nothing_is_selected_for_the_operator(self):
        self.assertEqual(self.rows(), ["COM5: USB Serial", "COM6: USB Serial"])
        self.assertFalse(self.box.select.isEnabled())
        self.box.accept()
        self.assertIsNone(self.box.selected)
        self.box.list.setCurrentRow(1)
        self.assertTrue(self.box.select.isEnabled())
        self.box.accept()
        self.assertIs(self.box.selected, self.b)

    def test_the_list_follows_the_cables(self):
        self.box.list.setCurrentRow(1)
        self.box.show_devices([self.c, self.a, self.b])
        self.assertEqual(self.rows(), ["COM4: UV390", "COM5: USB Serial", "COM6: USB Serial"])
        self.assertEqual(self.box.row(), 2)             # the same cable stays selected
        self.box.show_devices([self.c, self.a])
        self.assertFalse(self.box.select.isEnabled())               # it is gone: nothing is selected

    def test_one_cable_left(self):
        self.box.show()
        self.box.show_devices([self.a])
        self.assertFalse(self.box.isVisible())
        self.assertIsNone(self.box.selected)


if __name__ == "__main__":
    unittest.main()
