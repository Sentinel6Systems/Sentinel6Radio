# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Read, Backup, Write and Restore of a DM32 and a DB25 over the cable, against the simulated
radio (cable_sim.py). No serial port is opened."""

import copy
import json
import os
import struct
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from cable_sim import BLOCK, CableRadio                                       # noqa: E402
from s6cps import actions, detect                                                     # noqa: E402
from s6cps.core import backup, cablelink, keys, model, oglink, roster, usbscan, wmm    # noqa: E402
from s6cps.devices import (cable_keys, cable_radio, tyt_og, tyt_og_codeplug as cp,        # noqa: E402
                           tyt_og_settings as st, tyt_og_template as tp)
from s6cps.ui import words                                                    # noqa: E402

AES = bytes(range(32))
BASIC = bytes([5]) + bytes(31)


def made_up_codeplug():
    empty = b"\xff" * cable_radio.FIRST_MB
    return tp.apply_radio({"radio_id": 1102, "alias": "TEST", "write": True}, tp.apply(tp.default_lists(), empty))


class StoredKeys(unittest.TestCase):
    def test_the_values_of_the_agreed_page(self):
        """The CPS and both radios must give these results."""
        for value, stored in (
                (AES, "8c8353a5684a4f025e606e7965fd7abd00f2c0e7097d270f236970c96109801a"),
                (BASIC, "1f391ebea70b26145589a3ae40a3334083d347713ec4c18b3a310fecd49defb9"),
                (bytes.fromhex("0123456789") + bytes(27), "2899b534280190f24ad9a0bcfcbcde7cc509eb9129f3f3ef741b0b0d60fef370"),
                (bytes.fromhex("1234") + bytes(30), "d430b0d04080efb4d181f9c228f5f912593331c654657b68ccd6387833b9076a"),
                (bytes.fromhex("ffeeddccbbaa99887766554433221100") * 2,
                 "944d1e556fc652e852cd97efede2bffad31615124a9e0092cda193d08e275302")):
            self.assertEqual(cable_keys.wrap(value).hex(), stored)
            self.assertEqual(cable_keys.unwrap(bytes.fromhex(stored)), value)


class Commands:
    """The tests that both radios pass."""
    key = "dm32"

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.radio = CableRadio(self.key)
        self.port = model.Detected(model.CABLE, "COM5", 0x1A86, 0x7523, port="COM5", usb_port="1-2")
        for patch in (mock.patch.dict(os.environ, {"S6CPS_HOME": tmp.name}),
                      mock.patch.object(usbscan, "CABLES", True),
                      mock.patch.object(usbscan, "scan", self.scan),
                      mock.patch.object(cablelink, "open_port", lambda port: self.radio)):
            patch.start()
            self.addCleanup(patch.stop)
        image = made_up_codeplug()
        for start, end in cable_radio.CODEPLUG:
            self.radio.put(start, image[start:end])
        self.radio.set_key(3, (4, AES))
        self.unit = cablelink.unit_of(self.radio.hardware_id)
        roster.save({self.unit: {"variant": self.key, "label": "D", "radio_id": 1102}})
        (self.home / "firmware-releases.json").write_text(json.dumps({"builds": [
            {"platform_code": self.radio.number, "revision": "S6-1.3.70", "built": "20270110120000",
             "variant": self.key, "version": "1.3.70"}]}))

    def scan(self):
        return model.ScanResult(devices=[self.port])

    def options(self):
        return {"scan": self.scan, "pause": self.radio.sleep}

    def sent(self, letters):
        return [r for r in self.radio.requests if r[:len(letters)] == letters]

    def read(self):
        return actions.read_connected()[0]

    def codeplug(self):
        return actions.codeplug_of(self.read())

    # -- Read and Backup ------------------------------------------------------

    def test_read(self):
        read, listing = actions.read_connected()
        self.assertEqual(tp.encoded(tp.from_image(read.data["flash-first-1mb.bin"])), tp.encoded(tp.default_lists()))
        self.assertEqual(len(listing.channels), len(tp.default_lists()["channels"]))
        self.assertEqual((read.identity.radio_id, read.identity.label), (1102, "D"))
        self.assertEqual(self.sent(b"X") + self.sent(b"C"), [])         # a Read writes nothing
        asked = sum(struct.unpack(">H", r[6:8])[0] for r in self.sent(b"R\x01"))
        self.assertLess(asked, 220000)                                  # not the 1 MB: the parts that are used

    def test_the_memory_looks_as_a_uv390(self):
        image = self.read().data["flash-first-1mb.bin"]
        self.assertEqual(len(image), cable_radio.FIRST_MB)
        self.assertEqual(tyt_og.keys_in(image), {3: "AES-256"})
        for start, end in cable_radio.NOT_READ:
            self.assertEqual(image[start:end].count(0xFF), end - start)

    def test_backup(self):
        result, _ = actions.backup_connected()
        saved = backup.load(result.folder)
        self.assertEqual([f["name"] for f in saved.manifest["files"]], ["flash-first-1mb.bin", "hardware-id.bin"])
        self.assertEqual(saved.manifest["files"][0]["not_read"][0], "0x010000-0x01FFFF")
        self.assertEqual(saved.manifest["radio"]["unit"], self.unit)
        self.assertEqual(self.sent(b"X") + self.sent(b"C"), [])
        with self.assertRaises(actions.ActionError):
            actions.backup_connected(full=True)

    def test_a_backup_of_2_radios_is_not_saved(self):
        read_codeplug, other = cable_radio.CableMemory._key_block, b"another radio..."

        def swap(link):
            self.radio.hardware_id = other
            return read_codeplug(link)
        with mock.patch.object(cable_radio.CableMemory, "_key_block", swap), self.assertRaises(actions.ActionError):
            actions.backup_connected()
        self.assertEqual(backup.find(), [])

    # -- Write ----------------------------------------------------------------

    def write(self, tpl):
        return actions.write_connected(write=True, tpl=tpl, **self.options())[0]

    def test_write(self):
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"
        report = self.write(tpl)
        self.assertTrue(report.done)
        self.assertEqual((report.written, self.radio.restarts), ([0x3000], 1))
        self.assertEqual(self.codeplug()["channels"][0]["name"], "CHANGED")
        self.assertTrue(report.extra_written)                           # the magnetic model, at its own place
        self.assertEqual(self.radio.get(self.radio.type.models[0], 4, 0), b"S6WM")
        self.assertFalse(usbscan.CHOICE.held)
        # the same again: the radio has it all, nothing is sent and the radio does not restart
        before = len(self.sent(b"X"))
        report = self.write(self.codeplug())
        self.assertEqual((report.to_write, report.extra), ([], None))
        self.assertEqual((len(self.sent(b"X")), self.radio.restarts), (before, 1))

    def test_a_firmware_with_no_place_for_the_model(self):
        """The magnetic model never stops a Write."""
        raw = cable_radio.CableMemory._raw

        def refuse(link, place, length):
            if place in self.radio.type.models:
                raise oglink.LinkError("The radio rejected the read request.")
            return raw(link, place, length)
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"
        with mock.patch.object(cable_radio.CableMemory, "_raw", refuse):
            report = self.write(tpl)
        self.assertTrue(report.done)
        self.assertIsNone(report.extra)

    def test_a_radio_that_is_not_the_radio_of_the_profile(self):
        tpl = self.codeplug()
        self.radio.hardware_id = b"another radio..."
        with self.assertRaises(actions.ActionError) as e:
            self.write(tpl)
        self.assertIn("no Radio Profile", str(e.exception))
        self.assertEqual(self.sent(b"X"), [])

    def test_the_radio_does_not_restart(self):
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"
        self.radio.does_restart = False
        with self.assertRaises(actions.ActionError) as e:
            self.write(tpl)
        self.assertIn("does not answer after the reset", str(e.exception))
        self.assertEqual(e.exception.report.written, [0x3000])          # the caller knows what was written

    def test_the_cable_is_pulled(self):
        """An error for the operator, and the next Write completes."""
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"
        write_block = cablelink.CableLink.write_block

        def pull(link, address, data):
            self.radio.fail_at = (len(self.radio.requests) + 3, "pull")
            return write_block(link, address, data)
        with mock.patch.object(cablelink.CableLink, "write_block", pull), self.assertRaises(actions.ActionError):
            self.write(tpl)
        self.radio.pulled, self.radio.fail_at = False, None
        self.radio.sleep(20)
        self.assertNotEqual(self.codeplug()["channels"][0]["name"], "CHANGED")
        self.assertTrue(self.write(tpl).done)
        self.assertEqual(self.codeplug()["channels"][0]["name"], "CHANGED")

    # -- Encryption Keys ------------------------------------------------------

    def twelve(self):
        """12 throwaway keys."""
        table = keys.empty()
        for n in range(1, 13):
            keys.put(table, n, "KEY %d" % n, "%02X" % n + "5A" * 31)
        return table

    def write_keys(self, table):
        return actions.write_keys_connected(table, **self.options())

    def read_keys(self, known=None):
        return actions.read_keys_connected(known, **self.options())[0]

    def test_write_keys_and_read_keys(self):
        table, codeplug = self.twelve(), self.read().data["flash-first-1mb.bin"][:0xDA000]
        self.radio.requests.clear()
        result = self.write_keys(table)
        self.assertEqual((result.done, result.written, result.identical), (True, list(range(1, 13)), []))
        self.assertTrue(keys.same(self.read_keys(table), table))        # values and Key Aliases
        self.assertEqual(self.radio.restarts, 1)
        self.assertEqual(self.sent(b"X") + self.sent(b"C\x80"), [])      # only C 87, and no block
        self.assertEqual(self.read().data["flash-first-1mb.bin"][:0xDA000], codeplug)
        self.assertEqual(keys.state(roster.load()[self.unit], table), "Current")
        self.assertFalse(usbscan.CHOICE.held)
        self.radio.requests.clear()                                     # again: the radio has them all
        result = self.write_keys(table)
        self.assertEqual((result.written, len(result.identical), self.sent(b"C\x87")), ([], 12, []))

    def test_read_keys_writes_nothing(self):
        self.assertEqual([(k["key_id"], k["value"]) for k in self.read_keys()["keys"]], [(3, AES.hex().upper())])
        self.assertEqual(self.sent(b"X") + self.sent(b"C"), [])

    def test_the_radio_has_the_keys_of_the_list_and_no_others(self):
        table = self.twelve()
        self.write_keys(table)
        self.radio.requests.clear()
        keys.remove(table, 5)
        result = self.write_keys(table)                                 # 11 keys
        self.assertEqual((result.done, result.removed, result.written, len(result.identical)), (True, [5], [], 11))
        self.assertEqual(self.sent(b"C\x87"), [b"C\x87\x05\xff" + bytes(32)])
        self.assertEqual(words.keys_outcome(result), "Write Keys successful and verified. Key 5 removed.")
        self.assertTrue(keys.same(self.read_keys(table), table))
        for n in range(4, 13):
            keys.remove(table, n)
        self.write_keys(table)                                          # Key 1, 2 and 3 only
        self.assertEqual([k["key_id"] for k in self.read_keys()["keys"]], [1, 2, 3])
        self.assertEqual(keys.state(roster.load()[self.unit], table), "Current")

    def test_the_radio_refuses_a_key(self):
        self.radio.refuse_keys = (4,)
        with self.assertRaises(actions.ActionError) as e:
            self.write_keys(self.twelve())
        self.assertIn("The radio rejected the command (key). Write the keys again.", str(e.exception))
        self.assertEqual(e.exception.report.written, [1, 2, 3])
        self.assertEqual(self.radio.restarts, 1)                        # it leaves its programming screen
        self.assertNotIn("keys", roster.load()[self.unit])

    def test_a_removal_with_key_bytes_is_refused(self):
        link = cable_radio.CableMemory("sim")
        link.ask()
        for n, value in ((3, bytes(31) + b"\x01"), (0, bytes(32)), (13, bytes(32))):
            with self.assertRaises(oglink.LinkError):
                link.store_typed_key(n, cable_keys.REMOVE, value)
        self.assertEqual(cable_radio.all_keys(link), {3: (keys.AES, AES.hex().upper())})
        self.assertEqual(self.radio.timeout, cablelink.ANSWER_SECONDS)

    def test_the_cable_is_pulled_during_write_keys(self):
        table = self.twelve()
        store = cablelink.CableLink.store_typed_key

        def pull(link, n, code, value):
            if n == 6:
                self.radio.fail_at = (len(self.radio.requests) + 1, "pull")
            return store(link, n, code, value)
        with mock.patch.object(cablelink.CableLink, "store_typed_key", pull), \
                self.assertRaises(actions.ActionError) as e:
            self.write_keys(table)
        self.assertIn("Write the keys again.", str(e.exception))
        self.radio.pulled, self.radio.fail_at = False, None
        self.radio.sleep(20)
        result = self.write_keys(table)
        self.assertEqual((result.identical, result.written), ([1, 2, 3, 4, 5], [6, 7, 8, 9, 10, 11, 12]))
        self.assertTrue(keys.same(self.read_keys(table), table))

    def test_keys_of_a_radio_that_is_not_the_radio_of_the_profile(self):
        self.radio.hardware_id = b"another radio..."
        with self.assertRaises(actions.ActionError):
            self.write_keys(self.twelve())
        self.assertEqual(self.sent(b"C"), [])

    # -- Restore --------------------------------------------------------------

    def restore(self, folder):
        return actions.restore_connected(folder, write=True, **self.options())

    def test_restore(self):
        folder = actions.backup_connected()[0].folder
        image = self.read().data["flash-first-1mb.bin"]
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"
        self.write(tpl)
        self.radio.set_key(3, (0x10, BASIC))                            # another key, and one more
        self.radio.set_key(7, (4, AES))
        report = self.restore(folder)
        self.assertTrue(report.done)
        self.assertEqual(self.read().data["flash-first-1mb.bin"], image)
        self.assertEqual(sorted(r[2:4] for r in self.sent(b"C\x87")), [b"\x03\x04", b"\x07\xff"])
        self.assertEqual(self.radio.get(self.radio.type.keys, 1200, 0)[200:300], cable_keys.entry(4, AES))

    def test_the_keys_are_never_written_as_a_block(self):
        folder = actions.backup_connected()[0].folder
        self.radio.set_key(3, None)
        self.restore(folder)
        blocks = {int.from_bytes(r[2:5], "big") * BLOCK for r in self.sent(b"X\x01")}
        self.assertNotIn(self.radio.type.keys // BLOCK * BLOCK, blocks)
        self.assertEqual(tyt_og.keys_in(self.read().data["flash-first-1mb.bin"]), {3: "AES-256"})

    def test_a_backup_of_another_radio(self):
        folder = actions.backup_connected()[0].folder
        self.radio.hardware_id = b"another radio..."
        with self.assertRaises(actions.ActionError):
            self.restore(folder)
        self.assertEqual(self.sent(b"X") + self.sent(b"C"), [])

    def test_parts_that_are_not_of_the_codeplug(self):
        link = cable_radio.CableMemory("sim")
        link.ask()
        for address in (0x10000, 0x30000, 0xE000, 0x100000):
            with self.assertRaises(ValueError):
                link.write_block(address, bytes(BLOCK))
        with self.assertRaises(ValueError):
            link.read(oglink.AREA_FLASH, 0x810000, 16)
        self.assertEqual(cable_radio.MODELS, wmm.ADDRESSES)
        self.assertEqual(len(self.radio.requests), 1)


    # -- Battery --------------------------------------------------------------

    def test_battery(self):
        ident, b = actions.debug_connected("battery", scan=self.scan)
        self.assertEqual(ident.radio_id, 1102)
        self.assertEqual((b.raw, b.average_mv, b.percent, b.usb_ptt_allowed), (672, 8100, 94, False))
        self.assertEqual(words.battery_values(b)[0], ("8.10 V", "94 %", "None", "No", "None", "0:01:05"))
        self.assertEqual(self.sent(b"C"), [b"C\xc0"])

    def test_the_debug_menu(self):
        """Radio > Debug: the battery report only, and nothing for a radio with no battery."""
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui import app, template_form
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.addCleanup(template_form.POWER_VARIANT.__setitem__, 0, template_form.POWER_VARIANT[0])
        with mock.patch.object(app.Watcher, "start"):                   # no search for radios
            window = app.Window()
        self.addCleanup(window.deleteLater)
        command = window.commands["debug"]
        self.assertEqual(command.text(), words.DEBUG_COMMAND)
        window.show_status(detect.describe(self.scan(), radios=roster.load(), open_cable=cable_radio.CableMemory))
        self.assertEqual(command.text(), words.BATTERY_COMMAND)
        self.assertEqual((command.isEnabled(), window.debug_menu.isEnabled()), (self.radio.type.battery,) * 2)
        keys_page = window.template_page.keys_page
        self.assertTrue(keys_page.buttons["read"].isEnabled())
        window.show_status(detect.Status())
        self.assertEqual(command.text(), words.DEBUG_COMMAND)

    def test_usb_ptt_is_never_asked(self):
        for command in ("read", "on", "off"):
            with self.assertRaises(actions.ActionError):
                actions.debug_connected(command, scan=self.scan)
        self.assertEqual(self.radio.requests, [])

    # -- settings and buttons -------------------------------------------------

    def give_settings(self):
        """The radio has a settings record with permitted values, as its firmware makes it."""
        record = bytearray(b"\xa5" * st.SIZE)
        record[:4] = struct.pack("<L", st.KNOWN_LAYOUT)
        for field in st.FIELDS:
            if field[3] not in ("text", "table"):
                st._put(record, field[3], field[4], st.allowed(field)[0])
        st._set_bit(record, 4, False)                                   # the "Settings Updated" mark
        self.radio.put(st.ADDR, bytes(record))

    @staticmethod
    def round_of(n):
        """Settings where each one has value number n of its list (the last one if there are fewer)."""
        out = {"write": True}
        for f in st.FIELDS:
            values = st.allowed(f)
            out[f[0]] = "TEXT %d" % n if f[3] == "text" else values[min(n, len(values) - 1)]
        out["brightness_min"] = 0                                       # must be less than Day and Night
        return out


class CommandsDM32(Commands, unittest.TestCase):
    def test_each_setting_and_button_is_written_and_read_back(self):
        """Every value of every setting that the DM32 uses, through Writes and Reads of the radio."""
        self.give_settings()
        most = max(len(st.allowed(f)) for f in st.FIELDS if f[0] != "time_zone")
        image = self.read().data["flash-first-1mb.bin"]
        seen = {}
        for n in range(len(st.allowed(next(f for f in st.FIELDS if f[0] == "time_zone")))):
            wanted = self.round_of(n)
            if n < most and n % 8 == 0 or n in (1, 2, 3):               # through the radio
                tpl = self.codeplug()
                tpl["settings"] = wanted
                self.assertTrue(self.write(tpl).done)
                got = self.codeplug()["settings"]
            else:                                                       # the same code, without the radio
                got = st.settings_of(st.apply_settings(st.for_radio(wanted, "dm32"), image))
            for name in st.NAMES:
                if st.used(name, "dm32"):
                    self.assertEqual(got[name], wanted[name], (name, n))
                    seen.setdefault(name, set()).add(got[name])
        for f in st.FIELDS:
            if st.used(f[0], "dm32") and f[3] != "text" and f[0] != "brightness_min":
                self.assertEqual(seen[f[0]], set(st.allowed(f)), f[0])

    def test_a_setting_with_no_effect_keeps_its_byte(self):
        self.give_settings()
        before = self.codeplug()
        tpl = copy.deepcopy(before)
        tpl["settings"] = self.round_of(1)
        self.assertTrue(self.write(tpl).done)
        after = self.codeplug()["settings"]
        for name in st.NOT_USED["dm32"]:
            self.assertNotEqual(tpl["settings"][name], before["settings"][name], name)      # it was asked for
            self.assertEqual(after[name], before["settings"][name], name)
        self.assertEqual(st.for_radio(tpl["settings"], "5w"), tpl["settings"])      # a UV390 gets them all

    def test_the_option_is_off(self):
        self.give_settings()
        tpl = self.codeplug()
        tpl["settings"] = dict(self.round_of(1), write=False)
        self.assertEqual(self.write(tpl).to_write, [])

    def test_the_page_shows_only_what_the_radio_uses(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import Qt, QtWidgets
            from s6cps.ui import template_form
            from s6cps.ui.debug_window import DebugWindow
            from s6cps.ui.template_page import TemplatePage
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        from test_channel_order import Host
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.addCleanup(template_form.POWER_VARIANT.__setitem__, 0, template_form.POWER_VARIANT[0])
        host = Host()
        page = TemplatePage(host)
        self.addCleanup(page.deleteLater)
        shown = lambda: {n for n, box in page.setting_boxes.items() if not box.isHidden()}
        self.assertEqual(shown(), set(st.NAMES))                        # no radio: a UV390
        saver, tip = page.setting_boxes["eco_level"], Qt.ItemDataRole.ToolTipRole
        self.assertIn("Starts after 10 seconds", saver.itemData(1, tip))
        link = cable_radio.CableMemory("sim")
        host.status = types.SimpleNamespace(identity=cable_radio.identify(link))    # it has no Radio Profile
        page.show_power_names()
        self.assertEqual(shown(), {n for n in st.NAMES if st.used(n, "dm32")})
        self.assertTrue(page.setting_labels["temperature_offset"].isHidden())
        self.assertIsNone(saver.itemData(1, tip))                       # the UV390's own figures
        window = DebugWindow(None, host.colours, start=False, usb_ptt=False)
        self.addCleanup(window.deleteLater)
        self.assertTrue(window.ptt.isHidden() and window.turn_on.isHidden() and window.turn_off.isHidden())
        self.assertFalse(window.read_battery.isHidden())


class CommandsDB25(Commands, unittest.TestCase):
    key = "db25"

    def test_battery(self):
        with self.assertRaises(actions.ActionError) as e:               # a radio with no battery
            actions.debug_connected("battery", scan=self.scan)
        self.assertEqual(str(e.exception), "The radio rejected the command (battery report).")

    def test_the_settings_are_not_written(self):
        self.give_settings()
        tpl = self.codeplug()
        tpl["settings"] = self.round_of(1)
        self.assertEqual(self.write(tpl).to_write, [])


if __name__ == "__main__":
    unittest.main()
