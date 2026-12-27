# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The backup of a DM32 with the firmware of its maker, read through the start program of its
processor (core.stublink), against a made-up radio. No serial port is opened. Made-up data only."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import os
import sys
import tempfile
import unittest
import zlib
from datetime import datetime
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from s6cps.core import oglink, stockbackup, stublink                          # noqa: E402

SECTOR = 4096
SMALL = {"program": (0x04000000, None, 16 * SECTOR), "data": (0x140A0000, 18, 40 * SECTOR)}
WRITES = (0x03, 0x06, 0x08, 0x0A, 0x0B, 0x0C, 0x0E, 0x0F)       # requests of the helper that are not reads


def sum8(data):
    return sum(data) & 0xFF


def chip(seed, sectors):
    """Made-up content: plain sectors, a blank one, and one that packs well."""
    out = bytearray()
    for n in range(sectors):
        if n % 5 == 1:
            out += b"\xff" * SECTOR
        elif n % 5 == 2:
            out += bytes([seed + n & 0xFF]) * SECTOR
        else:
            out += bytes((i * (seed + n) + (i >> 8)) & 0xFF for i in range(SECTOR))
    return bytes(out)


class Radio:
    """A made-up DM32 as a serial port: off, then its start program, then the helper in its RAM."""

    def __init__(self, echo=False, late=False, deaf=False, damage=(), stale=None, drop_block=None, no_chip=False,
                 changing=False):
        self.chips = {0x04000000: bytearray(chip(3, 16)), 0x140A0000: bytearray(chip(7, 40))}
        self.echo, self.late, self.deaf, self.no_chip, self.changing = echo, late, deaf, no_chip, changing
        self.damage, self.stale, self.drop_block = set(damage), stale, drop_block
        self.state, self.out, self.box = "off", bytearray(), bytearray()
        self.ram, self.started_at, self.config = {}, None, None
        self.now, self.timeout, self.sent, self.ops, self.streams = 0.0, 0.1, bytearray(), [], 0
        self.rts = self.dtr = None

    def clock(self):
        return self.now

    def sleep(self, seconds):
        self.now += seconds

    def power_on(self):
        self.state = "rom-wait"
        self.out += b"\x00" + stublink.GREETING

    def reset_input_buffer(self):
        self.out.clear()

    def flush(self):
        pass

    def close(self):
        pass

    def read(self, n):
        if self.state == "off" and self.now >= 1.0 and not self.deaf:
            self.power_on()                     # the operator turns the radio on
        got = bytes(self.out[:n])
        del self.out[:n]
        if not got:
            self.now += self.timeout
        return got

    def write(self, data):
        data = bytes(data)
        self.sent += data
        if self.echo:
            self.out += data
        self.box += data
        while self.step():
            pass

    def step(self):
        box = self.box
        if self.state == "rom-wait":
            if len(box) < 4:
                return False
            del box[:4]
            if self.late:
                self.out += bytes.fromhex("00100003")       # it stopped waiting and starts the firmware
                self.state = "firmware"
            else:
                self.state = "rom"
            return True
        if self.state == "rom":
            if len(box) < 4:
                return False
            op, need = box[1], {0x18: 4 + 8 + 256, 0x1B: 4 + 4}.get(box[1], 4)
            if len(box) < need:
                return False
            frame = bytes(box[:need])
            del box[:need]
            if frame[0] != 2 or frame[3] != 3 or sum8(frame[4:]) != frame[2]:
                self.out += stublink.ROM_NO
            elif op == 0x18:
                block = len(self.ram)
                if self.drop_block == block:
                    self.drop_block = None      # lost one time: no answer
                    return True
                self.ram[int.from_bytes(frame[4:8], "big")] = frame[12:]
                self.out += stublink.ROM_OK
            elif op == 0x1B:
                self.started_at = int.from_bytes(frame[4:8], "big")
                self.out += stublink.ROM_OK
                self.state = "helper"
            return True
        if self.state == "helper":
            if len(box) < 6:
                return False
            n = box[2] << 8 | box[3]
            if len(box) < 6 + n:
                return False
            op, payload = box[1], bytes(box[6:6 + n])
            del box[:6 + n]
            self.ops.append(op)
            self.helper(op, payload)
            return True
        box.clear()
        return False

    def reply(self, status, body=b""):
        self.out += bytes([2, status, len(body) >> 8, len(body) & 0xFF, sum8(body), 3]) + body

    def helper(self, op, p):
        if op == 0x01:
            board, flags = self.config or (0, 0)
            body = (b"C7STUB" + bytes([8]) + (2048).to_bytes(2, "big") + (0x10000).to_bytes(4, "big") + bytes(4)
                    + bytes([board, flags]) + bytes(24))
            self.reply(5, body)
        elif op == 0x02:
            self.reply(5, (-int(self.now * 24e6) & 0xFFFFFFFF).to_bytes(4, "little"))
        elif op == 0x0D:
            self.config = (p[12], p[13])
            self.hz = int.from_bytes(p[:4], "big")
            self.reply(5)
        elif op == 0x05:
            self.reply(5, b"\xff\xff\xff" if self.no_chip else b"\x85\x20\x18")
        elif op == 0x07:
            base, at, count = int.from_bytes(p[:4], "big"), int.from_bytes(p[6:10], "big"), int.from_bytes(p[10:12], "big")
            body = b""
            for i in range(count):
                sector = bytes(self.chips[base][at + i * SECTOR:at + (i + 1) * SECTOR])
                body += zlib.crc32(sector).to_bytes(4, "big") + bytes([sector == b"\xff" * SECTOR])
            self.reply(5, body)
        elif op == 0x09:
            base, at, count, packed = int.from_bytes(p[:4], "big"), int.from_bytes(p[6:10], "big"), p[10], p[11]
            self.streams += 1
            for i in range(count):
                place = at + i * SECTOR
                sector = bytes(self.chips[base][place:place + SECTOR])
                crc = zlib.crc32(sector).to_bytes(4, "big")
                if self.stale == (base, place):             # a sector of another place, correct in itself
                    self.stale = None
                    sector = bytes(self.chips[base][0:SECTOR])
                    crc = zlib.crc32(sector).to_bytes(4, "big")
                if sector == b"\xff" * SECTOR:
                    method, data = 2, b""
                elif packed and len(set(sector)) == 1:      # one byte, then "the same 4095 times" in LZ4
                    method, data = 1, bytes([0x1F, sector[0], 1, 0]) + b"\xff" * 15 + bytes([251])
                else:
                    method, data = 0, sector
                if (base, place) in self.damage:
                    self.damage.discard((base, place))
                    data = data[:-1] + bytes([data[-1] ^ 1]) if data else data
                    crc = crc if data else bytes(4)
                self.reply(5, crc + bytes([method, len(data) >> 8, len(data) & 0xFF]) + data)
            if self.changing:
                self.chips[0x140A0000][5] ^= 1              # as the maker's firmware does at a power-on
        else:
            self.reply(0x0F)


