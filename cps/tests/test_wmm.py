# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The World Magnetic Model (firmware 1.3.56): NOAA's files, this software's own calculation, the
radio's sector, what a Write sends, a newer model from the Internet or a file, and the Bearing and
Coordinate Format settings. No radio, no Internet."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import datetime
import importlib.util
import io
import json
import math
import os
import struct
import sys
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps import actions                                  # noqa: E402
from s6cps.core import codec, gate, wmm                    # noqa: E402
from s6cps.devices import tyt_og_settings as st            # noqa: E402
from s6cps.ui import words                                 # noqa: E402
from test_backup import made_up_image                      # noqa: E402
from test_gate import Bench, FakeRadio                     # noqa: E402

REFERENCE = Path(__file__).resolve().parents[2] / "uv390" / "tools" / "wmm_sector.py"


def home(test):
    """A data folder of its own for the test."""
    tmp = tempfile.TemporaryDirectory()
    test.addCleanup(tmp.cleanup)
    patch = mock.patch.dict(os.environ, {"S6CPS_HOME": tmp.name})
    patch.start()
    test.addCleanup(patch.stop)
    return Path(tmp.name)


def later_model(epoch=2030.0, shift=0.0):
    """A made-up later model: the WMM2025 rows (the first one moved by `shift` nT) at a later epoch,
    with test values from this software's own calculation, written as NOAA writes them."""
    now = wmm.built_in()
    name = "WMM%d" % epoch
    rows = [list(r) for r in now.rows]
    rows[0][0] += shift
    cof = ["    %.1f            WMM-%d     11/13/%d" % (epoch, epoch, epoch - 1)]
    i = 0
    for n in range(1, 13):
        for m in range(n + 1):
            cof.append("%3d%3d%10.1f%10.1f%11.1f%11.1f" % ((n, m) + tuple(rows[i])))
            i += 1
    cof += ["9" * 48, "9" * 48]
    model = wmm.parse_cof("\n".join(cof) + "\n")
    lines = ["# Field 1: Date"]
    for year in (epoch, epoch + 2.5):
        for height in (0.0, 100.0):
            for lat, lon in ((80.0, 0.0), (0.0, 120.0), (-80.0, 240.0)):
                x, y, z = wmm.field(model, year, lat, lon, height)
                h = math.hypot(x, y)
                lines.append("%8.1f %6.1f %6.1f %6.1f %10.1f %10.1f %10.1f %10.1f %10.1f %7.2f %7.2f NaN"
                             % (year, height, lat, lon, x, y, z, h, math.sqrt(h * h + z * z),
                                math.degrees(math.atan2(z, h)), math.degrees(math.atan2(y, x))))
    return name, "\n".join(cof) + "\n", "\n".join(lines) + "\n"


def zipped(files):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as z:
        for name, text in files.items():
            z.writestr(name, text)
    return out.getvalue()


class Files(unittest.TestCase):
    def test_the_built_in_model(self):
        # the built in files are noaas
        import hashlib
        self.assertEqual(hashlib.sha256((wmm.BUILT_IN / "WMM2025.COF").read_bytes()).hexdigest(),
                         "dfa8597825af4e0b87ff4198a5b4fb661b3c49f4cd090cd0164e0259b075582f")
        self.assertEqual(hashlib.sha256((wmm.BUILT_IN / "WMM2025_TEST_VALUES.txt").read_bytes()).hexdigest(),
                         "ae289c94e2200e4deeae2dfdedf543a8a0e93096512b30d6a754199731f570d0")
        # the built in model
        model = wmm.built_in()
        self.assertEqual((model.name, model.epoch, len(model.rows)), ("WMM2025", 2025.0, 90))
        self.assertEqual(model.rows[0], (-29351.8, 0.0, 12.0, 0.0))
        self.assertEqual(model.valid_until, datetime.date(2029, 12, 31))
        self.assertFalse(model.expired(datetime.date(2029, 12, 31)))
        self.assertTrue(model.expired(datetime.date(2030, 1, 1)))
        self.assertEqual(len(model.tests), 12)
        # the calculation agrees with every noaa test value
        model = wmm.built_in()
        self.assertTrue(wmm.agrees(model))
        for t in model.tests:
            self.assertAlmostEqual(wmm.declination(model, t.year, t.lat, t.lon, t.height), t.decl, delta=0.006)
        # a wrong calculation does not agree
        model = wmm.built_in()
        model.rows = [model.rows[0]] + [(g * 1.001, h, gd, hd) for g, h, gd, hd in model.rows[1:]]
        self.assertFalse(wmm.agrees(model))

    def test_a_file_without_its_form_is_refused(self):
        text = (wmm.BUILT_IN / "WMM2025.COF").read_text()
        for bad in ("", "hello", text.replace("  1  1 ", "  1  2 "), "\n".join(text.splitlines()[:50])):
            with self.assertRaises(wmm.WmmError):
                wmm.parse_cof(bad)
        model = wmm.parse_cof(text)
        with self.assertRaises(wmm.WmmError):           # test values of another model
            wmm.with_tests(model, later_model()[2])


