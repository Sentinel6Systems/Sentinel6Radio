# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Each Sentinel6 firmware is accepted for each command, also one that this program does not know. Different firmware
is refused, and a radio with a memory layout that is not known can be read and not written."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import os
import struct
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps import actions, detect                                           # noqa: E402
from s6cps.core import gate, model, oglink, roster, template                # noqa: E402
from s6cps.devices import tyt_og, tyt_og_codeplug as cp, tyt_og_settings as st, tyt_og_template as tp   # noqa: E402
from test_backup import REGISTERS, UNIT                                     # noqa: E402
from test_gate import image_with_leftovers                                  # noqa: E402
from test_keys import KeyRadio, table                                       # noqa: E402
from test_template import Home                                              # noqa: E402

TEST9, BUILT = "S6-1.5.2-TEST9", "20261227120000"
TEN = tyt_og.FEATURE_10W


class Bench(Home):
    def setUp(self):
        super().setUp()
        self.connect()

    def connect(self, revision=TEST9, number=6, features=0, built=BUILT, registers=REGISTERS, mark=None):
        image = bytearray(image_with_leftovers().ljust(0x805000, b"\xff"))    # with the place of the magnetic model
        if mark is not None:
            struct.pack_into("<L", image, st.ADDR, mark)
        self.radio = KeyRadio(image, registers=registers, revision=revision)
        self.radio.info = struct.pack(tyt_og.INFO_FORMAT, 3, number, revision.encode(), built.encode(), 0xEF4018, features)
        self.radio.shows_time = True

    def codeplug(self):
        image = bytes(self.radio.flash)
        tpl = dict(template.new(tp.from_image(image), "test"), settings=st.settings_of(image) or {})
        if tpl["settings"]:
            for f in st.FIELDS:
                if f[3] != "text":
                    tpl["settings"][f[0]] = st.allowed(f)[-1]
            tpl["settings"].update(write=True, brightness_min=0, scan_step=5)
        tpl["channels"][0]["name"] = "NEW NAME"
        return tpl

    def write_codeplug(self, tpl=None, **more):
        return actions.write_connected(True, radios=self.radios, tpl=tpl or self.codeplug(),
                                       **dict(self.options(), **more))[0]

    def write_keys(self):
        return actions.write_keys_connected(table(), radios=self.radios, **self.options())

    def restore(self, folder):
        return actions.restore_connected(folder, True, radios=self.radios, **self.options())

    def found(self, command):
        """Read, Backup and the window look for the radio by themselves."""
        with mock.patch.object(actions.usbscan, "scan", self.scan), \
                mock.patch.object(oglink, "OgLink", lambda port: self.options()["open_link"](port)):
            return command()

    def nothing_written(self, command):
        """The command is refused before a session starts. Returns the text."""
        before = bytes(self.radio.flash)
        self.radio.requests.clear()
        with self.assertRaises(actions.ActionError) as e:
            command()
        self.assertEqual((bytes(self.radio.flash), self.radio.restarts), (before, 0))
        self.assertEqual([r for r in self.radio.requests if r[0] in ("X", "C")], [])
        return str(e.exception)


