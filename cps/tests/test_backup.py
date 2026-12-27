# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for Phase 2: backup, listing, roster. No radio, no USB."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import hashlib
import struct
import sys
import tempfile
import unittest
from datetime import date, datetime
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps import detect                                  # noqa: E402
from s6cps.core import backup, model, oglink, roster     # noqa: E402
from s6cps.devices import tyt_og, tyt_og_codeplug as cp  # noqa: E402

KEY = bytes(range(100, 132))            # stands for key material: must never come out of a listing
REGISTERS = bytes(256) + bytes([7]) * 256 + bytes(range(256))
UNIT = hashlib.sha256(REGISTERS).hexdigest()[:12]


def name16(text):
    return text.encode("ascii").ljust(16, b"\xff")


def freq(mhz):
    return bytes.fromhex("%08d" % round(mhz * 100000))[::-1]


def channel_record(name, rx, tx, dmr=True, cc=1, slot=1, contact=1, encrypt=0, tone=0xFFFF, wide=False):
    r = bytearray(56)
    r[0:16] = name16(name)
    r[16:20], r[20:24] = freq(rx), freq(tx)
    r[24] = 1 if dmr else 0
    struct.pack_into("<HH", r, 32, tone, tone)
    r[41] = encrypt
    r[44] = cc
    struct.pack_into("<H", r, 46, contact if dmr else 0)
    r[49] = 0x40 if slot == 2 else 0
    r[51] = 0x02 if wide else 0
    return bytes(r)


def made_up_image():
    """The first 1 MB of a small radio: three channels, a zone, a contact, a key block."""
    im = bytearray(b"\xff" * tyt_og.FIRST_MB)

    def put(at, data):
        im[at:at + len(data)] = data

    put(0x0080, bytes.fromhex("0040004860134017"))            # 400-480 and 136-174 MHz
    put(0x00E0, b"A\xff\xff\xff\xff\xff\xff\xff" + bytes.fromhex("00001102"))
    put(0x604B, struct.pack("<L", 0x4781))
    put(0x7540, name16("Fleet") + name16("Radio A"))
    put(0x3780, bytes([0x07]) + bytes(15))                    # channels 1 to 3 in use
    put(0x3790, channel_record("ENC", 446.00625, 446.00625, cc=1, slot=2, encrypt=3)
        + channel_record("CLEAR", 446.00625, 446.00625, encrypt=0xFF)
        + channel_record("Channel575", 462.575, 467.575, dmr=False, tone=0x8065, wide=True))
    put(0x8010, bytes([0x01]) + bytes(31))                    # zone 1 in use
    put(0x8030, name16("Test") + struct.pack("<80H", 1, 2, 3, *([0] * 77)))
    put(0xA7620, name16("TG 9990") + bytes.fromhex("00009990") + bytes([0, 0, 0, 0xFF]))
    put(0xAD620, bytes(76))                                   # no receive group lists
    block = bytearray(8 + 16 * 36)
    block[0:4], block[4], block[5] = b"AESK", 1, 3
    block[8:12] = bytes([1, 3, 0, 0])
    block[12:44] = KEY
    put(0x20000, b"OpenGD77" + b"\xff" * 4 + struct.pack("<LL", 7, len(block)) + bytes(block))
    return bytes(im)


class FakeLink:
    """Answers reads from an image and a set of registers. `flaky` returns
    one wrong byte in the second read of the flash."""

    def __init__(self, image, registers=REGISTERS, flaky=False):
        self.image, self.registers, self.flaky = image, registers, flaky
        self.bytes_read = 0

    def read(self, area, address, length):
        assert area == oglink.AREA_FLASH
        data = bytearray(self.image[address:address + length])
        second = self.bytes_read >= len(self.image)
        self.bytes_read += length
        if self.flaky and second and address == 0x5000:
            data[10] ^= 0x01
        return bytes(data)

    def read_once(self, area, address, length):
        assert area == oglink.AREA_SECURITY and (address, length) in ((0, 512), (2, 512))
        return self.registers[address * 256:address * 256 + 512].ljust(512, b"\x00")


def identity(unit=UNIT):
    return model.Identity(radio_type="tyt-mduv390-5w", variant_firmware="5w", radio_id=1102, unit=unit)


