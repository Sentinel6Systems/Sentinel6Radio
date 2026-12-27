# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for Restore to OEM Firmware: the TYT file, the checks, the
write of the Pre-S6 Backup and the whole sequence. No radio, no USB. The
chips are small made-up ones; the real chip has 16 MB."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import hashlib
import random
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps import actions                                   # noqa: E402
from s6cps.core import fwlink, model, oem, oglink, restore, roster  # noqa: E402
from s6cps.ui import words                                  # noqa: E402
from test_backup import UNIT                                # noqa: E402
from test_gate import FakeRadio                             # noqa: E402
from test_update import (FIRMWARE, NO_WAIT, PORT, SOCKET, Bench, FakeUpdateLink,   # noqa: E402
                         OemRadio)

SIZE = 4 * restore.SECTOR           # 256 KB


def tyt_container(application, fonts=b"F" * 3000):
    """A made-up file in the form of a TYT firmware file (not a real one)."""
    header = bytearray(b"\xff" * restore.HEADER)
    header[:len(restore.MAGIC)] = restore.MAGIC
    struct.pack_into("<L", header, restore.COUNT_AT, 2)
    struct.pack_into("<LL", header, restore.TABLE_AT, 0x00060000, len(fonts))
    struct.pack_into("<LL", header, restore.TABLE_AT + 8, fwlink.BASE, len(application))
    return bytes(header) + fonts + application + b"\xff" * 240 + restore.END_MARK


class ChipRadio(OemRadio):
    """A radio with TYT firmware whose chip can be erased and written, as a USB device."""

    def __init__(self, chip, unit_block=bytes(range(16))):
        super().__init__(chip)
        self.ANSWERS = {**OemRadio.ANSWERS, b"\xa2\x07": unit_block}
        self.erased = []
        self.written = []

    def ctrl_transfer(self, kind, request, value, interface, payload):
        if request == fwlink.DNLOAD and value >= 2:
            at = (value - 2) * 1024
            assert at // restore.SECTOR * restore.SECTOR in self.erased, "erase before write"
            self.chip[at:at + 1024] = bytes(a & b for a, b in zip(self.chip[at:at + 1024], payload))
            self.written.append(at)
            return None
        if request == fwlink.DNLOAD and bytes(payload)[:1] == b"\x41":
            at = struct.unpack("<L", bytes(payload)[1:])[0]
            self.chip[at:at + restore.SECTOR] = b"\xff" * restore.SECTOR
            self.erased.append(at)
        return super().ctrl_transfer(kind, request, value, interface, payload)


