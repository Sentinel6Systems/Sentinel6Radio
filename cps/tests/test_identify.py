# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests: no radio, no USB. Run from the project folder with
    python3 -m unittest discover -s tests
"""

import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps import detect                      # noqa: E402
from s6cps.core import model, oglink, usbscan  # noqa: E402
from s6cps.devices import tyt_og              # noqa: E402

BUILDS = tyt_og.load_builds()


class FakeRadio:
    """Answers read requests the way the firmware does, from a made-up radio."""

    def __init__(self, revision="5f593b2", built="20261211214013", radio_id=b"\x00\x00\x11\x02",
                 name=b"A\xff\xff\xff\xff\xff\xff\xff", mark=0x00, registers=True, code=6, features=0):
        self.info = struct.pack(tyt_og.INFO_FORMAT, 3, code, revision.encode(), built.encode(), 0xEF4018,
                                features)
        self.flash = {0x00E0: name + radio_id, 0x604B: struct.pack("<L", 0x4781)}
        third = bytearray(range(256))
        third[tyt_og.MARK_OFFSET] = mark
        self.registers = (bytes(256) + bytes([7]) * 256 + bytes(third)) if registers else b"\xff" * 768
        self.requests = []

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        pass

    def read_once(self, area, address, length):
        self.requests.append((area, address, length))
        if area == oglink.AREA_RADIO_INFO:
            return self.info
        if area == oglink.AREA_SECURITY:
            assert (address, length) in ((0, 512), (2, 512)), "only the two safe requests are allowed"
            return self.registers[address * 256:address * 256 + 512].ljust(512, b"\x00")
        raise AssertionError("unexpected area %d" % area)

    def read(self, area, address, length):
        self.requests.append((area, address, length))
        assert area == oglink.AREA_FLASH
        return self.flash[address][:length]


class Digits(unittest.TestCase):
    def test_radio_id(self):
        self.assertEqual(tyt_og.unpack_digits(b"\x00\x00\x11\x02"), 1102)
        self.assertEqual(tyt_og.unpack_digits(b"\x16\x77\x72\x15"), 16777215)
        self.assertIsNone(tyt_og.unpack_digits(b"\xff\xff\xff\xff"))


class Identify(unittest.TestCase):
    def test_5w_radio_on_5w_image(self):
        i = tyt_og.identify(FakeRadio(), BUILDS)
        self.assertEqual(i.radio_type, "tyt-mduv390-5w")
        self.assertEqual((i.radio_id, i.radio_name), (1102, "A"))
        self.assertEqual((i.variant_firmware, i.variant_hardware, i.variants_agree), ("5w", None, None))
        self.assertEqual(i.firmware_version, "1.0.0")
        self.assertTrue(i.firmware_confirmed)           # build time as read from a radio
        self.assertEqual(i.settings_layout, "0x4781")
        self.assertEqual(len(i.unit), 12)
        self.assertEqual(i.problems, [])

    def test_10w_radio_on_10w_image(self):
        i = tyt_og.identify(FakeRadio(revision="UNKNOWN", mark=0xF4, radio_id=b"\x00\x00\x11\x01"), BUILDS)
        self.assertEqual(i.radio_type, "tyt-mduv390-10w")
        self.assertEqual(i.radio_id, 1101)
        self.assertTrue(i.variants_agree)

    def test_the_features_bit_decides_when_5_and_10_watt_share_a_date(self):
        # 1.3.31: both builds have one revision and one built date. A 10 W radio read as UV390 5W.
        five, ten = ({"platform_code": 6, "revision": "S6-1.3.31", "variant": v, "version": "1.3.31",
                      "built": "20261219043003"} for v in ("5w", "10w"))
        for builds in ([five, ten], [ten, five]):
            self.assertEqual(tyt_og.match_build(builds, 6, "S6-1.3.31", "20261219043003", tyt_og.FEATURE_10W),
                             ("10w", "1.3.31", True, None))
            self.assertEqual(tyt_og.match_build(builds, 6, "S6-1.3.31", "20261219043003", 0),
                             ("5w", "1.3.31", True, None))
            i = tyt_og.identify(FakeRadio(revision="S6-1.3.31", built="20261219043003",
                                          features=tyt_og.FEATURE_10W, radio_id=b"\x00\x00\x11\x01"), builds)
            self.assertEqual((i.variant_firmware, i.radio_type, i.firmware_confirmed),
                             ("10w", "tyt-mduv390-10w", True))
        # Only the 5 W build is known: a 10 W radio still reads as UV390 10W, not confirmed.
        self.assertEqual(tyt_og.match_build([five], 6, "S6-1.3.31", "20261219043003", tyt_og.FEATURE_10W),
                         ("10w", "1.3.31", False, None))

    def test_radio_c_as_read_on_the_bench(self):
        # C is a 10 W radio on the 10 W image, and its hardware mark reads 0xFF.
        i = tyt_og.identify(FakeRadio(revision="UNKNOWN", built="20261211214606", mark=0xFF,
                                      radio_id=b"\x00\x00\x11\x01"), BUILDS)
        self.assertEqual(i.radio_type, "tyt-mduv390-10w")
        self.assertTrue(i.firmware_confirmed)
        self.assertIsNone(i.variant_hardware)
        self.assertEqual(i.problems, [])

    def test_wrong_image_is_a_problem_and_settles_no_type(self):
        i = tyt_og.identify(FakeRadio(revision="5f593b2", mark=0xF4), BUILDS)
        self.assertIsNone(i.radio_type)
        self.assertFalse(i.variants_agree)
        self.assertTrue(any("Wrong firmware" in p for p in i.problems))

    def test_unknown_build(self):
        i = tyt_og.identify(FakeRadio(revision="abc1234"), BUILDS)
        self.assertIsNone(i.radio_type)
        self.assertTrue(any("not recognized" in p for p in i.problems))

    def test_confirmed_build_has_no_version_note(self):
        i = tyt_og.identify(FakeRadio(), BUILDS)
        self.assertFalse(any("not confirmed" in n or "development" in n for n in i.notes))

    def test_development_build_is_not_called_a_release(self):
        i = tyt_og.identify(FakeRadio(built="20261211212405"), BUILDS)
        self.assertEqual(i.radio_type, "tyt-mduv390-5w")
        self.assertIsNone(i.firmware_version)
        self.assertFalse(i.firmware_confirmed)
        self.assertTrue(any("development version" in n for n in i.notes))

    def test_build_date_not_on_record_yet(self):
        i = tyt_og.identify(FakeRadio(), [dict(BUILDS[0], built=None)])
        self.assertEqual(i.firmware_version, "1.0.0")
        self.assertFalse(i.firmware_confirmed)

    def test_blank_factory_data(self):
        i = tyt_og.identify(FakeRadio(registers=False), BUILDS)
        self.assertIsNone(i.unit)
        self.assertIsNone(i.variant_hardware)
        self.assertEqual(i.radio_type, "tyt-mduv390-5w")        # from the image alone, and it says so
        self.assertTrue(any("The radio type is from the firmware" in n for n in i.notes))

    def test_two_units_have_different_fingerprints(self):
        a = tyt_og.identify(FakeRadio(), BUILDS)
        radio_b = FakeRadio()
        radio_b.registers = radio_b.registers[:300] + b"\x55" + radio_b.registers[301:]
        self.assertNotEqual(a.unit, tyt_og.identify(radio_b, BUILDS).unit)

    def test_only_reads_are_sent(self):
        radio = FakeRadio()
        tyt_og.identify(radio, BUILDS)
        self.assertEqual({a for a, _, _ in radio.requests},
                         {oglink.AREA_RADIO_INFO, oglink.AREA_FLASH, oglink.AREA_SECURITY})
        self.assertFalse([m for m in dir(oglink.OgLink) if "write" in m or "erase" in m or "send" in m])


class UsbText(unittest.TestCase):
    MAKER = "AnyRoad Technology"

    def test_download_mode(self):
        alts = ["@Internal Flash  /0x0800C000/01*016Kg,01*064Kg,07*128Kg", "@SPI Flash Memory /0x00000000/16*064Kg"]
        self.assertEqual(usbscan.classify_tyt(self.MAKER, alts), model.TYT_DOWNLOAD)

    def test_tyt_firmware(self):
        alts = ["@Internal Flash  /0x08000000/03*016Kg,01*016Kg,01*064Kg,07*128Kg", "@SPI Flash Memory /0x00000000/16*064Kg"]
        self.assertEqual(usbscan.classify_tyt(self.MAKER, alts), model.TYT_OEM)

    def test_something_else(self):
        self.assertEqual(usbscan.classify_tyt("STMicroelectronics", ["@Internal Flash  /0x08000000/04*016Kg"]),
                         model.TYT_UNKNOWN)
        self.assertEqual(usbscan.classify_tyt(self.MAKER, []), model.TYT_UNKNOWN)


class Describe(unittest.TestCase):
    def dev(self, kind, where="x"):
        return model.Detected(kind=kind, where=where, vid=0, pid=0, port=where)

    def test_nothing(self):
        self.assertEqual(detect.describe(model.ScanResult()).state, detect.NONE)

    def test_two_radios_are_not_opened(self):
        scan = model.ScanResult(devices=[self.dev(model.OUR_FIRMWARE, "a"), self.dev(model.OUR_FIRMWARE, "b")])
        st = detect.describe(scan, open_link=lambda port: self.fail("must not open a radio"))
        self.assertEqual(st.state, detect.PROBLEM)

    def test_download_mode_is_not_opened(self):
        scan = model.ScanResult(devices=[self.dev(model.TYT_DOWNLOAD)])
        st = detect.describe(scan, open_link=lambda port: self.fail("must not open a radio"))
        self.assertEqual(st.state, detect.ATTENTION)
        self.assertIsNone(st.identity)

    def test_one_radio_is_identified(self):
        scan = model.ScanResult(devices=[self.dev(model.OUR_FIRMWARE)])
        st = detect.describe(scan, open_link=lambda port: FakeRadio())
        self.assertEqual(st.headline, "UV390 5W")
        self.assertEqual(st.state, detect.OK)

    def test_silent_radio(self):
        def dead(port):
            raise oglink.LinkError("The radio stopped answering.")
        st = detect.describe(model.ScanResult(devices=[self.dev(model.OUR_FIRMWARE)]), open_link=dead)
        self.assertEqual(st.state, detect.PROBLEM)


if __name__ == "__main__":
    unittest.main()