def link_to(radio, **more):
    return stublink.StubLink("sim", connection=radio, clock=radio.clock, pause=radio.sleep, **more)


class Reader(unittest.TestCase):
    def setUp(self):
        patch = mock.patch.dict(stublink.CHIPS, SMALL)
        patch.start()
        self.addCleanup(patch.stop)

    def read_all(self, radio, **more):
        with link_to(radio, **more) as link:
            return link.read("program"), link.read("data")

    def test_both_chips(self):
        radio = Radio()
        program, data = self.read_all(radio)
        self.assertEqual((program, data), (chip(3, 16), chip(7, 40)))

    def test_the_helper_is_the_file_of_radiofoundry_and_is_loaded_whole(self):
        radio = Radio()
        self.read_all(radio)
        image = stublink.helper()
        self.assertEqual(b"".join(radio.ram[a] for a in sorted(radio.ram)), image)
        self.assertEqual((min(radio.ram), radio.started_at), (0x10000, 0x10000))
        self.assertEqual(image[0xA8:0xB0], b"\xff\x00\x00\x00" * 2)            # no pin is a light
        self.assertEqual(len(stublink.HELPER.read_bytes()), 8104)

    def test_no_radio_type_is_named_so_each_write_is_refused(self):
        radio = Radio()
        self.read_all(radio)
        self.assertEqual(radio.config, (0, 0))
        self.assertEqual(radio.hz, 24000000)

    def test_nothing_that_writes_is_ever_sent(self):
        radio = Radio(damage={(0x140A0000, 3 * SECTOR)}, stale=(0x04000000, 4 * SECTOR), drop_block=5)
        self.read_all(radio)
        self.assertFalse(set(radio.ops) & set(WRITES))
        self.assertEqual(set(radio.ops), {0x01, 0x02, 0x05, 0x07, 0x09, 0x0D})

    def test_the_first_bytes_are_the_answer_to_the_greeting(self):
        radio = Radio()
        self.read_all(radio)
        self.assertEqual(bytes(radio.sent[:4]), stublink.ANSWER)
        self.assertEqual(radio.sent.count(stublink.ANSWER), 1)

    def test_a_damaged_sector_is_read_again(self):
        radio = Radio(damage={(0x140A0000, 3 * SECTOR), (0x140A0000, 17 * SECTOR), (0x04000000, 0)})
        self.assertEqual(self.read_all(radio), (chip(3, 16), chip(7, 40)))

    def test_a_sector_of_another_place_is_found_by_the_last_check(self):
        radio = Radio(stale=(0x140A0000, 8 * SECTOR))
        self.assertEqual(self.read_all(radio)[1], chip(7, 40))

    def test_a_block_of_the_helper_that_is_lost_is_sent_again(self):
        radio = Radio(drop_block=7)
        self.assertEqual(self.read_all(radio)[0], chip(3, 16))

    def test_a_cable_that_sends_our_bytes_back(self):
        radio = Radio(echo=True)
        self.assertEqual(self.read_all(radio), (chip(3, 16), chip(7, 40)))

    def test_the_radio_is_never_turned_on(self):
        radio = Radio(deaf=True)
        with self.assertRaises(stublink.StubError) as stop:
            self.read_all(radio)
        self.assertEqual((str(stop.exception), bytes(radio.sent)), (stublink.NOT_STARTED, b""))

    def test_the_answer_came_too_late(self):
        radio = Radio(late=True)
        with self.assertRaises(stublink.StubError) as stop:
            self.read_all(radio)
        self.assertEqual(str(stop.exception), stublink.NOT_STARTED)             # the wait went on
        self.assertEqual(bytes(radio.sent), stublink.ANSWER)                    # nothing after it

    def test_a_radio_that_is_on_or_was_missed_is_caught_at_the_next_power_on(self):
        """Its start program was over before, or did not get the answer in time. Off and on again: found."""
        for before in (b"", b"\x00\xff\x7f", b"\x02\x24", bytes.fromhex("0002240003"), bytes.fromhex("00100003")):
            radio, found = Radio(), []
            radio.late = stublink.GREETING in before
            radio.out += before                                                 # with false bytes of the cable
            radio.state = "rom-wait" if radio.late else "firmware"
            step = radio.step

            def again(radio=radio, step=step):
                done = step()
                if radio.state == "firmware":
                    radio.box.clear()
                    radio.late, radio.state = False, "off"                      # the operator turns it off and on
                return done
            radio.step = again
            if radio.state == "firmware":
                radio.state = "off"
            self.assertEqual(self.read_all(radio, found=lambda: found.append(1)), (chip(3, 16), chip(7, 40)))
            self.assertEqual(found, [1])                                        # one time, for the good start only

    def test_the_answer_has_priority_only_during_the_wait(self):
        """The rest of the program must not delay the answer: the radio takes it for 48 ms."""
        for radio in (Radio(), Radio(deaf=True)):
            before, seen, real = sys.getswitchinterval(), set(), radio.read

            def read(n, radio=radio, real=real):
                if radio.state != "helper":
                    seen.add(round(sys.getswitchinterval(), 6))
                return real(n)
            radio.read = read
            try:
                self.read_all(radio)
            except stublink.StubError:
                pass
            self.assertIn(stublink.TURNS, seen)
            self.assertEqual(sys.getswitchinterval(), before)

    def test_the_wait_without_an_end(self):
        radio = Radio(deaf=True)
        with self.assertRaises(oglink.Canceled):
            self.read_all(radio, wait=None, canceled=lambda: radio.now > 1000)

    def test_cancel_while_it_waits(self):
        radio = Radio(deaf=True)
        with self.assertRaises(oglink.Canceled) as stop:
            self.read_all(radio, canceled=lambda: radio.now > 5)
        self.assertEqual(str(stop.exception), stublink.CANCELED)

    def test_a_chip_that_does_not_answer(self):
        with self.assertRaises(stublink.StubError) as stop:
            self.read_all(Radio(no_chip=True))
        self.assertEqual(str(stop.exception), stublink.NO_CHIP)

    def test_a_damaged_helper_file_is_not_loaded(self):
        radio = Radio()
        with mock.patch.object(stublink, "HELPER_SHA256", "00" * 32), self.assertRaises(stublink.StubError):
            self.read_all(radio)
        self.assertEqual(bytes(radio.sent), b"")

    def test_lz4(self):
        packed = bytes([0x1F, 0x41, 1, 0]) + b"\xff" * 15 + bytes([251])
        self.assertEqual(stublink.unpack_lz4(packed, 4096), b"A" * 4096)
        self.assertEqual(stublink.unpack_lz4(bytes([0x52]) + b"abcde" + bytes([5, 0, 0x50]) + b"fghij", 16),
                         b"abcde" + b"abcdea" + b"fghij")
        for bad in (bytes([0x10, 0x41, 9, 0]), bytes([0xF0])):
            with self.assertRaises((ValueError, IndexError)):
                stublink.unpack_lz4(bad, 4096)