class TytFile(unittest.TestCase):

    def test_the_application_part(self):
        data = tyt_container(FIRMWARE)
        known = {hashlib.sha256(data).hexdigest(): ("S119.038", "5w")}
        tyt = restore.tyt_file(data, "5w", known)
        self.assertEqual((tyt.version, tyt.variant), ("S119.038", "5w"))
        self.assertEqual(tyt.application, FIRMWARE)            # region 2 as stored
        self.assertEqual(tyt.fonts, b"F" * 3000)                # region 1 as stored, for Factory Defaults

    def test_the_fonts_go_first_as_tyt_sends_them(self):
        steps = fwlink.plan(FIRMWARE, b"F" * 0x5D400, started=True)
        self.assertEqual(steps[0][2], b"\x91\x31")                       # 91 01 came with identify()
        erases = [where for kind, where, _ in steps if kind == "erase"]
        self.assertEqual(erases[:10], [0x060000 + n * 0x10000 for n in range(10)])
        self.assertEqual(erases[10:], [a for a, _ in fwlink.AREAS])
        font_pieces = [where[1] for kind, where, _ in steps if kind == "data" and where[1] < fwlink.BASE]
        self.assertEqual((font_pieces[0], font_pieces[-1], len(font_pieces)), (0x060000, 0x0BD000, 373))
        self.assertEqual(fwlink.plan(FIRMWARE)[0][2], b"\x91\x01")              # without fonts: as before
        self.assertFalse([w for k, w, _ in fwlink.plan(FIRMWARE) if k == "erase" and w < fwlink.BASE])
        with self.assertRaises(ValueError):
            fwlink.plan(FIRMWARE, b"F" * 0xA0001)                               # more than 0x060000-0x0FFFFF

    def test_the_loader_gives_the_unit_block(self):
        from test_update import Loader
        loader = Loader()
        self.assertEqual(fwlink.identify(FakeUpdateLink(loader), **NO_WAIT), bytes(range(16)).hex())
        self.assertEqual(loader.asked, [q for q, _ in fwlink.QUESTIONS])
        self.assertEqual(loader.commands, [b"\x91\x01"])
        self.assertEqual(loader.erased, [])

    def test_an_unknown_file(self):
        with self.assertRaises(restore.RestoreError) as e:
            restore.tyt_file(tyt_container(FIRMWARE), "10w")
        self.assertEqual(str(e.exception), "This file is not a known TYT firmware file. "
                                           "Select a TYT firmware file for the UV390 10W.")

    def test_the_known_files(self):
        self.assertEqual(sorted(restore.TYT_FILES.values()),
                         [("S119.038", "5w"), ("S219.043", "10w"), ("S219.074", "10w"), ("S219.074", "5w")])
        self.assertEqual(restore.RADIO_TYPE, words.RADIO_TYPE)

    def test_a_file_that_is_not_complete(self):
        data = tyt_container(FIRMWARE)[:-5000]
        with self.assertRaises(restore.RestoreError):
            restore.application(data)
        with self.assertRaises(restore.RestoreError):
            restore.application(b"OutSecurityBin")


class RestoreBench(Bench):
    """A made-up radio A with a Pre-S6 Backup, and the fakes for a restore."""

    def setUp(self):
        super().setUp()
        rnd = random.Random(7)
        self.stock = bytearray(rnd.randbytes(SIZE))
        self.stock[restore.SECTOR * 2:restore.SECTOR * 3] = b"\xff" * restore.SECTOR     # a blank sector
        self.stock = bytes(self.stock)
        self.registers = self.rules.factory_data(self.open_link(PORT))
        self.folder = oem.take("A", SOCKET, root=oem.folder(), open_link=lambda port: oem.OemLink(device=OemRadio(self.stock)),
                               size=SIZE, **NO_WAIT)
        oem.add_factory_data(self.folder, self.registers, UNIT, variant="5w")
        roster.save({UNIT: {"variant": "5w", "label": "A", "radio_id": 1102, "keys": {"1": "abc"}}})
        self.radios = roster.load()
        later = bytearray(self.stock)                 # what Sentinel6 left on the chip
        later[0x100:0x200] = b"S6" * 128
        later[restore.SECTOR * 3 + 5] ^= 0xFF
        self.chip_radio = ChipRadio(bytes(later))
        self.tyt = restore.TytFile("S119.038", "5w", "x", FIRMWARE)

    def oem_link(self):
        return oem.OemLink(device=self.chip_radio)

    def scan_for(self, stages):
        def scan():
            stage = stages[-1] if stages else "backup"
            if stage in ("backup", "check"):
                return self.normal()
            if stage in ("mode", "send"):
                return self.update_mode()
            return model.ScanResult(devices=[model.Detected(model.TYT_OEM, "bus 1 port 2", 0x0483, 0xDF11,
                                                            usb_port=SOCKET)])
        return scan

    def run_restore(self, stages):
        return actions.restore_tyt_run(
            self.folder, self.tyt, lambda name, ticket: stages.append(name), scan=self.scan_for(stages),
            radios=self.radios, rules=self.rules, open_link=self.open_link, backups_root=self.root,
            open_update_link=lambda port: FakeUpdateLink(self.loader), open_oem=lambda port: self.oem_link(),
            **NO_WAIT)