class Sector(unittest.TestCase):
    def test_the_layout_of_the_firmware(self):
        # the layout of the firmware
        model = wmm.built_in()
        s = wmm.sector(model, 7)
        self.assertEqual(len(s), 4096)
        self.assertEqual(s[:6], b"S6WM\x01\x0c")
        self.assertEqual(struct.unpack_from("<HI", s, 6), (90, 7))
        self.assertEqual(s[12:28], b"WMM2025".ljust(16, b"\0"))
        self.assertEqual(struct.unpack_from("<ff", s, 28), (2025.0, 2030.0))
        self.assertEqual(s[36:64], b"NOAA/BGS coefficient file".ljust(28, b"\0"))
        self.assertEqual(struct.unpack_from("<4f", s, 64), struct.unpack("<4f", struct.pack("<4f", *model.rows[0])))
        self.assertEqual(struct.unpack_from("<I", s, 1564)[0], zlib.crc32(s[:1564]))
        self.assertEqual(s[1568:], b"\xff" * (4096 - 1568))
        points = [struct.unpack_from("<4fi", s, 1504 + 20 * k) for k in range(3)]
        self.assertEqual([(p[0], p[1], p[2], p[3]) for p in points],
                         [(2025.0, 80.0, 0.0, 0.0), (2027.5, 0.0, 120.0, 0.0), (2027.5, -80.0, 240.0, 0.0)])
        self.assertEqual([p[4] for p in points], [128, -24, 6849])
        # the radio s check passes with float coefficients
        # The radio keeps float32 numbers: its own declination at the 3 test points stays within 0.05 degrees.
        s = wmm.sector(wmm.built_in(), 1)
        rows = [struct.unpack_from("<4f", s, 64 + 16 * i) for i in range(90)]
        radio = wmm.Model("WMM2025", 2025.0, rows)
        for k in range(3):
            year, lat, lon, height, cdeg = struct.unpack_from("<4fi", s, 1504 + 20 * k)
            self.assertLessEqual(abs(wmm.declination(radio, year, lat, lon, height) * 100 - cdeg), 5)

    @unittest.skipUnless(REFERENCE.exists(), "the firmware's reference writer is not beside this repository")
    def test_the_same_bytes_as_the_firmware_s_reference_writer(self):
        spec = importlib.util.spec_from_file_location("wmm_sector_reference", REFERENCE)
        reference = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(reference)
        for sequence in (1, 2, 0xFFFFFFFF):
            self.assertEqual(wmm.sector(wmm.built_in(), sequence),
                             reference.build(str(wmm.BUILT_IN / "WMM2025.COF"),
                                             str(wmm.BUILT_IN / "WMM2025_TEST_VALUES.txt"), sequence))