class WholeBackup(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        for target, name, value in ((stockbackup, "DATA_SIZE", 40 * SECTOR),):
            patch = mock.patch.object(target, name, value)
            patch.start()
            self.addCleanup(patch.stop)
        patch = mock.patch.dict(stublink.CHIPS, {"program": (0x04000000, None, 0x100000), "data": SMALL["data"]})
        patch.start()
        self.addCleanup(patch.stop)

    def radio(self, **more):
        radio = Radio(**more)
        radio.chips[0x04000000] = bytearray(chip(3, 256))
        return radio

    def test_two_reads_in_one_power_on_are_saved(self):
        radio = self.radio()
        with link_to(radio) as link:
            target = stockbackup.take("Test radio", "dm32", link, root=self.folder.name)
        self.assertEqual(stockbackup.program_of(target), chip(3, 256))
        self.assertEqual((target / "data-chip.bin").read_bytes(), chip(7, 40))
        self.assertEqual(radio.sent.count(stublink.ANSWER), 1)

    def test_the_bar_moves_to_the_end(self):
        """The check after each read has its own text, each request of it moves the bar, and the bar is never full
        while work goes on (seen on a radio: "It is just sitting at 100%")."""
        radio, seen = self.radio(), []
        with link_to(radio) as link:
            stockbackup.take("Test radio", "dm32", link, root=self.folder.name,
                             progress=lambda done, total, text: seen.append((done / total, text, radio.ops.count(0x07))))
        texts = [text for n, (_, text, _) in enumerate(seen) if n == 0 or seen[n - 1][1] != text]
        self.assertEqual(texts, ["Reading radio (1 of 2)", "Checking the radio"] * 2
                         + ["Reading radio (2 of 2)", "Checking the radio"] * 2)
        places = [place for place, _, _ in seen]
        self.assertEqual(places, sorted(set(places)))                   # always on, never back
        self.assertTrue(0.97 < places[-1] < 1)
        checks = [asked for _, text, asked in seen if text == "Checking the radio"]
        self.assertEqual(checks, list(range(1, radio.ops.count(0x07) + 1)))

    def test_cancel_during_the_check(self):
        radio = self.radio()
        with link_to(radio, canceled=lambda: 0x07 in radio.ops) as link, self.assertRaises(oglink.Canceled):
            stockbackup.take("Test radio", "dm32", link, root=self.folder.name)
        self.assertEqual((radio.ops.count(0x07), os.listdir(self.folder.name)), (1, []))

    def test_a_radio_whose_memory_changes_is_not_saved(self):
        radio = self.radio(changing=True)
        with link_to(radio) as link, self.assertRaises(stockbackup.StockBackupError):
            stockbackup.take("Test radio", "dm32", link, root=self.folder.name)
        self.assertEqual(os.listdir(self.folder.name), [])


class Install(unittest.TestCase):
    """Install Sentinel6 Firmware for a DM32 with the firmware of its maker, all steps, made-up radios."""

    def setUp(self):
        import signing
        from pathlib import Path
        from cable_sim import CableRadio
        import test_dm32
        from s6cps import actions
        from s6cps.core import model, package, roster, usbscan
        from s6cps.devices import cable_radio
        self.t, self.actions, self.package = test_dm32, actions, package
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        root = Path(self.folder.name)
        offered = ("5w", "10w", "dm32")
        patches = [mock.patch.object(package, "VARIANTS", offered), mock.patch.object(roster, "VARIANTS", offered),
                   mock.patch.object(usbscan, "CABLES", True), mock.patch.object(stockbackup, "DATA_SIZE", 40 * SECTOR),
                   mock.patch.dict(model.RADIO_TYPE, {"dm32": "DM32 8W"}),
                   mock.patch.dict(stublink.CHIPS, {"program": (0x04000000, None, 0x100000), "data": SMALL["data"]}),
                   mock.patch.dict(os.environ, {"S6CPS_HOME": str(root / "home")})]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)
        package.make_with_pieces(root / "dm32.s6fw", test_dm32.with_codec_bytes(), test_dm32.PIECES, "1.5.1", "dm32",
                                 "S6-1.5.1", "20270110120000", sign=signing.sign)
        self.pkg = package.load(root / "dm32.s6fw")
        self.stock = Radio()                                    # the radio with the firmware of its maker
        self.stock.chips[0x04000000] = bytearray(test_dm32.program_chip())
        self.loader = test_dm32.Loader()
        self.new = CableRadio(revision=b"S6-1.5.1", built=b"20270110120000", mode="locked")
        self.scan = lambda: model.ScanResult(devices=[
            model.Detected(model.CABLE, "COM7", 0x0403, 0x6001, port="COM7", usb_port="1-2")])
        self.open_link = lambda port: cable_radio.CableMemory(port, connection=self.new)
        self.stages, self.radios, self.root = [], {}, root

    def install(self, **more):
        options = dict(
            stage=lambda name, ticket: self.stages.append(name), pause=lambda s: None, scan=self.scan,
            open_reader=lambda port: link_to(self.stock), take={"root": self.root / "backups"},
            send={"open_loader_link": lambda port: self.t.loader_link(self.loader)},
            confirm={"radios": self.radios, "open_link": self.open_link},
            answers=lambda port: True, codeplug=lambda ticket, outcome, number, progress: None)
        options.update(more)
        return self.actions.install_run_cable(self.pkg, "Test radio", **options)

    def test_all_steps(self):
        from s6cps.core import cablelink, roster
        ticket, outcome = self.install()
        self.assertEqual(self.stages, ["turn_on", "backup", "mode", "send", "normal", "verify", "codeplug"])
        self.assertEqual(self.loader.image(), self.t.with_codec_bytes())          # with the codec of this radio
        self.assertEqual(stockbackup.program_of(ticket.backup_folder), self.t.program_chip())
        profile = roster.load()[cablelink.unit_of(self.new.hardware_id)]
        self.assertEqual((profile["variant"], profile["label"]), ("dm32", "Test radio"))
        self.assertTrue(outcome.installed)
        self.assertFalse(set(self.stock.ops) & set(WRITES))

    def test_cancel_and_a_fault_in_the_backup(self):
        """Cancel: one sentence, one full stop. A fault: with its reason."""
        from s6cps.ui import words
        for deaf in (True, False):                              # in the wait, and while it reads
            self.stock = Radio(deaf=deaf)
            with self.assertRaises(oglink.Canceled) as stop:
                self.install(open_reader=lambda port: link_to(self.stock, wait=None,
                                                              canceled=lambda: self.stock.now > 2 or self.stock.streams > 1))
            self.assertEqual(str(stop.exception), words.CANCELED)
        self.stock = Radio(no_chip=True)
        with self.assertRaises(self.actions.ActionError) as stop:
            self.install()
        self.assertEqual(str(stop.exception), "Unable to read the radio: The memory of the radio does not answer. "
                                              "No data was written to the radio.")

    def test_a_radio_that_was_restored_gets_sentinel6_again(self):
        """Its Radio Profile stays, and the backup of this install is the newest one."""
        from s6cps.core import cablelink, restore_cable, roster
        backups = self.root / "backups"                         # two times: a test is faster than a second
        first, _ = self.install(take={"root": backups, "now": datetime(2027, 1, 10, 12)})
        unit = cablelink.unit_of(self.new.hardware_id)
        roster.note_restored(unit, "050", maker="Baofeng")
        self.radios.update(roster.load())
        self.loader, self.stages = self.t.Loader(), []
        self.stock.running = False
        self.stock = Radio()
        self.stock.chips[0x04000000] = bytearray(self.t.program_chip())
        second, outcome = self.install(take={"root": backups, "now": datetime(2027, 1, 10, 13)})
        self.assertTrue(outcome.installed)
        self.assertNotEqual(first.backup_folder, second.backup_folder)
        self.assertEqual({f for f, _ in restore_cable.backups_for(unit, self.root / "backups")},
                         {first.backup_folder, second.backup_folder})
        self.assertEqual([e["label"] for e in roster.load().values()], ["Test radio"])

    def test_the_last_step_gives_the_radio_its_radio_id(self):
        """The empty codeplug with the Radio ID, through the Write that each codeplug uses."""
        from s6cps.core import cablelink, roster, usbscan
        from s6cps.devices import cable_radio, tyt_og_template as tp
        with mock.patch.object(usbscan, "scan", self.scan), \
                mock.patch.object(cablelink, "open_port", lambda port: self.new):
            ticket, outcome = self.install(                     # the firmware of the package becomes a known release
                radio_id=2345, confirm={"radios": self.radios, "open_link": self.open_link},
                codeplug=lambda *step: self.actions._install_codeplug(*step, scan=self.scan, pause=self.new.sleep))
        self.assertEqual(self.stages[-1], "codeplug")
        self.assertEqual(outcome.radio_id, 2345)
        image = bytearray(b"\xff" * cable_radio.FIRST_MB)
        for start, end in cable_radio.CODEPLUG:
            image[start:end] = self.new.get(start, end - start)
        self.assertEqual(tp.radio_of(bytes(image))["radio_id"], 2345)
        profile = roster.load()[cablelink.unit_of(self.new.hardware_id)]
        self.assertFalse(profile.get("first_install"))

    def test_the_last_step_on_a_radio_that_never_says_no_codeplug(self):
        """The DM32 firmware 1.5.0 has no mark "no codeplug yet": after the install it answers as a normal
        radio whose codeplug place holds what the firmware of the maker left there."""
        from s6cps.core import cablelink, roster, usbscan
        from s6cps.devices import cable_radio, tyt_og_template as tp
        self.new.mode, self.new.takes_models = "normal", False
        for start, end in cable_radio.CODEPLUG:                 # made-up leftover data
            self.new.put(start, bytes((i * 7 + 3) % 251 for i in range(end - start)))
        with mock.patch.object(usbscan, "scan", self.scan), \
                mock.patch.object(cablelink, "open_port", lambda port: self.new):
            ticket, outcome = self.install(
                radio_id=2345, confirm={"radios": self.radios, "open_link": self.open_link},
                codeplug=lambda *step: self.actions._install_codeplug(*step, scan=self.scan, pause=self.new.sleep))
        image = bytearray(b"\xff" * cable_radio.FIRST_MB)
        for start, end in cable_radio.CODEPLUG:
            image[start:end] = self.new.get(start, end - start)
        self.assertEqual(tp.radio_of(bytes(image))["radio_id"], 2345)
        lists = tp.from_image(bytes(image))
        self.assertEqual([len(lists[name]) for name in ("channels", "zones", "contacts")], [0, 0, 0], lists.keys())
        self.assertFalse(roster.load()[cablelink.unit_of(self.new.hardware_id)].get("first_install"))

    def test_a_stopped_install_is_completed_later(self):
        """The firmware was sent and the radio did not answer: the rest is done later, nothing is sent again."""
        with self.assertRaises(self.actions.ActionError) as stop:
            self.install(answers=lambda port: False, wait_seconds=2)
        self.assertIn("The firmware was written to the radio.", str(stop.exception))
        note = self.actions.install_pending()
        self.assertEqual((note["name"], note["variant"]), ("Test radio", "dm32"))
        sent, self.stages = self.loader.image(), []
        self.loader.state = "closed"                            # a second send would fail
        ticket, outcome = self.actions.install_finish(
            stage=lambda name, ticket: self.stages.append(name), pause=lambda s: None, scan=self.scan,
            confirm={"radios": self.radios, "open_link": self.open_link},
            answers=lambda port: True, codeplug=lambda ticket, outcome, number, progress: None)
        self.assertEqual(self.stages, ["normal", "verify", "codeplug"])
        self.assertTrue(outcome.installed)
        self.assertEqual(self.loader.image(), sent)
        self.assertIsNone(self.actions.install_pending())

    def test_a_transfer_that_stops_is_sent_again(self):
        """The radio has no complete firmware: it cannot be read again, so the codec comes from its backup."""
        with self.assertRaises(self.actions.ActionError) as stop:
            self.install(send={"open_loader_link": lambda port: self.t.loader_link(self.t.Loader(stop_at=2))})
        self.assertTrue(stop.exception.firmware_incomplete)
        note = self.actions.install_pending()
        self.assertFalse(self.actions.install_was_sent(note))
        device = self.scan().devices[0]
        self.assertEqual(self.actions.install_pending_for(None, device), note)
        self.assertIsNone(self.actions.install_pending_for(None))
        self.stages = []
        ticket, outcome = self.actions.install_finish(
            stage=lambda name, ticket: self.stages.append(name), pause=lambda s: None, scan=self.scan,
            confirm={"radios": self.radios, "open_link": self.open_link},
            send={"open_loader_link": lambda port: self.t.loader_link(self.loader)},
            answers=lambda port: True, codeplug=lambda ticket, outcome, number, progress: None)
        self.assertEqual(self.stages, ["mode", "send", "normal", "verify", "codeplug"])
        self.assertEqual(self.loader.image(), self.t.with_codec_bytes())
        self.assertTrue(outcome.installed)
        self.assertIsNone(self.actions.install_pending())

    def test_a_loader_that_does_not_answer_leaves_no_note(self):
        with self.assertRaises(self.actions.ActionError) as stop:
            self.install(send={"open_loader_link": lambda port: self.t.loader_link(self.t.Loader(silent=True))})
        self.assertFalse(stop.exception.firmware_incomplete)
        self.assertIsNone(self.actions.install_pending())

    def test_the_stopped_install_waits_for_the_radio(self):
        with self.assertRaises(self.actions.ActionError):
            self.install(answers=lambda port: False, wait_seconds=2)
        with self.assertRaises(self.actions.ActionError) as stop:
            self.actions.install_finish(pause=lambda s: None, scan=self.scan, wait_seconds=2,
                                        answers=lambda port: False)
        self.assertIn("not in normal mode", str(stop.exception))
        self.assertIsNotNone(self.actions.install_pending())

    def test_the_codec_from_a_backup_on_this_computer(self):
        """Update Firmware and Recover later: the codec comes from the Pre-S6 Backup, no file is asked for."""
        ticket, _ = self.install()
        ready = self.actions._codec_from_backups(self.pkg, root=self.root / "backups")
        self.assertTrue(ready.complete)
        self.assertEqual(ready.data, self.t.with_codec_bytes())
        self.assertIsNone(self.actions._codec_from_backups(self.pkg, root=self.root / "none"))

    def test_a_radio_with_another_codec_gets_nothing(self):
        self.stock.chips[0x04000000][0xC000 + 0x55000] ^= 1
        with self.assertRaises(self.actions.ActionError) as stop:
            self.install()
        self.assertIn("does not match its checksum", str(stop.exception))
        self.assertIn("No data was written", str(stop.exception))
        self.assertEqual((self.loader.state, self.stages), (1, ["turn_on", "backup"]))

    def test_no_backup_no_install(self):
        self.stock.changing = True
        with self.assertRaises(self.actions.ActionError):
            self.install()
        self.assertEqual((self.loader.state, self.stages), (1, ["turn_on", "backup"]))

    def test_nothing_is_sent_before_the_operator_continues(self):
        with self.assertRaises(self.actions.ActionError) as stop:
            self.install(started=lambda: False, wait_seconds=2)
        self.assertEqual((self.loader.state, self.stages), (1, ["turn_on", "backup", "mode"]))


