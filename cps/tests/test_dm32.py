# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The DM32: what is on the cable in each state, the cable's lines, its update package and the
update loader of its maker, against simulated radios. No serial port is opened. Made-up data only."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import os
import struct
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import signing                                                                # noqa: E402
from cable_sim import CableRadio                                              # noqa: E402
from s6cps import detect                                                      # noqa: E402
from s6cps.core import cablelink, fwlink, loaderlink, model, package, radio_types, update      # noqa: E402
from s6cps.devices import cable_radio, tyt_og_settings                        # noqa: E402

DM32 = radio_types.TYPES["dm32"]
QUESTION = bytes.fromhex("5209000000000040")
_PLAIN = bytes((i * 7 + (i >> 9)) & 0xFF for i in range(300 * 1024 + 517))        # 301 pieces: the number wraps
FIRMWARE = _PLAIN[:0x100] + b"S6-PROFILE=RELEASE;" + _PLAIN[0x113:]             # a release build says so


class Loader:
    """The update loader of the maker, as a serial port. It answers steps 1 to 3 one time."""

    def __init__(self, name=b"BFUV32-V2", refuse=(), stray=b"", silent=False, stop_at=None):
        self.name, self.refuse, self.silent, self.stop_at = name, set(refuse), silent, stop_at
        self.inbox, self.out, self.state = bytearray(), bytearray(stray), 1
        self.erased, self.pieces, self.size, self.done, self.closed = False, [], None, False, False
        self.timeout = 1.0
        self.now = 0.0

    def clock(self):
        return self.now

    def reset_input_buffer(self):
        self.out.clear()

    def flush(self):
        pass

    def close(self):
        self.closed = True

    def read(self, n):
        got = bytes(self.out[:n])
        del self.out[:n]
        if not got:
            self.now += self.timeout
        return got

    def write(self, data):
        if self.stop_at is not None and len(self.pieces) >= self.stop_at:
            raise OSError("device disconnected")
        if not self.silent:
            self.inbox += data
            while self.step():
                pass

    def step(self):
        box = self.inbox
        fixed = {1: (b"\x52", b"\x06"), 2: (b"\x4d\x00\x00\x00\x01", b"\x4d\x01\x09"), 3: (b"\x06", self.name),
                 4: (b"\x45\x00\x00\x00\x00", b"\x06"), 5: (b"\x31", b"\x43"), 6: (b"\x01", b"\x43")}
        if not box:
            return False
        if self.state in fixed:
            want, answer = fixed[self.state]
            if len(box) < len(want):
                return False
            if bytes(box[:len(want)]) != want:
                box.clear()
                return False
            del box[:len(want)]
            self.out += answer
            self.state += 1
            return True
        if self.state == 7:
            if len(box) < 132:
                return False
            frame = bytes(box[:132])
            del box[:132]
            assert frame[:2] == b"\x00\xff" and struct.unpack(">H", frame[-2:])[0] == loaderlink.check_value(frame[2:130])
            self.size = int(frame[2:130].split(b"\0")[1])
            self.erased = True
            self.out += b"\x06\x43"
            self.state = 8
            return True
        if self.state == 8:
            first = box.pop(0)
            if first == 2:
                self.out.append(0x43)
                self.state = 9
            elif first == 4:
                self.done = True
                self.state = 10
            return True
        if self.state == 9:
            if len(box) < 1028:
                return False
            frame = bytes(box[:1028])
            del box[:1028]
            number, data = frame[0], frame[2:1026]
            good = (frame[1] == 0xFF - number and number == (len(self.pieces) + 1) & 0xFF
                    and struct.unpack(">H", frame[-2:])[0] == loaderlink.check_value(data))
            if good and len(self.pieces) + 1 in self.refuse:
                self.refuse.discard(len(self.pieces) + 1)
                good = False
            if good:
                self.pieces.append(data)
            self.out.append(0x06 if good else 0x15)
            self.state = 8
            return True
        box.clear()
        return False

    def image(self):
        return b"".join(self.pieces)[:self.size]


def loader_link(loader):
    return loaderlink.LoaderLink("sim", connection=loader, clock=loader.clock, pause=lambda s: None)