class Restore(RestoreBench):
    """Restore to OEM Firmware on a made-up radio."""

    def test_cancel_before_the_firmware_leaves_no_mark(self):
        """At each stage before the TYT firmware: the radio is not marked "restore not done"."""
        for at in ("check", "mode", "send"):
            stages = []

            def stage(name, ticket):
                stages.append(name)
                if name == at:
                    raise oglink.Canceled("Canceled.")
            with self.assertRaises(oglink.Canceled):
                actions.restore_tyt_run(
                    self.folder, self.tyt, stage, scan=self.scan_for(stages), radios=self.radios, rules=self.rules,
                    open_link=self.open_link, backups_root=self.root,
                    open_update_link=lambda port: FakeUpdateLink(self.loader), open_oem=lambda port: self.oem_link(),
                    **NO_WAIT)
            self.assertEqual((roster.restoring(roster.load()), self.loader.erased), ([], []), at)

    def test_a_radio_with_newer_firmware(self):
        """Restore to OEM Firmware needs no known memory layout: the memory is erased."""
        self.radio.info = FakeRadio(b"", built="20270101000000", revision="S6-1.6.0").info
        self.radio.flash[0x604B:0x604F] = b"\x82\x47\0\0"
        stages = []
        self.run_restore(stages)
        self.assertEqual(stages[-1], "verify")

    def test_the_backup_is_found(self):
        found = restore.backups_for(UNIT)
        self.assertEqual([f for f, _ in found], [self.folder])
        self.assertEqual(restore.backups_for("another"), [])

    def test_the_checks(self):
        about, chip = restore.check_backup(self.folder, self.registers, "5w", self.tyt, "A")
        self.assertEqual(chip, self.stock)
        with self.assertRaises(restore.RestoreError) as e:
            restore.check_backup(self.folder, bytes(768), "5w", self.tyt, "A")       # another radio
        self.assertEqual(str(e.exception), "This Pre-S6 Backup is not from this radio. No data was sent to the radio.")
        with self.assertRaises(restore.RestoreError) as e:
            restore.check_backup(self.folder, self.registers, "5w", restore.TytFile("S219.043", "10w", "x", b""), "A")
        self.assertEqual(str(e.exception), "This TYT firmware file is for the UV390 10W. Radio A is a UV390 5W. "
                                           "Select a file for the UV390 5W.")
        chip_file = self.folder / oem.CHIP_FILE
        chip_file.chmod(0o600)
        chip_file.write_bytes(self.stock[:-1] + b"\x00")
        with self.assertRaises(restore.RestoreError) as e:
            restore.check_backup(self.folder, self.registers, "5w", self.tyt, "A")
        self.assertEqual(str(e.exception), "The Pre-S6 Backup is damaged. No data was sent to the radio.")

    def test_only_the_sectors_that_differ_are_written(self):
        about = oem.load(self.folder)
        outcome = restore.write_back(self.oem_link(), self.stock, about, **NO_WAIT)
        self.assertEqual(outcome.written, [0, restore.SECTOR * 3])
        self.assertTrue(outcome.unit_checked)
        self.assertEqual(bytes(self.chip_radio.chip), self.stock)
        self.assertEqual(self.chip_radio.erased, [0, restore.SECTOR * 3])
        self.assertEqual(self.chip_radio.commands[-1], b"\x91\x05")              # the session is ended

    def test_nothing_is_written_to_another_radio(self):
        self.chip_radio = ChipRadio(bytes(self.chip_radio.chip), unit_block=b"\x01" * 16)
        with self.assertRaises(restore.RestoreError) as e:
            restore.write_back(self.oem_link(), self.stock, oem.load(self.folder), **NO_WAIT)
        self.assertIn("not from this radio", str(e.exception))
        self.assertEqual(self.chip_radio.erased, [])

    def test_a_backup_with_no_unit_block(self):
        about = dict(oem.load(self.folder), identify={})
        with self.assertRaises(restore.RestoreError) as e:
            restore.write_back(self.oem_link(), self.stock, about, **NO_WAIT)
        self.assertEqual(str(e.exception), restore.UNIT_UNKNOWN)
        self.assertEqual(self.chip_radio.erased, [])

    def test_reads_that_differ(self):
        self.chip_radio.changes_at = 10
        with self.assertRaises(restore.RestoreError) as e:
            restore.write_back(self.oem_link(), self.stock, oem.load(self.folder), **NO_WAIT)
        self.assertEqual(str(e.exception), restore.READS_DIFFER)
        self.assertEqual(self.chip_radio.erased, [])

    def test_the_whole_restore(self):
        stages = []
        ticket, outcome = self.run_restore(stages)
        self.assertEqual(stages, list(actions.RESTORE_STAGES))
        self.assertEqual([n for letter, n in self.radio.requests if letter == "C" and n < 7], [0, 5])    # one session
        self.assertEqual(self.loader.firmware(len(FIRMWARE)), FIRMWARE)                 # the TYT firmware
        self.assertEqual(bytes(self.chip_radio.chip), self.stock)                        # the Pre-S6 Backup
        self.assertIsNotNone(ticket.backup_folder)                                       # the backup before
        entry = roster.load()[UNIT]
        self.assertEqual(entry["firmware_version"], "TYT S119.038")
        self.assertNotIn("restoring", entry)
        self.assertNotIn("keys", entry)                                                  # no Sentinel6 keys now
        date = words.long_date(oem.load(self.folder)["taken"])
        self.assertEqual(words.restore_tyt_outcome(ticket, outcome),
                         ["Done. Radio A has TYT firmware S119.038 and its Pre-S6 Backup from %s. "
                          "The data on the radio is identical to the backup." % date])

    def test_nothing_is_sent_to_another_radio(self):
        original = self.rules.factory_data
        self.rules.factory_data = lambda link: bytes(768)                   # the factory data of another radio
        self.addCleanup(setattr, self.rules, "factory_data", original)
        with self.assertRaises(actions.ActionError) as e:
            actions.restore_tyt_run(self.folder, self.tyt, scan=self.scan_for([]), radios=self.radios,
                                    rules=self.rules, open_link=self.open_link, backups_root=self.root,
                                    open_update_link=lambda port: FakeUpdateLink(self.loader), **NO_WAIT)
        self.assertEqual(str(e.exception), restore.NOT_THIS_RADIO)
        self.assertEqual(self.loader.commands, [])
        self.assertNotIn("restoring", roster.load()[UNIT])

    def test_another_radio_in_firmware_update_mode(self):
        self.loader.unit_block = b"\x01" * 16
        with self.assertRaises(actions.ActionError) as e:
            self.run_restore([])
        self.assertEqual(str(e.exception), restore.NOT_THIS_RADIO)
        self.assertEqual(self.loader.erased, [])                            # nothing erased
        self.assertNotIn(b"\x91\x31", self.loader.commands)
        self.assertNotIn("restoring", roster.load()[UNIT])

    def test_the_loader_is_asked_first(self):
        self.run_restore([])
        self.assertEqual(self.loader.asked, [q for q, _ in fwlink.QUESTIONS])
        self.assertEqual(self.loader.commands, [b"\x91\x01", b"\x91\x31"])
        self.assertFalse([a for a in self.loader.erased if a < fwlink.BASE])      # no fonts with a backup

    def test_the_rest_of_a_restore_that_stopped(self):
        roster.set_restoring(UNIT, self.folder.name, "S119.038")
        self.assertEqual([u for u, _ in actions.restore_tyt_pending()], [UNIT])
        tyt_normal = model.ScanResult(devices=[model.Detected(model.TYT_OEM, "bus 1 port 2", 0x0483, 0xDF11,
                                                              usb_port=SOCKET)])
        ticket, outcome = actions.restore_tyt_resume(UNIT, scan=lambda: tyt_normal,
                                                     open_oem=lambda port: self.oem_link())
        self.assertEqual(bytes(self.chip_radio.chip), self.stock)
        self.assertTrue(outcome.unit_checked)
        self.assertEqual(actions.restore_tyt_pending(), [])

    def test_recover_checks_the_radio_with_its_pre_s6_backup(self):
        from types import SimpleNamespace
        from s6cps.core import update
        ticket = SimpleNamespace(package=SimpleNamespace(complete=True, data=FIRMWARE), usb_port=SOCKET,
                                 identity=SimpleNamespace(label="A", radio_id=1102, unit=UNIT))
        self.assertEqual(actions._known_unit_block(UNIT), bytes(range(16)).hex())
        with self.assertRaises(update.UpdateError) as e:
            update.send(ticket, open_update_link=lambda port: FakeUpdateLink(self.loader),
                        unit_block="01" * 16, **NO_WAIT)
        self.assertEqual(str(e.exception), "This radio is not radio A. Select the Radio Profile of the connected "
                                           "radio. No data was written to the radio.")
        self.assertEqual(self.loader.erased, [])                            # refused before 91 31
        self.assertEqual(self.loader.commands, [b"\x91\x01"])
        update.send(ticket, open_update_link=lambda port: FakeUpdateLink(self.loader),
                    unit_block=bytes(range(16)).hex(), **NO_WAIT)
        self.assertEqual(self.loader.firmware(len(FIRMWARE)), FIRMWARE)
        self.assertEqual(self.loader.commands, [b"\x91\x01", b"\x91\x01", b"\x91\x31"])

    def test_the_texts(self):
        self.assertEqual(words.RESTORE_TYT_STEPS, ("Backup", "Check", "Firmware Update mode", "Send TYT Firmware",
                                                   "Normal mode", "Write Pre-S6 Backup", "Verify"))
        self.assertEqual(sorted(words.RESTORE_TYT_STEP_OF), sorted(actions.RESTORE_STAGES))
        for stage in actions.RESTORE_STAGES:
            self.assertTrue(words.restore_tyt_stage_text(stage))
        self.assertEqual(words.long_date("2026-12-11T19:48:00"), "11 December 2026")