class Plan(unittest.TestCase):
    """What a Write sends: the sector with the lower sequence number gets the model, one higher."""

    def setUp(self):
        self.model = wmm.built_in()
        self.empty = b"\xff" * 4096
        name, cof, tests = later_model()
        self.later = wmm.with_tests(wmm.parse_cof(cof), tests)

    def test_what_the_radio_has_already(self):
        # a radio with no model
        self.assertEqual(wmm.plan(self.model, [self.empty, self.empty]), (0x803000, wmm.sector(self.model, 1)))
        # a radio with this model gets nothing
        mine = wmm.sector(self.model, 5)
        self.assertIsNone(wmm.plan(self.model, [mine, self.empty]))
        self.assertIsNone(wmm.plan(self.model, [self.empty, mine]))
        self.assertIsNone(wmm.plan(self.model, [wmm.sector(self.model, 4), mine]))
        # a radio with another model gets it in the other sector
        other = bytearray(wmm.sector(self.model, 5))
        other[64:68] = struct.pack("<f", -29000.0)
        struct.pack_into("<I", other, 1564, zlib.crc32(bytes(other[:1564])))
        self.assertEqual(wmm.plan(self.model, [bytes(other), self.empty]), (0x804000, wmm.sector(self.model, 6)))
        self.assertEqual(wmm.plan(self.model, [self.empty, bytes(other)]), (0x803000, wmm.sector(self.model, 6)))
        # both sectors hold a model: the one in use has the higher number, the other is written
        self.assertEqual(wmm.plan(self.model, [wmm.sector(self.model, 4), bytes(other)]),
                         (0x803000, wmm.sector(self.model, 6)))

    def test_sequence_numbers_and_damaged_sectors(self):
        # a sequence number that wraps
        self.assertIsNone(wmm.plan(self.model, [wmm.sector(self.model, 0xFFFFFFFF), wmm.sector(self.model, 0)]))
        newer = wmm.plan(self.later, [wmm.sector(self.model, 0xFFFFFFFF), wmm.sector(self.model, 0)])
        self.assertEqual(newer, (0x803000, wmm.sector(self.later, 1)))     # 0 is after 0xFFFFFFFF
        # a sector that is not a model is written over
        broken = bytearray(wmm.sector(self.model, 5))
        broken[100] ^= 1                                    # the CRC does not agree
        self.assertEqual(wmm.plan(self.model, [bytes(broken), self.empty]), (0x803000, wmm.sector(self.model, 1)))
        self.assertEqual(wmm.plan(self.model, [bytes(broken), wmm.sector(self.model, 2)]), None)
        # a later model in the radio is kept
        self.assertIsNone(wmm.plan(self.model, [wmm.sector(self.later, 3), self.empty]))
        self.assertEqual(wmm.plan(self.later, [wmm.sector(self.model, 3), self.empty]),
                         (0x804000, wmm.sector(self.later, 4)))


class FakeLink:
    def __init__(self, flash):
        self.flash, self.reads = flash, []

    def read(self, area, at, n):
        self.reads.append(at)
        return bytes(self.flash.get(at, b"\xff" * n))


class ModelBlock(unittest.TestCase):
    def setUp(self):
        home(self)

    def test_which_firmware_gets_the_model(self):
        # firmware before 1 3 56 gets no model
        for revision in ("S6-1.3.55", "S6-1.3.55-RNGD", "5f593b2", None):
            link = FakeLink({})
            self.assertIsNone(actions.model_block(link, SimpleNamespace(firmware_revision=revision)))
            self.assertEqual(link.reads, [])
        # 1 3 56 gets the model once
        link = FakeLink({})
        at, block, name = actions.model_block(link, SimpleNamespace(firmware_revision="S6-1.3.56"))
        self.assertEqual((at, name), (0x803000, "WMM2025"))
        self.assertEqual(link.reads, [0x803000, 0x804000])
        link.flash[at] = block
        self.assertIsNone(actions.model_block(link, SimpleNamespace(firmware_revision="S6-1.3.57")))