class EachSentinel6Firmware(Bench):
    ALL = ((TEST9, 0, "5w"), ("S6-1.6.0", 0, "5w"), ("S6-1.5.0", 0, "5w"), ("S6-1.5.2", 0, "5w"), ("S6-2.0.0-A", 0, "5w"),
           (TEST9, TEN, "10w"), ("S6-1.6.0", TEN, "10w"), ("5f593b2", 0, "5w"), ("UNKNOWN", 0, "10w"))

    FOUR = (ALL[0], ALL[6], ALL[7], ALL[8])         # a whole Write is slow: one test firmware, a later one, the 2 old ones

    def each(self, which=ALL):
        for revision, features, variant in which:
            old = {"5f593b2": "20261211214013", "UNKNOWN": "20261211214606"}.get(revision)
            for built in (BUILT, "") if old is None else (old,):
                with self.subTest(revision=revision, features=features, built=built):
                    self.radios[UNIT]["variant"] = variant
                    self.connect(revision, features=features, built=built)
                    yield revision, variant

    def test_the_window(self):
        for revision, variant in self.each():
            status = detect.describe(self.scan(), radios=self.radios, open_link=self.options()["open_link"])
            i = status.identity
            self.assertEqual((status.state, i.variant_firmware, i.problems), (detect.OK, variant, []))
            self.assertEqual(i.firmware_version, revision[3:] if revision.startswith("S6-") else "1.0.0")
            self.assertFalse([n for n in i.notes if "firmware (" in n or "confirmed" in n])

    def test_read_backup_restore(self):
        for revision, variant in self.each():
            self.assertEqual(self.found(actions.read_connected)[0].identity.variant_firmware, variant)
            folder = self.found(actions.backup_connected)[0].folder
            self.radio.flash[0x3000] ^= 0xFF
            self.assertTrue(self.restore(folder).done)

    def test_write(self):
        for revision, variant in self.each(self.FOUR):
            steps = []
            report = self.write_codeplug(set_clock=True, stage=steps.append)
            self.assertEqual((report.done, report.clock), (True, gate.CLOCK_SET))
            self.assertEqual(steps, ["check", "read", "compare", "write", "reset", "verify", "clock"])
            self.assertEqual(st.settings_of(bytes(self.radio.flash))["scan_step"], 5)

    def test_keys(self):
        for revision, variant in self.each():
            self.assertTrue(self.write_keys().done)
            got, _ = actions.read_keys_connected(radios=self.radios, **self.options())
            self.assertEqual([k["value"] for k in got["keys"]], [k["value"] for k in table()["keys"]])

    def test_the_magnetic_model_goes_only_to_firmware_that_has_a_place_for_it(self):
        for revision, sent in ((TEST9, True), ("S6-1.6.0", True), ("S6-1.3.55", False)):
            self.connect(revision)
            self.assertIs(self.write_codeplug().extra_written, True if sent else None, revision)


class DifferentFirmware(Bench):
    def test_not_recognized(self):
        for change in (dict(revision="UNKNOWN", built="20250101000000"), dict(revision="5f593b2", built="20250101000000"),
                       dict(revision="abc1234"), dict(revision=""), dict(revision="S6-"), dict(revision="S6-abc"),
                       dict(revision="XS6-1.5.2"), dict(number=5), dict(number=0x5332)):
            self.connect(**change)
            for command in (self.write_codeplug, self.write_keys,
                            lambda: actions.read_keys_connected(radios=self.radios, **self.options())):
                self.assertIn(model.NOT_SENTINEL6, self.nothing_written(command), change)

    def test_the_wrong_radio_type(self):
        folder = self.found(actions.backup_connected)[0].folder
        registers = bytearray(REGISTERS)
        registers[512 + tyt_og.MARK_OFFSET] = tyt_og.MARK_10W               # 5 W firmware on a 10 W radio
        for change in (dict(features=TEN), dict(registers=bytes(registers))):
            self.connect(**change)
            for command in (self.write_codeplug, self.write_keys, lambda: self.restore(folder)):
                self.nothing_written(command)
        self.connect()
        self.radios.clear()
        self.assertIn("This radio has no Radio Profile", self.nothing_written(self.write_codeplug))