class States(unittest.TestCase):
    def find(self, radio):
        return cablelink.CableLink("sim", connection=radio).find()

    def test_sentinel6_firmware(self):
        radio = CableRadio()
        self.assertEqual(self.find(radio).radio.key, "dm32")
        self.assertEqual(radio.requests, [QUESTION])

    def test_the_makers_firmware_gets_one_more_question(self):
        radio = CableRadio(mode="maker")
        with self.assertRaises(cablelink.MakerFirmware) as stop:
            self.find(radio)
        self.assertEqual(stop.exception.radio.key, "dm32")
        self.assertEqual(radio.requests, [QUESTION, b"PSEARCH"])

    def test_update_mode_gets_nothing_more(self):
        radio = CableRadio(mode="update")
        with self.assertRaises(cablelink.UpdateMode):
            self.find(radio)
        self.assertEqual(radio.requests, [QUESTION])

    def test_another_device_gets_nothing_more(self):
        radio = CableRadio(mode="other")
        with self.assertRaises(cablelink.NotRecognized):
            self.find(radio)
        self.assertEqual(radio.requests, [QUESTION])

    def test_a_radio_that_is_off(self):
        radio = CableRadio(mode="off")
        with self.assertRaises(cablelink.NoAnswer):
            self.find(radio)
        self.assertEqual(radio.requests, [QUESTION, b"PSEARCH"] * 2)   # two short questions, two times, then nothing

    def test_the_start_bytes_of_the_chip_are_never_sent(self):
        for mode in ("normal", "maker", "update", "other", "off"):
            radio = CableRadio(mode=mode)
            try:
                self.find(radio)
            except Exception:
                pass
            self.assertNotIn(bytes.fromhex("02140003"), b"".join(radio.requests))

    def test_the_status(self):
        scan = model.ScanResult(devices=[model.Detected(model.CABLE, "COM7", 0x0403, 0x6001, port="COM7")])
        radio = CableRadio(mode="maker")
        st = detect.describe(scan, open_cable=lambda port: cable_radio.CableMemory(port, connection=radio))
        self.assertEqual((st.state, st.headline, st.maker_firmware),
                         (detect.ATTENTION, "Radio with Baofeng firmware", "dm32"))
        self.assertIsNone(st.identity)


class Lines(unittest.TestCase):
    def test_rts_on_and_dtr_off_before_the_port_opens(self):
        events = []

        class Port:
            def __init__(self, *a, **k):
                self.port = None

            def __setattr__(self, name, value):
                if name in ("rts", "dtr"):
                    events.append((name, value))
                object.__setattr__(self, name, value)

            def open(self):
                events.append(("open", self.port))

            def reset_input_buffer(self):
                events.append(("empty", None))

        with mock.patch.dict(sys.modules, {"serial": types.SimpleNamespace(Serial=Port)}):
            cablelink.open_port("COM7", pause=lambda s: events.append(("pause", s)))
        self.assertEqual(sorted(events[:2]), [("dtr", False), ("rts", True)])
        self.assertEqual(events[2:], [("open", "COM7"), ("pause", cablelink.SETTLE_SECONDS), ("empty", None)])