class Gate(Bench):
    """The model goes through the write gate after the codeplug, and never stops a Write."""

    def setUp(self):
        super().setUp()
        self.radio.flash += b"\xff" * (0x805000 - len(self.radio.flash))
        self.block = wmm.sector(wmm.built_in(), 1)
        self.asked = []

    def extra(self, link, ident):
        self.asked.append(ident.unit)
        return 0x803000, self.block, "WMM2025"

    def test_only_the_model_differs(self):
        report = gate.run(lambda b: b, self.rules, self.radios, write=True, extra=self.extra, **self.options())
        self.assertTrue(report.done)
        self.assertTrue(report.extra_written)
        self.assertEqual(report.to_write, [])
        self.assertEqual(bytes(self.radio.flash[0x803000:0x804000]), self.block)
        self.assertEqual(self.radio.blocks_written, [0x803000])
        self.assertEqual(self.radio.restarts, 1)
        lines = words.write_outcome(report, "Fleet", 3)
        self.assertTrue(lines[0].startswith("Write successful and verified."))
        self.assertEqual(lines[1], "The magnetic model WMM2025 was written to the radio.")

    def test_the_model_after_the_codeplug(self):
        def change(before):
            b = bytearray(before)
            b[0x7540] = ord("G")
            return bytes(b)
        report = gate.run(change, self.rules, self.radios, write=True, extra=self.extra, **self.options())
        self.assertTrue(report.done and report.extra_written)
        self.assertEqual(self.radio.blocks_written, [0x7000, 0x803000])

    def test_a_refused_model_does_not_stop_the_write(self):
        answer = self.radio.answer_of

        def refuse(req):
            if req[:2] == b"X\x01" and int.from_bytes(req[2:5], "big") == 0x803:
                return b"-"
            return answer(req)
        self.radio.answer_of = refuse
        report = gate.run(lambda b: b, self.rules, self.radios, write=True, extra=self.extra, **self.options())
        self.assertTrue(report.done)
        self.assertIs(report.extra_written, False)
        self.assertEqual(bytes(self.radio.flash[0x803000:0x804000]), b"\xff" * 4096)
        self.assertEqual(words.write_outcome(report, "Fleet", 3)[1], "The radio did not take the magnetic model WMM2025.")

    def test_a_look_only_run_writes_nothing(self):
        report = gate.run(lambda b: b, self.rules, self.radios, write=False, extra=self.extra, **self.options())
        self.assertEqual(report.extra[0], 0x803000)
        self.assertEqual(self.radio.blocks_written, [])

    def test_a_wiped_radio_is_not_asked(self):
        self.radio.locked = True
        gate.run(lambda b: b, self.rules, self.radios, write=False, extra=self.extra, **self.options())
        self.assertEqual(self.asked, [])

    def test_no_model_to_send_and_nothing_else(self):
        report = gate.run(lambda b: b, self.rules, self.radios, write=True, extra=lambda link, ident: None,
                          **self.options())
        self.assertEqual(self.radio.blocks_written, [])
        self.assertEqual(words.write_outcome(report, "Fleet", 3),
                         ["The radio and the codeplug are identical. No data was written to the radio."])