class DifferentLayout(Bench):
    def test_the_settings_have_a_different_mark(self):
        folder, codeplug = self.found(actions.backup_connected)[0].folder, self.codeplug()
        for revision, mark in (("S6-1.6.0", 0x4782), (TEST9, 0x4780), (TEST9, 0)):
            self.connect(revision, mark=mark)
            for command in (lambda: self.write_codeplug(codeplug), self.write_keys, lambda: self.restore(folder)):
                self.assertIn("The firmware on this radio needs a newer version of Sentinel6 CPS. Update Sentinel6 CPS.",
                              self.nothing_written(command))
            self.found(actions.read_connected)                              # to read is permitted
            self.found(actions.backup_connected)

    def test_the_backup_has_a_different_mark(self):
        self.connect("S6-1.6.0", mark=0x4782)
        folder = self.found(actions.backup_connected)[0].folder
        self.connect()
        self.assertEqual(self.nothing_written(lambda: self.restore(folder)), model.BACKUP_LAYOUT)

    def test_a_radio_with_no_codeplug(self):
        """After a first install: the settings that the firmware made have the mark."""
        folder, codeplug = self.found(actions.backup_connected)[0].folder, self.codeplug()
        self.connect("S6-1.6.0", mark=0x4782)
        self.radios[UNIT]["first_install"] = True
        roster.save(self.radios)
        for command in (lambda: self.write_codeplug(codeplug), lambda: self.restore(folder)):
            self.assertEqual(self.nothing_written(command), model.DIFFERENT_LAYOUT)
        self.assertTrue(roster.load()[UNIT].get("first_install"))

    def test_the_zone_scan_data_has_a_different_mark(self):
        codeplug = self.codeplug()
        for version, size in ((2, cp.SCAN_SIZE), (1, 500)):
            self.connect("S6-1.6.0")
            self.radio.flash[0x20000:0x2000C] = b"OpenGD77" + b"\xff" * 4
            self.radio.flash[0x2000C:0x20015] = struct.pack("<LLB", cp.CUSTOM_SCAN, size, version)
            before = bytes(self.radio.flash)
            with self.assertRaises(actions.ActionError) as e:
                self.write_codeplug(codeplug)
            self.assertEqual(str(e.exception), model.DIFFERENT_LAYOUT)
            self.assertEqual((bytes(self.radio.flash), self.writes_sent(), self.radio.restarts), (before, [], 0))

    def test_no_settings_in_the_radio(self):
        """The other data can be written; the settings cannot."""
        tpl = self.codeplug()
        self.connect(mark=0xFFFFFFFF)
        self.nothing_written_in_a_session(lambda: self.write_codeplug(tpl))
        tpl["settings"]["write"] = False
        self.assertTrue(self.write_codeplug(tpl).done)

    def nothing_written_in_a_session(self, command):
        with self.assertRaises(actions.ActionError):
            command()
        self.assertEqual((self.writes_sent(), self.radio.restarts), ([], 0))


class InTheWindow(Bench):
    """The window on the simulated radio (test_cancel uses it too)."""

    def setUp(self):
        super().setUp()
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtCore, QtWidgets
            from s6cps.ui import app, template_form
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.QtCore, self.QtWidgets, self.app = QtCore, QtWidgets, app
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.addCleanup(template_form.POWER_VARIANT.__setitem__, 0, template_form.POWER_VARIANT[0])


    def wait(self, true, seconds=20):
        clock = self.QtCore.QElapsedTimer()
        clock.start()
        while not true():
            self.qt.processEvents()
            self.QtCore.QThread.msleep(2)
            self.assertLess(clock.elapsed(), seconds * 1000)

    def test_write_keys_has_no_question(self):
        with mock.patch.object(self.app.Watcher, "start"):
            window = self.app.Window()
        self.addCleanup(window.deleteLater)
        window.show_status(detect.describe(self.scan(), radios=roster.load(), open_link=self.options()["open_link"]))
        real = actions.write_keys_connected
        with mock.patch.object(self.app, "question_box", lambda *a: self.fail("a question")), \
                mock.patch.object(actions, "write_keys_connected",
                                  lambda *a, **k: real(*a, **dict(k, radios=self.radios, **self.options()))):
            window.start_keys("write", table())
            self.wait(lambda: window.worker is None)
        self.assertEqual((window.failure, self.radio.restarts), (None, 1))


if __name__ == "__main__":
    unittest.main()
