# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests: which update packages can go in a release of the program (packaging/release_firmware.py), and one
firmware is one line in the firmware list. All packages are made here, with a made-up key."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / "packaging")]

import release_firmware as rf                                              # noqa: E402
import signing                                                             # noqa: E402
import test_dm32                                                           # noqa: E402
from s6cps.core import firmware, package                                   # noqa: E402

BUILT = "20270110120000"


def make(folder, variant, built=BUILT, sign=signing.sign, name=None):
    path = Path(folder) / (name or firmware.file_name("1.6.0", variant))
    if variant == "dm32":
        package.make_with_pieces(path, test_dm32.with_codec_bytes(), test_dm32.PIECES, "1.6.0", "dm32", "S6-1.6.0", built,
                                 sign=sign)
    else:
        package.make(path, bytes([1]) * 0x2000, "1.6.0", variant, "S6-1.6.0", built, sign=sign)
    return path


class ReleaseFirmware(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.inside, self.release, self.added = (Path(tmp.name) / n for n in ("inside", "release", "added"))
        for folder in (self.inside, self.release, self.added):
            folder.mkdir()
        builds = [{"variant": v, "version": "1.6.0", "built": BUILT} for v in ("5w", "10w", "dm32")]
        patch = mock.patch.object(rf.tyt_og, "load_builds", lambda: builds)
        patch.start()
        self.addCleanup(patch.stop)

    def both(self, variant, **options):
        return shutil.copy(make(self.release, variant, **options), self.inside)

    def problems(self):
        return "\n".join(rf.problems(self.inside, self.release))

    def test_one_signed_package_for_each_radio_type(self):
        for variant in ("5w", "10w"):
            self.both(variant)
        self.assertEqual(self.problems(), "0 update packages for DM32 8W, not 1")
        self.both("dm32")
        self.assertEqual(self.problems(), "")

    def test_a_second_package_for_one_radio_type(self):
        for variant in ("5w", "10w", "dm32"):
            self.both(variant)
        self.both("dm32", built="20270110110000", name="Sentinel6-DM32-1.6.0-20270110110000.s6fw")
        said = self.problems()
        self.assertIn("2 update packages for DM32 8W, not 1", said)
        self.assertIn("the build 20270110110000 is not in firmware_builds.json", said)

    def test_a_different_file_than_in_the_release(self):
        for variant in ("5w", "10w", "dm32"):
            self.both(variant)
        make(self.release, "dm32", built="20270110110000")
        self.assertEqual(self.problems(), "Sentinel6-DM32-1.6.0.s6fw: not the same file as in the release folder")
        (self.release / "Sentinel6-DM32-1.6.0.s6fw").unlink()
        self.assertEqual(self.problems(), "Sentinel6-DM32-1.6.0.s6fw: not in the release folder")
        self.both("dm32")
        (self.inside / "Sentinel6-DM32-1.6.0.s6fw").unlink()
        self.assertIn("in the release folder, but not in the program", self.problems())

    def test_a_package_that_is_not_signed(self):
        for variant in ("5w", "10w"):
            self.both(variant)
        self.both("dm32", sign=None)
        self.assertIn("is not signed by Sentinel6 Systems", self.problems())

    def test_a_build_with_no_release_folder(self):
        self.assertEqual(rf.problems(self.inside), [])                  # no firmware in it: not for a release
        self.both("5w")
        self.assertIn("S6_RELEASE", rf.problems(self.inside)[0])
        with mock.patch.object(rf, "problems", lambda release: ["x"]), self.assertRaises(SystemExit):
            rf.check(None)

    def test_an_imported_copy_is_not_a_second_line(self):
        """The firmware was imported from a file, and a newer program brings the same firmware."""
        item = firmware.import_file(make(self.release, "dm32"), added=self.added)
        self.assertEqual([i.included for i in firmware.items("dm32", self.inside, self.added)], [False])
        self.both("dm32")
        found = firmware.items("dm32", self.inside, self.added)
        self.assertEqual([(i.key, i.included) for i in found], [(item.key, True)])
        self.assertTrue(item.package.path.exists())


if __name__ == "__main__":
    unittest.main()