class Listing(unittest.TestCase):
    def setUp(self):
        self.lst = cp.listing(made_up_image())

    def test_radio(self):
        self.assertEqual((self.lst.radio_id, self.lst.radio_name), (1102, "A"))
        self.assertEqual(self.lst.boot_lines, ["Fleet", "Radio A"])
        self.assertEqual(self.lst.settings_layout, "0x4781")

    def test_channels(self):
        enc, clear, fm = self.lst.channels
        self.assertEqual((enc.number, enc.name, enc.mode, enc.rx_mhz), (1, "ENC", "DMR", 446.00625))
        self.assertEqual((enc.colour_code, enc.timeslot, enc.contact, enc.encryption), (1, 2, 1, "key 3"))
        self.assertEqual((clear.timeslot, clear.encryption), (1, "clear"))
        self.assertEqual((fm.mode, fm.rx_mhz, fm.tx_mhz, fm.wide), ("FM", 462.575, 467.575, True))
        self.assertEqual((fm.rx_tone, fm.tx_tone), ("DCS 065N", "DCS 065N"))

    def test_zones_contacts_keys(self):
        self.assertEqual([(z.number, z.name, z.channels) for z in self.lst.zones], [(1, "Test", [1, 2, 3])])
        self.assertEqual([(c.number, c.name, c.call_id, c.call_type) for c in self.lst.contacts],
                         [(1, "TG 9990", 9990, "group")])
        self.assertEqual(self.lst.group_lists, 0)
        self.assertEqual(self.lst.problems, [])

    def test_no_key_bytes_come_out(self):
        everything = repr(self.lst.to_dict()) + "\n".join(cp.lines(self.lst))
        self.assertNotIn(KEY.hex(), everything)
        self.assertNotIn(repr(KEY), everything)
        self.assertNotIn(KEY.hex()[:16], everything)

    def test_tones(self):
        self.assertIsNone(cp.tone(0xFFFF))
        self.assertEqual(cp.tone(0x0885), "88.5 Hz")
        self.assertEqual(cp.tone(0xC023), "DCS 023I")

    def test_dangling_references_are_reported(self):
        im = bytearray(made_up_image())
        im[0x3780] = 0x03                                    # channel 3 no longer in use
        lst = cp.listing(bytes(im))
        self.assertTrue(any("Zone 1" in p and "3" in p for p in lst.problems))

    def test_leftover_font_data_is_counted_not_listed(self):
        im = bytearray(made_up_image())
        junk = bytes.fromhex("67c07000a8a0aec028802aa02ce00000")
        im[0x9B1B0:0x9B1B0 + 16] = junk                       # bank 2 "in use" bits, as read from A
        im[0x9B1C0:0x9B1C0 + 128 * 56] = (junk * 448)[:128 * 56]
        im[0xA7620 + 508 * 24:0xA7620 + 509 * 24] = bytes.fromhex("24802880d080000013e0fa0013e0fa80148078800000 3f80")
        im[0xAD620:0xAD624] = bytes.fromhex("00400040")
        lst = cp.listing(bytes(im))
        self.assertEqual([c.number for c in lst.channels], [1, 2, 3])
        self.assertEqual([c.number for c in lst.contacts], [1])
        self.assertEqual(lst.group_lists, 0)
        self.assertEqual(set(lst.leftovers), {"channels", "contacts", "RX Group Lists"})
        self.assertEqual(lst.problems, [])
        text = "\n".join(cp.lines(lst))
        self.assertIn("Not shown", text)
        self.assertIn("The next Write removes it.", text)

    def test_blank_radio(self):
        lst = cp.listing(b"\xff" * tyt_og.FIRST_MB)
        self.assertEqual((lst.radio_id, lst.zones, lst.contacts), (None, [], []))