FONTS = random.Random(9).randbytes(restore.FONTS_LENGTH)       # made-up fonts, "deciphered" on the chip


class FactoryDefaults(RestoreBench):
    """Factory Defaults: the TYT firmware, the TYT fonts and an erased memory, no backup."""

    def setUp(self):
        super().setUp()
        memory = bytearray(random.Random(3).randbytes(restore.FRESH_END))     # Sentinel6 data everywhere
        end = fwlink.FONTS_AT + restore.FONTS_LENGTH
        memory[fwlink.FONTS_AT:end] = FONTS                                   # what the loader wrote
        memory[end:] = b"\xff" * (restore.FRESH_END - end)                    # the loader erased the rest
        self.chip_radio = ChipRadio(bytes(memory))
        self.tyt = restore.TytFile("S119.038", "5w", "x", FIRMWARE, b"F" * restore.FONTS_LENGTH)
        original = restore.FONTS_SHA256
        restore.FONTS_SHA256 = hashlib.sha256(FONTS).hexdigest()
        self.addCleanup(setattr, restore, "FONTS_SHA256", original)

    def run_fresh(self, stages):
        return actions.restore_tyt_run(
            None, self.tyt, lambda name, ticket: stages.append(name), scan=self.scan_for(stages),
            radios=self.radios, rules=self.rules, open_link=self.open_link, backups_root=self.root,
            open_update_link=lambda port: FakeUpdateLink(self.loader), open_oem=lambda port: self.oem_link(),
            **NO_WAIT)

    def test_factory_defaults(self):
        stages = []
        ticket, outcome = self.run_fresh(stages)
        self.assertEqual(stages, list(actions.RESTORE_STAGES))
        self.assertEqual(self.loader.firmware(len(FIRMWARE)), FIRMWARE)
        self.assertEqual(self.loader.memory[fwlink.FONTS_AT], b"F" * 1024)       # the fonts, as stored
        self.assertEqual(self.loader.erased[:10], [a for a, _ in fwlink.FONT_AREAS])
        self.assertEqual(self.chip_radio.erased, restore.FRESH_ERASE)
        self.assertIsNone(restore.fresh_problem(bytes(self.chip_radio.chip[:restore.FRESH_END])))
        self.assertEqual(self.chip_radio.written, [])                          # no codeplug is written
        entry = roster.load()[UNIT]
        self.assertEqual(entry["firmware_version"], "TYT S119.038")
        self.assertNotIn("restoring", entry)
        self.assertNotIn("keys", entry)
        self.assertEqual(words.restore_tyt_outcome(ticket, outcome),
                         ["Done. Radio A has TYT firmware S119.038 and an empty memory. Program it with TYT's own "
                          "CPS before you use it."])

    def test_no_backup_is_needed(self):
        for folder in list(restore.backups_for(UNIT)):
            import shutil
            shutil.rmtree(folder[0])
        self.run_fresh([])
        self.assertEqual(self.chip_radio.erased, restore.FRESH_ERASE)

    def test_another_radio_after_the_firmware(self):
        self.chip_radio = ChipRadio(bytes(self.chip_radio.chip), unit_block=b"\x01" * 16)
        with self.assertRaises(actions.ActionError) as e:
            self.run_fresh([])
        self.assertEqual(str(e.exception), restore.NOT_SAME_RADIO)
        self.assertEqual(self.chip_radio.erased, [])
        self.assertTrue(roster.load()[UNIT]["restoring"]["fresh"])               # it can be done later

    def test_a_memory_that_is_not_empty(self):
        self.chip_radio.chip[0xC0000] = 0x00                                    # left over after the fonts
        with self.assertRaises(actions.ActionError) as e:
            self.run_fresh([])
        self.assertEqual(str(e.exception), restore.VERIFY_FAILED_FRESH)

    def test_the_file_must_be_for_the_radio_type(self):
        self.tyt = restore.TytFile("S219.043", "10w", "x", FIRMWARE, b"F")
        with self.assertRaises(actions.ActionError) as e:
            self.run_fresh([])
        self.assertIn("is for the UV390 10W", str(e.exception))
        self.assertEqual(self.loader.commands, [])

    def test_the_rest_of_a_factory_defaults_that_stopped(self):
        roster.set_restoring(UNIT, None, "S119.038", fresh=restore.fingerprint(bytes(range(16)).hex()))
        tyt_normal = model.ScanResult(devices=[model.Detected(model.TYT_OEM, "bus 1 port 2", 0x0483, 0xDF11,
                                                              usb_port=SOCKET)])
        ticket, outcome = actions.restore_tyt_resume(UNIT, scan=lambda: tyt_normal,
                                                     open_oem=lambda port: self.oem_link())
        self.assertEqual(self.chip_radio.erased, restore.FRESH_ERASE)
        self.assertEqual(actions.restore_tyt_pending(), [])
        self.assertIn("an empty memory", words.restore_tyt_outcome(ticket, outcome)[0])

    def test_the_fresh_texts(self):
        self.assertEqual(words.FRESH_STEPS, ("Backup", "Check", "Firmware Update mode", "Send TYT Firmware",
                                             "Normal mode", "Erase Memory", "Verify"))
        for stage in actions.RESTORE_STAGES:
            self.assertTrue(words.restore_tyt_stage_text(stage, fresh=True))
        headline, explanation, button = words.restore_fresh_question(self.radios_ident(), self.tyt)
        self.assertEqual(headline, "Erase radio A and put the TYT firmware on it?")
        self.assertEqual(button, "Erase and Restore")
        self.assertIn("until you are told to.", explanation)

    def radios_ident(self):
        from types import SimpleNamespace
        return SimpleNamespace(label="A", radio_id=1102, unit=UNIT)


if __name__ == "__main__":
    unittest.main()
