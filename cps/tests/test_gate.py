# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for Phase 3: the write gate, against a made-up radio that
answers on the wire the way the firmware does. No radio, no USB."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import hashlib
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps import actions                                  # noqa: E402
from s6cps.core import backup, gate, model, oglink        # noqa: E402
from s6cps.devices import tyt_og, tyt_og_codeplug as cp   # noqa: E402
from s6cps.ui import words                                 # noqa: E402
from test_backup import REGISTERS, UNIT, made_up_image       # noqa: E402

JUNK = bytes.fromhex("67c07000a8a0aec028802aa02ce00000")
PORT = "/dev/ttyFAKE"
# The 4 KB blocks that clearing the leftovers changes in the made-up radio: the
# in-use marks of channel banks 2 to 8, one contact slot, the group list lengths.
CLEANED = [0x9B000, 0x9C000, 0x9E000, 0xA0000, 0xA2000, 0xA3000, 0xA5000, 0xAA000, 0xAD000]


def image_with_leftovers():
    im = bytearray(made_up_image())
    im[0x9B1B0:0x9B1B0 + 16] = JUNK
    im[0x9B1C0:0x9B1C0 + 128 * 56] = (JUNK * 448)[:128 * 56]
    im[0xA7620 + 508 * 24:0xA7620 + 509 * 24] = bytes.fromhex("24802880d080000013e0fa0013e0fa801480788000003f80")
    im[0xAD620:0xAD624] = bytes.fromhex("00400040")
    im[0x7524:0x7538] = bytes(range(20))                      # quick keys
    return bytes(im)