class Newer(unittest.TestCase):
    """A newer model from the Internet: 2 sites must give the same coefficients and test values."""

    NCEI = "https://www.ncei.noaa.gov/products/world-magnetic-model/wmm-coefficients"
    ARCHIVE = "https://web.archive.org/web/2099/" + NCEI

    def setUp(self):
        self.home = home(self)
        self.list = self.home / "list.json"
        self.list.write_text(json.dumps({"sources": [{"url": self.NCEI}, {"url": self.ARCHIVE}]}))
        self.name, self.cof, self.tests = later_model()
        self.zip = zipped({"WMM2030COF/WMM.COF": self.cof})
        self.pages = {
            self.NCEI: b'<a href="/sites/default/files/2029-12/WMM2030COF.zip">coefficients</a>'
                       b'<a href="https://www.ncei.noaa.gov/sites/default/files/2030-02/WMM2030_TEST_VALUES.txt">t</a>',
            "https://www.ncei.noaa.gov/sites/default/files/2029-12/WMM2030COF.zip": self.zip,
            "https://www.ncei.noaa.gov/sites/default/files/2030-02/WMM2030_TEST_VALUES.txt": self.tests.encode(),
            self.ARCHIVE: b'<a href="/web/20300105/https://www.ncei.noaa.gov/sites/default/files/2029-12/WMM2030COF.zip">'
                          b'c</a><a href=\'/web/20300105/https://www.ncei.noaa.gov/sites/default/files/2030-02/'
                          b'WMM2030_TEST_VALUES.txt\'>t</a>',
            "https://web.archive.org/web/20300105/https://www.ncei.noaa.gov/sites/default/files/2029-12/WMM2030COF.zip":
                self.zip,
            "https://web.archive.org/web/20300105/https://www.ncei.noaa.gov/sites/default/files/2030-02/"
            "WMM2030_TEST_VALUES.txt": self.tests.encode(),
        }
        self.got = []

    def get(self, url, most):
        self.got.append(url)
        if url not in self.pages:
            raise codec.CodecError("No answer: HTTP 404 Not Found")
        return self.pages[url]

    def newer(self, user=False):
        return wmm.newer(wmm.built_in(), self.get, self.list, user)

    def test_two_sites_with_the_same_model(self):
        # two sites with the same model
        found = self.newer()
        self.assertEqual((found.name, found.epoch), ("WMM2030", 2030.0))
        self.assertTrue(wmm.agrees(found))
        # kept and used
        found = self.newer()
        wmm.keep(found)
        wmm.keep(found)                                     # a second time: the copy is replaced
        self.assertEqual(wmm.current().name, "WMM2030")

    def test_one_site_only_is_not_enough(self):
        del self.pages[self.ARCHIVE]
        with self.assertRaises(wmm.WmmError) as e:
            self.newer()
        text = str(e.exception)
        self.assertTrue(text.startswith("Unable to get a newer World Magnetic Model from the Internet. "))
        self.assertIn("web.archive.org: No answer: HTTP 404 Not Found", text)
        self.assertIn("ncei.noaa.gov: WMM2030 is on 1 site only.", text)
        self.assertTrue(text.endswith("Select the file on this computer, or add a source in %s."
                                      % (self.home / "sources.txt")))

    def test_two_sites_that_differ(self):
        _, cof, tests = later_model(shift=5.0)
        other = "https://web.archive.org/web/20300105/https://www.ncei.noaa.gov/sites/default/files/2029-12/WMM2030COF.zip"
        self.pages[other] = zipped({"WMM.COF": cof})
        with self.assertRaises(wmm.WmmError) as e:
            self.newer()
        self.assertIn("WMM2030 is on 1 site only.", str(e.exception))

    def test_test_values_that_do_not_agree(self):
        lines = self.tests.splitlines()
        values = lines[1].split()
        values[10] = "9.99"                                 # the declination of the first test value
        lines[1] = " ".join(values)
        wrong = "\n".join(lines) + "\n"
        for url in list(self.pages):
            if url.endswith("TEST_VALUES.txt"):
                self.pages[url] = wrong.encode()
        with self.assertRaises(wmm.WmmError) as e:
            self.newer()
        self.assertIn("WMM2030 did not pass the checks.", str(e.exception))

    def test_no_newer_model_and_no_answer(self):
        # no newer model
        now = (wmm.BUILT_IN / "WMM2025.COF").read_text()
        for url in list(self.pages):
            if url.endswith(".zip"):
                self.pages[url] = zipped({"WMM.COF": now})
        self.assertIsNone(self.newer())
        # no source answers
        self.pages.clear()
        with self.assertRaises(wmm.WmmError) as e:
            self.newer()
        self.assertIn("ncei.noaa.gov: No answer: HTTP 404 Not Found", str(e.exception))

    def test_his_own_sources_come_first(self):
        mine = "https://mine.example/WMM2030COF.zip"
        self.pages[mine] = zipped({"WMM.COF": self.cof, "WMM2030_TEST_VALUES.txt": self.tests})
        own = self.home / "sources.txt"
        own.write_text(codec.USER_NOTES + "wmm %s\n" % mine)
        del self.pages[self.ARCHIVE]
        found = wmm.newer(wmm.built_in(), self.get, self.list, own)
        self.assertEqual(found.name, "WMM2030")
        self.assertEqual(self.got[0], mine)

    def test_the_built_in_list_has_three_hosts(self):
        hosts = {wmm._site(u) for u in wmm.sources(user=False)}
        self.assertEqual(hosts, {"ncei.noaa.gov", "web.archive.org", "sourceforge.net"})


