# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""A file that is empty or damaged: the user gets a sentence, never an error of Python. Made-up files only."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import io
import os
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

from s6cps import actions, detect
from s6cps.core import backup, channel_import, codec, firmware, keys, oem, paths, radio_ids, settings, stockbackup, template


def damaged_zip():
    """A package whose packed firmware is damaged in the middle."""
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("manifest.json", b"{}")
        z.writestr("firmware.bin", bytes(i * i & 0xFF for i in range(9000)))
    data = bytearray(out.getvalue())
    at = data.index(b"firmware.bin") + 12
    data[at:at + 40] = b"\xff" * 40
    return bytes(data)


CONTENTS = {"empty": b"", "zeros": bytes(5000), "not text": bytes(range(256)) * 20, "cut": b'{"format": 1, "ra',
            "a list": b"[]", "null": b"null", "a wrong list": b'{"radios": []}', "a damaged zip": damaged_zip()}


class DamagedFiles(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        patch = mock.patch.dict(os.environ, {"S6CPS_HOME": str(self.root / "home")})
        patch.start()
        self.addCleanup(patch.stop)

    def each(self, path, name, errors, function):
        path.parent.mkdir(parents=True, exist_ok=True)
        for content, data in CONTENTS.items():
            with self.subTest(file=name, content=content):
                path.write_bytes(data)
                with self.assertRaises(errors) as stop:
                    function()
                text = str(stop.exception)
                for raw in ("Expecting", "char 0", "codec can", "Errno", "Error", "object has"):
                    self.assertNotIn(raw, text)
                if content in ("empty", "zeros", "not text", "cut", "a list", "null") and name in self.OURS:
                    self.assertTrue(text.endswith(paths.DAMAGED), text)

    OURS = ("keys", "codeplug", "backup", "TYT backup", "Baofeng backup")

    def test_each_file_that_the_user_opens(self):
        r = self.root
        self.each(r / "a.s6keys", "keys", keys.KeysError, lambda: keys.import_file(r / "a.s6keys", "made-up passphrase"))
        self.each(r / "a.json", "codeplug", actions.ActionError, lambda: actions.template_open(str(r / "a.json")))
        self.each(r / "o" / oem.DESCRIPTION, "TYT backup", oem.OemError, lambda: oem.load(r / "o"))
        self.each(r / "s" / stockbackup.DESCRIPTION, "Baofeng backup", stockbackup.StockBackupError,
                  lambda: stockbackup.load(r / "s"))
        self.each(r / "a.s6fw", "firmware", firmware.FirmwareError, lambda: firmware.import_file(r / "a.s6fw"))
        self.each(r / "a.csv", "channels", channel_import.ImportProblem, lambda: channel_import.rows(r / "a.csv"))
        self.each(r / "a.bin", "codec", codec.CodecError, lambda: codec.from_file(r / "a.bin", "0" * 64))
        self.each(r / "t.bin", "TYT file", actions.ActionError, lambda: actions.restore_tyt_file(r / "t.bin", "5w"))
        self.each(r / "b.bin", "Baofeng file", actions.ActionError, lambda: actions.restore_cable_file(r / "b.bin", "dm32"))

    def test_a_backup(self):
        file = self.root / "b" / backup.MANIFEST
        file.parent.mkdir()
        file.write_bytes(b"")
        with self.assertRaises(backup.BackupError) as stop:
            backup.load(file.parent)
        self.assertEqual(str(stop.exception), "Unable to read the backup %s. %s" % (file.parent, paths.DAMAGED))

    def test_the_lists_of_the_program(self):
        """Files that the CPS reads by itself: they are left out, or one sentence is displayed."""
        for file in (paths.roster_file(), paths.settings_file(), template.folder() / ("A" + template.EXT),
                     firmware.folder() / "a.s6fw"):
            file.parent.mkdir(parents=True, exist_ok=True)
        for content, data in CONTENTS.items():
            with self.subTest(content=content):
                paths.roster_file().write_bytes(data)
                self.assertEqual(detect.load_roster(), (None, "Unable to read the Radio Profile file. " + paths.DAMAGED))
                paths.settings_file().write_bytes(data)
                settings.load()
                (template.folder() / ("A" + template.EXT)).write_bytes(data)
                template.revisions(), template.all_revisions(), radio_ids.known()
                (firmware.folder() / "a.s6fw").write_bytes(data)
                self.assertEqual(firmware.items(included=None), [])


if __name__ == "__main__":
    unittest.main()
