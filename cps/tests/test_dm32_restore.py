# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Restore to OEM Firmware for a DM32, with a stop at each step, against made-up radios.
No serial port is opened. Made-up data only."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import hashlib
import json
import os
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import test_dm32 as t                                                                   # noqa: E402
import test_dm32_backup as b                                                            # noqa: E402
from cable_sim import CableRadio                                                        # noqa: E402
from s6cps import actions, detect                                                               # noqa: E402
from s6cps.core import (cablelink, model, oglink, package, restore, restore_cable, roster, stockbackup, stublink,   # noqa: E402
                        stubwrite, usbscan)
from s6cps.devices import cable_radio                                                   # noqa: E402

SECTOR = 4096
PROGRAM, DATA = 0x04000000, 0x140A0000
CALIBRATION = 0x23000
HARDWARE_ID = bytes(range(0x40, 0x50))
UNIT = cablelink.unit_of(HARDWARE_ID)
OWN = range(*stubwrite.OWN)


def program_chip():
    chip = bytearray(t.program_chip())
    chip[0:0xC000] = b"\x55" * 0xC000                       # the boot loader
    chip[0xC000:0xC000 + 64] = bytes(range(1, 65))
    return bytes(chip)


def data_chip():
    """What the radio had before the install: the maker's data below 0x700000, one page at the end."""
    chip = bytearray(b"\xff" * 0x1000000)
    for at in range(0, 0x40000, SECTOR):
        chip[at:at + SECTOR] = bytes((i * 5 + at // SECTOR) & 0x7F for i in range(SECTOR - 1)) + b"\x01"
    chip[CALIBRATION:CALIBRATION + SECTOR] = bytes((i * 11) & 0xFF for i in range(SECTOR - 1)) + b"\x02"
    chip[0xFFF000:0xFFF010] = bytes(16)
    return chip


class Chips(b.Radio):
    """The start program and the helper of a made-up DM32 that also takes a write, as the real one does."""

    def __init__(self, data, program, hardware_id=HARDWARE_ID, misses=0, pull_after=None, bad_writes=0, **more):
        super().__init__(**more)
        self.chips = {PROGRAM: program, DATA: data}
        self.hardware, self.misses, self.pull_after, self.bad_writes = hardware_id, misses, pull_after, bad_writes
        self.written = []

    def power_on(self):
        if self.out:
            return
        if self.misses:                         # it started its firmware: the operator turns it off and on again
            self.misses -= 1
            self.out += bytes.fromhex("00100003")
            return
        super().power_on()

    def helper(self, op, p):
        if op == 0x05 and p[10:11] == b"\x4b":
            assert len(p) == 15 and p[8:10] == b"\x00\x10"
            self.reply(5, self.hardware)
        elif op == 0x0E:
            unit, flags, pin, at, data = int.from_bytes(p[:4], "big"), p[4], p[5], int.from_bytes(p[6:10], "big"), p[10:]
            if self.config[0] == 0:
                return self.reply(0x0F)
            assert (unit, flags, pin) == (DATA, 3, 18) and at % SECTOR == 0 and len(data) in (0, SECTOR)
            if self.pull_after is not None and len(self.written) >= self.pull_after:
                raise OSError("device disconnected")
            sector = data or b"\xff" * SECTOR
            if self.bad_writes:
                self.bad_writes -= 1
                sector = b"\x00" + sector[1:]
            self.chips[DATA][at:at + SECTOR] = sector
            self.written.append(at)
            self.reply(5, zlib.crc32(sector).to_bytes(4, "big"))
        else:
            super().helper(op, p)


class Files:
    """A reader for stockbackup.take(): the 2 chips from memory."""

    def __init__(self, program, data):
        self.kept = {"program": bytes(program), "data": bytes(data)}

    def read(self, chip, report):
        return self.kept[chip]


class Bench(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        offered = ("5w", "10w", "dm32")
        maker = program_chip()[0xC000:]
        self.digest = hashlib.sha256(maker.rstrip(b"\xff")).hexdigest()
        for patch in (mock.patch.object(package, "VARIANTS", offered), mock.patch.object(roster, "VARIANTS", offered),
                      mock.patch.object(usbscan, "CABLES", True),
                      mock.patch.dict(model.RADIO_TYPE, {"dm32": "DM32 8W"}),
                      mock.patch.dict(restore_cable.MAKER_FIRMWARE, {self.digest: ("050", "dm32")}),
                      mock.patch.dict(os.environ, {"S6CPS_HOME": str(self.root / "home")})):
            patch.start()
            self.addCleanup(patch.stop)
        self.before = data_chip()
        self.folder = stockbackup.take("Test radio", "dm32", Files(program_chip(), self.before))
        stockbackup.add_unit(self.folder, UNIT, "Sentinel6 1.5.0")
        # The radio now: the same chip, with the data of Sentinel6 in its own part.
        self.now = bytearray(self.before)
        for at in (0x700000, 0x711000, 0x720000, 0x79B000, 0xF00000, 0xF10000, 0xF20000, 0xF23000):
            self.now[at:at + SECTOR] = bytes((i * 3 + at // SECTOR) & 0xFF for i in range(SECTOR))
        self.counters = bytes(self.now[0xF20000:0xF24000])
        self.program = bytearray(program_chip())        # after the maker's loader
        self.sentinel6 = self.new_radio()
        roster.add(SimpleNamespace(unit=UNIT, radio_id=1234), "dm32", "B")
        self.loader, self.stages = t.Loader(), []
        self.chips = Chips(self.now, self.program)
        self.scan = lambda: model.ScanResult(devices=[
            model.Detected(model.CABLE, "COM7", 0x0403, 0x6001, port="COM7", usb_port="1-2")])

    def new_radio(self):
        radio = CableRadio(revision=b"S6-1.5.0", built=b"20270110120000", hardware_id=HARDWARE_ID)
        radio.put(CALIBRATION - 0x700000, self.before[CALIBRATION:CALIBRATION + SECTOR])
        return radio

    def options(self, **more):
        options = dict(
            stage=lambda name, ticket: self.stages.append(name), pause=lambda s: None, scan=self.scan, wait_seconds=3,
            started=lambda: True, answers=lambda port: True,
            open_loader_link=lambda port: t.loader_link(self.loader), open_writer=lambda port: self.writer(self.chips))
        options.update(more)
        return options

    @staticmethod
    def writer(chips):
        return stubwrite.StubWriter("sim", connection=chips, clock=chips.clock, pause=chips.sleep)

    def restore(self, folder="", maker=None, **more):
        folder = self.folder if folder == "" else folder
        maker = maker or actions.restore_cable_firmware(self.folder, UNIT, "dm32")
        return actions.restore_cable_run(folder, maker, **self.options(
            open_link=lambda port: cable_radio.CableMemory(port, connection=self.sentinel6),
            backups_root=self.root / "backups", **more))

    def resume(self, maker=None, **more):
        self.stages, self.chips = [], Chips(self.now, self.program)
        return actions.restore_cable_resume(UNIT, maker, **self.options(**more))

    def fails(self, function, **more):
        with self.assertRaises(actions.ActionError) as stop:
            function(**more)
        return str(stop.exception)

    def mark(self):
        return roster.load()[UNIT].get("restoring")

    def expected(self):
        """The chip as before the install, with the two counters of Sentinel6 as they are now."""
        return bytes(self.before[:0xF20000]) + self.counters + bytes(self.before[0xF24000:])

    def check_done(self):
        self.assertEqual(bytes(self.now), self.expected())
        self.assertEqual(self.loader.image(), restore_cable.trimmed(program_chip()[0xC000:]))
        entry = roster.load()[UNIT]
        self.assertNotIn("restoring", entry)
        self.assertEqual(entry["firmware_version"], "Baofeng 050")


class WholeRestore(Bench):
    def test_from_the_backup(self):
        self.assertEqual([f for f, _ in actions.restore_cable_backups(UNIT)], [self.folder])
        ticket, written = self.restore()
        self.assertEqual(self.stages, ["backup", "check", "mode", "send", "normal", "turn_on", "write", "verify"])
        self.check_done()
        self.assertEqual(written, 6)                                    # only what is different
        self.assertEqual(ticket.tyt.version, "050")
        self.assertTrue(ticket.backup_folder.is_dir())                  # the Sentinel6 codeplug is kept on this computer

    def test_nothing_else_is_written(self):
        self.restore()
        self.assertTrue(self.chips.written)
        for at in self.chips.written:
            self.assertTrue(at in OWN and at != 0x710000, hex(at))
        self.assertNotIn(0x710000, stubwrite.own_sectors())

    def test_from_the_makers_file(self):
        """No Pre-S6 Backup: the part of Sentinel6 is empty after it, and the maker's codeplug stays."""
        file = self.root / "maker.bin"
        firmware = program_chip()[0xC000:].rstrip(b"\xff")
        file.write_bytes(b"BFUV32-V2".ljust(256, b"\0") + firmware + b"\xff" * 300)
        maker = actions.restore_cable_file(file, "dm32")
        self.assertEqual((maker.version, maker.variant), ("050", "dm32"))
        ticket, _ = self.restore(folder=None, maker=maker)
        self.check_done()
        self.assertIsNone(ticket.folder)

    def test_the_check_before_the_write_is_not_called_reading(self):
        """The radio gives only checksums there. With "Reading" it looks like one more Pre-S6 Backup."""
        for folder in (self.folder, None):                              # the backup, and a file of the maker
            self.now[0x700000] = 0x11
            self.loader, self.chips, seen = t.Loader(), Chips(self.now, self.program), []

            def progress(done, total, text):
                if self.stages[-1] in ("write", "verify"):
                    seen.append((self.stages[-1], text, done / total, self.chips.ops.count(0x07)))
            self.restore(folder=folder, progress=progress)
            self.assertEqual(list(dict.fromkeys(text for _, text, _, _ in seen)),
                             ["Checking the radio", "Writing radio", "Verifying"])
            for stage in ("write", "verify"):                           # always on, never back, never full before the end
                places = [place for s, _, place, _ in seen if s == stage]
                self.assertEqual(places, sorted(places))
                self.assertTrue(0.97 < places[-1] < 1, places[-1])
            asked = [n for _, text, _, n in seen if text != "Writing radio"]
            self.assertEqual(asked, list(range(1, self.chips.ops.count(0x07) + 1)))     # each check moves the bar

    def test_the_radio_is_found_after_it(self):
        """After the restore the operator turns the radio off and on. The cable stays connected."""
        self.restore()
        radio = CableRadio(mode="off")
        link = lambda port: cable_radio.CableMemory(port, connection=radio)
        self.addCleanup(cablelink.let_go)
        st = detect.describe(self.scan(), open_cable=link)
        self.assertEqual(st.headline, cablelink.NO_ANSWER[0])           # the helper program runs, or the radio is off
        self.assertFalse(detect.has_changed(st, open_cable=link))
        radio.mode = "maker"
        self.assertTrue(detect.has_changed(st, open_cable=link))
        self.assertEqual(detect.describe(self.scan(), open_cable=link).maker_firmware, "dm32")

    def test_what_was_there_before_comes_back(self):
        """A radio that had other firmware in the part of Sentinel6 before the install."""
        page = bytes((i * 13) & 0xFF for i in range(SECTOR))
        self.before[0x720000:0x721000] = page
        folder = stockbackup.take("Test radio", "dm32", Files(program_chip(), self.before), root=self.root / "more")
        stockbackup.add_unit(folder, UNIT)
        self.restore(folder=folder)
        self.assertEqual(bytes(self.now[0x720000:0x721000]), page)
        self.assertEqual(bytes(self.now), self.expected())

    def test_a_change_at_another_place_is_found(self):
        """The check after the write covers the whole data chip, not only the part that was written."""
        for at in (0x5000, CALIBRATION + 1, 0x6FFFFF, 0x710000, 0xF20000, 0xFFF000):
            self.now[0x700000] = 0x11                           # there is something to write
            self.loader = t.Loader()
            chips = self.chips = Chips(self.now, self.program)
            real, kept = chips.helper, self.now[at]

            def helper(op, p):
                real(op, p)
                if op == 0x0E and chips.written:
                    self.now[at] = kept ^ 1
            chips.helper = helper
            text = self.fails(self.restore)
            self.assertIn("Verification failed at address 0x%06X" % (at & ~0xFFF), text)
            self.now[at] = kept

    def test_a_missed_start_and_a_bad_write_are_repeated(self):
        self.chips = Chips(self.now, self.program, misses=2, bad_writes=1)
        self.restore()
        self.check_done()

    def test_a_radio_after_wipe_radio(self):
        self.sentinel6.mode = "locked"
        ticket, _ = self.restore()
        self.assertIsNone(ticket.backup_folder)
        self.check_done()


class Stops(Bench):
    """A stop at each step, and the way on."""

    def test_backup_and_check(self):
        """The cable is pulled at each request in turn: nothing was sent, no mark."""
        self.fails(self.restore, started=lambda: False)                 # the first 2 steps whole
        self.assertEqual(self.stages, ["backup", "check", "mode"])
        last = len(self.sentinel6.requests) - 2                         # the end of the session is not needed
        self.assertGreater(last, 10)
        for at in range(1, last):
            self.sentinel6 = self.new_radio()
            self.sentinel6.fail_at = (at, "pull")
            self.assertIn("No data was written to the radio.", self.fails(self.restore), at)
            self.assertEqual((self.loader.state, self.mark(), self.chips.written), (1, None, []), at)

    def test_cancel_in_the_mode_step(self):
        text = self.fails(self.restore, started=lambda: False, canceled=lambda: True)
        self.assertEqual(text, actions.RESTORE_CANCELED)
        self.assertEqual((self.loader.state, self.mark()), (1, None))

    def test_cancel_at_the_last_moment(self):
        def stage(name, ticket):
            if name == "send":
                raise oglink.Canceled("Canceled.")
        with self.assertRaises(oglink.Canceled):
            self.restore(stage=stage)
        self.assertEqual((self.loader.state, self.mark()), (1, None))

    def test_not_in_update_mode(self):
        whole, self.loader = self.loader, t.Loader(silent=True)
        clicks = iter([True, True])                                     # Continue two times, then nobody
        self.assertIn("was not changed", self.fails(self.restore, started=lambda: next(clicks, False)))
        self.assertEqual(self.stages.count("mode"), 3)
        self.assertIsNone(self.mark())
        self.loader = whole

    def test_continue_too_early(self):
        """The radio is in the mode at the second Continue: the two first steps are not done again."""
        whole, self.loader = self.loader, t.Loader(silent=True)
        seen = []

        def stage(name, ticket):
            self.stages.append(name)
            if name == "mode":
                seen.append(ticket.not_in_mode)
                if len(seen) == 2:
                    self.loader = whole
        self.restore(stage=stage)
        self.assertEqual((seen, self.stages.count("send"), self.stages.count("backup")), ([False, True], 2, 1))
        self.check_done()

    def test_the_transfer_stops(self):
        whole, self.loader = self.loader, t.Loader(stop_at=2)
        text = self.fails(self.restore)
        self.assertIn("Click Restore to OEM Firmware again", text)
        self.assertEqual((self.mark()["sent"], self.chips.written), (False, []))
        pending = actions.restore_cable_pending()
        self.assertEqual([unit for unit, _ in pending], [UNIT])
        self.assertFalse(actions.restore_cable_was_sent(pending[0][1]))
        self.loader = t.Loader(stop_at=0)                               # it stops again: the mark stays
        self.fails(self.resume)
        self.assertEqual(self.mark()["sent"], False)
        self.loader = whole
        self.resume()
        self.assertEqual(self.stages, ["mode", "send", "normal", "turn_on", "write", "verify"])
        self.check_done()

    def test_the_transfer_of_a_file_stops(self):
        maker = actions.restore_cable_firmware(self.folder, UNIT, "dm32")
        whole, self.loader = self.loader, t.Loader(stop_at=2)
        self.fails(self.restore, folder=None, maker=maker)
        self.loader = whole
        self.fails(self.resume)                                         # the file is needed again
        self.resume(maker=maker)
        self.check_done()

    def test_the_radio_does_not_answer_after_the_transfer(self):
        self.assertIn("Click Restore to OEM Firmware again", self.fails(self.restore, answers=lambda port: False))
        self.assertTrue(self.mark()["sent"])
        self.resume()
        self.assertEqual(self.stages, ["turn_on", "write", "verify"])              # the firmware is not sent again
        self.check_done()

    def test_the_radio_is_not_turned_on_for_the_write(self):
        self.chips = Chips(self.now, self.program, deaf=True)
        self.assertIn(stublink.NOT_STARTED, self.fails(self.restore))
        off = Chips(self.now, self.program, deaf=True)          # and Cancel in the wait
        self.assertEqual(self.fails(lambda: self.resume(open_writer=lambda port: stubwrite.StubWriter(
            "sim", connection=off, clock=off.clock, pause=off.sleep, wait=None,
            canceled=lambda: off.now > 500))), actions.RESTORE_CABLE_NOT_WRITTEN % "Baofeng")
        self.assertEqual(self.stages, ["turn_on"])
        self.stages, self.chips = [], Chips(self.now, self.program)
        self.resume()
        self.check_done()

    def test_the_cable_is_pulled_after_each_write(self):
        self.chips = Chips(self.now, self.program, pull_after=0)
        with self.assertRaises((actions.ActionError, OSError)):
            self.restore()
        for n in range(6):
            self.assertTrue(self.mark()["sent"])
            self.stages, self.chips = [], Chips(self.now, self.program, pull_after=1)
            if n < 5:
                self.assertIn("Restore to OEM Firmware again", self.fails(
                    lambda: actions.restore_cable_resume(UNIT, **self.options())), n)
            else:
                actions.restore_cable_resume(UNIT, **self.options())
        self.check_done()

    def test_a_memory_that_does_not_keep_the_data(self):
        self.chips = Chips(self.now, self.program, bad_writes=99)
        self.assertIn("does not keep the data", self.fails(self.restore))
        self.assertTrue(self.mark()["sent"])

    def test_the_makers_firmware_is_not_complete(self):
        self.program[0xC000 + 0x55000] ^= 1
        self.assertIn("does not have the complete Baofeng firmware", self.fails(self.restore))
        self.assertTrue(self.mark())

    def test_recover_ends_a_restore_that_stopped(self):
        roster.set_restoring(UNIT, self.folder.name, "050", sent=False)
        ticket = SimpleNamespace(port="COM7")
        with mock.patch.object(actions.update, "recover_ticket", lambda *a: ticket), \
                mock.patch.object(actions, "_send_on_cable", lambda *a: None), \
                mock.patch.object(actions, "_verify_on_cable", lambda *a: "good"):
            self.assertEqual(actions.recover_run(None, UNIT, pause=lambda s: None, scan=self.scan), (ticket, "good"))
        self.assertIsNone(self.mark())


class WrongRadio(Bench):
    def refused(self, text, **more):
        self.assertIn(text, self.fails(self.restore, **more))
        self.assertEqual((self.loader.state, self.mark(), self.chips.written), (1, None, []))

    def test_another_calibration(self):
        self.sentinel6.put(CALIBRATION - 0x700000 + 20, b"\x00\x01")
        self.refused(restore.NOT_THIS_RADIO)

    def test_the_backup_of_another_radio(self):
        folder = stockbackup.take("Other", "dm32", Files(program_chip(), self.before))
        stockbackup.add_unit(folder, "0123456789ab")
        self.assertEqual([f for f, _ in actions.restore_cable_backups(UNIT)], [self.folder])
        maker = actions.restore_cable_firmware(self.folder, UNIT, "dm32")
        self.refused(restore.NOT_THIS_RADIO, folder=folder, maker=maker)

    def test_a_damaged_backup(self):
        maker = actions.restore_cable_firmware(self.folder, UNIT, "dm32")
        with open(self.folder / "data-chip.bin", "r+b") as f:
            f.seek(0x100000)
            f.write(b"\0")
        self.refused(restore.DAMAGED, maker=maker)

    def test_a_backup_that_is_not_complete(self):
        """Half of a chip with a good checksum, or one chip only."""
        for part in ("half", "one"):
            folder = stockbackup.take(part, "dm32", Files(program_chip(), self.before))
            stockbackup.add_unit(folder, UNIT)
            about = stockbackup.load(folder)
            entry = next(e for e in about["files"] if e["chip"] == "data")
            if part == "half":
                data = bytes(self.before[:0x800000])
                (folder / entry["name"]).write_bytes(data)
                entry.update(size=len(data), sha256=hashlib.sha256(data).hexdigest())
            else:
                about["files"].remove(entry)
            (folder / stockbackup.DESCRIPTION).write_text(json.dumps(about))
            with self.assertRaises(actions.ActionError) as stop:
                actions.restore_cable_firmware(folder, UNIT, "dm32")
            self.assertEqual(str(stop.exception), restore.DAMAGED, part)

    def test_no_hardware_id(self):
        for value in (0x00, 0x5A, 0xFF):
            self.assertIsNone(cablelink.unit_of(bytes([value]) * 16))

    def test_a_backup_with_no_firmware(self):
        folder = stockbackup.take("Empty", "dm32", Files(t.program_chip(), self.before))     # it starts empty
        stockbackup.add_unit(folder, UNIT)
        with self.assertRaises(actions.ActionError) as stop:
            actions.restore_cable_firmware(folder, UNIT, "dm32")
        self.assertEqual(str(stop.exception), restore.DAMAGED)

    def test_no_profile(self):
        self.assertIn("no Radio Profile", self.fails(self.restore, radios={}))
        self.assertEqual(self.loader.state, 1)

    def test_another_radio_at_the_write(self):
        """The radio was exchanged after the check: its own number is asked before a byte is written."""
        self.chips = Chips(self.now, self.program, hardware_id=bytes(range(1, 17)))
        self.assertIn(restore.NOT_SAME_RADIO, self.fails(self.restore))
        self.assertEqual(self.chips.written, [])
        self.assertTrue(self.mark()["sent"])

    def test_another_calibration_at_the_write(self):
        self.now[CALIBRATION + 9] ^= 1
        self.assertIn(restore.NOT_SAME_RADIO, self.fails(self.restore))
        self.assertEqual(self.chips.written, [])

    def test_a_file_that_is_not_known(self):
        good = b"BFUV32-V2".ljust(256, b"\0") + program_chip()[0xC000:].rstrip(b"\xff")
        path = self.root / "x.bin"
        for data in (b"", b"text", good[256:], good[:-1], good[:500] + b"\x00" + good[501:], b"BFUV99-V2" + good[9:]):
            path.write_bytes(data)
            with self.assertRaises(actions.ActionError) as stop:
                actions.restore_cable_file(path, "dm32")
            self.assertIn("not a known Baofeng firmware file", str(stop.exception))


class Guard(unittest.TestCase):
    """What the write side can never touch."""

    def test_the_places(self):
        self.assertFalse(any(map(stubwrite.permitted, (
            0, 0x1000, CALIBRATION, 0x6FF000, 0x710000, 0xF20000, 0xF23000, 0xF24000, 0xFFF000, 0x700001, 0x1000000, -0x1000))))
        self.assertTrue(all(map(stubwrite.permitted, (0x700000, 0x70F000, 0x711000, 0xF00000, 0xF1F000))))

    def test_no_request_leaves_for_another_place(self):
        radio = Chips(bytearray(0), bytearray(0))
        with stubwrite.StubWriter("sim", connection=radio, clock=radio.clock, pause=radio.sleep) as writer:
            for at in (0, CALIBRATION, 0x6FF000, 0x710000, 0xF20000, 0xF24000):
                with self.assertRaises(ValueError):
                    writer.write_sector(at, b"\xff" * SECTOR)
        self.assertEqual(bytes(radio.sent), b"")


class InstallKeepsTheHardwareId(b.Install):
    """The install puts the Hardware ID in the Pre-S6 Backup: without it the restore does not find the backup."""

    def test_all_steps(self):
        ticket, _ = self.install()
        unit = cablelink.unit_of(self.new.hardware_id)
        about = stockbackup.load(ticket.backup_folder)
        self.assertEqual(about["hardware_id"], unit)
        self.assertEqual([f for f, _ in restore_cable.backups_for(unit, self.root / "backups")], [ticket.backup_folder])


for _name in [n for n in dir(b.Install) if n.startswith("test_") and n != "test_all_steps"]:
    setattr(InstallKeepsTheHardwareId, _name, None)         # the others run in test_dm32_backup


class Window(unittest.TestCase):
    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui import theme, update_dialog, words
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.dialog, self.words, self.colours = update_dialog, words, theme.DAY
        self.ident = SimpleNamespace(label="B", radio_id=1234, unit=UNIT)
        self.maker = restore.TytFile("050", "dm32", "", b"x")
        self.about = {"taken": "2026-12-26T10:00:00"}

    def box(self, way, question):
        box = self.dialog.UpdateDialog(None, None, "radio B", self.colours, restore=way,
                                       confirm=(question[0], self.words.paragraphs(question[1]), question[2]))
        self.addCleanup(box.deleteLater)
        return box

    def test_the_steps_are_those_of_a_uv390(self):
        w = self.words
        box = self.box(("run", "/made/up", self.maker), w.restore_tyt_question(self.ident, self.maker, self.about))
        self.assertEqual(box.names[1:], ("Backup", "Check", "Firmware Update mode", "Send Baofeng Firmware",
                                         "Normal mode", "Write Pre-S6 Backup", "Verify"))
        seen = [box.text.text()]
        for stage in actions.RESTORE_STAGES:
            box.on_stage(stage)
            seen.append(box.text.text())
            self.assertEqual(not box.proceed.isHidden(), stage == "mode")
        self.assertNotIn("TYT", " ".join(seen))
        self.assertIn("Baofeng firmware 050", seen[0])
        self.assertIn("Click Continue.", " ".join(seen))

    def test_the_calls(self):
        calls = []
        with mock.patch.object(self.dialog.actions, "restore_cable_run", lambda *a, **k: calls.append(a[:2])), \
                mock.patch.object(self.dialog.actions, "restore_cable_resume", lambda *a, **k: calls.append(a[:2])):
            w, no = self.words, lambda *a: False
            q = w.restore_file_question(self.ident, self.maker)
            for way in (("run", "/made/up", self.maker), ("fresh", self.maker),
                        ("resume", UNIT, False, "dm32", True, None), ("resume", UNIT, True, "dm32", False, self.maker)):
                box = self.box(way, q)
                box.sequence(no, no, no)
                self.assertNotIn("TYT", " ".join(box.names))
                if way[0] == "resume":
                    self.assertEqual(box.first, "turn_on" if way[4] else "mode")
        self.assertEqual(calls, [("/made/up", self.maker), (None, self.maker), (UNIT, None), (UNIT, self.maker)])

    def test_the_texts(self):
        w = self.words
        for sent in (True, False):
            for fresh in (True, False):
                self.assertNotIn("TYT", " ".join(w.restore_cable_resume_question(self.ident, "dm32", sent, fresh)))
        for folder in (None, "/made/up"):
            ticket = restore.Ticket(self.ident, None, folder, self.about, self.maker)
            text = " ".join(w.restore_tyt_outcome(ticket, 8))
            self.assertIn("Done. Radio B has Baofeng firmware 050", text)
            self.assertNotIn("TYT", text)
        self.assertIn("select Restore to OEM Firmware… in the Radio menu",
                      " ".join(w.install_lines_cable("Baofeng", "/made/up", 1)))
        self.assertEqual(w.restore_steps("10w"), w.RESTORE_TYT_STEPS)
        self.assertEqual(w.restore_steps("5w", True), w.FRESH_STEPS)


if __name__ == "__main__":
    unittest.main()