def geographiclib_zip(model, ident=b"WMM2025A", tesla=False, name="wmm2025", epoch=None):
    """A hand-made zip in GeographicLib's layout (its public page): magnetic/NAME.wmm and NAME.wmm.cof."""
    epoch = model.epoch if epoch is None else epoch
    header = ("WMMF-2\n# a test file\nName %s\nDescription World Magnetic Model\nRadius 6371200\n"
              "NumModels 1\nEpoch %g\nDeltaEpoch 5\nMinTime %g\nMaxTime %g\nID %s\n"
              % (name, epoch, epoch, epoch + 5, ident.decode()))
    scale = 1e-9 if tesla else 1.0
    data = bytearray(ident)
    for k in (0, 2):                                       # the field, then the change a year
        rows = {}
        i = 0
        for n in range(1, 13):
            for m in range(n + 1):
                rows[(n, m)] = model.rows[i]
                i += 1
        c = [0.0 if n == 0 else rows[(n, m)][k] for m in range(13) for n in range(m, 13)]
        s = [rows[(n, m)][k + 1] for m in range(1, 13) for n in range(m, 13)]
        data += struct.pack("<ii", 12, 12) + struct.pack("<%dd" % (len(c) + len(s)), *[v * scale for v in c + s])
    return zipped({"magnetic/%s.wmm" % name: header, "magnetic/%s.wmm.cof" % name: bytes(data)})


class GeographicLib(unittest.TestCase):
    """GeographicLib's copy of the model."""

    def test_its_file_gives_the_model(self):
        # it decodes to the 90 lines of wmm cof
        now = wmm.built_in()
        models, tests = [], []
        wmm._found_in("wmm2025.zip", geographiclib_zip(now), models, tests)
        self.assertEqual(len(models), 1)
        self.assertEqual((models[0].name, models[0].epoch), ("WMM2025", 2025.0))
        self.assertEqual(models[0].rows, now.rows)
        self.assertEqual(models[0].key(), now.key())
        self.assertEqual(wmm.parse_cof(models[0].cof).rows, now.rows)       # what keep() writes reads back the same
        self.assertEqual(tests, [])
        # a file in tesla
        models = []
        wmm._found_in("x.zip", geographiclib_zip(wmm.built_in(), tesla=True), models, [])
        self.assertEqual(models[0].key(), wmm.built_in().key())

    def test_files_that_are_not_a_wmm(self):
        now = wmm.built_in()
        for z in (geographiclib_zip(now, ident=b"WMMHR25A", name="wmmhr2025"),
                  geographiclib_zip(now, ident=b"IGRF14-A", name="igrf14"), geographiclib_zip(now, epoch=2030.0)):
            models = []
            wmm._found_in("x.zip", z, models, [])
            self.assertEqual(models, [])
        good = geographiclib_zip(now)
        with zipfile.ZipFile(io.BytesIO(good)) as z:
            header, data = z.read("magnetic/wmm2025.wmm"), z.read("magnetic/wmm2025.wmm.cof")
        for bad in (b"WMM2025X" + data[8:], data[:-8], data + b"\0" * 8):
            models = []
            wmm._found_in("x.zip", zipped({"wmm2025.wmm": header, "wmm2025.wmm.cof": bad}), models, [])
            self.assertEqual(models, [])

    def test_its_list_page_counts_as_a_site(self):
        """NOAA alone plus GeographicLib: 2 sites give the coefficients. The test values stay NOAA's
        and the Internet Archive's."""
        home(self)
        name, cof, tests = later_model()
        later = wmm.with_tests(wmm.parse_cof(cof), tests)
        ncei = "https://www.ncei.noaa.gov/products/world-magnetic-model/wmm-coefficients"
        archive = "https://web.archive.org/web/2099/" + ncei
        sf = "https://sourceforge.net/projects/geographiclib/files/magnetic-distrib/"
        pages = {
            ncei: b'<a href="/f/WMM2030COF.zip">c</a><a href="/f/WMM2030_TEST_VALUES.txt">t</a>',
            "https://www.ncei.noaa.gov/f/WMM2030COF.zip": zipped({"WMM.COF": cof}),
            "https://www.ncei.noaa.gov/f/WMM2030_TEST_VALUES.txt": tests.encode(),
            archive: b'<a href="/web/1/https://www.ncei.noaa.gov/f/WMM2030_TEST_VALUES.txt">t</a>',
            "https://web.archive.org/web/1/https://www.ncei.noaa.gov/f/WMM2030_TEST_VALUES.txt": tests.encode(),
            sf: b'<a href="https://sourceforge.net/projects/geographiclib/files/magnetic-distrib/wmm2030.zip/download">'
                b'a</a><a href="/projects/geographiclib/files/magnetic-distrib/wmm2030.zip/stats/timeline">s</a>'
                b'<a href="/projects/geographiclib/files/magnetic-distrib/wmmhr2030.zip/download">h</a>'
                b'<a href="/projects/geographiclib/files/magnetic-distrib/wmm2025.zip/download">o</a>'
                b'<a href="/projects/geographiclib/files/magnetic-distrib/wmm2020.zip/download">o</a>',
            sf + "wmm2030.zip/download": geographiclib_zip(later, ident=b"WMM2030A", name="wmm2030"),
            sf + "wmm2025.zip/download": geographiclib_zip(wmm.built_in()),
        }
        got = []

        def get(url, most):
            got.append(url)
            if url not in pages:
                raise codec.CodecError("No answer: HTTP 404 Not Found")
            return pages[url]
        listing = Path(tempfile.mkdtemp()) / "list.json"
        self.addCleanup(lambda: listing.unlink())
        listing.write_text(json.dumps({"sources": [{"url": u} for u in (ncei, archive, sf)]}))
        found = wmm.newer(wmm.built_in(), get, listing, False)
        self.assertEqual(found.key(), later.key())
        self.assertNotIn(sf + "wmm2020.zip/download", got)              # only its 2 latest models
        self.assertNotIn(sf + "wmmhr2030.zip/download", got)
        del pages[sf]
        with self.assertRaises(wmm.WmmError) as e:                      # NOAA alone: 1 site
            wmm.newer(wmm.built_in(), get, listing, False)
        self.assertIn("WMM2030 is on 1 site only.", str(e.exception))