class UpdateLoader(unittest.TestCase):
    def send(self, loader, data=FIRMWARE, name=DM32.loader):
        with loader_link(loader) as link:
            return loaderlink.send(link, data, name, DM32.limit)

    def test_the_whole_firmware(self):
        loader = Loader(refuse={3, 256})
        self.assertEqual(self.send(loader), fwlink.COMPLETE)
        self.assertEqual(loader.image(), FIRMWARE)
        self.assertEqual((len(loader.pieces), loader.done, loader.closed), (301, True, True))

    def test_a_false_byte_before_the_first_answer(self):
        loader = Loader()
        with loader_link(loader) as link:
            loader.out += b"\x00\x00"           # after the link emptied its buffer
            loader.reset_input_buffer = lambda: None
            loaderlink.start(link, DM32.loader)
        self.assertEqual(loader.state, 7)

    def test_not_in_update_mode(self):
        loader = Loader(silent=True)
        with self.assertRaises(fwlink.UpdateLinkError) as stop:
            self.send(loader)
        self.assertEqual((str(stop.exception), stop.exception.firmware_incomplete), (loaderlink.NOT_IN_MODE, False))

    def test_another_radio_is_not_erased(self):
        loader = Loader(name=b"BFUV31-V1")
        with self.assertRaises(fwlink.UpdateLinkError) as stop:
            self.send(loader)
        self.assertIn("not a radio of this type", str(stop.exception))
        self.assertIn(loaderlink.START_AGAIN, str(stop.exception))
        self.assertFalse(loader.erased or stop.exception.firmware_incomplete)

    def test_the_cable_is_pulled(self):
        loader = Loader(stop_at=10)
        with self.assertRaises(fwlink.UpdateLinkError) as stop:
            self.send(loader)
        self.assertTrue(loader.erased and stop.exception.firmware_incomplete)

    def test_a_piece_that_is_refused_each_time(self):
        loader = Loader()
        loader.refuse = type("Always", (set,), {"discard": lambda self, n: None})({2})
        with self.assertRaises(fwlink.UpdateLinkError) as stop:
            self.send(loader)
        self.assertIn("piece 2 of 301", str(stop.exception))
        self.assertEqual(stop.exception.stage, fwlink.WRITING)

    def test_firmware_that_does_not_fit(self):
        for data in (b"", bytes(8192), b"\x01" * (DM32.limit + 1)):
            loader = Loader()
            with self.assertRaises(ValueError):
                self.send(loader, data)
            self.assertEqual(loader.state, 1)