class Backup(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / "backups"
        self.image = made_up_image()

    def tearDown(self):
        self.tmp.cleanup()

    def take(self, link, ident=None, now=datetime(2026, 12, 11, 22, 0, 0)):
        return backup.take(ident or identity(), tyt_og.backup_parts(link), root=self.root, now=now)

    def test_saved_and_read_back(self):
        seen = []
        result = backup.take(identity(), tyt_og.backup_parts(FakeLink(self.image)), root=self.root,
                             now=datetime(2026, 12, 11, 22, 0, 0),
                             progress=lambda done, total, text: seen.append((done, total)))
        self.assertEqual(result.folder, self.root / ("id-1102-" + UNIT) / "2026-12-11-220000")
        self.assertEqual((result.folder / "flash-first-1mb.bin").read_bytes(), self.image)
        self.assertEqual((result.folder / "factory-data.bin").read_bytes(), REGISTERS)
        self.assertEqual(seen[-1], (2 * (tyt_og.FIRST_MB + 768),) * 2)
        again = backup.load(result.folder)
        self.assertEqual(again.manifest["radio"]["radio_id"], 1102)
        self.assertTrue(again.manifest["read_twice"])
        self.assertEqual(again.data["flash-first-1mb.bin"], self.image)
        self.assertEqual([f for f, _ in backup.find(self.root, UNIT)], [result.folder])
        self.assertEqual(backup.find(self.root, "someone-else"), [])

    def test_read_reads_one_time_and_saves_nothing(self):
        from s6cps.ui import words
        link = FakeLink(self.image)
        seen = []
        data = backup.read_once(tyt_og.backup_parts(link), lambda done, total, text: seen.append((done, total, text)))
        self.assertEqual(data, {"flash-first-1mb.bin": self.image})
        self.assertEqual(link.bytes_read, tyt_og.FIRST_MB)                    # one time, not two
        self.assertEqual(seen[-1], (tyt_og.FIRST_MB, tyt_og.FIRST_MB, "Reading codeplug"))
        self.assertFalse(self.root.exists())
        self.assertEqual(cp.listing(data["flash-first-1mb.bin"]).radio_id, 1102)
        manifest = {"taken": "2026-12-12T14:05:00", "radio": {"radio_id": 1102, "label": "A"}}
        self.assertEqual(words.read_headline(manifest),
                         "Codeplug read from radio 1102 (A), 12 December 2026, 14:05:00")

    def test_a_read_that_is_too_short(self):
        parts = [backup.Part("flash-first-1mb.bin", "codeplug", 8192, lambda report: bytes(5000))]
        with self.assertRaises(backup.BackupError) as e:
            backup.read_once(parts)
        self.assertIn("Then read the radio again.", str(e.exception))

    def test_two_reads_that_differ_save_nothing(self):
        with self.assertRaises(backup.BackupError) as e:
            self.take(FakeLink(self.image, flaky=True))
        self.assertIn("0x005000", str(e.exception))
        self.assertEqual(backup.find(self.root), [])
        self.assertFalse(self.root.exists() and any(self.root.rglob("*.bin")))

    def test_radio_changed_on_the_way(self):
        with self.assertRaises(backup.BackupError):
            self.take(FakeLink(self.image), identity(unit="000000000000"))
        self.assertEqual(backup.find(self.root), [])

    def test_damaged_backup_is_refused(self):
        result = self.take(FakeLink(self.image))
        f = result.folder / "flash-first-1mb.bin"
        f.chmod(0o600)
        data = bytearray(f.read_bytes())
        data[123] ^= 0xFF
        f.write_bytes(bytes(data))
        with self.assertRaises(backup.BackupError):
            backup.load(result.folder)

    def test_differences(self):
        a = bytes(20000)
        b = bytearray(a)
        b[5], b[4097], b[16000] = 1, 1, 1
        self.assertEqual(backup.differences(a, bytes(b)), [(0, 8192), (12288, 16384)])


class Roster(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.file = Path(self.tmp.name) / "roster.json"

    def tearDown(self):
        self.tmp.cleanup()

    def test_add_and_agree(self):
        roster.add(identity(), "5w", "A", path=self.file, today=date(2026, 12, 11))
        radios = roster.load(self.file)
        self.assertEqual(radios[UNIT]["variant"], "5w")
        i = identity()
        i.notes.append(roster.TYPE_NOTE + ". The radio cannot confirm it.")
        roster.check(i, radios)
        self.assertEqual((i.in_roster, i.label, i.variants_agree, i.problems), (True, "A", True, []))
        self.assertEqual(i.notes, [])

    def test_wrong_image_on_a_radio_on_record(self):
        roster.add(identity(), "10w", "C", path=self.file)
        i = roster.check(identity(), roster.load(self.file))
        self.assertIsNone(i.radio_type)
        self.assertIn("Wrong firmware", i.problems[0])
        self.assertIn("UV390 10W radio", i.problems[0])

    def test_not_on_record(self):
        i = roster.check(identity(), {})
        self.assertIs(i.in_roster, False)
        self.assertEqual(i.radio_type, "tyt-mduv390-5w")
        self.assertTrue(any("Save Radio Profile" in n for n in i.notes))

    def test_needs_a_fingerprint(self):
        with self.assertRaises(ValueError):
            roster.add(identity(unit=None), "5w", path=self.file)
        with self.assertRaises(ValueError):
            roster.add(identity(), "7w", path=self.file)

    def test_describe_turns_red_on_a_mismatch(self):
        from test_identify import FakeRadio
        scan = model.ScanResult(devices=[model.Detected(model.OUR_FIRMWARE, "/dev/ttyACM0", 0x1FC9, 0x0094,
                                                        port="/dev/ttyACM0")])
        radio = FakeRadio()
        unit = tyt_og.identify(radio).unit
        st = detect.describe(scan, open_link=lambda port: radio, radios={unit: {"variant": "10w", "label": "C"}})
        self.assertEqual(st.state, detect.PROBLEM)
        self.assertEqual(st.headline, "Wrong firmware on this radio")
        st = detect.describe(scan, open_link=lambda port: radio, radios={unit: {"variant": "5w", "label": "A"}})
        self.assertEqual((st.state, st.identity.label), (detect.OK, "A"))


class Hint(unittest.TestCase):
    def test_factory_byte_that_disagrees_is_a_note_only(self):
        from test_identify import FakeRadio
        radio = FakeRadio()
        regs = bytearray(radio.registers)
        regs[512 + tyt_og.HINT_OFFSET] = 0x01                 # as on our 10 W radio
        radio.registers = bytes(regs)
        i = tyt_og.identify(radio)
        self.assertEqual(i.radio_type, "tyt-mduv390-5w")
        self.assertEqual(i.problems, [])
        text = ("This radio looks like a UV390 10W radio, but it has the UV390 5W firmware on it. "
                "Check the label before you transmit.")
        self.assertIn(text, i.notes)
        self.assertEqual(tyt_og.looks_like_text(i), text)

        # Once the radio has a profile, the profile settles it and the note goes.
        agreed = roster.check(tyt_og.identify(radio), {i.unit: {"variant": "5w", "label": "A"}})
        self.assertFalse(any("looks like" in n for n in agreed.notes))
        self.assertEqual(tyt_og.looks_like_text(agreed), "")
        wrong = roster.check(tyt_og.identify(radio), {i.unit: {"variant": "10w"}})
        self.assertFalse(any("looks like" in n for n in wrong.notes))
        self.assertTrue(any("Wrong firmware" in p for p in wrong.problems))


class FullSkipsLastHeard(unittest.TestCase):
    """backup --full never asks for the Last Heard ring."""

    def test_the_ring_is_not_read(self):
        asked = []

        class Link:
            def read(self, area, address, length):
                asked.append((address, length))
                return bytes([address >> 16 & 0xFF]) * length

        part = tyt_og.backup_parts(Link(), full=True)[0]
        data = part.read(lambda n: None)
        first, last = tyt_og.LAST_HEARD
        self.assertEqual(len(data), tyt_og.FULL_CHIP)
        self.assertFalse([a for a, n in asked if a <= last and a + n > first])
        self.assertEqual(data[first:last + 1], b"\xff" * 0x10000)
        self.assertEqual(data[first - 1], 0x80)
        self.assertEqual(data[last + 1], 0x82)
        self.assertEqual(part.not_read, ((first, last),))

    def test_a_normal_backup_skips_nothing(self):
        self.assertEqual(tyt_og.backup_parts(object())[0].not_read, ())


if __name__ == "__main__":
    unittest.main()
