# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Read, Backup, Write and Restore of a DM32 and a DB25 over the cable, against the simulated
radio (cable_sim.py). No serial port is opened."""

import no_radio        # noqa: F401  first: no test reaches a real radio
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
from s6cps.core import gate    # noqa: E402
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

    def scan(self):
        return model.ScanResult(devices=[self.port])

    def options(self):
        return {"scan": self.scan, "pause": self.radio.sleep}

    def only_reads(self):
        """Nothing was written, and each session that started has its end."""
        self.assertEqual(self.sent(b"X"), [])
        commands = self.sent(b"C")
        self.assertEqual(commands, [b"C\x00", b"C\x05"] * (len(commands) // 2))
        self.assertFalse(self.radio.programming)

    def sent(self, letters):
        """The question "which blocks are empty" (C C3) is left out: it changes nothing (test_empty_blocks.py)."""
        return [r for r in self.radio.requests if r[:len(letters)] == letters and r != b"C\xc3"]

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
        self.only_reads()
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
        self.only_reads()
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

    def test_a_radio_that_refuses_the_model_blocks(self):
        """An early DM32 firmware reads the model blocks (empty) and refuses a write there: the Write is good."""
        self.radio.takes_models = False
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"
        report = self.write(tpl)
        self.assertTrue(report.done)
        self.assertIs(report.extra_written, False)
        self.assertEqual(self.codeplug()["channels"][0]["name"], "CHANGED")
        self.assertEqual(self.radio.restarts, 1)

    def test_the_places_that_are_never_touched(self):
        """Read, Backup, Write and the keys: no request for the settings of the firmware, the Wipe mark,
        Last Heard or the SPDR call counter; and each read is one that the firmware takes."""
        self.radio.takes_models = False
        tpl = self.codeplug()
        actions.backup_connected()
        tpl["channels"][0]["name"] = "CHANGED"
        self.write(tpl)
        offset = self.radio.type.offset
        never = [(offset + 0x10000, offset + 0x20000)] + list(self.radio.no_read)
        for req in self.radio.requests:
            if req[:1] == b"R" and req[1] == 1:
                address, length = struct.unpack(">LH", req[2:8])
            elif req[:2] == b"X\x01":
                address, length = int.from_bytes(req[2:5], "big") * 4096, 4096
            elif req[:2] == b"X\x02":
                address, length = struct.unpack(">LH", req[2:8])
                self.assertLessEqual(len(req), 2048)
            else:
                continue
            for a, b in never:
                self.assertFalse(address < b and address + length > a, "0x%06x" % address)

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

    def test_a_read_shows_what_the_radio_changed_itself(self):
        """The radio writes into its codeplug (Zone Skip from a scan, a channel edited on the radio, Scan at
        Power-On): the next Read shows the radio's values. The bytes are set here as the radio sets them."""
        before = self.codeplug()
        channel = before["channels"][0]
        at = tp.channel_at(channel["number"])
        record = bytearray(self.radio.get(at, cp.CHANNEL_SIZE))
        record[51] ^= 0x20                                              # Zone Skip
        wanted = 1 if channel.get("admit", 0) != 1 else 0
        record[cp.ADMIT_BYTE] = wanted                                  # Admit Criteria
        self.radio.put(at, bytes(record))
        self.give_settings()
        raw = bytearray(self.radio.get(st.ADDR, st.SIZE))
        on = not st._get(bytes(raw), "bit", 7)
        st._set_bit(raw, 7, on)                                         # Scan at Power-On
        self.radio.put(st.ADDR, bytes(raw))
        after = self.codeplug()
        self.assertEqual(after["channels"][0]["zone_skip"], not channel["zone_skip"])
        self.assertEqual(after["channels"][0]["admit"], wanted)
        self.assertEqual(after["settings"]["scan_on_boot"], on)
        self.only_reads()

    # -- a radio with a codeplug and no Radio ID --

    def no_radio_id(self):
        """Channels and settings are there; the Radio Alias and the Radio ID are FF."""
        self.give_settings()
        self.radio.put(tyt_og.ADDR_RADIO_NAME, b"\xff" * 12)
        roster.save({self.unit: {"variant": self.key, "label": "E", "radio_id": None}})
        self.radio.takes_models = False
        ident = detect.describe(self.scan(), radios=roster.load(), open_cable=cable_radio.CableMemory).identity
        self.assertEqual((ident.radio_id, ident.locked, ident.in_roster), (None, False, True))
        self.assertIn("The radio has no Radio ID", ident.problems[0])
        return ident

    def test_a_write_gives_a_radio_with_no_radio_id_its_radio_id(self):
        ident = self.no_radio_id()
        settings = self.radio.get(st.ADDR, st.SIZE)
        tpl = self.codeplug()
        self.assertGreater(len(tpl["channels"]), 0)
        tpl["channels"][0]["name"] = "CHANGED"
        tpl["radio"] = {"write": True, "radio_id": 1201, "alias": "ECHO"}
        change = actions.radio_id_change(tpl, ident)
        self.assertEqual(change.question(), "Give radio E the Radio ID 1201?")
        report, _ = actions.write_connected(True, tpl=tpl, radio_change=change, **self.options())
        self.assertTrue(report.done)
        self.assertEqual(self.radio.get(tyt_og.ADDR_RADIO_NAME, 12), b"ECHO\xff\xff\xff\xff\x00\x00\x12\x01")
        self.assertEqual(self.radio.get(st.ADDR, st.SIZE), settings)            # the radio's own settings stay
        self.assertEqual(self.codeplug()["channels"][0]["name"], "CHANGED")
        self.assertEqual(report.identity.problems, [])
        self.assertTrue(self.write(self.codeplug()))                            # the next Write is a normal one

    def test_a_write_without_a_radio_id_to_a_radio_that_has_none(self):
        self.no_radio_id()
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"
        with self.assertRaises(actions.ActionError) as e:
            self.write(tpl)
        self.assertEqual(str(e.exception), actions.NO_RADIO_ID)
        tpl["radio"] = {"write": True, "radio_id": 1201, "alias": ""}           # given, but not confirmed
        with self.assertRaises(actions.ActionError) as e:
            self.write(tpl)
        self.assertIn("The Radio ID was not changed.", str(e.exception))
        self.only_reads()

    def test_the_other_commands_still_refuse_a_radio_with_no_radio_id(self):
        folder = actions.backup_connected()[0].folder
        self.no_radio_id()
        for command in (lambda: self.restore(folder), lambda: self.write_keys(self.twelve())):
            with self.assertRaises(actions.ActionError) as e:
                command()
            self.assertIn("The radio has no Radio ID", str(e.exception))
        self.only_reads()

    def test_the_texts_for_a_radio_with_no_radio_id(self):
        self.no_radio_id()
        line = words.read_headline(self.read().manifest)
        self.assertTrue(line.startswith("Codeplug read from radio E, "), line)
        self.assertEqual(words.profile_missing(None), "This radio has no Radio Profile on this computer.")
        self.assertEqual(words.profile_missing(1102), "Radio 1102 has no Radio Profile on this computer.")
        self.assertEqual(words.profile_name(1102, "A"), "radio 1102 (A)")

    # -- the session: from C 00 the radio is out of service until C 05 or its restart; there is no time-out --

    def test_each_operation_that_reads_has_a_session(self):
        for name, operation in (("Read", self.read), ("Backup", actions.backup_connected), ("Read Keys", self.read_keys)):
            with self.subTest(name):
                self.radio.requests.clear()
                operation()
                self.assertEqual(self.sent(b"C"), [b"C\x00", b"C\x05"])
                self.assertFalse(self.radio.programming)
                order = [r[:1] for r in self.radio.requests]
                self.assertEqual(order[-1], b"C")                       # the end is the last command
                start = self.radio.requests.index(b"C\x00")             # before the start: only what the radio is
                asked = [r for r in self.radio.requests[:start] if r[:2] == b"R\x01"]
                self.assertLess(sum(struct.unpack(">H", r[6:8])[0] for r in asked), 9000)

    def test_a_status_question_has_no_session(self):
        detect.describe(self.scan(), radios=roster.load(), open_cable=cable_radio.CableMemory)
        self.assertEqual(self.sent(b"C"), [])

    def test_an_operation_that_stops_ends_its_session(self):
        """The radio refuses a read in the middle: the end is sent, and the error says no more than that."""
        for name, operation in (("Read", self.read), ("Backup", actions.backup_connected), ("Read Keys", self.read_keys)):
            with self.subTest(name):
                self.radio.requests.clear()
                self.radio.no_read = ((self.radio.type.keys, self.radio.type.keys + 16),)
                with self.assertRaises(actions.ActionError) as e:
                    operation()
                self.radio.no_read = ()
                self.assertEqual(self.sent(b"C"), [b"C\x00", b"C\x05"])
                self.assertFalse(self.radio.programming)
                self.assertNotIn(words.OUT_OF_SERVICE, str(e.exception))

    def test_a_result_is_not_lost_with_the_end(self):
        """All is read, compared and saved, and only the end does not arrive: a success, with what to do."""
        for name, operation in (("Backup", lambda: actions.backup_connected()[0]),
                                ("Write Keys", lambda: self.write_keys(self.twelve()))):
            with self.subTest(name):
                self.radio.requests.clear()
                self.assertFalse(operation().out_of_service)
                count = len(self.radio.requests)
                if name == "Write Keys":                    # the same number of requests: all keys are sent again
                    for n in range(1, 13):
                        self.radio.set_key(n, (4, AES) if n == 3 else None)
                    self.radio.requests.clear()
                    self.write_keys(self.twelve())
                    count = len(self.radio.requests)
                    for n in range(1, 13):
                        self.radio.set_key(n, (4, AES) if n == 3 else None)
                self.radio.requests.clear()
                self.radio.fail_at = (count, "pull")
                result = operation()
                self.assertEqual(self.radio.requests[-1], b"C\x05")
                self.assertTrue(result.out_of_service and self.radio.programming)
                self.radio.pulled, self.radio.fail_at = False, None
                self.radio.power_cycle()
                self.radio.sleep(10)
                self.radio.out.clear()
        self.assertTrue(result.done)
        self.assertTrue(words.keys_outcome(result).endswith(". " + words.OUT_OF_SERVICE))

    def test_a_pulled_cable_in_a_read_says_what_to_do(self):
        for name, operation in (("Read", self.read), ("Backup", actions.backup_connected), ("Read Keys", self.read_keys)):
            self.radio.requests.clear()
            operation()
            count = len(self.radio.requests)
            start = self.radio.requests.index(b"C\x00") + 1             # the number of the request that starts it
            for at in (start + 1,) + (() if name == "Backup" else (count,)):     # the first read in it; the end itself
                with self.subTest("%s, request %d of %d" % (name, at, count)):
                    self.radio.requests.clear()
                    self.radio.fail_at = (at, "pull")
                    with self.assertRaises(actions.ActionError) as e:
                        operation()
                    self.assertTrue(str(e.exception).endswith(". " + words.OUT_OF_SERVICE), str(e.exception))
                    self.assertTrue(self.radio.programming)
                    self.radio.pulled, self.radio.fail_at = False, None
                    self.radio.power_cycle()
                    self.radio.sleep(10)
                    self.radio.out.clear()
            self.radio.requests.clear()
            self.radio.fail_at = (start, "pull")                        # with the start: it possibly arrived
            with self.assertRaises(actions.ActionError) as e:
                operation()
            self.assertIn(words.OUT_OF_SERVICE, str(e.exception))
            self.radio.pulled, self.radio.fail_at = False, None

    def test_a_write_ends_its_session(self):
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"
        report = self.write(tpl)
        self.assertEqual([c for c in self.sent(b"C") if c[1:2] in (b"\x00", b"\x05", b"\x06") and c[1:3] != b"\x06\x07"],
                         [b"C\x00", b"C\x05"] + [b"C\x00", b"C\x06\x01"] + [b"C\x00", b"C\x05"])
        self.assertFalse(self.radio.programming or report.out_of_service)      # a Read, the Write, its verification

    def test_a_write_that_the_radio_stops_ends_its_session(self):
        """The radio refuses a block: the restart is sent, the radio is in service again."""
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"
        with mock.patch.object(cablelink.CableLink, "write_block",
                               side_effect=oglink.LinkError("The radio rejected the command.")), \
                self.assertRaises(actions.ActionError) as e:
            self.write(tpl)
        self.assertEqual(self.sent(b"C")[-2:], [b"C\x00", b"C\x06\x01"])
        self.assertFalse(self.radio.programming or e.exception.report.out_of_service)
        self.assertNotIn(words.OUT_OF_SERVICE, words.stopped(str(e.exception), e.exception.report, words.WRITE))

    def test_a_pulled_cable_leaves_the_radio_out_of_service(self):
        """The restart cannot be sent. The radio waits, with no time-out, until it is turned off and on;
        the message says so. Then the Write completes."""
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"
        write_block = cablelink.CableLink.write_block

        def pull(link, address, data):
            self.radio.fail_at = (len(self.radio.requests) + 3, "pull")
            return write_block(link, address, data)
        with mock.patch.object(cablelink.CableLink, "write_block", pull), self.assertRaises(actions.ActionError) as e:
            self.write(tpl)
        report = e.exception.report
        self.assertTrue(report.writing_started and report.out_of_service)
        text = words.stopped(str(e.exception), report, words.WRITE)
        self.assertIn("The radio has only a part of the data.", text)
        self.assertIn(words.OUT_OF_SERVICE + " Perform the Write again.", text)
        self.radio.pulled, self.radio.fail_at = False, None
        self.radio.sleep(600)
        self.assertTrue(self.radio.programming)                         # still waiting
        self.radio.power_cycle()                                        # off, then on
        self.radio.sleep(10)
        self.assertFalse(self.radio.programming)
        self.assertTrue(self.write(tpl).done)

    def test_the_answer_to_the_session_start_is_lost(self):
        """C 00 arrived and its answer did not: the end is still sent. Nothing was written yet."""
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"
        need = gate._WriteLink._need

        def lost(link, n, what):
            if what == "session start":
                raise oglink.LinkError("The radio did not answer.")
            return need(link, n, what)
        with mock.patch.object(gate._WriteLink, "_need", lost), self.assertRaises(actions.ActionError):
            self.write(tpl)
        self.assertEqual(self.sent(b"C")[-2:], [b"C\x00", b"C\x05"])
        self.assertFalse(self.radio.programming)

    def test_write_keys_ends_its_session(self):
        self.write_keys(self.twelve())
        self.assertFalse(self.radio.programming)
        self.assertEqual(self.sent(b"C")[0], b"C\x00")
        self.assertEqual(self.sent(b"C\x06")[-1], b"C\x06\x01")
        self.assertEqual(self.sent(b"C")[-2:], [b"C\x00", b"C\x05"])    # the keys are read again after the restart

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
        self.only_reads()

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
        self.only_reads()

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
        if not self.radio.type.battery:                                 # the firmware refuses the question
            with self.assertRaises(actions.ActionError) as e:
                actions.debug_connected("battery", scan=self.scan)
            self.assertEqual(str(e.exception), "The radio rejected the command (battery report).")
            return
        ident, b = actions.debug_connected("battery", scan=self.scan)
        self.assertEqual(ident.radio_id, 1102)
        self.assertEqual((b.raw, b.average_mv, b.percent, b.usb_ptt_allowed), (672, 8100, 94, False))
        self.assertEqual(words.battery_values(b)[0], ("8.10 V", "94 %", "None", "No", "None", "0:01:05"))
        self.assertEqual(self.sent(b"C"), [b"C\xc0"])
        answer = self.radio.answer                                      # firmware that refuses the question, or is silent
        for said, text in ((b"-", "The radio rejected the command (battery report)."), (b"", "The radio does not answer")):
            with mock.patch.object(self.radio, "answer", lambda req: said if req == b"C\xc0" else answer(req)), \
                    self.assertRaises(actions.ActionError) as e:
                actions.debug_connected("battery", scan=self.scan)
            self.assertTrue(str(e.exception).startswith(text), str(e.exception))

    def test_the_radio_menu(self):
        """Which commands are on for a DM32: running, silent or in update mode, and with its maker's firmware."""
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
        look = lambda: {k for k in ("read", "write", "backup", "restore", "update", "recover", "install", "restore_tyt")
                        if window.commands[k].isEnabled()}
        window.show_status(detect.describe(self.scan(), radios=roster.load(), open_cable=cable_radio.CableMemory))
        way_back = {"restore_tyt"} if self.radio.type.program else set()
        self.assertEqual(look(), {"read", "write", "backup", "restore", "update"} | way_back)
        self.assertEqual(window.commands["restore_tyt"].toolTip(),
                         words.RESTORE_CABLE_TIP if way_back else "This command is not for a DB25 20W.")
        one = dict(device=self.scan().devices[0], scan=self.scan())
        for headline in (cablelink.NO_ANSWER[0], cablelink.UPDATE_MODE[0]):
            window.show_status(detect.Status(headline=headline, **one))
            self.assertEqual(look(), {"recover"})
            self.assertEqual(window.commands["restore_tyt"].toolTip(),
                             "Connect a Sentinel6 radio in normal mode, or one radio with Baofeng firmware.")
            with mock.patch.object(actions, "restore_cable_pending", lambda: [("0" * 12, {})]):
                window.update_commands()                                # a restore whose transfer stopped goes on
                self.assertEqual(look(), {"recover", "restore_tyt"})
        window.show_status(detect.Status(headline="Radio with Baofeng firmware", maker_firmware="dm32", **one))
        self.assertEqual(look(), {"install", "restore_tyt"})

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

    def write_in_the_window(self, change, record=None):
        """Read, change something in the window, click Write. Returns (window, the names asked for, the
        arguments of the Write window)."""
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui import app, template_form
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.addCleanup(template_form.POWER_VARIANT.__setitem__, 0, template_form.POWER_VARIANT[0])
        self.give_settings()
        if record:
            image = tp.apply_record(record, self.read().data["flash-first-1mb.bin"])
            self.radio.put(cp.ADDR_CUSTOM, image[cp.ADDR_CUSTOM:cp.ADDR_CUSTOM + 2 * BLOCK])
        with mock.patch.object(app.Watcher, "start"):                   # no search for radios
            window = app.Window()
        self.addCleanup(window.deleteLater)
        page, asked, seen = window.template_page, [], {}
        page.take_read(self.read())
        change(page)
        window.show_status(detect.describe(self.scan(), radios=roster.load(), open_cable=cable_radio.CableMemory))

        class Box:
            def __init__(box, *_, **how):
                seen.update(how)

            def exec(box):
                report, _ = seen["write"][0](lambda *_: None, None, None)
                seen["outcome"] = seen["write"][1](report, None)
        write = actions.write_connected
        with mock.patch.object(app, "UpdateDialog", Box), \
                mock.patch.object(page, "save_as", lambda: asked.append("a name") or False), \
                mock.patch.object(app.QtWidgets.QMessageBox, "warning", lambda *a: self.fail(a[-1])), \
                mock.patch.object(actions, "write_connected", lambda *a, **k: write(*a, **dict(k, **self.options()))):
            window.start_write()
        return window, asked, seen

    def test_cancel_before_the_write(self):
        """Cancel in the Read, and at the last moment before the Write: the session has its end, nothing is sent."""
        tpl = self.codeplug()
        tpl["channels"][0]["name"] = "CHANGED"

        def stop(*a):
            raise oglink.Canceled("Canceled.")
        for how in ({"progress": lambda done, total, text: done and stop()},
                    {"stage": lambda name: name == "write" and stop()}):
            self.radio.requests.clear()
            with self.assertRaises(oglink.Canceled) as e:
                actions.write_connected(True, tpl=tpl, **dict(self.options(), **how))
            self.only_reads()
            self.assertEqual((e.exception.report.out_of_service, self.radio.restarts), (False, 0))

    def test_each_sentinel6_firmware(self):
        for n, revision in enumerate((b"S6-1.5.0-TEST10", b"S6-1.6.0", b"S6-1.5.0")):
            self.radio.revision, self.radio.built = revision, b"" if n else b"20261227000000"
            tpl = self.codeplug()
            tpl["channels"][0]["name"] = "NAME %d" % n
            self.assertTrue(actions.write_connected(True, tpl=tpl, **self.options())[0].done)
            self.assertTrue(actions.write_keys_connected(self.twelve(), **self.options()).done)
            folder = actions.backup_connected()[0].folder
            tpl["channels"][0]["name"] = "OTHER"
            actions.write_connected(True, tpl=tpl, **self.options())
            self.assertTrue(actions.restore_connected(folder, True, **self.options()).done)

    def test_the_data_of_the_maker_is_not_a_settings_record(self):
        """After a first install: what the maker's firmware had at the place of the settings is not kept, and the
        next Write is not refused for it."""
        tpl, radios = self.codeplug(), roster.load()
        radios[self.unit].update(first_install=True)
        roster.save(radios)
        self.radio.put(tyt_og.ADDR_SETTINGS, struct.pack("<L", 0x12345678))
        tpl["radio"] = {"radio_id": 1102, "alias": "", "write": True}
        self.assertTrue(actions.write_connected(True, tpl=tpl, **self.options())[0].done)
        self.assertEqual(self.radio.get(tyt_og.ADDR_SETTINGS, 4), struct.pack("<L", 0x4781))
        tpl["channels"][0]["name"] = "SECOND"
        self.assertTrue(actions.write_connected(True, tpl=tpl, **self.options())[0].done)

    # s6_settings_default_rec() of the firmware, made with its own source
    STANDARD = ("814700000000007f00000000400300000000000000000000000000000000000000000000000000"
                "000000000000000000000000000000000000000000000000000000000000000002040504000000"
                "646400000000000500000000000a030100000000000000750a0a0a0100050300000000000000")

    def test_a_radio_with_no_settings_record_gets_the_settings(self):
        """A new radio has no record until its menu saves one: a Write with settings works all the same."""
        if self.key != "dm32":
            self.skipTest("the firmware of the DB25 does not read the settings yet")
        standard = bytes.fromhex(self.STANDARD)
        self.assertEqual(len(standard), st.SIZE)
        for mode in ("normal", "locked"):
            self.radio.put(st.ADDR, b"\xff" * st.SIZE)
            tpl = self.codeplug()
            tpl["radio"] = {"radio_id": 1102, "alias": "", "write": True}
            image = st.with_record(b"\xff" * 0x100000)
            self.assertEqual(image[st.ADDR:st.ADDR + st.SIZE], standard)
            tpl["settings"] = dict(st.settings_of(image), write=True, brightness_day=40)
            self.radio.mode = mode
            self.assertTrue(actions.write_connected(True, tpl=tpl, **self.options())[0].done, mode)
            self.assertEqual(self.radio.get(st.ADDR, 4), struct.pack("<L", 0x4781))
            self.assertEqual(actions.codeplug_of(self.read())["settings"]["brightness_day"], 40, mode)

    def test_different_firmware_and_a_different_layout(self):
        tpl, folder = self.codeplug(), actions.backup_connected()[0].folder
        tpl["channels"][0]["name"] = "CHANGED"
        good = self.radio.revision
        for revision, mark, text in ((b"9a0856e", 0x4781, model.NOT_SENTINEL6), (b"", 0x4781, model.NOT_SENTINEL6),
                                     (b"S6-1.6.0", 0x4782, model.DIFFERENT_LAYOUT[:60]), (good, 0, model.DIFFERENT_LAYOUT[:60])):
            self.radio.revision = revision
            self.radio.put(tyt_og.ADDR_SETTINGS, struct.pack("<L", mark))
            self.radio.requests.clear()
            for command in (lambda: actions.write_connected(True, tpl=tpl, **self.options()),
                            lambda: actions.write_keys_connected(self.twelve(), **self.options()),
                            lambda: actions.restore_connected(folder, True, **self.options())):
                with self.assertRaises(actions.ActionError) as e:
                    command()
                self.assertIn(text, str(e.exception))
                self.assertEqual((self.sent(b"X"), self.sent(b"C"), self.radio.restarts), ([], [], 0))

    @staticmethod
    def new_alias(page):
        page.radio_write.setChecked(True)
        page.radio_alias.setText("E")
        page.radio_edited()

    def test_a_write_of_the_radio_alias_only_saves_nothing(self):
        before = self.codeplug()
        for record in (None, ("Fleet", 12, "2026-12-20 10:00:00")):
            with self.subTest(record=record):
                window, asked, seen = self.write_in_the_window(self.new_alias, record)
                self.assertEqual(asked, [])                                     # no name, no save
                self.assertNotIn("The changes are saved first", " ".join(seen["confirm"][1]))
                self.assertTrue(dict((o[0], o[1]) for o in seen["options"])[words.WRITE_RADIO])     # the option is on
                self.assertIsNone(window.template_page.saved)
                self.assertFalse(list(self.home.rglob("*.s6template")))
                read = self.read()
                after = actions.codeplug_of(read)
                self.assertEqual(after["radio"]["alias"], "E")
                self.assertTrue(tp.same(actions.template.lists_of(after), actions.template.lists_of(before)))
                kept = actions.radio_record(read)
                self.assertEqual(kept, ("Fleet", 12, 20261220) if record else None)
                self.assertEqual(seen["about"], "Codeplug: Fleet, revision 12" if record else "Codeplug: not saved")
                entry = roster.load()[self.unit]
                self.assertEqual((entry.get("template_revision"), entry.get("template_name")),
                                 (12, "Fleet") if record else (roster.NOT_SAVED, entry.get("template_name")))
                self.radio.put(tyt_og.ADDR_RADIO_NAME, b"RadioE\xff\xff")

    def test_a_saved_codeplug_with_only_a_new_alias_gets_no_new_revision(self):
        def opened(page):
            page.saved = dict(copy.deepcopy(page.template), revision=3, saved="2026-12-20 10:00:00")
            page.take(copy.deepcopy(page.saved), "Template")
            self.new_alias(page)
        window, asked, seen = self.write_in_the_window(opened)
        self.assertEqual(asked, [])
        self.assertNotIn("saved first", " ".join(seen["confirm"][1]))
        self.assertEqual(window.template_page.saved["revision"], 3)
        self.assertEqual(self.codeplug()["radio"]["alias"], "E")

    FLEET = ("Fleet", 12, "2026-12-20 10:00:00")

    def in_the_radio(self):
        """(the record in the radio, the Codeplug column of the Fleet list)."""
        read = self.read()
        return actions.radio_record(read), words.fleet_rows(roster.load())[0][4]

    def test_a_changed_codeplug_from_a_read_is_written_and_claims_no_revision(self):
        def channel(page):
            page.template["channels"][0]["name"] = "CHANGED"
            page.refresh()

        def named(page):
            page.display_edited("My Radio")
        for change, record, about in ((channel, None, "Codeplug: not saved"), (named, ("My Radio", 0, 0), "Codeplug: not saved")):
            with self.subTest(change=change.__name__):
                window, asked, seen = self.write_in_the_window(change, self.FLEET)
                self.assertEqual((asked, seen["about"]), ([], about))
                self.assertEqual(self.in_the_radio()[0], record)
                self.assertEqual(roster.load()[self.unit]["template_revision"], roster.NOT_SAVED)
                self.assertEqual(self.in_the_radio()[1], "Not a saved revision")
                self.assertFalse(list(self.home.rglob("*.s6template")))
                self.assertIn("The codeplug is not saved.", seen["outcome"][0])
                self.assertTrue(window.template_page.changed)           # closing the window still asks

    def test_a_changed_setting_counts_only_if_it_is_sent(self):
        for send in (False, True):
            with self.subTest(send=send):
                def setting(page):
                    own = page.template["settings"]
                    own.update(leds=not own["leds"], write=send)
                    page.refresh()
                self.write_in_the_window(setting, self.FLEET)
                self.assertEqual(self.in_the_radio()[0], None if send else ("Fleet", 12, 20261220))

    def test_a_radio_with_no_gps_receiver_keeps_its_gps_settings(self):
        self.give_settings()
        at = st.ADDR + 111
        for bits, answer in ((0x80, False), (0, None), (0x40, True), (0xC0, None)):
            with self.subTest(bits=bits):
                self.radio.gps_bits = bits
                self.assertEqual(cable_radio.identify(cable_radio.CableMemory("sim")).gps, answer)
        if self.key == "dm32":
            for bits in (0x80, 0x40):               # a codeplug of a radio with GPS On, written to one with no receiver
                self.radio.gps_bits = bits
                self.radio.put(at, b"\x10")
                tpl = self.codeplug()
                tpl["settings"] = {"write": True, "gps": 2, "coordinate_format": 1}
                self.write(tpl)
                self.assertEqual((self.radio.get(at, 1), self.radio.get(st.ADDR + 83, 1)),
                                 (b"\x10" if bits == 0x80 else b"\x12", b"\x01"))
        self.assertNotIn("gps", st.for_radio({"write": True, "gps": 2, "leds": True}, "5w", False))
        self.assertEqual(st.for_radio({"write": True, "gps": 2}, "5w", None), {"write": True, "gps": 2})

    def test_a_read_codeplug_in_a_different_radio(self):
        """It is not changed: the other radio has the same codeplug, and the same record."""
        window, _, _ = self.write_in_the_window(lambda page: None, self.FLEET)
        page = window.template_page
        self.assertEqual(page.record_for(self.unit), actions.KEEP_RECORD)
        self.assertEqual(page.record_for("0123456789ab"), ("Fleet", 12, 20261220))
        page.template["channels"][0]["name"] = "CHANGED"
        page.refresh()
        self.assertEqual(page.record_for("0123456789ab"), actions.NO_RECORD)
        page.note_written(self.unit, actions.NO_RECORD)                 # after that Write, only the alias is new
        self.new_alias(page)
        self.assertEqual(page.record_for(self.unit), actions.KEEP_RECORD)

    def test_a_changed_saved_codeplug_is_saved_first(self):
        def changed(page):
            page.saved = actions.template_save_as(copy.deepcopy(page.template), "Fleet")
            page.take(copy.deepcopy(page.saved), "Template")
            page.template["channels"][0]["name"] = "CHANGED"
            page.refresh()
        window, asked, seen = self.write_in_the_window(changed)
        self.assertEqual(asked, [])
        self.assertIn("The changes are saved first, as revision 2 of Fleet.", seen["confirm"][1])
        self.assertEqual(window.template_page.saved["revision"], 2)
        record, fleet = self.in_the_radio()
        self.assertEqual((record[:2], fleet), (("Fleet", 2), "Fleet 2"))

    def test_typing_the_alias_turns_the_option_on(self):
        window, _, _ = self.write_in_the_window(lambda page: None)
        page = window.template_page
        self.assertFalse(page.radio_write.isChecked())
        self.assertTrue(page.radio_alias.isEnabled() and page.radio_id.isEnabled())
        for field, text in ((page.radio_alias, "E"), (page.radio_id, "1203")):
            page.radio_write.setChecked(False)
            field.setText(text)
            field.textEdited.emit(text)                                 # as typing does
            self.assertTrue(page.radio_write.isChecked() and page.template["radio"]["write"])
        self.assertEqual((page.template["radio"]["alias"], page.template["radio"]["radio_id"]), ("E", 1203))
        page.radio_write.setChecked(False)                              # and off again by hand
        self.assertFalse(page.template["radio"]["write"])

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
    def lose(self, command):
        """The radio does not get this command: no answer, and nothing changes in it."""
        answer = self.radio.answer
        self.radio.answer = lambda req: b"" if req.startswith(command) else answer(req)

    def last_step(self, out_of_service):
        """The last step of an install: the empty codeplug with the Radio ID."""
        self.radio.mode = "locked"
        outcome = types.SimpleNamespace(identity=types.SimpleNamespace(unit=self.unit), out_of_service=out_of_service)
        actions._give_radio_id(types.SimpleNamespace(), outcome, 1102, lambda *_: None, None, lambda seconds: None,
                               lambda *step: actions._install_codeplug(*step, **self.options()))
        return outcome.out_of_service

    def test_the_end_of_an_install_that_was_lost_before_the_last_step(self):
        self.assertFalse(self.last_step(True))                  # its restart put the radio back into service
        self.assertFalse(self.radio.programming)

    def test_the_end_of_the_last_step_of_an_install_is_lost(self):
        self.lose(b"C\x05")
        self.assertTrue(self.last_step(False))
        self.assertTrue(self.radio.programming)

    def test_the_last_step_of_an_install_stops(self):
        self.lose(b"X\x03")                                     # no block gets to the radio
        self.lose(b"C\x05")
        self.lose(b"C\x06")
        with self.assertRaises(actions.ActionError) as e:
            self.last_step(False)
        self.assertTrue(str(e.exception).startswith(actions.INSTALL_NO_CODEPLUG))
        self.assertTrue(str(e.exception).endswith(". " + words.OUT_OF_SERVICE), str(e.exception))

    def test_a_write_that_stops_at_the_radio_id_and_loses_its_end(self):
        tpl = self.codeplug()
        tpl["radio"] = {"write": True, "radio_id": 2222, "alias": "X"}          # the change was not confirmed
        with self.assertRaises(actions.ActionError) as e:
            actions.write_connected(True, tpl=copy.deepcopy(tpl), **self.options())
        self.assertFalse(e.exception.report.out_of_service)
        self.lose(b"C\x05")
        with self.assertRaises(actions.ActionError) as e:
            actions.write_connected(True, tpl=tpl, **self.options())
        self.assertTrue(words.stopped(str(e.exception), e.exception.report, words.WRITE).endswith(words.OUT_OF_SERVICE))

    def test_each_setting_and_button_is_written_and_read_back(self):
        """Every value of every setting that the DM32 uses, through Writes and Reads of the radio."""
        self.give_settings()
        most = max(len(st.allowed(f)) for f in st.FIELDS)
        image = self.read().data["flash-first-1mb.bin"]
        seen = {}
        for n in range(most):
            wanted = self.round_of(n)
            if n % 8 == 0 or n in (1, 2, 3):               # through the radio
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
        self.assertEqual({n for n in tpl["settings"] if n not in st.for_radio(tpl["settings"], "5w")},
                         {"large_text", "last_talker_time"})                    # a UV390 gets all but these two

    def test_the_option_is_off(self):
        self.give_settings()
        tpl = self.codeplug()
        tpl["settings"] = dict(self.round_of(1), write=False)
        self.assertEqual(self.write(tpl).to_write, [])

    def test_a_dm32_has_no_nmea_output(self):
        """The window does not offer it and shows "On"; the codeplug keeps its value until the user changes it."""
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui import template_form
            from s6cps.ui.template_page import TemplatePage
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        app = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.addCleanup(template_form.POWER_VARIANT.__setitem__, 0, template_form.POWER_VARIANT[0])
        self.give_settings()
        tpl = self.codeplug()
        tpl["settings"]["gps"] = st.GPS_NMEA
        from test_channel_order import Host
        host = Host()                       # the page goes with it
        page = TemplatePage(host)
        self.addCleanup(page.deleteLater)
        box = page.setting_boxes["gps"]

        def look():
            return [box.itemText(n) for n in range(box.count())], box.currentText(), page.template["settings"]["gps"]

        both = ["Not Detected", "Off", "On", "On, NMEA Output"]
        for variant, texts, text in (("dm32", both[:3], "On"), ("5w", both, both[3]), ("dm32", both[:3], "On")):
            with mock.patch.object(page, "radio_variant", lambda variant=variant: variant):
                page.template = tpl
                page.refresh()
                self.assertEqual(look(), (texts, text, st.GPS_NMEA), variant)
                self.assertEqual("NMEA" in box.toolTip(), variant == "5w")
        with mock.patch.object(page, "radio_variant", lambda: "dm32"):
            box.setCurrentIndex(1)
            self.assertEqual(look()[1:], ("Off", 1))
            box.setCurrentIndex(2)
            self.assertEqual(look()[1:], ("On", st.GPS_ON))
        app.processEvents()

    def test_a_codeplug_whose_source_is_a_text(self):
        """A made-up codeplug file for a first test: its "source" is a text. The page takes it, with no radio
        connected and after a Write."""
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui import template_form
            from s6cps.ui.template_page import TemplatePage
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        try:
            import dm32_test_codeplug
        except ImportError:
            self.skipTest("the tool that makes this file is not in the published source")
        from s6cps.core import template
        from test_channel_order import Host
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.addCleanup(template_form.POWER_VARIANT.__setitem__, 0, template_form.POWER_VARIANT[0])
        page = TemplatePage(Host())
        self.addCleanup(page.deleteLater)
        tpl = template.load(dm32_test_codeplug.make(str(self.home / "DM32-Test-1.s6template")))
        self.assertIsInstance(tpl["source"], str)
        page.take(tpl, "Template")
        self.assertEqual(page.radio_variant(), "5w")                    # no radio: a UV390
        page.show_power_names(redraw=True)
        page.written()
        self.assertEqual(template.source_of(tpl), {})
        self.assertEqual(template.source_of({"source": {"unit": "u"}}), {"unit": "u"})
        self.assertEqual((template.source_of({}), template.source_of(None)), ({}, {}))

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
        self.assertEqual(shown(), {n for n in st.NAMES if st.used(n, "5w")})     # no radio: a UV390
        link = cable_radio.CableMemory("sim")
        host.status = types.SimpleNamespace(identity=cable_radio.identify(link))    # it has no Radio Profile
        page.show_power_names()
        self.assertEqual(shown(), {n for n in st.NAMES if st.used(n, "dm32")})
        self.assertTrue(page.setting_labels["temperature_offset"].isHidden())
        gps = {"gps", "bearing", "dmr_position"}
        for variant in ("dm32", "5w"):                                  # the radio says if it has a GPS receiver
            for answer in (False, None, False, True):
                host.status = types.SimpleNamespace(identity=types.SimpleNamespace(
                    variant_firmware=variant, roster_variant=variant, gps=answer))
                page.show_power_names()
                self.assertEqual(shown(), {n for n in st.NAMES if st.used(n, variant)} - (gps if answer is False else set()))
        host.status = types.SimpleNamespace(identity=types.SimpleNamespace(variant_firmware="5w", roster_variant="5w", gps=False))
        page.show_power_names()
        host.status = types.SimpleNamespace(identity=None)              # no radio: all are shown again
        page.show_power_names()
        self.assertTrue(gps <= shown())
        window = DebugWindow(None, host.colours, start=False, usb_ptt=False)
        self.addCleanup(window.deleteLater)
        self.assertTrue(window.ptt.isHidden() and window.turn_on.isHidden() and window.turn_off.isHidden())
        self.assertFalse(window.read_battery.isHidden())


class CommandsDB25(Commands, unittest.TestCase):
    key = "db25"

    def test_the_settings_are_not_written(self):
        self.give_settings()
        tpl = self.codeplug()
        tpl["settings"] = self.round_of(1)
        self.assertEqual(self.write(tpl).to_write, [])


if __name__ == "__main__":
    unittest.main()
