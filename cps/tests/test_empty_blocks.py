# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Less data on the cable: the radio says which codeplug blocks are empty (C C3), and after a
Write only the written blocks are read. The results must be the same as without it. Made-up radio, made-up data."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import os
import random
import struct
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from cable_sim import BLOCK, CableRadio
from s6cps.core import backup, cablelink, gate, model
from s6cps.devices import cable_radio, tyt_og
from test_cable_commands import AES, made_up_codeplug

QUESTION = b"C\xc3"
PLACES = cable_radio.MAP_BLOCKS


def images():
    """{name: {address: 4 KB}}: only the blocks that are not empty."""
    dice = random.Random(6)
    small = made_up_codeplug()
    return {"full": {a: dice.randbytes(BLOCK) for a in PLACES},
            "small": {a: small[a:a + BLOCK] for a in PLACES if small[a:a + BLOCK] != b"\xff" * BLOCK},
            "one byte in each second block": {a: b"\xff" * (BLOCK - 1) + b"\xfe" for a in PLACES[::2]},
            "empty": {}}


class Case(unittest.TestCase):
    def setUp(self):
        home = tempfile.TemporaryDirectory()
        self.addCleanup(home.cleanup)
        self.home = Path(home.name)
        patch = mock.patch.dict(os.environ, {"S6CPS_HOME": home.name})
        patch.start()
        self.addCleanup(patch.stop)

    @staticmethod
    def radio(blocks, says_empty=True):
        radio = CableRadio("dm32")
        for at, data in blocks.items():
            radio.put(at, data)
        radio.set_key(3, (4, AES))
        radio.says_empty = says_empty
        return radio

    @staticmethod
    def link(radio, session=True):
        link = cable_radio.CableMemory("sim", connection=radio)
        link.ask()
        if session:
            link.start_session()
        return link

    def read(self, radio):
        return backup.read_once(cable_radio.backup_parts(self.link(radio)))["flash-first-1mb.bin"]

    @staticmethod
    def asked(radio):
        return radio.requests.count(QUESTION)

    @staticmethod
    def reads(radio):
        """The places in the radio that were read, as addresses of a UV390."""
        out = []
        for r in radio.requests:
            if r[:2] == b"R\x01":
                out.append(struct.unpack(">L", r[2:6])[0] - radio.type.offset)
        return out

    def change(self, radio, operation, keep_backup=False, **more):
        ident = model.Identity(platform_code=radio.number, radio_type=radio.type.radio_type, variant_firmware="dm32",
                               unit=cablelink.unit_of(radio.hardware_id), settings_layout=tyt_og.KNOWN_MARK, radio_id=1102)
        rules = cable_radio.gate_rules()
        rules.identify = lambda link: (link.ask(), ident)[1]
        port = model.Detected(model.CABLE, "COM5", 0x1A86, 0x7523, port="COM5", usb_port="1-2")
        with mock.patch.object(gate, "check_identity", lambda *a: None), \
                mock.patch.object(gate.roster, "check", lambda found, radios: found):
            return gate.run(operation, rules, {}, write=True, scan=lambda: model.ScanResult(devices=[port]), keep_backup=keep_backup,
                            open_link=lambda name: cable_radio.CableMemory(name, connection=radio), pause=radio.sleep,
                            **more)


