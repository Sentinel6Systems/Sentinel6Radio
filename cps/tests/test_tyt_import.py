# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Import TYT Codeplug: a file of the TYT CPS becomes a codeplug. All data here is made up."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
sys.path.insert(0, str(Path(__file__).resolve().parent))

from s6cps.core.channel_import import ImportProblem                       # noqa: E402
from s6cps.devices import tyt_cps_file as tyt, tyt_og_codeplug as cp      # noqa: E402
from s6cps.devices import tyt_og_settings as st, tyt_og_template as tp    # noqa: E402
from s6cps.ui import words                                                # noqa: E402
from test_backup import made_up_image                                     # noqa: E402

SCANS = 0x18860                             # the scan lists of a TYT codeplug: the import does not use them
KEY = bytes(range(0xA1, 0xB1))              # a made-up key: it must never come out of the file


def name(text, size=16):
    return text.encode("utf-16-le").ljust(size * 2, b"\x00")


class File:
    """A made-up TYT CPS file."""

    def __init__(self, model=b"MD-UV390"):
        self.model = model
        self.image = bytearray(b"\xff" * 0xD0000)
        for at, size in ((tyt.GROUPS, 96 * 250), (tyt.ZONES, 64 * 250), (SCANS, 104 * 250),
                         (tyt.ZONES_MORE, 224 * 250)):
            self.image[at:at + size] = bytes(size)
        for at in range(*tyt.KEYS, 16):
            self.put(at, KEY)
        self.put(0x2040, name("HELLO", 10) + name("TEST", 10))
        self.put(0x2080, b"\xfe\x7f\xef")               # LEDs on, tones on, talk permit Digital, text
        self.put(0x2084, struct.pack("<L", 1101))
        self.put(0x2095, b"\x03")                       # 15 s
        self.put(0x20AB, bytes([(7 << 3) | 7]))         # UTC-5
        self.put(0x20B0, name("ALPHA UNIT 1"))
        self.put(0x2102, bytes([14, 5, 4, 13]))         # Scan, Monitor, Power Select, Talkaround

    def put(self, at, data):
        self.image[at:at + len(data)] = data

    def channel(self, n, text, rx, tx=None, digital=False, **more):
        r = bytearray(64)
        bcd = lambda mhz: bytes.fromhex("%08d" % round(mhz * 100000))[::-1]
        r[0] = 0x60 | (2 if digital else 1) | more.get("width", 0) << 2
        r[1] = more.get("cc", 1) << 4 | (8 if more.get("slot") == 2 else 4) | (2 if more.get("rx_only") else 0)
        r[2] = 0x30 if more.get("encrypted") else 0
        r[4] = more.get("admit", 0) << 6 | 0x24
        r[5] = 0xC0 | (4 if more.get("encrypted") else 0)
        r[6:8] = struct.pack("<H", more.get("contact", 0))
        r[8] = more.get("tot", 4)
        r[12] = more.get("group", 0)
        r[16:20], r[20:24] = bcd(rx), bcd(tx or rx)
        r[24:28] = struct.pack("<HH", more.get("rx_tone", 0xFFFF), more.get("tx_tone", 0xFFFF))
        r[30] = 0x0C | more.get("power", 3)
        r[32:64] = name(text)
        self.put(tyt.CHANNELS + (n - 1) * 64, r)

    def contact(self, n, text, call_id, kind=1):
        self.put(tyt.CONTACTS + (n - 1) * 36, call_id.to_bytes(3, "little") + bytes([0xC0 | kind]) + name(text))

    def group(self, n, text, *contacts):
        self.put(tyt.GROUPS + (n - 1) * 96, name(text) + struct.pack("<%dH" % len(contacts), *contacts))

    def zone(self, n, text, upper=(), lower=()):
        upper = list(upper) + [0] * (64 - len(upper))
        self.put(tyt.ZONES + (n - 1) * 64, name(text) + struct.pack("<16H", *upper[:16]))
        self.put(tyt.ZONES_MORE + (n - 1) * 224, struct.pack("<48H", *upper[16:])
                 + struct.pack("<%dH" % len(lower), *lower))

    def scan(self, n, text, channels, first=0xFFFF, sample=8):
        self.put(SCANS + (n - 1) * 104, name(text) + struct.pack("<3H", first, 0xFFFF, 0xFFFF)
                 + bytes([0xF1, 0x14, sample, 0xFF]) + struct.pack("<%dH" % len(channels), *channels))

    def data(self):
        head = b"DfuSe".ljust(0x125, b"\x00") + self.model.ljust(16, b"\x00")
        return (head.ljust(0x225, b"\xff") + bytes(self.image[:0x40000]) + b"UFD".ljust(16, b"\x00")
                + bytes(self.image[0x40000:]))

    def read(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "made-up.rdt"
            path.write_bytes(self.data())
            return tyt.read(path)

    def result(self):
        return tyt.convert(self.read())


def full():
    f = File()
    f.channel(1, "FM ONE", 146.52, 147.12, width=2, rx_tone=0x0885, tx_tone=0x8023, power=0, admit=2)
    f.channel(2, "FM TWO", 446.0, rx_tone=0xC065, power=2, rx_only=True)
    f.channel(5, "DMR ONE", 441.0, 446.0, digital=True, cc=7, slot=2, contact=3, group=2, admit=3, encrypted=True,
              tot=37)
    f.contact(1, "Unused", 91)
    f.contact(3, "Local Group Long", 3100)
    f.contact(4, "Friend", 1002, kind=2)
    f.group(2, "Groups", 3, 4)
    f.zone(1, "Home", upper=[5, 1], lower=[1, 2])
    f.scan(1, "Scan One", [2])
    return f


class ReadTheFile(unittest.TestCase):
    def test_the_keys_are_never_read(self):
        for at, size in tyt.PARTS:
            self.assertTrue(at + size <= tyt.KEYS[0] or at >= tyt.KEYS[1])
        parts = full().read()
        self.assertFalse(any(KEY[:4] in part for part in parts.values()))
        self.assertNotIn(KEY[:4].hex(), repr(tyt.convert(parts)))

    def test_files_that_are_refused(self):
        good = File().data()
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "x.rdt"
            for data, said in ((b"", "not a codeplug file"), (good[:-1], "not a codeplug file"),
                               (b"X" + good[1:], "not a codeplug file"),
                               (File(b"MD-2017").data(), "for the MD-2017"), (good, "has no channels")):
                path.write_bytes(data)
                with self.assertRaises(ImportProblem) as e:
                    tyt.convert(tyt.read(path))
                self.assertIn(said, str(e.exception))
            with self.assertRaises(ImportProblem):
                tyt.read(Path(folder) / "none.rdt")


class IntoACodeplug(unittest.TestCase):
    def setUp(self):
        self.result = full().result()
        self.lists = self.result.lists

    def test_channels(self):
        one, two, dmr = self.lists["channels"]
        self.assertEqual((one["name"], one["mode"], one["rx_mhz"], one["tx_mhz"], one["wide"], one["rx_tone"],
                          one["tx_tone"], one["power_level"], one["admit"], one["tot"]),
                         ("FM ONE", "FM", 146.52, 147.12, True, "88.5 Hz", "DCS 023N", 3, 1, 4))
        self.assertEqual((two["wide"], two["rx_tone"], two["tx_tone"], two["power_level"], two["rx_only"]),
                         (False, "DCS 065I", None, 6, True))
        self.assertEqual((dmr["number"], dmr["mode"], dmr["colour_code"], dmr["timeslot"], dmr["contact"],
                          dmr["group_list"], dmr["admit"], dmr["tot"], dmr["power_level"]),
                         (3, "DMR", 7, 2, 2, 1, 2, 37, cp.POWER_TOP))

    def test_encryption_is_off_and_the_user_is_told(self):
        self.assertEqual(self.lists["channels"][2]["encryption"], "clear")
        self.assertEqual(self.result.encrypted, ["DMR ONE"])
        self.assertTrue(any("Encryption is now off" in line and "DMR ONE" in line
                            for line in words.tyt_import_lines(self.result)))

    def test_contacts_and_groups(self):
        self.assertEqual([(c["number"], c["name"], c["call_id"], c["call_type"]) for c in self.lists["contacts"]],
                         [(1, "Unused", 91, "group"), (2, "Local Group Lon", 3100, "group"),
                          (3, "Friend", 1002, "private")])
        self.assertEqual(self.lists["rx_group_lists"], [{"number": 1, "name": "Groups", "contacts": [2, 3]}])
        self.assertEqual(self.result.renamed, 1)

    def test_zones_and_no_scan_lists(self):
        p1, sample = cp.SCAN_DEFAULT
        self.assertEqual(self.lists["zones"], [
            {"number": 1, "name": "Home", "channels": [3, 1, 2], "p1": p1, "sample": sample}])
        self.assertFalse(any(c["zone_skip"] for c in self.lists["channels"]))
        self.assertIn("scan lists", words.tyt_import_lines(self.result)[-2])

    def test_it_can_be_written(self):
        self.assertEqual(tp.problems(self.lists), [])
        again = tp.from_image(tp.apply(self.lists, made_up_image()))
        self.assertTrue(tp.same(again, self.lists))

    def test_settings(self):
        self.assertEqual(self.result.settings, {
            "write": False, "leds": True, "welcome_1": "HELLO", "welcome_2": "TEST", "backlight_timeout": 15,
            "tx_beep": 1, "sb1_short": 2, "sb1_long": 1, "sb2_long": 3})
        self.assertEqual(st.problems(dict(self.result.settings, write=True)), [])
        f = full()
        f.put(0x2081, b"\x7b")                          # all tones off
        f.put(0x2082, b"\xff")                          # a picture at the start
        off = f.result().settings
        self.assertEqual((off["key_beep"], off["tx_beep"], off["rx_beep"], "welcome_1" in off), (False, 0, 0, False))

    def test_radio_id_is_not_written_by_itself(self):
        self.assertEqual(self.result.radio, {"radio_id": 1101, "alias": "ALPHA UN", "write": False})


class InTheWindow(unittest.TestCase):
    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        home = mock.patch.dict(os.environ, {"S6CPS_HOME": folder.name})
        home.start()
        self.addCleanup(home.stop)
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui import app, template_form
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.widgets = QtWidgets
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.addCleanup(template_form.POWER_VARIANT.__setitem__, 0, template_form.POWER_VARIANT[0])
        with mock.patch.object(app.Watcher, "start"):   # no search for radios
            self.window = app.Window()
        self.addCleanup(self.window.deleteLater)
        self.path = Path(folder.name) / "made-up.rdt"
        self.path.write_bytes(full().data())

    def test_the_codeplug_is_displayed_and_not_saved(self):
        page = self.window.template_page
        with mock.patch.object(self.widgets.QFileDialog, "getOpenFileName", return_value=(str(self.path), "")), \
                mock.patch.object(self.widgets.QDialog, "exec", return_value=1):
            self.window.commands["import_tyt"].trigger()
        self.assertEqual(len(page.template["channels"]), 3)
        self.assertEqual(page.describe(), "Imported from made-up.rdt, not saved")
        self.assertTrue(page.can_save)
        self.assertEqual((page.radio_id.text(), page.radio_write.isChecked(), page.settings_write.isChecked()),
                         ("1101", False, False))
        # A setting that the file does not have is "From Radio", and a Write keeps the radio's value.
        self.assertEqual(page.setting_boxes["scan_mode"].currentIndex(), -1)
        self.assertEqual(page.setting_boxes["scan_mode"].placeholderText(), "From Radio")
        self.assertEqual(page.setting_boxes["backlight_timeout"].currentText(), "15 s")
        image = bytearray(made_up_image())
        struct.pack_into("<L", image, st.ADDR, st.KNOWN_LAYOUT)
        image[st.ADDR + 84] = 2                         # Scan Mode: Stop
        after = st.settings_of(st.apply_settings(dict(page.template["settings"], write=True), bytes(image)))
        self.assertEqual((after["scan_mode"], after["backlight_timeout"]), (2, 15))


class Limits(unittest.TestCase):
    def test_a_long_zone_and_too_many_zones(self):
        f = File()
        for n in range(1, 71):
            f.channel(n, "CH %d" % n, 440 + n / 40)
        f.zone(1, "A Zone With Name", upper=range(1, 41), lower=range(41, 71))
        for n in range(2, 20):
            f.zone(n, "Zone %d" % n, upper=[n])
        r = f.result()
        self.assertEqual([(z["name"], len(z["channels"])) for z in r.lists["zones"][:3]],
                         [("A Zone With Name", 32), ("A Zone With Na 2", 32), ("A Zone With Na 3", 6)])
        self.assertEqual(len(r.lists["zones"]), tp.ZONES_MAX)
        self.assertEqual(len(r.no_room["zones"]), 5)
        self.assertEqual(tp.problems(r.lists), [])

    def test_the_contacts_in_use_come_first(self):
        f = File()
        f.channel(1, "DMR", 441.0, digital=True, contact=5000)
        for n in range(1, 5001):
            f.contact(n, "C%d" % n, n)
        r = f.result()
        self.assertEqual(len(r.lists["contacts"]), cp.CONTACTS_MAX)
        self.assertEqual(r.lists["contacts"][-1]["name"], "C5000")
        self.assertEqual(r.lists["channels"][0]["contact"], cp.CONTACTS_MAX)
        self.assertEqual(len(r.no_room["contacts"]), 5000 - cp.CONTACTS_MAX)
        self.assertTrue(any("and %d more" % (5000 - cp.CONTACTS_MAX - 12) in s for s in words.tyt_import_lines(r)))

    def test_channels_the_radio_cannot_use(self):
        f = File()
        f.channel(1, "GOOD", 146.52, rx_tone=0x1ABC)    # a tone that is not a number
        f.channel(2, "TOO HIGH", 927.5)
        f.channel(3, "测试", 446.0)             # no letter that the radio can show
        f.zone(1, "Z", upper=[2, 1, 3])
        r = f.result()
        self.assertEqual([c["name"] for c in r.lists["channels"]], ["GOOD", "Channel 2"])
        self.assertEqual(r.lists["channels"][0]["rx_tone"], None)
        self.assertEqual(r.lists["zones"][0]["channels"], [1, 2])
        self.assertEqual((r.no_tune, r.renamed), (["TOO HIGH"], 1))


if __name__ == "__main__":
    unittest.main()
