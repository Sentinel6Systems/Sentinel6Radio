# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for Phase 4: the update package, the sender for Firmware
Update mode, and the guided update. No radio, no USB."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import json
import os
import stat
import struct
import sys
import tempfile
import unittest
import zipfile
from unittest import mock
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

import signing                                                             # noqa: E402
from s6cps import actions                                   # noqa: E402
from s6cps.core import backup, fwlink, model, oem, package, roster, update   # noqa: E402
from s6cps.devices import tyt_og                            # noqa: E402
from s6cps.ui import words                                  # noqa: E402
from test_backup import UNIT                                # noqa: E402
from test_gate import FakeRadio, FakeSerial, image_with_leftovers   # noqa: E402
from s6cps.core import oglink                               # noqa: E402

PORT, SOCKET = "/dev/ttyFAKE", "1-2"
OLD, NEW = "20261211214013", "20261220101500"               # the date the firmware reports
FIRMWARE = bytes(range(256)) * 600 + b"end"                 # 153,603 bytes: three areas, last piece short
NO_WAIT = dict(pause=lambda seconds: None)


class Loader:
    """The radio's loader in Firmware Update mode, as a USB device."""

    def __init__(self):
        self.memory = {}                # address -> the 1024 bytes written there
        self.erased = []
        self.commands = []
        self.address = None
        self.fails_at = None            # the number of the data piece that never arrives
        self.pieces = 0
        self.unit_block = bytes(range(16))      # its answer to a2 07
        self.asked = []

    def ctrl_transfer(self, kind, request, value, interface, payload):
        if request == fwlink.GETSTATUS:
            return bytes([0, 0, 0, 0, fwlink.IDLE, 0])
        if request == fwlink.UPLOAD:
            assert kind == fwlink.IN and value == 0
            answer = self.unit_block if self.asked[-1:] == [b"\xa2\x07"] else b"\x00" * 32
            return answer[:payload]
        assert request == fwlink.DNLOAD and kind == fwlink.OUT
        payload = bytes(payload)
        if value == 0 and payload[:1] == b"\xa2":
            self.asked.append(payload)
        elif value == 0 and payload[:1] == b"\x91":
            self.commands.append(payload)
        elif value == 0 and payload[:1] == b"\x41":
            self.erased.append(struct.unpack("<L", payload[1:])[0])
        elif value == 0 and payload[:1] == b"\x21":
            self.address = struct.unpack("<L", payload[1:])[0]
        else:
            assert value >= 2 and len(payload) == 1024 and self.address is not None
            self.pieces += 1
            if self.fails_at == self.pieces:
                raise IOError("USB cable removed")
            at = self.address + (value - 2) * 1024
            if fwlink.FONTS_AT <= at < fwlink.FONTS_END:          # the fonts, on the memory chip
                assert any(a <= at < a + size for a, size in fwlink.FONT_AREAS if a in self.erased), "erase first"
                self.memory[at] = payload
                return None
            assert fwlink.BASE <= at < fwlink.END, "nothing below the firmware space"
            assert any(a <= at < a + size for a, size in fwlink.AREAS if a in self.erased), "erase before write"
            self.memory[at] = payload

    def firmware(self, length):
        return b"".join(self.memory[a] for a in sorted(self.memory) if a >= fwlink.BASE)[:length]


class FakeUpdateLink(fwlink.UpdateLink):
    def __init__(self, loader):
        super().__init__(device=loader)