class InstallWindow(unittest.TestCase):
    """The install window for a radio on a programming cable."""

    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui import theme, update_dialog, words
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.dialog, self.words, self.colours = update_dialog, words, theme.DAY

    def test_recover_and_a_transfer_that_is_sent_again(self):
        from types import SimpleNamespace
        pkg = SimpleNamespace(text="Sentinel6 1.5.1", manifest={"built": "20270110120000"}, variant="dm32")
        for more, names in (({"recover_unit": "0" * 12}, self.words.RECOVER_CABLE_STEPS),
                            ({"install": None, "finish": "send"}, self.words.INSTALL_STEPS)):
            box = self.dialog.UpdateDialog(None, pkg, "Test radio", self.colours, confirm=("Q?", ["Line."], "Go"), **more)
            self.addCleanup(box.deleteLater)
            self.assertEqual(box.names, (self.words.CONFIRM_STEP,) + names)
            box.on_stage("mode")
            self.assertIn(self.words.procedure(self.words.CABLE_UPDATE_MODE), box.text.text())
            self.assertFalse(box.proceed.isHidden())
            box.on_stage("send")
            self.assertTrue(box.proceed.isHidden())
            self.assertEqual(box.mark_of(box.step_of["send"], box.step_of["send"], False)[0], "▸")
            self.assertEqual(box.text.text(), "The firmware is being sent to the radio.\n\n" + self.words.CABLE_CARE)
            box.on_stage("normal")
            self.assertEqual(box.text.text(), self.words.CABLE_STARTS)
            self.assertTrue(box.turn_on_timer.isActive())
            box.worker = mock.Mock(ticket=None)
            box.worker.cancel.is_set.return_value = False
            box.not_turned_on()                                 # it did not start by itself in 2 minutes
            self.assertEqual((box.text.text(), box.proceed.text(), box.proceed.isHidden()),
                             (self.words.CABLE_NOT_TURNED_ON, "Try Again", False))
            box.proceed.click()
            self.assertEqual((box.text.text(), box.proceed.isHidden(), box.mode_started.is_set()),
                             (self.words.CABLE_STARTS, True, False))
            box.on_stage("verify")
            self.assertEqual(box.text.text(), "The verification is in progress.\n\n" + self.words.CABLE_CARE)
            self.assertFalse(box.turn_on_timer.isActive())
            box.worker.ticket = SimpleNamespace(not_in_mode=True, port="COM7", backup_folder="/made/up")
            box.on_stage("mode")                                # Continue was clicked too early
            self.assertTrue(box.text.text().startswith("The radio is not in Firmware Update mode.\n\nPut the radio in"))
            self.assertTrue(box.proceed.isEnabled())
            self.assertNotIn("/made/up", box.text.text())       # the folder is in the result
            box.proceed.click()
            self.assertEqual((box.mode_is_on(), box.mode_is_on()), (True, False))       # one click, one try
            box.worker = None

    def test_the_steps(self):
        calls = []

        def run(pkg, name, stage, progress, canceled, started=None, radio_id=None, pause=None):
            calls.append((pkg, name, radio_id, started()))
            return None, None
        from types import SimpleNamespace
        pkg = SimpleNamespace(text="Sentinel6 1.5.1", manifest={"built": "20270110120000"}, variant="dm32")
        lines = self.words.install_lines_cable("Baofeng", "/made/up", 2345)
        with mock.patch.object(self.dialog.actions, "install_run_cable", run):
            box = self.dialog.UpdateDialog(None, pkg, "Test radio", self.colours,
                                           install=("dm32", "Test radio", 2345),
                                           confirm=(self.words.INSTALL_QUESTION[0], lines, "Install"))
            self.addCleanup(box.deleteLater)
            self.assertEqual(box.names[-len(self.words.INSTALL_STEPS):], self.words.INSTALL_STEPS)
            self.assertIn("The Baofeng firmware and the Baofeng codeplug are replaced.", box.text.text())
            self.assertIn(self.words.CABLE_PROMPTED, box.text.text())
            self.assertNotIn("TYT", box.text.text())
            self.assertEqual(box.first, "turn_on")
            box.on_stage("turn_on")
            self.assertIn("Turn off the radio. Then turn it on again.", box.text.text())
            self.assertEqual((box.bar.maximum(), box.bar_text.text()), (0, self.words.CABLE_WAITING))    # it moves
            self.assertTrue(box.proceed.isHidden())
            self.assertTrue(box.turn_on_timer.isActive())
            box.worker = mock.Mock()
            box.worker.cancel.is_set.return_value = False
            box.worker.ticket = None
            box.not_turned_on()                                 # the 2 minutes are over
            self.assertIn(self.words.CABLE_TURN_ON, box.text.text())
            self.assertEqual((box.proceed.text(), box.proceed.isHidden()), ("Try Again", False))
            box.proceed.click()
            self.assertEqual((box.text.text(), box.proceed.isHidden(), box.bar.maximum()),
                             (self.words.INSTALL_CABLE_TURN_ON, True, 0))
            self.assertFalse(box.mode_started.is_set())         # it is not the Continue of the next step
            box.not_turned_on()
            box.on_stage("backup")                              # found: also behind that text
            box.worker = None
            self.assertNotIn(self.words.CABLE_TURN_ON, box.text.text())
            self.assertIn("Do not disconnect the programming cable.", box.text.text())
            self.assertFalse(box.turn_on_timer.isActive())
            self.assertTrue(box.proceed.isHidden())
            box.on_stage("mode")                                # no ticket yet: still the cable texts
            self.assertIn(self.words.procedure(self.words.CABLE_UPDATE_MODE), box.text.text())
            self.assertFalse(box.proceed.isHidden())
            self.assertFalse(box.mode_started.is_set())
            box.proceed.click()
            self.assertTrue(box.mode_started.is_set())
            box.sequence(lambda *a: None, lambda *a: None, lambda: False)
        self.assertEqual(calls, [(pkg, "Test radio", 2345, True)])


if __name__ == "__main__":
    unittest.main()