class Actions(unittest.TestCase):
    def setUp(self):
        self.home = home(self)

    def test_nothing_newer(self):
        # the question after the last day
        self.assertIsNone(actions.model_expired(datetime.date(2029, 12, 31)))
        self.assertEqual(actions.model_expired(datetime.date(2030, 1, 1)),
                         "WMM2025 is valid until 31 December 2029. Get a newer World Magnetic Model from the Internet?")
        # no newer model on the internet
        with mock.patch.object(wmm, "newer", lambda now, get: None):
            self.assertEqual(actions.model_check(),
                             "There is no newer World Magnetic Model on the Internet. The radios keep WMM2025.")
        # an older file
        self.assertEqual(actions.model_file(wmm.BUILT_IN / "WMM2025.COF"), "WMM2025 was checked. The radios keep WMM2025.")

    def test_a_newer_model_from_the_internet(self):
        name, cof, tests = later_model()
        found = wmm.with_tests(wmm.parse_cof(cof), tests)
        with mock.patch.object(wmm, "newer", lambda now, get: found):
            self.assertEqual(actions.model_check(),
                             "WMM2030 was got from the Internet and checked. The next Write sends it to each radio.")
        self.assertEqual(wmm.current().name, "WMM2030")
        self.assertIsNone(actions.model_expired(datetime.date(2030, 1, 1)))

    def test_a_file_on_this_computer(self):
        name, cof, tests = later_model()
        z = self.home / "WMM2030COF.zip"
        z.write_bytes(zipped({"WMM2030COF/WMM.COF": cof, "WMM2030COF/WMM2030_TestValues.txt": tests}))
        self.assertEqual(actions.model_file(z), "WMM2030 was checked. The next Write sends it to each radio.")
        self.assertEqual(wmm.current().name, "WMM2030")

    def test_a_cof_file_with_its_test_values_beside_it(self):
        name, cof, tests = later_model(2035.0)
        (self.home / "WMM.COF").write_text(cof)
        (self.home / "WMM2035_TEST_VALUES.txt").write_text(tests)
        self.assertEqual(actions.model_file(self.home / "WMM.COF"),
                         "WMM2035 was checked. The next Write sends it to each radio.")

    def test_a_file_that_is_not_a_model(self):
        bad = self.home / "x.zip"
        for data in (b"hello", zipped({"WMM.COF": "hello"}), b"\xff" * 10):
            bad.write_bytes(data)
            with self.assertRaises(actions.ActionError) as e:
                actions.model_file(bad)
            self.assertEqual(str(e.exception), "This file is not a World Magnetic Model that Sentinel6 CPS knows.")