class PackageFile(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "s6-1.0.1-5w.s6fw"
        package.make(self.path, FIRMWARE, "1.0.1", "5w", "S6-1.0.1", NEW, sign=signing.sign)

    def tearDown(self):
        self.tmp.cleanup()

    def test_load(self):
        pkg = package.load(self.path)
        self.assertEqual(pkg.data, FIRMWARE)
        self.assertEqual(pkg.text, "Sentinel6 firmware 1.0.1, UV390 5W")
        self.assertEqual(words.package_text(pkg), "Sentinel6 firmware 1.0.1, UV390 5W (20 December 2026, 10:15:00)")

    def test_a_changed_package_is_refused(self):
        with zipfile.ZipFile(self.path) as z:
            manifest, signature = z.read("manifest.json"), z.read("manifest.sig")
        with zipfile.ZipFile(self.path, "w") as z:
            z.writestr("manifest.json", manifest)
            z.writestr("manifest.sig", signature)
            z.writestr("firmware.bin", FIRMWARE[:-1] + b"X")
        with self.assertRaises(package.PackageError) as e:
            package.load(self.path)
        self.assertIn("does not match its checksum", str(e.exception))

    def test_a_file_that_is_not_a_package(self):
        self.path.write_bytes(b"OutSecurityBin")
        with self.assertRaises(package.PackageError):
            package.load(self.path)

    def test_firmware_that_does_not_fit(self):
        with self.assertRaises(package.PackageError):
            package.make(self.path.with_name("big.s6fw"), bytes(0x100000), "1.0.1", "5w", "x", NEW,
                         sign=signing.sign)
            package.load(self.path.with_name("big.s6fw"))


class Sender(unittest.TestCase):
    def test_plan(self):
        steps = fwlink.plan(FIRMWARE)
        self.assertEqual([s[2] for s in steps[:2]], [b"\x91\x01", b"\x91\x31"])
        self.assertEqual([s[1] for s in steps if s[0] == "erase"], [a for a, _ in fwlink.AREAS])
        self.assertEqual([s[1] for s in steps if s[0] == "address"], [0x0800C000, 0x08010000, 0x08020000])
        data = [s for s in steps if s[0] == "data"]
        self.assertEqual(len(data), 151)                        # 16 + 64 + 71 pieces
        self.assertTrue(all(len(s[2]) == 1024 for s in data))
        self.assertEqual(data[-1][2][-1], 0xFF)                 # the last piece is filled
        self.assertEqual([s[1][0] for s in data[:2]], [2, 3])   # piece numbers start at 2 in each area
        self.assertEqual(data[16][1], (2, 0x08010000))

    def test_send(self):
        loader = Loader()
        self.assertEqual(fwlink.send(FakeUpdateLink(loader), FIRMWARE, **NO_WAIT), 151)
        self.assertEqual(loader.commands, [b"\x91\x01", b"\x91\x31"])
        self.assertEqual(loader.firmware(len(FIRMWARE)), FIRMWARE)
        self.assertEqual(min(loader.memory), 0x0800C000)

    def test_a_transfer_that_stops(self):
        loader = Loader()
        loader.fails_at = 40
        with self.assertRaises(fwlink.UpdateLinkError) as e:
            fwlink.send(FakeUpdateLink(loader), FIRMWARE, **NO_WAIT)
        self.assertTrue(e.exception.firmware_incomplete)

    def test_a_radio_that_does_not_answer_at_the_start(self):
        class Dead:
            def ctrl_transfer(self, *a):
                raise IOError("no device")
        with self.assertRaises(fwlink.UpdateLinkError) as e:
            fwlink.send(FakeUpdateLink(Dead()), FIRMWARE, limit=0.01, **NO_WAIT)
        self.assertFalse(e.exception.firmware_incomplete)


class Bench(unittest.TestCase):
    """A made-up radio in normal mode and a made-up loader. No tests of its own."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        home = mock.patch.dict(os.environ, {"S6CPS_HOME": self.tmp.name})     # nothing goes to the real folder
        home.start()
        self.addCleanup(home.stop)
        self.stages = []
        root = Path(self.tmp.name)
        self.root = root / "backups"
        package.make(root / "new.s6fw", FIRMWARE, "1.0.1", "5w", "S6-1.0.1", NEW, sign=signing.sign)
        self.package = package.load(root / "new.s6fw")
        self.radio = FakeRadio(image_with_leftovers(), built=OLD)
        self.loader = Loader()
        self.radios = {UNIT: {"variant": "5w", "label": "A"}}
        self.rules = tyt_og.gate_rules()

    def tearDown(self):
        self.tmp.cleanup()

    def normal(self, socket=SOCKET):
        return model.ScanResult(devices=[model.Detected(model.OUR_FIRMWARE, PORT, 0x1FC9, 0x0094, port=PORT,
                                                        usb_port=socket)])

    def update_mode(self, socket=SOCKET):
        return model.ScanResult(devices=[model.Detected(model.TYT_DOWNLOAD, "bus 1 port 2", 0x0483, 0xDF11,
                                                        usb_port=socket)])

    def only_reads(self):
        """Nothing was written, and there was a session with its end."""
        sent = [r for r in self.radio.requests if r[0] != "R" and r not in (("C", 0xC0), ("C", 7))]
        self.assertEqual(sent, [("C", 0), ("C", 5)] * max(1, len(sent) // 2))
        self.assertFalse(self.radio.busy_screen)

    def open_link(self, port):
        return oglink.OgLink(port, connection=FakeSerial(self.radio))

    def prepare(self, pkg=None, radios=None):
        return update.prepare(pkg or self.package, self.radios if radios is None else radios, self.rules,
                              backups_root=self.root, scan=self.normal, open_link=self.open_link)

    def confirm(self, ticket):
        return update.confirm(ticket, self.radios, self.rules, scan=self.normal, open_link=self.open_link)

    def stage(self, name, ticket):
        self.stages.append(name)
        if name == "normal":
            self.radio.info = FakeRadio(b"", built=NEW, revision="S6-1.0.1").info                  # the radio starts the new firmware


class OemRadio:
    """A radio with the firmware of its manufacturer, in normal mode, as a USB device."""

    ANSWERS = {b"\xa2\x02": b"\x01\x02\x03\x04", b"\xa2\x03": b"000001".ljust(24, b"\xff"),
               b"\xa2\x04": b"\xff" * 8, b"\xa2\x07": bytes(range(16))}

    def __init__(self, chip):
        self.chip = bytearray(chip)
        self.commands = []
        self.reads = 0
        self.changes_at = None          # the number of the read that gives a different byte

    def ctrl_transfer(self, kind, request, value, interface, payload):
        if request == fwlink.GETSTATUS:
            return bytes([0, 0, 0, 0, fwlink.IDLE, 0])
        if request == oem.UPLOAD:
            assert kind == fwlink.IN
            if value == 0:
                last = self.commands[-1] if self.commands else b""
                return self.ANSWERS.get(last, b"DR780".ljust(64, b"\x00"))[:payload]      # payload: the length
            self.reads += 1
            at = (value - 2) * 1024
            piece = bytearray(self.chip[at:at + 1024])
            if self.reads == self.changes_at:
                piece[5] ^= 1
            return bytes(piece)
        assert request == fwlink.DNLOAD and kind == fwlink.OUT
        self.commands.append(bytes(payload))
        return None


class InstallBench(Bench):
    """A radio with TYT firmware, for the tests of an install."""

    SIZE = 64 * 1024                    # the made-up chip is small: the real one has 16 MB

    def setUp(self):
        super().setUp()
        import random
        self.chip = random.Random(4).randbytes(self.SIZE)
        self.oem = OemRadio(self.chip)
        self.oem_root = Path(self.tmp.name) / "pre-s6-backups"

    def take(self, name="Radio D"):
        return oem.take(name, SOCKET, root=self.oem_root, open_link=lambda port: oem.OemLink(device=self.oem),
                        size=self.SIZE, pause=lambda seconds: None)


class Install(InstallBench):
    """A first install: a radio with TYT firmware gets the Sentinel6 firmware."""

    def test_the_backup_of_the_whole_chip(self):
        seen = []
        folder = oem.take("Radio D", SOCKET, root=self.oem_root, progress=lambda *a: seen.append(a),
                          open_link=lambda port: oem.OemLink(device=self.oem), size=self.SIZE,
                          pause=lambda seconds: None)
        self.assertEqual((folder / oem.CHIP_FILE).read_bytes(), self.chip)
        self.assertEqual(self.oem.reads, 2 * self.SIZE // 1024)                   # read 2 times
        # Only a read session: start, the address, and the end. Nothing is erased and nothing is written.
        self.assertEqual(self.oem.commands, [b"\x91\x01", b"\xa2\x01", b"\xa2\x02", b"\xa2\x03", b"\xa2\x04",
                                             b"\xa2\x07", b"\x21\x00\x00\x00\x00", b"\x91\x05"])
        about = oem.load(folder)
        self.assertEqual((about["name"], about["radio_says"], about["read_twice"]), ("Radio D", "DR780", True))
        self.assertEqual(oem.unit_block(about), bytes(range(16)).hex())          # the a2 07 block is kept
        self.assertNotIn("a204", about["identify"])                              # the password is not kept
        self.assertTrue(folder.name.startswith("Radio-D-"))
        self.assertEqual(stat.S_IMODE(os.stat(folder / oem.CHIP_FILE).st_mode), 0o600)
        self.assertEqual({a[2] for a in seen}, {"Reading radio (1 of 2)", "Reading radio (2 of 2)", "Comparing"})
        (folder / oem.CHIP_FILE).chmod(0o600)
        (folder / oem.CHIP_FILE).write_bytes(self.chip[:-1] + b"\x00")
        with self.assertRaises(oem.OemError):                                     # a damaged backup is seen
            oem.load(folder)

    def test_2_reads_that_are_not_identical_save_nothing(self):
        self.oem.changes_at = self.SIZE // 1024 + 3                               # in the second read
        with self.assertRaises(oem.OemError) as e:
            self.take()
        self.assertEqual(str(e.exception), "Verification failed. The 2 copies are not identical. "
                                           "No data was written to the radio. Perform the installation again.")
        self.assertFalse(self.oem_root.exists() and list(self.oem_root.iterdir()))
        self.assertEqual(self.oem.commands[-1], b"\x91\x05")                     # the session is ended

    def test_the_name_of_the_radio(self):
        for name in ("", " D", "D/1", "x" * 33):
            self.assertIsNotNone(oem.name_problem(name), name)
        self.assertIsNone(oem.name_problem("Radio D (spare)"))
        with self.assertRaises(oem.OemError):
            self.take("D/1")
        self.assertEqual(self.oem.commands, [])                                   # nothing was sent

    def test_the_wrong_radio_type(self):
        folder = self.take()
        with self.assertRaises(update.UpdateError) as e:
            update.install_ticket(self.package, "10w", "Radio D", folder, SOCKET)
        self.assertIn("No data was written to the radio.", str(e.exception))

    def test_the_whole_install(self):
        folder = self.take()
        ticket = update.install_ticket(self.package, "5w", "Radio D", folder, SOCKET)
        self.assertTrue(ticket.recover)                                           # no codeplug to compare with
        self.assertIs(update.find(ticket, self.update_mode()).kind, model.TYT_DOWNLOAD)
        update.send(ticket, open_update_link=lambda port: fwlink.UpdateLink(device=self.loader),
                    pause=lambda seconds: None)
        self.assertEqual(self.loader.commands, [b"\x91\x01", b"\x91\x31"])       # the same as an update
        self.stage("normal", ticket)
        # The radio starts the Sentinel6 firmware on the data of the other firmware: no Radio ID that is one.
        self.radio.flash[0x00E0:0x00EC] = b"\xab" * 12
        self.radios = {}
        roster.save({})
        outcome = self.confirm(ticket)
        i = outcome.identity
        self.assertEqual((outcome.installed, outcome.compared), (True, False))
        self.assertEqual((i.unit, i.label, i.locked, i.fresh, i.radio_id, i.problems), (UNIT, "Radio D", True, True, None, []))
        entry = roster.load()[UNIT]
        self.assertEqual((entry["variant"], entry["label"], entry["radio_id"], entry["first_install"]),
                         ("5w", "Radio D", None, True))
        about = oem.load(folder)                                                  # the factory data is in the backup
        self.assertEqual(about["hardware_id"], UNIT)
        self.assertEqual([f["name"] for f in about["files"]], [oem.CHIP_FILE, oem.FACTORY_FILE])
        self.assertEqual(len((folder / oem.FACTORY_FILE).read_bytes()), 768)
        self.assertEqual(words.update_outcome(ticket, outcome),
                         ["Installation successful and verified. Radio D has Sentinel6 firmware 1.0.1.",
                          "The radio has no codeplug yet. Open a codeplug and click Write. Then click Write Keys. "
                          "Do not transmit before the Write."])
        self.assertIn("Pre-S6 Backup successful and verified. It is in %s." % folder,
                      words.update_stage_text("mode", backup_folder=folder))
        # A backup of this radio is not possible before its first Write.
        with self.assertRaises(backup.BackupError):
            backup.take(i, self.rules.parts(self.open_link(PORT)), root=self.root)
        self.assertTrue(roster.set_first_install(UNIT, False))
        self.assertFalse(roster.check(tyt_og.identify(self.open_link(PORT)), roster.load()).fresh)

    def test_the_texts(self):
        from s6cps import detect
        st = detect.describe(model.ScanResult(devices=[model.Detected(model.TYT_OEM, "bus 1 port 2", 0x0483, 0xDF11)]))
        self.assertEqual(st.advice, "This radio has TYT firmware. To use it with Sentinel6 CPS, install the "
                                    "Sentinel6 firmware: click Install Sentinel6 Firmware. To keep the TYT "
                                    "firmware, use the TYT software to program this radio.")
        self.assertEqual(words.INSTALL_STEPS, ("Pre-S6 Backup", "Firmware Update mode", "Update", "Normal mode",
                                               "Radio Profile", "Radio ID"))
        self.assertEqual(sorted(set(words.INSTALL_STEP_OF) - {"again", "codeplug"}), sorted(words.UPDATE_STEP_OF))


class FirstStart(InstallBench):
    """Step 4 of an install: the first start after TYT firmware can end in
    Firmware Update mode, and steps 4 and 5 can be done later (1.3.7)."""

    def scans(self, *results):
        it = iter(results)
        return lambda: next(it)

    def wait(self, scan, seconds):
        told = []
        actions._wait_normal_install(None, scan, lambda s: None, lambda: False,
                                     lambda name, ticket: told.append(name), seconds)
        return told

    def test_a_second_start_is_waited_for(self):
        empty = model.ScanResult(devices=[])
        um = self.update_mode()
        # Still in Firmware Update mode after the send, off, on in Firmware Update mode again (the hint,
        # and the time starts again), then normal mode. Without the new start the 3 seconds run out.
        told = self.wait(self.scans(um, empty, um, um, self.normal()), 3)
        self.assertEqual(told, ["again"])

    def test_no_time_limit(self):
        # The window waits until the radio is ready or Cancel is clicked.
        import inspect
        for run in (actions.update_run, actions.install_run, actions.install_finish, actions.restore_tyt_run,
                    actions.recover_run):
            self.assertIsNone(inspect.signature(run).parameters["wait_seconds"].default, run.__name__)
        um = self.update_mode()
        told = self.wait(self.scans(*([um] * 1000 + [self.normal()])), None)    # far past the old 3 minutes
        self.assertEqual(told, [])

    def test_no_normal_mode(self):
        with self.assertRaises(actions.ActionError) as e:
            self.wait(self.scans(*[self.update_mode()] * 5), 3)
        self.assertEqual(str(e.exception), "The radio is not in normal mode. The firmware was written to the "
                                           "radio. Turn the radio off and on. To complete the install, select "
                                           "Install Sentinel6 Firmware… again.")

    def test_the_steps_in_a_column(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.update_dialog import UpdateDialog
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.assertEqual(UpdateDialog.step_text(1, "Pre-S6 Backup", "✓"), "✓  1  Pre-S6 Backup")
        self.assertEqual(UpdateDialog.step_text(4, "Normal mode", "▸"), "▸  4  Normal mode")
        self.assertEqual(UpdateDialog.step_text(5, "Radio Profile", ""), "\u2007  5  Radio Profile")
        self.assertEqual(UpdateDialog.step_text(6, "Radio ID", "▸"), "▸  6  Radio ID")

    def test_the_texts_of_step_4(self):
        normal = words.update_stage_text("normal", install=True)
        self.assertIn("After an install, the radio can start in Firmware Update mode the first time. "
                      "Then turn it off and on again.", normal)
        self.assertTrue(words.update_stage_text("again", install=True).startswith(
            "The radio is in Firmware Update mode. Turn off the radio, then turn it on again."))
        self.assertNotIn("After an install", words.update_stage_text("normal"))        # an update: as before
        self.assertTrue(words.update_stage_text("backup", install=True).startswith(
            "A backup of the radio is taken before the install."))
        self.assertTrue(words.update_stage_text("backup").startswith("A backup of the radio is taken before the update."))

    def finish_bench(self):
        folder = self.take()
        ticket = update.install_ticket(self.package, "5w", "Radio D", folder, SOCKET)
        actions._note_install(ticket)
        self.assertEqual(actions.install_pending()["backup_folder"], str(folder))
        self.radio.flash[0x00E0:0x00EC] = b"\xab" * 12
        roster.save({})
        return folder

    def finish(self, radios, codeplug=None):
        self.given = []                         # the Radio ID step: (Hardware ID, Radio ID); no radio is written
        fake = lambda ticket, outcome, number, progress: self.given.append((outcome.identity.unit, number))
        return actions.install_finish(stage=self.stage, pause=lambda s: None, scan=self.normal,
                                      confirm={"radios": radios, "scan": self.normal, "open_link": self.open_link,
                                               "unit_of": lambda device, rules, lock=None: UNIT},
                                      codeplug=codeplug or fake)

    def test_steps_4_and_5_later(self):
        folder = self.finish_bench()
        ticket, outcome = self.finish({})
        self.assertEqual((outcome.installed, outcome.identity.unit), (True, UNIT))
        self.assertEqual(self.stages, ["normal", "verify", "codeplug"])           # the firmware is not sent again
        self.assertEqual(self.loader.commands, [])
        # The last step: the radio gets a Radio ID, 1234 if none was entered.
        self.assertEqual(self.given, [(UNIT, 1234)])
        self.assertEqual(outcome.radio_id, 1234)
        self.assertEqual(words.update_outcome(ticket, outcome)[1],
                         "The radio has Radio ID 1234 and an empty codeplug. To give the radio channels, "
                         "open a codeplug and click Write.")
        self.assertEqual(oem.load(folder)["hardware_id"], UNIT)                  # the factory data is in the backup
        self.assertIsNone(actions.install_pending())

    def test_the_radio_id_of_an_install(self):
        self.assertIsNone(actions.install_radio_id_problem(""))               # empty: the default
        self.assertEqual(actions.install_radio_id("  "), 1234)
        self.assertEqual(actions.install_radio_id(" 1002 "), 1002)
        self.assertIsNone(actions.install_radio_id_problem("16776415"))
        for bad in ("0", "abc", "-5", "12.5", "16776416", "16777215"):       # 16777215: All Call
            self.assertEqual(actions.install_radio_id_problem(bad),
                             "The Radio ID must be a number from 1 to 16776415.", bad)
        self.assertEqual(words.install_lines("/x", 1002)[5],
                         "The radio gets Radio ID 1002. You can change it later with a Write.")
        self.assertEqual(words.update_stage_text("codeplug", install=True),
                         "The radio gets an empty codeplug with its Radio ID.\n\n"
                         "Do not disconnect the programming cable.")

    def test_the_radio_id_step_fails(self):
        self.finish_bench()

        def fails(ticket, outcome, number, progress):
            raise actions.ActionError("Write failed.")
        with self.assertRaises(actions.ActionError) as e:
            self.finish({}, codeplug=fails)
        self.assertEqual(str(e.exception), "The Sentinel6 firmware is installed and verified, but the radio did "
                                           "not get its Radio ID. Open a codeplug and click Write. Write failed.")
        self.assertIsNone(actions.install_pending())           # the install itself is complete

    def test_an_old_note_does_not_touch_a_radio_that_is_set_up(self):
        # Review, 1.3.12: a note that stayed after the radio was set up in another way put the
        # mark "no codeplug yet" back, and the next Write emptied the radio.
        self.finish_bench()
        profile = {UNIT: {"variant": "5w", "label": "Radio D"}}        # set up: no first-install mark
        roster.save(profile)
        with self.assertRaises(actions.ActionError) as e:
            self.finish(profile)
        self.assertEqual(str(e.exception), "There is no install to complete.")
        self.assertIsNone(actions.install_pending())                   # the old note is removed
        self.assertFalse(roster.load()[UNIT].get("first_install"))
        self.assertEqual(self.stages, ["normal"])                      # no verification, no Radio Profile change

    def test_which_radio_the_note_is_for(self):
        from types import SimpleNamespace as Radio
        self.finish_bench()
        here, there = Radio(usb_port=SOCKET), Radio(usb_port="bus 9 port 9")
        new = Radio(in_roster=False, label=None, fresh=False)
        self.assertIsNotNone(actions.install_pending_for(new, here))
        self.assertIsNone(actions.install_pending_for(new, there))      # no Radio Profile: the USB port of the install
        self.assertIsNone(actions.install_pending_for(Radio(in_roster=True, label="A", fresh=False), here))
        self.assertIsNotNone(actions.install_pending_for(Radio(in_roster=True, label="Radio D", fresh=True), here))
        self.assertIsNotNone(actions.install_pending())
        self.assertIsNone(actions.install_pending_for(Radio(in_roster=True, label="Radio D", fresh=False), here))
        self.assertIsNone(actions.install_pending())                   # set up already: the note is removed

    def test_the_note_of_another_radio(self):
        self.finish_bench()
        with self.assertRaises(actions.ActionError) as e:
            self.finish({UNIT: {"variant": "5w", "label": "A"}})
        self.assertEqual(str(e.exception), "This radio is not radio Radio D. Connect radio Radio D. "
                                           "No data was written to the radio.")
        self.assertIsNotNone(actions.install_pending())


class Guided(Bench):
    """The four steps of an update."""

    def test_a_wiped_radio(self):
        self.radio.locked = True
        ticket = self.prepare()
        self.assertEqual((ticket.backup_folder, ticket.recover), (None, False))     # nothing to back up
        self.assertEqual(len(ticket.before), self.rules.size)
        self.only_reads()

    def test_the_whole_update(self):
        ticket = self.prepare()
        self.assertEqual((ticket.usb_port, ticket.identity.label), (SOCKET, "A"))
        self.assertTrue((ticket.backup_folder / "flash-first-1mb.bin").exists())
        self.only_reads()     # step 1 only reads

        self.assertIsNone(update.find(ticket, self.normal()))                     # not in Firmware Update mode yet
        self.assertIsNotNone(update.find(ticket, self.update_mode()))

        update.send(ticket, open_update_link=lambda socket: FakeUpdateLink(self.loader), **NO_WAIT)
        self.assertEqual(self.loader.firmware(len(FIRMWARE)), FIRMWARE)

        self.radio.info = FakeRadio(b"", built=NEW, revision="S6-1.0.1").info                          # the radio starts the new firmware
        outcome = self.confirm(ticket)
        self.assertEqual(outcome.identity.firmware_version, "1.0.1")
        self.assertEqual(outcome.changed, [])
        self.assertEqual(words.update_outcome(ticket, outcome), [
            "Update successful and verified. Radio 1102 (A) has Sentinel6 firmware 1.0.1, UV390 5W.",
            "The codeplug and the backup from before the update are identical."])

    def test_a_5_watt_package_is_not_sent_to_a_10_watt_radio(self):
        with self.assertRaises(update.UpdateError) as e:
            self.prepare(radios={UNIT: {"variant": "10w", "label": "C"}})
        self.assertIn("This update package is for UV390 5W radios. This radio is a UV390 10W radio.", str(e.exception))
        self.assertFalse((self.root).exists())                                    # stopped before the backup

    def test_a_radio_with_no_radio_profile(self):
        with self.assertRaises(update.UpdateError) as e:
            self.prepare(radios={})
        self.assertIn("has no Radio Profile", str(e.exception))

    def test_a_radio_with_the_wrong_firmware_can_be_updated_to_the_right_one(self):
        # A UV390 10W radio that runs the UV390 5W firmware: the UV390 10W package must be accepted.
        path = Path(self.tmp.name) / "ten.s6fw"
        package.make(path, FIRMWARE, "1.0.1", "10w", "UNKNOWN", NEW, sign=signing.sign)
        ticket = self.prepare(package.load(path), radios={UNIT: {"variant": "10w", "label": "C"}})
        self.assertEqual(ticket.package.variant, "10w")

    def test_another_usb_port_is_refused(self):
        ticket = self.prepare()
        with self.assertRaises(update.UpdateError) as e:
            update.find(ticket, self.update_mode("1-4"))
        self.assertIn("not on the USB port of radio 1102", str(e.exception))

    def test_two_radios_are_refused(self):
        ticket = self.prepare()
        both = model.ScanResult(devices=self.update_mode().devices + self.normal("1-4").devices)
        with self.assertRaises(update.UpdateError):
            update.find(ticket, both)

    def test_a_transfer_that_stops_says_what_to_do(self):
        ticket = self.prepare()
        self.loader.fails_at = 10
        with self.assertRaises(update.UpdateError) as e:
            update.send(ticket, open_update_link=lambda socket: FakeUpdateLink(self.loader), **NO_WAIT)
        self.assertTrue(e.exception.firmware_incomplete)
        self.assertIn("Put the radio in Firmware Update mode and update it again.", str(e.exception))

    def test_a_radio_that_still_reports_the_old_firmware(self):
        ticket = self.prepare()
        with self.assertRaises(update.UpdateError) as e:
            self.confirm(ticket)
        self.assertIn("does not report the firmware of the update package", str(e.exception))

    def test_each_sentinel6_firmware_can_be_updated(self):
        for revision, mark in (("S6-1.5.2-TEST9", 0x4781), ("S6-1.6.0", 0x4781), ("S6-1.6.0", 0x4782)):
            self.radio.info = FakeRadio(b"", built="20270101000000", revision=revision).info
            self.radio.flash[0x604B:0x604F] = mark.to_bytes(4, "little")
            ticket = self.prepare()
            self.assertIn("version %s, UV390 5W" % revision[3:], words.update_question(ticket.identity, self.package)[1])
            self.radio.info = FakeRadio(b"", built=NEW, revision="S6-1.0.1").info
            self.assertEqual(self.confirm(ticket).identity.firmware_version, "1.0.1")

    def test_a_new_build_of_the_same_version(self):
        """The radio has 1.0.1 and gets another build of 1.0.1: the build time tells which one it has."""
        old = FakeRadio(b"", built="20261227064351", revision="S6-1.0.1").info
        self.radio.info = old
        ticket = self.prepare()
        text = words.update_question(ticket.identity, self.package)[1]
        self.assertIn("version 1.0.1, UV390 5W (%s)" % words.firmware_date("20261227064351"), text)
        self.assertIn("version 1.0.1, UV390 5W (%s)" % words.firmware_date(NEW), text)
        with self.assertRaises(update.UpdateError):         # the first build still runs
            self.confirm(ticket)
        self.radio.info = FakeRadio(b"", built=NEW, revision="S6-1.0.1").info
        self.assertEqual(self.confirm(ticket).identity.firmware_built, NEW)

    def test_a_different_radio_after_the_update(self):
        ticket = self.prepare()
        self.radio.registers = bytes(767) + b"\x07"
        self.radio.info = FakeRadio(b"", built=NEW, revision="S6-1.0.1").info
        with self.assertRaises(update.UpdateError) as e:
            self.confirm(ticket)
        self.assertIn("is not radio 1102", str(e.exception))

    def test_a_codeplug_that_the_update_changed(self):
        ticket = self.prepare()
        self.radio.info = FakeRadio(b"", built=NEW, revision="S6-1.0.1").info
        self.radio.flash[0x6000] ^= 0xFF                                          # the new firmware reset a setting
        outcome = self.confirm(ticket)
        self.assertEqual(outcome.changed, [0x6000])
        self.assertIn("NOTE: 1 part of the codeplug is not identical", words.update_outcome(ticket, outcome)[1])


class WholeSequence(Bench):
    """actions.update_run: the sequence that the command line and the window use."""

    def run_update(self, **more):
        options = dict(
            stage=self.stage, pause=lambda seconds: None,
            scan=lambda: self.normal() if self.loader.memory else self.update_mode(),
            prepare=dict(radios=self.radios, backups_root=self.root, scan=self.normal, open_link=self.open_link),
            send=dict(open_update_link=lambda socket: FakeUpdateLink(self.loader), **NO_WAIT),
            confirm=dict(radios=self.radios, scan=self.normal, open_link=self.open_link))
        options.update(more)
        return actions.update_run(self.package, **options)

    def test_the_stages_in_order(self):
        ticket, outcome = self.run_update()
        self.assertEqual(tuple(self.stages), actions.STAGES)
        self.assertEqual(self.loader.firmware(len(FIRMWARE)), FIRMWARE)
        self.assertEqual(outcome.identity.firmware_version, "1.0.1")
        self.assertIn("complete: 151 pieces", (ticket.backup_folder / "firmware-update.log").read_text())
        if os.name == "posix":                      # the log is private, like the backup
            self.assertEqual((ticket.backup_folder / "firmware-update.log").stat().st_mode & 0o777, 0o600)

    def test_cancel_while_waiting_for_firmware_update_mode(self):
        with self.assertRaises(actions.ActionError) as e:
            self.run_update(canceled=lambda: True)
        self.assertEqual(str(e.exception), "Update canceled. No data was written to the radio.")
        self.assertEqual((self.loader.erased, self.loader.memory), ([], {}))

    def test_cancel_during_the_backup(self):
        """The stop comes out of the progress: no backup, no firmware, and the session of the radio has its end."""
        ends, normal = [], self.open_link

        def open_link(port):
            link = normal(port)
            close = link.close
            link.close = lambda: (close(), ends.append(link.session))
            return link

        def progress(done, total, text):
            if done:
                raise oglink.Canceled("Canceled.")
        with self.assertRaises(oglink.Canceled) as e:
            self.run_update(progress=progress, prepare=dict(radios=self.radios, backups_root=self.root,
                                                            scan=self.normal, open_link=open_link))
        self.assertEqual((str(e.exception), ends), ("Canceled.", [False]))
        self.assertEqual((self.stages, self.loader.erased, backup.find(root=self.root)), (["backup"], [], []))

    def test_a_radio_that_does_not_go_to_firmware_update_mode(self):
        with self.assertRaises(actions.ActionError) as e:
            self.run_update(scan=self.normal, wait_seconds=3)
        self.assertIn("not in Firmware Update mode. No data was written", str(e.exception))
        self.assertEqual(self.loader.erased, [])

    def test_a_transfer_that_stops_is_marked(self):
        self.loader.fails_at = 5
        with self.assertRaises(actions.ActionError) as e:
            self.run_update()
        self.assertTrue(e.exception.firmware_incomplete)
        self.assertEqual(self.stages, ["backup", "mode", "send"])

    def test_another_radio_during_the_wait_stops_the_update(self):
        """A is turned off, C is connected in normal mode: stop before any write."""
        scans = iter([self.normal(), model.ScanResult(), self.normal()] + [self.update_mode()] * 5)
        asked = []

        def identify(device):
            asked.append(device.port)
            return "c" * 12

        with self.assertRaises(actions.ActionError) as e:
            self.run_update(scan=lambda: next(scans), identify=identify)
        self.assertEqual(str(e.exception), "Another radio is connected. No data was written to the radio.")
        self.assertEqual(asked, [PORT])
        self.assertEqual((self.loader.erased, self.loader.memory), ([], {}))
        self.assertEqual(self.stages, ["backup", "mode"])

    def test_the_same_radio_again_in_normal_mode_continues(self):
        """The operator turns the radio on without the buttons, then does it again correctly."""
        before = [self.normal(), model.ScanResult(), self.normal(), model.ScanResult()]
        scans = iter(before)
        asked = []

        def scan():
            got = next(scans, None)
            if got is not None:
                return got
            return self.normal() if self.loader.memory else self.update_mode()

        def identify(device):
            asked.append(device.port)
            return UNIT

        ticket, outcome = self.run_update(scan=scan, identify=identify)
        self.assertEqual(asked, [PORT])                 # identified once: when it came back
        self.assertEqual(self.loader.firmware(len(FIRMWARE)), FIRMWARE)

    def test_a_radio_that_does_not_leave_normal_mode_is_not_identified_again(self):
        def identify(device):
            raise AssertionError("identified while it did not leave normal mode")

        with self.assertRaises(actions.ActionError):
            self.run_update(scan=self.normal, wait_seconds=3, identify=identify)

    def test_the_list_is_for_one_radio(self):
        ticket = self.prepare()
        a = ticket.identity
        self.assertEqual(words.firmware_for(a), "Firmware for radio 1102 (A), UV390 5W")
        self.assertTrue(actions.same_radio(a, a))
        other = model.Identity(unit="c" * 12)
        self.assertFalse(actions.same_radio(a, other))
        self.assertFalse(actions.same_radio(a, None))
        self.assertFalse(actions.same_radio(model.Identity(), model.Identity()))
        self.assertEqual(words.RADIO_CHANGED, "The connected radio changed. Click Update Firmware again.")

    def test_the_question_and_the_instructions(self):
        ticket = self.prepare()
        headline, explanation, button = words.update_question(ticket.identity, self.package)
        self.assertEqual(headline, "Update radio 1102 (A) with Sentinel6 firmware 1.0.1, UV390 5W?")
        self.assertEqual(explanation, "The firmware on the radio is currently version 1.0.0, UV390 5W "
                         "(11 December 2026, 21:40:13). The update is version 1.0.1, UV390 5W "
                         "(20 December 2026, 10:15:00).\n\nA backup is taken automatically before the update. "
                         "The update process takes approximately 2 minutes. Follow the on-screen prompts.")
        self.assertEqual(button, "Update")
        self.assertIn("2.  Press and hold the PTT button and the top side button.", words.update_stage_text("mode"))
        for name in actions.STAGES:
            self.assertIn(name, words.UPDATE_STEP_OF)
            self.assertTrue(words.update_stage_text(name))


class Recover(Bench):
    """A radio in Firmware Update mode that does not start: no identity, no backup."""

    OTHER = "aaaaaaaaaaaa"

    def recover(self, unit=UNIT, **more):
        options = dict(
            stage=self.stage, pause=lambda seconds: None, radios=self.radios,
            scan=lambda: self.normal() if self.loader.memory else self.update_mode(),
            send=dict(open_update_link=lambda socket: FakeUpdateLink(self.loader), **NO_WAIT),
            confirm=dict(scan=self.normal, open_link=self.open_link))
        options.update(more)
        return actions.recover_run(self.package, unit, **options)

    def test_the_whole_recover(self):
        ticket, outcome = self.recover()
        self.assertEqual(tuple(self.stages), actions.RECOVER_STAGES)
        self.assertEqual(self.loader.firmware(len(FIRMWARE)), FIRMWARE)
        self.only_reads()     # the radio is only read
        self.assertFalse(outcome.compared)
        self.assertEqual(words.update_outcome(ticket, outcome), [
            "Recover successful and verified. Radio 1102 (A) has Sentinel6 firmware 1.0.1, UV390 5W.",
            "The codeplug was not verified, because a backup cannot be taken before a Recover."])
        logs = list((Path(self.tmp.name) / "logs").glob("recover-%s-*.log" % UNIT))
        self.assertEqual(len(logs), 1)
        self.assertIn("complete: 151 pieces", logs[0].read_text())

    def test_a_radio_profile_of_the_other_type_is_refused(self):
        self.radios[UNIT]["variant"] = "10w"
        with self.assertRaises(actions.ActionError) as e:
            self.recover()
        self.assertIn("This update package is for UV390 5W radios. The Radio Profile is for a UV390 10W radio.",
                      str(e.exception))
        self.assertEqual(self.loader.erased, [])

    def test_a_radio_that_is_not_in_firmware_update_mode_is_refused(self):
        with self.assertRaises(actions.ActionError) as e:
            self.recover(scan=self.normal)
        self.assertIn("Connect one radio only, in Firmware Update mode.", str(e.exception))
        self.assertEqual(self.loader.erased, [])

    def test_the_wrong_radio_profile_is_found_afterwards(self):
        # The operator selects B (UV390 5W), but the connected radio is C, a UV390 10W radio.
        self.radios = {self.OTHER: {"variant": "5w", "label": "B", "radio_id": 1002},
                       UNIT: {"variant": "10w", "label": "C", "radio_id": 1101}}
        with self.assertRaises(actions.ActionError) as e:
            self.recover(self.OTHER)
        text = str(e.exception)
        self.assertIn("The radio that was updated is not radio 1002. Its Hardware ID is %s." % UNIT, text)
        self.assertIn("Wrong firmware. This radio is a UV390 10W radio. It has the UV390 5W firmware. Do not transmit. "
                      "Update the radio with the UV390 10W firmware.", text)

    def test_the_radio_profiles_for_a_package(self):
        from s6cps.core import roster
        roster.save({self.OTHER: {"variant": "5w", "label": "B", "radio_id": 1002},
                     UNIT: {"variant": "5w", "label": "A", "radio_id": 1102},
                     "cccccccccccc": {"variant": "10w", "label": "C", "radio_id": 1101}})
        found = actions.profiles_for(self.package)
        self.assertEqual([words.profile_text(unit, entry) for unit, entry in found],
                         ["A, UV390 5W, Radio ID 1102", "B, UV390 5W, Radio ID 1002"])

    def test_the_question(self):
        headline, explanation, button = words.recover_question(UNIT, {"label": "A", "radio_id": 1102}, self.package)
        self.assertEqual((headline, button), ("Recover radio 1102 (A) with Sentinel6 firmware 1.0.1, UV390 5W?",
                                              "Recover"))
        self.assertTrue(explanation.startswith("WARNING: A radio in Firmware Update mode cannot be identified. "
                                               "Make sure that the connected radio is radio 1102 (A), a UV390 5W radio."))
        self.assertIn("A backup cannot be taken in Firmware Update mode.", explanation)
        for name in actions.RECOVER_STAGES:
            self.assertTrue(words.update_stage_text(name, recover=True))



class CodecInEveryPath(unittest.TestCase):
    """Install Sentinel6 Firmware, Update Firmware and Recover each put the voice
    codec into the package before they send it (1.3.6: Install did not)."""

    def test_every_path_adds_the_voice_codec(self):
        import inspect
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui import app
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        for name in ("choose_install", "choose_update", "choose_recover"):
            source = inspect.getsource(getattr(app.Window, name))
            self.assertIn("self.with_codec(", source, name)
            # Before the dialog that sends the firmware (the last one; Complete sends none).
            self.assertLess(source.index("self.with_codec("), source.rindex("UpdateDialog("), name)

    def test_the_sentences_of_a_question(self):
        self.assertEqual(words.sentences("The codeplug has changes that are not saved. Read replaces them."),
                         ["The codeplug has changes that are not saved.", "Read replaces them."])
        self.assertEqual(words.sentences(""), [])

    def test_the_install_question_names_the_backup_and_the_undo(self):
        from pathlib import Path
        from s6cps.ui import words
        lines = words.install_lines(Path("/home/user/Sentinel6CPS/pre-s6-backups"))
        self.assertEqual(lines[2], "/home/user/Sentinel6CPS/pre-s6-backups")
        self.assertEqual(lines[3], "To undo the install, select Restore to OEM Firmware… in the Radio menu.")

if __name__ == "__main__":
    unittest.main()