class FakeRadio:
    """The radio's memory and behaviour; FakeSerial is its USB side."""

    def __init__(self, image, registers=REGISTERS, built="20261211214013", revision="5f593b2"):
        self.flash = bytearray(image)
        self.registers = registers
        self.info = struct.pack(tyt_og.INFO_FORMAT, 3, 6, revision.encode(), built.encode(), 0xEF4018, 0)
        self.sector = -1
        self.buffer = bytearray(4096)
        self.requests = []          # every request, as (letter, number)
        self.blocks_written = []
        self.restarts = 0
        self.busy_screen = False    # the session: out of service
        self.sessions = 0
        self.gps, self.gps_before = "On", None      # the setting GPS; "NMEA": the start of a session turns it off
        self.screens = []           # what is on the radio's own screen: "CPS", "lock" (the lock message)
        self.locks_before_end = False   # True: a key is pressed with the keypad locked, in the last seconds
        self.looks = []             # the requests that empty and read the picture
        self.picture = "home"       # what the picture shows; "": empty
        self.transmits = None       # a list: the answers to "do you transmit", one after the other
        self.corrupt_block = None   # address of a block that never takes the write
        self.dies_after = None      # stop answering after this many block writes
        self.clock = None           # the time of the last set-clock command
        self.clock_requests = []    # each set-clock request, whole, and the restarts before it
        self.shows_time = False     # True: firmware that gives its time in the radio information
        self.clock_runs_wrong = 0   # seconds that the clock the radio shows is away from the time sent
        self.clock_dead = False     # True: no answer to the set-clock command
        self.locked = False         # True: a wiped radio, with random data and no codeplug
        self.accepts_codeplug = True    # a wiped radio takes the codeplug that a session wrote
        self.session = set()        # the blocks written since the last reset
        self.silent = 0             # this many requests after a reset get no answer: the radio is still starting
        self.quiet_reset = False    # True: no answer to the reset command

    def answer(self, req):
        if self.silent:
            self.silent -= 1
            return b""
        return self.answer_of(req)

    def answer_of(self, req):
        kind, n = req[0:1], req[1]
        look = (kind == b"R" and n == oglink.AREA_SCREEN) or (kind == b"C" and n == 1)
        (self.looks if look else self.requests).append((kind.decode(), n))     # the check of the end: apart
        if kind == b"R":
            address, length = struct.unpack(">LH", req[2:8])
            if n == oglink.AREA_FLASH:
                data = bytes(self.flash[address:address + length])
            elif n == oglink.AREA_RADIO_INFO:
                data = self.info
                if self.locked:     # bit 4 of the features
                    data = data[:44] + struct.pack("<H", struct.unpack_from("<H", data, 44)[0] | 0x10) + data[46:]
                if self.shows_time:
                    data = struct.pack("<L", 4) + data[4:] + struct.pack("<L", max(0, (self.clock or 0) + self.clock_runs_wrong))
            elif n == oglink.AREA_SCREEN:
                assert address + length <= oglink.SCREEN_SIZE
                data = b"\x12\x34" * (length // 2)
                if self.picture and address <= 2048 < address + length:
                    data = b"\xff\xff" + data[2:]
            elif n == oglink.AREA_SECURITY:
                assert (address, length) in ((0, 512), (2, 512))
                data = self.registers[address * 256:address * 256 + 512].ljust(512, b"\x00")
            else:
                return b"-"
            return b"R" + struct.pack(">H", len(data)) + data
        if kind == b"X":
            if self.dies_after is not None and len(self.blocks_written) >= self.dies_after:
                return b""
            if n == 1 and self.sector == -1:
                self.sector = int.from_bytes(req[2:5], "big")
                assert self.sector * 4096 != 0x10000, "the calibration block must never be sent"
                self.buffer[:] = self.flash[self.sector * 4096:(self.sector + 1) * 4096]
                return b"X\x01"
            if n == 2 and self.sector >= 0:
                address, length = struct.unpack(">LH", req[2:8])
                assert len(req) == 8 + length <= 64, "one small USB packet per request"
                for i in range(length):
                    at = address + i
                    if at // 4096 == self.sector and not 0x7524 <= at <= 0x7537:   # quick keys are dropped
                        self.buffer[at % 4096] = req[8 + i]
                    elif at // 4096 == self.sector and getattr(self, "own_quick_keys", None) is not None:
                        # a radio with no codeplug: the firmware puts its own quick keys there
                        self.buffer[at % 4096] = self.own_quick_keys[at - 0x7524]
                return b"X\x02"
            if n == 3 and self.sector >= 0:
                at = self.sector * 4096
                if at == 0x7000 and getattr(self, "own_vfos", None) is not None:
                    self.buffer[0x590:0x600] = self.own_vfos          # the firmware saves its VFO records too
                if at != self.corrupt_block:
                    self.flash[at:at + 4096] = self.buffer
                self.blocks_written.append(at)
                self.session.add(at)
                self.sector = -1
                return b"X\x03"
            self.sector = -1
            return b"-"
        if kind == b"C":
            if n == 0xC0 and self.transmits is not None:        # the battery report; bit 0: it transmits
                now = self.transmits.pop(0) if self.transmits else False
                return b"C\xc0" + struct.pack("<BHHHBBBBLH", 1, 672, 8080, 8100, 94, 5, int(now), 0, 65000, 81)
            if n == 0:
                assert not self.busy_screen, "a second start puts a second programming screen on a UV390"
                self.busy_screen = True
                self.screens.append("CPS")
                self.sessions += 1
                if self.gps == "NMEA":
                    self.gps, self.gps_before = "On", "NMEA"
            if n in (6, 7) and self.gps_before:
                self.gps, self.gps_before = self.gps_before, None
            if n == 1:
                self.picture = ""
                if self.locks_before_end:
                    self.screens.append("lock")
            if n == 5:
                assert self.busy_screen, "an end with no start takes a screen of the radio away"
                assert not self.session, "after a write the end is the restart"
                self.screens.pop()
                self.busy_screen = "CPS" in self.screens
                if not self.screens or self.screens[-1] == "lock":
                    self.picture = "drawn"          # these draw themselves; the programming screen draws nothing
            if n == 6 and req[2] == 1:
                self.restarts += 1
                self.busy_screen, self.screens, self.picture = False, [], "home"
                if getattr(self, "own_mark", False):
                    self.flash[0x2F003] = 0x01                           # B: one bit, at each start
                if self.locked and self.session and self.accepts_codeplug:
                    for at in range(0, 0x100000, 4096):     # what the session did not write becomes empty
                        if at not in self.session and at != 0x10000:
                            self.flash[at:at + 4096] = b"\xff" * 4096
                    self.locked = False
                    made = getattr(self, "settings_default", None)
                    if made and bytes(self.flash[0x604B:0x604D]) == b"\xff\xff":   # no settings: the firmware makes them
                        self.flash[0x604B:0x604B + len(made)] = made
                self.session = set()
                self.silent = getattr(self, "slow_start", 0)
                if self.quiet_reset:
                    return b""
            if n == 6 and req[2] == 7:
                self.clock_requests.append((req, self.restarts))
                if self.clock_dead:
                    return b""
                self.clock = struct.unpack("<L", req[3:7])[0]
            return b"-"
        return b"-"


class FakeSerial:
    def __init__(self, radio):
        self.radio, self.out = radio, b""

    def reset_input_buffer(self):
        self.out = b""

    def write(self, data):
        self.out = self.radio.answer(bytes(data))

    def flush(self):
        pass

    def read(self, n):
        got, self.out = self.out[:n], self.out[n:]
        return got

    def close(self):
        pass


class Bench(unittest.TestCase):
    """A radio on the bench, remembered as a UV390 5W radio, and a place for backups."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        home = mock.patch.dict(os.environ, {"S6CPS_HOME": self.tmp.name})     # nothing goes to the real folder
        home.start()
        self.addCleanup(home.stop)
        self.root = Path(self.tmp.name) / "backups"
        self.radio = FakeRadio(image_with_leftovers())
        self.radios = {UNIT: {"variant": "5w", "label": "A"}}
        self.rules = tyt_og.gate_rules()
        self.waited = []

    def tearDown(self):
        self.tmp.cleanup()

    def scan(self):
        return model.ScanResult(devices=[model.Detected(model.OUR_FIRMWARE, PORT, 0x1FC9, 0x0094, port=PORT)])

    def options(self):
        return dict(backups_root=self.root, scan=self.scan,
                    open_link=lambda port: gate._WriteLink(port, connection=FakeSerial(self.radio)),
                    wait_for_restart=lambda port: self.waited.append(port) or self.scan().devices[0])

    def run_gate(self, operation, write=True, radios=None, expect_unit=None):
        return gate.run(operation, self.rules, self.radios if radios is None else radios,
                        expect_unit=expect_unit, write=write, **self.options())

    def writes_sent(self):
        return [r for r in self.radio.requests if r[0] == "X"]


class Clean(Bench):
    def test_looking_first_writes_nothing(self):
        report = self.run_gate(cp.without_leftovers, write=False)
        self.assertEqual(report.to_write, CLEANED)
        self.assertFalse(report.done)
        self.assertEqual(self.writes_sent(), [])
        self.assertEqual(self.radio.restarts, 0)
        self.assertTrue((report.backup_folder / "flash-first-1mb.bin").exists())   # the backup is still taken

    def test_clean(self):
        before = bytes(self.radio.flash)
        report = self.run_gate(cp.without_leftovers)
        self.assertTrue(report.done)
        self.assertEqual(self.radio.blocks_written, CLEANED)
        self.assertEqual((self.radio.restarts, self.waited), (1, [PORT]))
        lst = cp.listing(bytes(self.radio.flash))
        self.assertEqual(lst.leftovers, {})
        self.assertEqual([c.name for c in lst.channels], ["ENC", "CLEAR", "Channel575"])
        self.assertEqual([c.number for c in lst.contacts], [1])
        # nothing outside the three blocks changed, and the backup is what the radio held before
        changed = gate.blocks_that_differ(before, bytes(self.radio.flash))
        self.assertEqual(changed, CLEANED)
        self.assertEqual((report.backup_folder / "flash-first-1mb.bin").read_bytes(), before)

    def test_clean_twice_changes_nothing_the_second_time(self):
        self.run_gate(cp.without_leftovers)
        self.radio.requests.clear()
        report = self.run_gate(cp.without_leftovers)
        self.assertEqual((report.to_write, report.done), ([], False))
        self.assertEqual(self.writes_sent(), [])


class Refusals(Bench):
    def refused(self, text, **kw):
        with self.assertRaises(gate.GateError) as e:
            self.run_gate(cp.without_leftovers, **kw)
        self.assertIn(text, str(e.exception))
        self.assertEqual(self.writes_sent(), [])
        self.assertEqual(self.radio.restarts, 0)
        return e.exception

    def test_a_radio_that_is_not_remembered(self):
        self.refused("has no Radio Profile", radios={})

    def test_wrong_firmware_for_the_radio(self):
        self.refused("Wrong firmware", radios={UNIT: {"variant": "10w"}})

    def test_not_the_radio_that_was_chosen(self):
        self.refused("not the radio that you selected", expect_unit="000000000000")

    def test_two_radios(self):
        self.scan = lambda: model.ScanResult(devices=[
            model.Detected(model.OUR_FIRMWARE, PORT, 0x1FC9, 0x0094, port=PORT),
            model.Detected(model.TYT_DOWNLOAD, "bus 1 port 2", 0x0483, 0xDF11)])
        self.refused("Connect one radio only")

    def test_a_change_of_the_wrong_size(self):
        with self.assertRaises(gate.GateError):
            self.run_gate(lambda before: before[:-1])
        self.assertEqual(self.writes_sent(), [])


class Safety(Bench):
    def test_calibration_and_id_database_are_left_alone(self):
        def operation(before):
            im = bytearray(before)
            im[0x10010] ^= 0xFF
            im[0x30000] ^= 0xFF
            im[0x00E0] = ord("Z")
            return bytes(im)
        report = self.run_gate(operation)
        self.assertEqual(report.written, [0x0000])
        self.assertEqual([at for at, _ in report.left_alone], [0x10000, 0x30000])
        self.assertTrue(report.done)

    def test_quick_keys_are_kept(self):
        keys = bytes(self.radio.flash[0x7524:0x7538])

        def operation(before):
            im = bytearray(before)
            im[0x7520:0x7540] = bytes(32)                      # runs over the quick keys
            return bytes(im)
        report = self.run_gate(operation)
        self.assertTrue(report.done)
        self.assertEqual(bytes(self.radio.flash[0x7524:0x7538]), keys)
        self.assertEqual(bytes(self.radio.flash[0x7520:0x7524]), bytes(4))

    def test_radio_owned_bytes(self):
        # Where the new data has nothing (0xFF) the radio keeps its bytes; where it has bytes
        # (a Restore) they are written and compared (review, 1.3.12).
        self.rules.radio_owned = ((0xAA010, 0xAA014),)
        self.radio.flash[0xAA010:0xAA014] = mine = b"\x55" * 4

        def blank_there(image):
            im = bytearray(cp.without_leftovers(image))
            im[0xAA000:0xAB000] = b"\xff" * 4096
            return bytes(im)

        def data_there(image):
            im = bytearray(cp.without_leftovers(image))
            im[0xAA010:0xAA014] = b"\x01\x02\x03\x04"
            return bytes(im)

        self.run_gate(blank_there)
        self.assertEqual(bytes(self.radio.flash[0xAA010:0xAA014]), mine)
        self.run_gate(data_there)
        self.assertEqual(bytes(self.radio.flash[0xAA010:0xAA014]), b"\x01\x02\x03\x04")

    def test_a_block_that_does_not_take_the_write_stops_everything(self):
        self.radio.corrupt_block = 0xAA000
        with self.assertRaises(gate.GateError) as e:
            self.run_gate(cp.without_leftovers)
        self.assertIn("is not the data that was sent", str(e.exception))
        self.assertNotIn("Write failed", str(e.exception))             # the window says it once (words.stopped)
        log = (Path(self.tmp.name) / "write-check.log").read_text()     # which bytes differ, and both values
        self.assertIn("block 0x0aa000:", log)
        self.assertIn("  sent blank (FF), ", log)
        self.assertIn(" bits differ", log)
        self.assertNotIn("radio ", log)                                 # no bytes of the radio in the file
        self.assertEqual(oct(os.stat(Path(self.tmp.name) / "write-check.log").st_mode & 0o777), "0o600")
        self.assertEqual(self.radio.blocks_written, CLEANED[:7] + [0xAA000, 0xAA000])   # tried twice, then stopped
        self.assertEqual(e.exception.report.written, CLEANED[:7])
        self.assertTrue(e.exception.report.backup_folder.exists())
        self.assertEqual(self.radio.restarts, 1)       # the radio leaves its programming screen

    def test_a_radio_that_stops_answering_part_way(self):
        self.radio.dies_after = 1
        with self.assertRaises(gate.GateError) as e:
            self.run_gate(cp.without_leftovers)
        self.assertIn("backup from before the write", str(e.exception))
        self.assertEqual(e.exception.report.written, [0x9B000])

    def test_a_different_radio_after_the_restart(self):
        def swap(port):
            self.radio.registers = bytes(768 - 1) + b"\x01"
            return self.scan().devices[0]
        options = self.options()
        options["wait_for_restart"] = swap
        with self.assertRaises(gate.GateError) as e:
            gate.run(cp.without_leftovers, self.rules, self.radios, write=True, **options)
        self.assertIn("different radio", str(e.exception))

    def test_the_read_only_link_still_cannot_write(self):
        for name in ("write_block", "restart", "store_key", "store_typed_key", "_write_step"):
            self.assertFalse(hasattr(oglink.OgLink, name))
        self.assertFalse(hasattr(gate, "WriteLink"))


class Session(Bench):
    """The session of a UV390: from C 00 it is out of service, until C 05 or its restart."""

    def commands(self):
        return [n for letter, n in self.radio.requests if letter == "C" and n not in (0xC0, 7)]

    def test_a_write(self):
        report = self.run_gate(cp.without_leftovers)
        self.assertTrue(report.done)
        self.assertEqual(self.commands(), [0, 6, 0, 5])         # the Write, its restart, the verification
        first = self.radio.requests.index(("C", 0))
        self.assertNotIn(("X", 1), self.radio.requests[:first])
        self.assertFalse(self.radio.busy_screen or report.out_of_service)

    def test_nothing_to_write(self):
        self.run_gate(cp.without_leftovers)
        self.radio.requests.clear()
        report = self.run_gate(cp.without_leftovers)
        self.assertEqual((report.to_write, self.commands()), ([], [0, 5]))      # no restart
        self.assertFalse(self.radio.busy_screen or report.out_of_service)

    def test_a_stop_before_the_first_block_puts_the_radio_back(self):
        def broken(image):
            return image[:-1]
        with self.assertRaises(gate.GateError) as e:
            self.run_gate(broken)
        self.assertEqual(self.commands(), [0, 5])
        self.assertFalse(self.radio.busy_screen or e.exception.report.out_of_service)

    def test_a_stop_after_the_first_block_ends_with_the_restart(self):
        self.radio.corrupt_block = CLEANED[1]
        with self.assertRaises(gate.GateError) as e:
            self.run_gate(cp.without_leftovers)
        self.assertEqual(self.commands(), [0, 6])               # never C 05: the codeplug has to be read again
        self.assertFalse(self.radio.busy_screen or e.exception.report.out_of_service)

    def test_a_radio_that_stops_answering(self):
        self.radio.dies_after = 1
        answer = self.radio.answer
        self.radio.answer = lambda req: b"" if self.radio.blocks_written else answer(req)
        with self.assertRaises(gate.GateError) as e:
            self.run_gate(cp.without_leftovers)
        self.assertTrue(e.exception.report.out_of_service)

    def test_a_command_says_that_the_radio_is_out_of_service(self):
        """The command line, when the radio stops in the middle of a Restore."""
        import contextlib
        import io
        from s6cps import __main__ as program
        answer = self.radio.answer
        self.radio.answer = lambda req: b"" if self.radio.blocks_written else answer(req)
        said = io.StringIO()
        with contextlib.redirect_stdout(said):
            code = program._change("Restore", True, lambda write, progress: actions.change_connected(
                cp.without_leftovers, write, radios=self.radios, **self.options()))
        self.assertEqual(code, 1)
        self.assertIn("Restore failed.", said.getvalue())
        self.assertIn(words.OUT_OF_SERVICE, said.getvalue())

    def test_cancel_after_a_lost_end(self):
        answer = self.radio.answer
        self.assertEqual(words.canceled(self.run_gate(cp.without_leftovers, write=False)), words.CANCELED)
        self.radio.answer = lambda req: b"" if req == b"C\x05" else answer(req)
        report = self.run_gate(cp.without_leftovers, write=False)               # the look before the question
        self.assertEqual(words.canceled(report), words.CANCELED + " " + words.OUT_OF_SERVICE)

    def test_no_session_while_the_radio_transmits(self):
        """Firmware 1.5.0 turns an FM transmitter off on its transmit screen only; C 00 takes that away."""
        before = bytes(self.radio.flash)
        self.radio.transmits = [True]                           # already before the start
        with self.assertRaises(gate.GateError) as e:
            self.run_gate(cp.without_leftovers)
        self.assertIn(oglink.TRANSMITS, str(e.exception))
        self.assertEqual(self.commands(), [])
        self.radio.transmits = [False, True]                    # PTT pressed between the question and the start
        with self.assertRaises(gate.GateError) as e:
            self.run_gate(cp.without_leftovers)
        self.assertIn(oglink.TRANSMITS, str(e.exception))
        self.assertEqual(self.commands(), [0, 5])               # back in service at once
        self.assertEqual((bytes(self.radio.flash), self.radio.busy_screen), (before, False))
        self.radio.transmits = []
        self.assertTrue(self.run_gate(cp.without_leftovers).done)

    def test_the_read_only_link(self):
        def link():
            return oglink.OgLink(PORT, connection=FakeSerial(self.radio))
        with link() as one:
            one.start_session()
            one.start_session()                                 # one start only
            self.assertTrue(self.radio.busy_screen)
        self.assertEqual((self.commands(), self.radio.busy_screen, one.session), ([0, 5], False, False))
        self.assertEqual(self.radio.looks[0], ("C", 1))
        self.assertLess(len(self.radio.looks), 50)              # one look at an empty picture, a short one after the end
        with link():
            pass                                                # no session: no end is sent
        self.assertEqual(self.commands(), [0, 5])
        with self.assertRaises(ValueError), link() as one:
            one.start_session()
            raise ValueError
        self.assertEqual((self.commands(), self.radio.busy_screen), ([0, 5, 0, 5], False))
        self.assertEqual(oglink.stopped("It stopped", one), "It stopped")
        one.session = True
        self.assertEqual(oglink.stopped("It stopped", one), "It stopped. " + oglink.OUT_OF_SERVICE)
        self.assertEqual(oglink.stopped("It stopped", None), "It stopped")

    def link(self):
        return oglink.OgLink(PORT, connection=FakeSerial(self.radio))

    def test_the_lock_message_on_top_of_the_programming_screen(self):
        """The end takes the lock message away: the radio would stay out of service, with a success in the CPS."""
        self.radio.locks_before_end = True
        with self.link() as one:
            one.start_session()
            one.end_session()
        self.assertEqual((self.commands(), self.radio.screens, one.session), ([0, 5, 5], [], False))
        self.assertTrue(self.run_gate(cp.without_leftovers).done)
        self.assertEqual((self.radio.screens, self.radio.busy_screen), ([], False))

    def test_a_session_that_an_earlier_one_left_open(self):
        for left in (["CPS"], ["CPS", "CPS"]):          # the cable was pulled, or the CPS was stopped
            with self.subTest(left=left):
                self.radio.screens, self.radio.busy_screen = list(left), False
                with self.link() as one:
                    one.start_session()
                    one.end_session()
                self.assertEqual((self.radio.screens, one.session), ([], False))

    def test_an_end_that_never_works_is_an_error(self):
        self.radio.screens = ["CPS"] * 9
        with self.assertRaises(oglink.LinkError) as e, self.link() as one:
            one.start_session()
            one.end_session()
        self.assertEqual((self.commands(), one.session), ([0, 5, 5, 5, 5], True))
        self.assertEqual(oglink.stopped(e.exception, one), oglink.OUT_OF_SERVICE)

    def test_no_second_end_while_the_radio_transmits_or_does_not_show_its_picture(self):
        self.radio.locks_before_end = True
        self.radio.transmits = [False, False, True]
        with self.link() as one:
            one.start_session()
        self.assertEqual(self.commands(), [0, 5])
        self.radio.screens, self.radio.busy_screen, self.radio.transmits = [], False, None
        answer = self.radio.answer
        self.radio.answer = lambda req: b"-" if req[:2] == b"R\x06" else answer(req)
        with self.link() as one:
            one.start_session()
        self.assertEqual((self.commands(), one.session), ([0, 5, 0, 5], False))

    def test_the_gps_output_comes_back(self):
        """GPS "On, NMEA Output": the start turns it off in the radio, which saves that when it is turned off."""
        self.radio.gps = "NMEA"
        with self.link() as one:
            one.start_session()
            self.assertEqual(self.radio.gps, "On")
        self.assertEqual((self.radio.gps, self.radio.requests[-2:]), ("NMEA", [("C", 5), ("C", 7)]))
        self.assertTrue(self.run_gate(cp.without_leftovers).done)
        self.assertEqual(self.radio.gps, "NMEA")
        self.radio.gps = "On"
        with self.link() as one:
            one.start_session()
        self.assertEqual(self.radio.gps, "On")

    def test_an_end_with_no_answer_is_sent_one_time(self):
        answer = self.radio.answer
        self.radio.answer = lambda req: (answer(req), b"")[1] if req == b"C\x05" else answer(req)
        with self.assertRaises(oglink.LinkError), self.link() as one:
            one.start_session()
            one.end_session()
        self.assertEqual((self.commands(), one.session), ([0, 5], True))
        report = self.run_gate(cp.without_leftovers)        # verified: a success, and the text says what to do
        self.assertTrue(report.done and report.out_of_service)
        self.assertIn(words.OUT_OF_SERVICE, words.after_lines(report))

    def test_firmware_with_no_battery_report(self):
        from s6cps.core import usbptt
        for error in (usbptt.Refused, usbptt.NeedsNewFirmware):         # locked after Wipe Radio; older than 1.3.43
            with mock.patch.object(usbptt, "battery", side_effect=error("")), self.link() as one:
                one.start_session()
                self.assertTrue(one.session)

    def test_a_lost_answer_after_the_end_is_no_error(self):
        answer = self.radio.answer
        self.radio.answer = lambda req: b"" if req == b"C\x07" else answer(req)
        with self.link() as one:
            one.start_session()
            one.end_session()
        self.assertFalse(one.session or self.radio.busy_screen)

    def test_the_text_of_a_write_that_left_the_radio_out_of_service(self):
        for started in (False, True):
            report = gate.Report(writing_started=started, out_of_service=True)
            self.assertIn(words.OUT_OF_SERVICE, words.stopped("It stopped.", report, words.WRITE))
            self.assertIn(words.OUT_OF_SERVICE, words.after_lines(report))
            report.out_of_service = False
            self.assertNotIn(words.OUT_OF_SERVICE, words.stopped("It stopped.", report, words.WRITE))


class Restore(Bench):
    def test_restore_puts_the_backup_back(self):
        original = bytes(self.radio.flash)
        first = self.run_gate(cp.without_leftovers)
        self.assertNotEqual(bytes(self.radio.flash), original)
        self.radio.blocks_written.clear()

        saved = backup.load(first.backup_folder)
        image = saved.data["flash-first-1mb.bin"]
        report = self.run_gate(lambda before: image, expect_unit=saved.manifest["radio"]["unit"])
        self.assertTrue(report.done)
        self.assertEqual(self.radio.blocks_written, CLEANED)
        self.assertEqual(bytes(self.radio.flash), original)

    def test_a_backup_of_another_radio_is_refused(self):
        first = self.run_gate(cp.without_leftovers, write=False)
        other = bytes(767) + b"\x02"
        self.radio.registers = other
        self.radios[hashlib.sha256(other).hexdigest()[:12]] = {"variant": "5w", "label": "B"}
        with self.assertRaises(actions.ActionError) as e:
            actions.restore_connected(first.backup_folder, write=True, radios=self.radios, **self.options())
        self.assertIn("not the radio that you selected", str(e.exception))
        self.assertEqual(self.writes_sent(), [])


class Clock(Bench):
    """Set Clock at Write: the time goes to the radio last, after the write is verified."""
    NOW = 1797256800            # a time after this version was made

    def setUp(self):
        super().setUp()
        self.paused = []

    def run_with_clock(self, clock="now", write=True):
        return gate.run(cp.without_leftovers, self.rules, self.radios, write=write, pause=self.paused.append,
                        clock=(lambda: self.NOW) if clock == "now" else clock, **self.options())

    def test_without_the_option_no_time_is_sent(self):
        report = self.run_gate(cp.without_leftovers)
        self.assertTrue(report.done)
        self.assertEqual((report.clock, self.radio.clock_requests), (None, []))

    def test_the_time_is_sent_after_the_reset_and_the_verification(self):
        report = self.run_with_clock()
        self.assertTrue(report.done)
        self.assertEqual(report.clock, gate.CLOCK_SENT)        # this firmware does not show its time
        # one command: C, 6, 7 and the time in 4 bytes, low byte first; the radio had restarted before it
        self.assertEqual(self.radio.clock_requests, [(b"C\x06\x07" + struct.pack("<L", self.NOW), 1)])
        self.assertEqual(self.radio.clock, self.NOW)
        self.assertEqual(self.paused, [1.0])                   # a pause before the operator disconnects
        # after it, the radio is only asked for its time, and the session ends
        self.assertEqual(self.radio.requests[-4:], [("C", 6), ("R", oglink.AREA_RADIO_INFO), ("C", 5), ("C", 7)])
        self.assertEqual(self.radio.blocks_written, CLEANED)   # the command writes no block

    def test_firmware_that_shows_its_time_confirms_the_clock(self):
        self.radio.shows_time = True
        self.assertEqual(self.run_with_clock().clock, gate.CLOCK_SET)
        self.assertEqual(self.radio.requests[-3:], [("R", oglink.AREA_RADIO_INFO), ("C", 5), ("C", 7)])   # the time was read back

    def test_a_few_seconds_of_difference_are_accepted(self):
        self.radio.shows_time = True
        self.radio.clock_runs_wrong = gate.CLOCK_TOLERANCE
        self.assertEqual(self.run_with_clock().clock, gate.CLOCK_SET)

    def test_a_radio_that_shows_a_different_time(self):
        self.radio.shows_time = True
        self.radio.clock_runs_wrong = -3600
        report = self.run_with_clock()
        self.assertEqual((report.clock, report.done), (gate.CLOCK_DIFFERENT, True))

    def test_a_radio_that_does_not_answer_keeps_the_write_successful(self):
        self.radio.clock_dead = True
        report = self.run_with_clock()
        self.assertEqual((report.clock, report.done), (gate.CLOCK_NO_ANSWER, True))
        self.assertEqual(self.radio.clock, None)

    def test_a_wrong_date_on_this_computer_is_not_sent(self):
        report = self.run_with_clock(clock=lambda: None)
        self.assertEqual((report.clock, report.done), (gate.CLOCK_COMPUTER, True))
        self.assertEqual((self.radio.clock_requests, self.paused), ([], []))

    def test_looking_only_sends_no_time(self):
        looked = self.run_with_clock(write=False)
        self.assertEqual((looked.clock, self.radio.clock_requests), (None, []))

    def test_a_write_to_a_radio_that_has_the_data_already_still_sends_the_time(self):
        from s6cps.ui import words
        self.run_with_clock()
        self.radio.clock_requests.clear()
        blocks, restarts = len(self.writes_sent()), self.radio.restarts
        again = self.run_with_clock()
        self.assertEqual((again.to_write, again.done, again.clock), ([], False, gate.CLOCK_SENT))
        self.assertEqual(len(self.radio.clock_requests), 1)
        # no block was sent the second time, and the radio was not reset
        self.assertEqual((len(self.writes_sent()), self.radio.restarts), (blocks, restarts))
        self.assertEqual(words.nothing_to_do(words.WRITE, again),
                         "The radio and the codeplug are identical. No data was written to the radio. "
                         "This computer's time was sent to the radio.")
        self.assertEqual(words.nothing_to_do(words.WRITE),
                         "The radio and the codeplug are identical. No data was written to the radio.")

    def test_a_write_that_fails_sends_no_time(self):
        self.radio.corrupt_block = 0xAA000
        with self.assertRaises(gate.GateError):
            self.run_with_clock()
        self.assertEqual(self.radio.clock_requests, [])

    def test_restore_with_the_option(self):
        first = self.run_gate(cp.without_leftovers)
        report = actions.restore_connected(first.backup_folder, write=True, radios=self.radios, set_clock=True,
                                           pause=self.paused.append, **self.options())
        self.assertTrue(report.done)
        self.assertEqual(report.clock, gate.CLOCK_SENT)
        self.assertLessEqual(abs(actions.clock_now() - self.radio.clock), 5)   # the time of this computer
        self.radio.clock_requests.clear()
        self.run_gate(cp.without_leftovers)
        actions.restore_connected(first.backup_folder, write=True, radios=self.radios, **self.options())
        self.assertEqual(self.radio.clock_requests, [])         # without the option: nothing

    def test_the_time_of_this_computer(self):
        import calendar
        from s6cps import MADE
        made = calendar.timegm(MADE + (0, 0, 0))
        self.assertEqual(actions.clock_now(lambda: made + 0.9), made)       # UTC seconds, whole
        self.assertIsNone(actions.clock_now(lambda: made - 1))              # a date before this version: wrong
        self.assertIsNone(actions.clock_now(lambda: 0))

    def test_the_lines_that_are_shown(self):
        from s6cps.ui import words
        report = gate.Report()
        self.assertIsNone(words.clock_line(report))
        said = "Restore successful and verified. The radio has the same data as the backup of today."
        self.assertEqual(words.outcome(words.RESTORE, "today", report=report), said)
        for clock, line in ((gate.CLOCK_SET, "The radio's clock was set to this computer's time."),
                            (gate.CLOCK_SENT, "This computer's time was sent to the radio."),
                            (gate.CLOCK_DIFFERENT, "The radio's clock was not set. The radio shows a different time."),
                            (gate.CLOCK_NO_ANSWER, "The radio's clock was not set. The radio did not answer."),
                            (gate.CLOCK_COMPUTER,
                             "The radio's clock was not set. This computer's clock shows a wrong date.")):
            report.clock = clock
            self.assertEqual(words.clock_line(report), line)
            self.assertEqual(words.outcome(words.RESTORE, "today", report=report), said + " " + line)
        self.assertEqual((words.SET_CLOCK, words.SET_CLOCK_TIP),
                         ("Set Clock at Write",
                          "Sets the radio's clock from this computer's clock each time you write to the radio."))

    def test_the_setting_stays_between_two_runs(self):
        from s6cps.core import settings
        path = Path(self.tmp.name) / "settings.json"
        self.assertTrue(settings.get(settings.SET_CLOCK, path))             # no file: on
        self.assertTrue(settings.put(settings.SET_CLOCK, False, path))
        self.assertFalse(settings.get(settings.SET_CLOCK, path))
        self.assertEqual(path.read_text(), '{\n "set_clock_at_write": false\n}\n')   # this value only
        for damaged in ("not a file of settings", '{"set_clock_at_write": "no"}', "[1, 2]"):
            path.write_text(damaged)
            self.assertTrue(settings.get(settings.SET_CLOCK, path))         # the default
        with self.assertRaises(ValueError):
            settings.put("another", True, path)


class WindowWords(Bench):
    """What the window says about a change, without opening a window."""

    def test_question_before_putting_a_backup_back(self):
        from s6cps.ui import words
        report = self.run_gate(cp.without_leftovers, write=False)
        taken = words.when({"taken": "2026-12-12T09:25:06"})
        self.assertEqual(taken, "12 December 2026, 09:25:06")
        headline, explanation, button = words.question(words.RESTORE, report, taken)
        self.assertIn("The Restore writes 9 parts of the memory of the radio.", explanation)
        self.assertIn("CAUTION: Do not disconnect the programming cable. Do not turn off the radio.", explanation)
        self.assertEqual(headline, "Restore radio 1102 (A) from the backup of 12 December 2026, 09:25:06?")
        self.assertEqual(button, "Restore")

    def test_what_is_said_when_a_change_stops(self):
        from s6cps.ui import words
        self.assertEqual(words.stopped("Why.", None),
                         "Unable to restore the radio. Why. No data was written to the radio.")
        self.assertEqual(words.outcome(words.RESTORE, "12 December 2026, 09:25:06"),
                         "Restore successful and verified. The radio has the same data as the backup of "
                         "12 December 2026, 09:25:06.")
        self.radio.corrupt_block = 0xAA000
        with self.assertRaises(gate.GateError) as e:
            self.run_gate(cp.without_leftovers)
        text = words.stopped(str(e.exception), e.exception.report)
        self.assertTrue(text.startswith("Restore failed. The radio has only a part of the data."))
        self.assertIn(str(e.exception.report.backup_folder), text)

    # Texts that are used word for word.
    APPROVED = ("This radio's factory data can't be read, so its Radio ID can't be changed. ",
                "Selects the cable that the program uses for a DM32 or a DB25.",
                "During this procedure you will be prompted to turn the radio on and off.")     # the operator's own words

    def test_wording_follows_the_guide(self):
        """Terms that the operator must not see, anywhere in the program."""
        import re
        root = Path(gate.__file__).resolve().parent.parent
        banned = ("roster", "mismatch", "fingerprint", "leftover", "put back", "put it back", "download",
                  "upload", "restart", "reboot", "colour", "recognised", "don't", "can't", "won't",
                  "please", "nothing was", "could not", "switch it", "switched on", "usb cable",
                  "on record", "not settled", "remember this radio", "check again", "saved as",
                  "timeslot", "repeater slot", "receive group", "transmit key", "will be", "has been", "twice")
        found = []
        for path in sorted(root.rglob("*.py")):
            source = path.read_text(encoding="utf-8")
            source = re.sub(r'"""[\s\S]*?"""', "", source)                 # not the notes for programmers
            for number, line in enumerate(source.splitlines(), 1):
                line = line.split("  #")[0]
                for text in re.findall(r'"((?:[^"\\]|\\.)*)"', line):
                    if " " not in text.strip():                             # a name inside the code, not a sentence
                        continue
                    if text in self.APPROVED:                                  
                        continue
                    for word in banned:
                        if word in text.lower():
                            found.append("%s:%d: %r in %r" % (path.name, number, word, text))
                    # The program is not named as the one that acts ("The codeplug was read", not
                    # "The program read the codeplug").
                    if re.search(r"\b(the|this) program\b", text.lower()):
                        found.append("%s:%d: names the program in %r" % (path.name, number, text))
        self.assertEqual(found, [])

    def test_buttons(self):
        from s6cps.ui import words
        window = (Path(words.__file__).parent / "app.py").read_text(encoding="utf-8")
        for command in ("Open Codeplug…", "Save Codeplug", "Save Codeplug As…", "Discard Changes", "Exit", "Read", "Backup", "Write", "Restore From S6 Backup…",
                        "Update Firmware…", "Recover…", "Save Radio Profile…", "Refresh", "Add", "Edit…",
                        "Delete", "Night Colors"):
            self.assertIn('self.command("%s"' % command, window)
        for menu in ("File", "Radio", "Codeplug"):
            self.assertIn('("%s", (' % menu, window)


if __name__ == "__main__":
    unittest.main()