class Reading(Case):
    def test_the_same_bytes_with_and_without_the_question(self):
        for name, blocks in images().items():
            with self.subTest(name):
                old, new = self.radio(blocks, says_empty=False), self.radio(blocks)
                self.assertEqual(self.read(new), self.read(old))
                read = {a // BLOCK * BLOCK for a in self.reads(new)} & set(PLACES)
                self.assertEqual(read, set(blocks))             # each block with data is read, no other one
                self.assertEqual({a // BLOCK * BLOCK for a in self.reads(old)} & set(PLACES), set(PLACES))

    def test_an_answer_that_is_not_good_means_read_everything(self):
        blocks = images()["small"]
        right = self.read(self.radio(blocks, says_empty=False))

        def with_byte(n, value):
            return lambda full: full[:n] + bytes([value]) + full[n + 1:]
        bad = {"refused": lambda full: b"-", "no answer": lambda full: b"", "cut": lambda full: full[:11],
               "one byte only": lambda full: full[:1], "version": with_byte(2, 2), "count": with_byte(3, 51),
               "a different command": with_byte(1, 0xC0), "all empty": lambda full: full[:4] + b"\xff" * 14,
               "too long": lambda full: full + b"\xff" * 20,
               "bits that are not blocks": lambda full: full[:4] + b"\xff" * 7 + bytes(7)}
        for n in range(4, 18):                                  # each single bit of the two maps
            for bit in range(8):
                bad["byte %d bit %d" % (n, bit)] = lambda full, n=n, bit=bit: (
                    full[:n] + bytes([full[n] ^ 1 << bit]) + full[n + 1:])
        for name, change in bad.items():
            with self.subTest(name):
                radio = self.radio(blocks, says_empty=change)
                self.assertEqual(self.read(radio), right)
                if name != "too long":
                    self.assertEqual({a // BLOCK * BLOCK for a in self.reads(radio)} & set(PLACES), set(PLACES))

    def test_only_in_a_session(self):
        radio = self.radio({})
        self.assertEqual(self.link(radio, session=False).empty_blocks(), set())
        self.assertEqual(self.asked(radio), 0)

    def test_a_backup_asks_for_each_copy(self):
        """A block that is empty at the first copy and not at the second: no backup."""
        radio = self.radio(images()["small"])
        parts = cable_radio.backup_parts(self.link(radio))
        ident = model.Identity(unit=cablelink.unit_of(radio.hardware_id))
        self.assertTrue(backup.take(ident, parts, root=self.home / "b").folder.exists())
        self.assertEqual(self.asked(radio), 2)
        free = next(a for a in reversed(PLACES) if radio.get(a, BLOCK) == b"\xff" * BLOCK)
        read_keys = cable_radio.CableMemory._key_block      # the key table is read last: then this block gets data
        with mock.patch.object(cable_radio.CableMemory, "_key_block",
                               lambda link: (read_keys(link), radio.put(free, b"new"))[0]), \
                self.assertRaises(backup.BackupError) as e:
            backup.take(ident, parts, root=self.home / "b")
        self.assertIn("The 2 copies are not identical", str(e.exception))


class Writing(Case):
    def both(self, blocks, operation, **more):
        """The same change with and without the question. Returns the new radio and its report."""
        old, new = self.radio(blocks, says_empty=False), self.radio(blocks)
        first, second = self.change(old, operation, **more), self.change(new, operation, **more)
        self.assertEqual((first.written, first.left_alone, first.notes), (second.written, second.left_alone, second.notes))
        self.assertTrue(first.done and second.done)
        self.assertEqual(old.memory, new.memory)
        return new, second

    def test_a_write_and_a_restore_give_the_same_radio(self):
        target = made_up_codeplug()
        for name, blocks in images().items():
            for keep in (False, True):                          # a Write; a Restore, with its backup
                with self.subTest(name, keep_backup=keep):
                    self.both(blocks, lambda before: target if name != "small" else
                              before[:0xA0000] + b"changed" + before[0xA0007:], keep_backup=keep)

    def test_after_the_restart_only_the_written_blocks_are_read(self):
        radio = self.radio(images()["full"])
        self.change(radio, lambda before: before[:0xA0000] + b"changed" + before[0xA0007:])
        start = radio.requests.index(b"C\x06\x01")
        after = {a // BLOCK * BLOCK for a in self.reads(radio)[-4:]}
        late = [r for r in radio.requests[start:] if r[:2] == b"R\x01"]
        self.assertEqual((len(late), after), (4, {0xA0000}))

    def test_a_written_block_that_is_different_after_the_restart(self):
        radio = self.radio(images()["full"])
        restart = radio.power_cycle

        def lose():
            restart()
            radio.put(0xA0000, b"lost")
        radio.power_cycle = lose
        with self.assertRaises(gate.GateError) as e:
            self.change(radio, lambda before: before[:0xA0000] + b"changed" + before[0xA0007:])
        self.assertIn("is not the data that was written (1 of 1 parts)", str(e.exception))

    def test_a_block_that_becomes_empty(self):
        radio, report = self.both(images()["full"], lambda before: before[:0xA0000] + b"\xff" * BLOCK + before[0xA1000:])
        self.assertEqual((report.written, radio.get(0xA0000, BLOCK)), ([0xA0000], b"\xff" * BLOCK))

    def test_the_log_of_the_times_has_no_data(self):
        self.change(self.radio(images()["small"]), lambda before: before[:0xA0000] + b"changed" + before[0xA0007:])
        text = (self.home / "logs" / "step-times.log").read_text()
        for name in ("read the codeplug, ", "step: read", "step: write", "step: reset", "step: verify"):
            self.assertIn(name, text)
        self.assertNotIn("changed", text)


if __name__ == "__main__":
    unittest.main()