class Package(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.path = Path(self.folder.name) / "dm32.s6fw"

    def make(self, data=FIRMWARE, **manifest):
        with mock.patch.object(package, "VARIANTS", ("5w", "10w", "dm32")):
            made = package.manifest_for(data, "1.5.0", "dm32", "S6-1.5.0", "20270110120000")
            made.update(manifest)
            import json
            import zipfile
            text = (json.dumps(made, indent=2, sort_keys=True) + "\n").encode()
            with zipfile.ZipFile(self.path, "w") as z:
                z.writestr("manifest.json", text)
                z.writestr("manifest.sig", signing.sign(text))
                z.writestr("firmware.bin", data)
            return package.load(self.path)

    def test_a_package_for_the_dm32(self):
        pkg = self.make()
        self.assertEqual((pkg.manifest["base"], pkg.manifest["platform_code"], pkg.manifest["radio_type"]),
                         (0x0300C000, 0x5332, "baofeng-dm32uv"))

    def test_only_a_release_build(self):
        """A build for the workbench is refused: by its manifest, by its marker, with no marker, with two."""
        import hashlib
        self.assertEqual(self.make(profile="RELEASE").manifest["profile"], "RELEASE")
        bench = FIRMWARE.replace(b"S6-PROFILE=RELEASE;", b"S6-PROFILE=BENCH;;;")
        two = FIRMWARE[:0x400] + b"S6-PROFILE=RELEASE;" + FIRMWARE[0x413:]
        for data, more in ((FIRMWARE, {"profile": "BENCH"}), (bench, {}), (_PLAIN, {}), (two, {}),
                           (bench, {"profile": "RELEASE"})):
            with self.assertRaises(package.PackageError) as stop:
                self.make(data, sha256=hashlib.sha256(data).hexdigest(), **more)
            self.assertEqual(str(stop.exception), "dm32.s6fw is not a Sentinel6 firmware update package.")

    def test_a_marker_that_comes_with_the_codec_is_refused(self):
        """The marker is counted again in the firmware with its codec."""
        donor = bytearray(program_chip())
        donor[0xC000 + 0x55000:0xC000 + 0x55000 + 19] = b"S6-PROFILE=RELEASE;"
        complete = bytearray(with_codec_bytes())
        complete[0x2000:0x2000 + 19] = b"S6-PROFILE=RELEASE;"
        with mock.patch.object(package, "VARIANTS", ("5w", "10w", "dm32")):
            package.make_with_pieces(self.path, bytes(complete), PIECES, "1.5.1", "dm32", "S6-1.5.1",
                                     "20270110120000", sign=signing.sign)
            pkg = package.load(self.path)
            with self.assertRaises(package.PackageError):
                pkg.with_codec(package.maker_firmware(bytes(donor), "dm32"))

    def test_the_address_of_a_uv390_is_refused(self):
        with self.assertRaises(package.PackageError):
            self.make(base=0x0800C000)

    def test_a_radio_type_that_is_not_offered(self):
        self.make()
        with mock.patch.object(package, "VARIANTS", ("5w", "10w")), self.assertRaises(package.PackageError) as stop:
            package.load(self.path)
        self.assertIn("not supported", str(stop.exception))

    def test_sent_through_the_loader(self):
        ticket = update.Ticket(self.make(), model.Identity(), None, None, b"")
        loader = Loader()
        update.send_cable(ticket, "sim", open_loader_link=lambda port: loader_link(loader))
        self.assertEqual(loader.image(), FIRMWARE)
        with self.assertRaises(update.UpdateError) as stop:
            update.send_cable(ticket, "sim", open_loader_link=lambda port: loader_link(Loader(silent=True)))
        self.assertIn("was not changed", str(stop.exception))
        with self.assertRaises(update.UpdateError) as stop:
            update.send_cable(ticket, "sim", open_loader_link=lambda port: loader_link(Loader(stop_at=5)))
        self.assertTrue(stop.exception.firmware_incomplete)


CODEC = bytes((i * 13 + 5) & 0xFF or 1 for i in range(3000))                   # made up: stands for the codec
PIECES = [[0x2000, 0x55000, 2000], [0x2800, 0x70000, 1000]]


def with_codec_bytes():
    data = bytearray(FIRMWARE)
    data[0x2000:0x2000 + 2000], data[0x2800:0x2800 + 1000] = CODEC[:2000], CODEC[2000:]
    return bytes(data)


def program_chip(codec=CODEC):
    """A made-up read of a program chip: 1 MB, the maker's firmware from 0xC000."""
    chip = bytearray(b"\xff" * 0x100000)
    chip[0xC000 + 0x55000:0xC000 + 0x55000 + 2000] = codec[:2000]
    chip[0xC000 + 0x70000:0xC000 + 0x70000 + 1000] = codec[2000:]
    return bytes(chip)


class CodecFromTheRadio(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.path = Path(self.folder.name) / "dm32.s6fw"
        patch = mock.patch.object(package, "VARIANTS", ("5w", "10w", "dm32"))
        patch.start()
        self.addCleanup(patch.stop)
        self.complete = with_codec_bytes()
        package.make_with_pieces(self.path, self.complete, PIECES, "1.5.1", "dm32", "S6-1.5.1", "20270110120000",
                                 sign=signing.sign)
        self.pkg = package.load(self.path)

    def test_the_package_holds_no_codec(self):
        self.assertFalse(self.pkg.complete)
        import zipfile
        stored = zipfile.ZipFile(self.path).read("firmware.bin")
        self.assertEqual(stored[0x2000:0x2000 + 2000].count(0), 2000)
        self.assertNotIn(CODEC[:64], stored)

    def test_the_codec_from_the_backup_of_the_program_chip(self):
        donor = package.maker_firmware(program_chip(), "dm32")
        done = self.pkg.with_codec(donor)
        self.assertTrue(done.complete)
        self.assertEqual(done.data, self.complete)

    def test_the_codec_from_the_makers_file(self):
        file = b"BFUV32-V2" + b"\xff" * 244 + b"END" + program_chip()[0xC000:]
        self.assertEqual(self.pkg.with_codec(package.maker_firmware(file, "dm32")).data, self.complete)

    def test_a_backup_with_another_codec_is_refused(self):
        other = program_chip(bytes(b ^ 1 for b in CODEC))
        with self.assertRaises(package.PackageError) as stop:
            self.pkg.with_codec(package.maker_firmware(other, "dm32"))
        self.assertIn("does not match its checksum", str(stop.exception))

    def test_a_file_that_is_neither(self):
        self.assertIsNone(package.maker_firmware(b"\x01" * 5000, "dm32"))
        self.assertIsNone(package.maker_firmware(program_chip(), "5w"))
        with self.assertRaises(package.PackageError):
            self.pkg.with_codec(b"\x01" * 5000)

    def test_firmware_with_no_codec_is_never_sent(self):
        ticket = update.Ticket(self.pkg, model.Identity(), None, None, b"")
        loader = Loader()
        with self.assertRaises(update.UpdateError) as stop:
            update.send_cable(ticket, "sim", open_loader_link=lambda port: loader_link(loader))
        self.assertIn("no voice codec", str(stop.exception))
        self.assertEqual(loader.state, 1)

    def test_pieces_that_are_not_correct(self):
        import json
        import zipfile
        for pieces in ([], [[0x2000, 0, 0]], [[0x2000, 0, 10 ** 7]], [[0, 0, 16]], [[0x2800, 0, 8], [0x2000, 0, 8]],
                       [[0x2000, -1, 8]], "x"):
            made = dict(self.pkg.manifest, codec={"pieces": pieces})
            text = (json.dumps(made, sort_keys=True) + "\n").encode()
            with zipfile.ZipFile(self.path, "w") as z:
                z.writestr("manifest.json", text)
                z.writestr("manifest.sig", signing.sign(text))
                z.writestr("firmware.bin", self.pkg.data)
            with self.assertRaises(package.PackageError, msg=pieces):
                package.load(self.path)

    def test_each_radio_type_has_one_way(self):
        """A UV390 package cannot name pieces, and a DM32 package cannot name a file of the Internet."""
        with self.assertRaises(package.PackageError):
            package.make_with_pieces(self.path, self.complete[:0x10000] + bytes(0x1000), [[0x2000, 0, 16]],
                                     "1.5.1", "5w", "x", "20270110120000", sign=signing.sign)
            package.load(self.path)


class StockBackup(unittest.TestCase):
    class Reader:
        def __init__(self, change=None):
            self.reads, self.change = [], change
            self.chips = {"program": program_chip(), "data": bytes(range(256)) * 16}

        def read(self, chip, report):
            self.reads.append(chip)
            data = self.chips[chip]
            report(len(data))
            if self.change == len(self.reads):
                data = data[:100] + b"\x00" + data[101:]
            return data

    def setUp(self):
        from s6cps.core import stockbackup
        self.sb = stockbackup
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        patch = mock.patch.object(stockbackup, "DATA_SIZE", 4096)      # a small chip for the tests
        patch.start()
        self.addCleanup(patch.stop)

    def test_two_identical_reads_are_saved(self):
        reader, seen = self.Reader(), []
        target = self.sb.take("Test radio", "dm32", reader, root=self.folder.name,
                              progress=lambda done, total, text: seen.append((done, total, text)))
        self.assertEqual(reader.reads, ["program", "data", "program", "data"])
        self.assertTrue(0.97 < seen[-1][0] / seen[-1][1] < 1)                # near the end, but not full: it is saved now
        description = self.sb.load(target)
        self.assertEqual([f["chip"] for f in description["files"]], ["program", "data"])
        self.assertEqual(self.sb.program_of(target), program_chip())
        if os.name == "posix":
            self.assertEqual(os.stat(target / "program-chip.bin").st_mode & 0o077, 0)

    def test_reads_that_differ_are_not_saved(self):
        for change in (3, 4):
            with self.assertRaises(self.sb.StockBackupError) as stop:
                self.sb.take("Test radio", "dm32", self.Reader(change), root=self.folder.name)
            self.assertEqual(str(stop.exception), self.sb.NOT_IDENTICAL)
        self.assertEqual(os.listdir(self.folder.name), [])

    def test_a_read_that_stops(self):
        reader = self.Reader()
        reader.chips["data"] = reader.chips["data"][:100]
        with self.assertRaises(self.sb.StockBackupError) as stop:
            self.sb.take("Test radio", "dm32", reader, root=self.folder.name)
        self.assertIn("not complete", str(stop.exception))
        self.assertEqual(os.listdir(self.folder.name), [])

    def test_a_damaged_backup_is_found(self):
        target = self.sb.take("Test radio", "dm32", self.Reader(), root=self.folder.name)
        (target / "data-chip.bin").write_bytes(b"x" * 4096)
        with self.assertRaises(self.sb.StockBackupError):
            self.sb.program_of(target)

    def test_the_backup_gives_the_codec_to_the_package(self):
        with mock.patch.object(package, "VARIANTS", ("5w", "10w", "dm32")):
            path = Path(self.folder.name) / "dm32.s6fw"
            package.make_with_pieces(path, with_codec_bytes(), PIECES, "1.5.1", "dm32", "S6-1.5.1",
                                     "20270110120000", sign=signing.sign)
            pkg = package.load(path)
        target = self.sb.take("Test radio", "dm32", self.Reader(), root=Path(self.folder.name) / "b")
        done = pkg.with_codec(package.maker_firmware(self.sb.program_of(target), "dm32"))
        self.assertEqual(done.data, with_codec_bytes())


class GuidedUpdate(unittest.TestCase):
    """The whole update of a DM32 with Sentinel6 firmware: backup, the loader, the start, the check."""

    def setUp(self):
        from s6cps import actions
        from s6cps.core import usbscan
        self.actions = actions
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        for target, name, value in ((package, "VARIANTS", ("5w", "10w", "dm32")), (usbscan, "CABLES", True)):
            patch = mock.patch.object(target, name, value)
            patch.start()
            self.addCleanup(patch.stop)
        names = mock.patch.dict(model.RADIO_TYPE, {"dm32": DM32.name})      # as when the DM32 is offered
        names.start()
        self.addCleanup(names.stop)
        self.radio = CableRadio(revision=b"S6-1.5.0", built=b"20270101120000")
        self.radio.put(0xE0, b"TEST\xff\xff\xff\xff" + bytes.fromhex("00001102"))
        path = Path(self.folder.name) / "dm32.s6fw"
        package.make(path, FIRMWARE, "1.5.1", "dm32", "S6-1.5.1", "20270110120000", sign=signing.sign)
        self.pkg = package.load(path)
        self.unit = cablelink.unit_of(self.radio.hardware_id)
        self.radios = {self.unit: {"variant": "dm32", "radio_id": 1102, "label": "Test"}}
        self.scan = lambda: model.ScanResult(devices=[
            model.Detected(model.CABLE, "COM7", 0x0403, 0x6001, port="COM7", usb_port="1-2")])
        self.loader = Loader()
        self.stages = []

    @staticmethod
    def loader_of(loader):
        return loader

    def run_update(self, loader=None, after=None, **more):
        loader = loader or self.loader
        open_link = lambda port: cable_radio.CableMemory(port, connection=self.radio)

        def answers(port):
            if after:
                after()
            return True
        return self.actions.update_run(
            self.pkg, stage=lambda name, ticket: self.stages.append(name), pause=lambda s: None, scan=self.scan,
            prepare={"radios": self.radios, "open_link": open_link, "backups_root": Path(self.folder.name) / "b"},
            send={"open_loader_link": lambda port: loader_link(self.loader_of(loader))},
            confirm={"radios": self.radios, "open_link": open_link},
            answers=answers, **more)

    def new_firmware(self):
        self.radio.revision, self.radio.built = b"S6-1.5.1", b"20270110120000"

    def test_the_whole_update(self):
        ticket, outcome = self.run_update(after=self.new_firmware)
        self.assertEqual(self.stages, list(self.actions.STAGES))
        self.assertEqual((ticket.port, self.loader.image(), outcome.changed), ("COM7", FIRMWARE, []))
        self.assertEqual(outcome.identity.firmware_revision, "S6-1.5.1")
        self.assertTrue((Path(ticket.backup_folder) / "firmware-update.log").exists())

    def test_the_radio_still_has_the_old_firmware(self):
        with self.assertRaises(self.actions.ActionError) as stop:
            self.run_update()
        self.assertIn("does not report the firmware", str(stop.exception))

    def test_nothing_is_sent_before_the_operator_continues(self):
        with self.assertRaises(self.actions.ActionError) as stop:
            self.run_update(started=lambda: False, wait_seconds=3)
        self.assertIn("No data was written", str(stop.exception))
        self.assertEqual((self.loader.state, self.stages), (1, ["backup", "mode"]))

    def test_not_in_update_mode(self):
        with self.assertRaises(self.actions.ActionError) as stop:
            self.run_update(loader=Loader(silent=True))
        self.assertIn("was not changed", str(stop.exception))
        self.assertFalse(getattr(stop.exception, "firmware_incomplete", False))

    def test_continue_too_early(self):
        """One click, the radio is not in the mode; a second click, and it is. The backup is made one time."""
        def update():
            with mock.patch.object(self, "loader_of", lambda loader: next(loaders)):
                return self.run_update(after=self.new_firmware, started=lambda: True)

        def recover():
            return self.recover(send={"open_loader_link": lambda port: loader_link(next(loaders))}, started=lambda: True)

        for run in (update, recover):       # after the update the radio has the new firmware already
            loaders = iter([Loader(silent=True), Loader()])
            self.stages.clear()
            ticket, _ = run()
            self.assertEqual([s for s in self.stages if s != "backup"], ["mode", "send", "mode", "send", "normal", "verify"])
            self.assertLessEqual(self.stages.count("backup"), 1)
            self.assertTrue(ticket.not_in_mode)

    def test_a_different_radio_in_the_mode_is_not_asked_again(self):
        with self.assertRaises(self.actions.ActionError) as stop:
            self.run_update(loader=Loader(name=b"BFUV99-V1"), started=lambda: True)
        self.assertIn("not a radio of this type", str(stop.exception))
        self.assertEqual(self.stages, ["backup", "mode", "send"])

    def test_a_package_for_another_radio_type(self):
        self.radios[self.unit]["variant"] = "5w"
        with self.assertRaises(self.actions.ActionError) as stop:
            self.run_update()
        self.assertEqual((self.loader.state, self.stages), (1, ["backup"]))


    def recover(self, loader=None, **more):
        options = dict(
            stage=lambda name, ticket: self.stages.append(name), pause=lambda s: None, scan=self.scan, radios=self.radios,
            send={"open_loader_link": lambda port: loader_link(loader or self.loader)},
            confirm={"open_link": lambda port: cable_radio.CableMemory(port, connection=self.radio)}, answers=lambda port: True)
        options.update(more)
        with mock.patch.dict(os.environ, {"S6CPS_HOME": self.folder.name}):
            return self.actions.recover_run(self.pkg, self.unit, **options)

    def test_an_update_that_stops_is_repeated_with_recover(self):
        with self.assertRaises(self.actions.ActionError) as stop:
            self.run_update(loader=Loader(stop_at=2))
        self.assertTrue(stop.exception.firmware_incomplete)
        self.assertIn("Put the radio in Firmware Update mode and update it again.", str(stop.exception))
        self.stages.clear()
        self.new_firmware()
        ticket, outcome = self.recover()
        self.assertEqual(self.stages, ["mode", "send", "normal", "verify"])
        self.assertEqual((self.loader.image(), ticket.recover, outcome.compared), (FIRMWARE, True, False))
        self.assertTrue(list((Path(self.folder.name) / "logs").glob("*.log")))

    def test_recover_sends_nothing_before_continue(self):
        with self.assertRaises(self.actions.ActionError) as stop:
            self.recover(started=lambda: False, wait_seconds=2)
        self.assertIn("No data was written", str(stop.exception))
        self.assertEqual((self.loader.state, self.stages), (1, ["mode"]))

    def test_recover_needs_the_cable_and_the_correct_profile(self):
        with self.assertRaises(self.actions.ActionError):
            self.recover(scan=lambda: model.ScanResult(devices=[]))
        self.radios[self.unit]["variant"] = "10w"
        with self.assertRaises(self.actions.ActionError) as stop:
            self.recover()
        self.assertIn("Wrong firmware", str(stop.exception))
        self.assertEqual((self.loader.state, self.stages), (1, []))


class Settings(unittest.TestCase):
    def test_what_the_dm32_uses(self):
        for name in ("apo_with_rf", "dmr_position", "filter_time", "gps", "timeout_beep", "screen_inverted", "crc_ignored",
                     "rx_agc"):
            self.assertTrue(tyt_og_settings.used(name, "dm32"), name)
        for name in ("temperature_offset", "large_text", "volume_indicator", "volume_color",
                     "mic_gain_fm", "last_talker_time"):
            self.assertFalse(tyt_og_settings.used(name, "dm32"), name)

    def test_the_name(self):
        self.assertEqual(DM32.name, "DM32 8W")
        self.assertIn("dm32", radio_types.OFFERED)


if __name__ == "__main__":
    unittest.main()