class Settings(unittest.TestCase):
    """Bearing (byte 82) and Coordinate Format (byte 83), firmware 1.3.56."""

    def setUp(self):
        image = bytearray(made_up_image())
        record = bytearray(image[st.ADDR:st.ADDR + st.SIZE])        # a radio with permitted values
        for field in st.FIELDS:
            if field[3] not in ("text", "table"):
                st._put(record, field[3], field[4], st.allowed(field)[0])
        record[82:84] = b"\xff\xff"                                 # never written: the radio reads True and DD
        image[st.ADDR:st.ADDR + st.SIZE] = record
        self.image = bytes(image)
        self.fields = {f[0]: f for f in st.FIELDS}

    def test_names_and_values(self):
        bearing, form = self.fields["bearing"], self.fields["coordinate_format"]
        self.assertEqual([st.value_text(bearing, v) for v in st.allowed(bearing)], ["True", "Magnetic", "Grid"])
        self.assertEqual(st.allowed(bearing), [0, 2, 1])
        self.assertEqual([st.value_text(form, v) for v in st.allowed(form)], ["Decimal Degrees", "MGRS", "UTM", "DMS"])
        self.assertEqual((bearing[1], form[1]), ("Time and Location", "Time and Location"))
        self.assertEqual(st.HINTS["bearing"],
                         "The north that the radio uses for bearings. Magnetic uses the World Magnetic Model.")
        self.assertEqual(st.HINTS["coordinate_format"],
                         "How the radio shows positions. DMS is degrees, minutes and seconds.")
        names = [f[0] for f in st.FIELDS]
        self.assertEqual(names.index("bearing"), names.index("coordinate_format") + 1)

    def test_a_byte_that_is_not_a_value_reads_as_the_standard(self):
        got = st.settings_of(self.image)                    # 0xFF in both bytes
        self.assertEqual((got["bearing"], got["coordinate_format"]), (0, 0))
        b = bytearray(self.image)
        b[st.ADDR + 82], b[st.ADDR + 83] = 2, 3
        got = st.settings_of(bytes(b))
        self.assertEqual((got["bearing"], got["coordinate_format"]), (2, 3))

    def test_written_only_when_it_changes(self):
        same = dict(st.settings_of(self.image), write=True)
        after = st.apply_settings(same, self.image)
        self.assertEqual(after[st.ADDR + 82:st.ADDR + 84], b"\xff\xff")
        after = st.apply_settings(dict(same, bearing=1, coordinate_format=1), self.image)
        self.assertEqual(after[st.ADDR + 82:st.ADDR + 84], bytes([1, 1]))
        after = st.apply_settings(dict(same, bearing=2, coordinate_format=1), after)
        self.assertEqual(after[st.ADDR + 82:st.ADDR + 84], bytes([2, 1]))
        after = st.apply_settings(dict(same, bearing=0, coordinate_format=0), after)
        self.assertEqual(after[st.ADDR + 82:st.ADDR + 84], bytes([0, 0]))
        with self.assertRaises(ValueError):
            st.apply_settings(dict(same, bearing=3), self.image)


class Words(unittest.TestCase):
    def test_the_credit_and_the_command(self):
        self.assertIn("World Magnetic Model, by NOAA NCEI and the British Geological Survey",
                      words.built_with_html("#000"))
        self.assertEqual(words.MODEL_COMMAND, "Check for a Newer Magnetic Model")
        self.assertEqual((words.MODEL_GET, words.MODEL_NOT_NOW), ("Get Model", "Not Now"))


if __name__ == "__main__":
    unittest.main()
