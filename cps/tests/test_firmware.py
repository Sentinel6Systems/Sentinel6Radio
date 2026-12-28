# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for the firmware list: the firmware that came with the software,
the firmware that was added, and the check for new firmware. No radio, no Internet."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import hashlib
import json
import sys
import tempfile
import unittest
import zipfile
from unittest import mock
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

import signing                                                             # noqa: E402
from s6cps.core import firmware, package                                   # noqa: E402
from s6cps.core import release_sources as rs                                # noqa: E402
from s6cps.ui import words                                                 # noqa: E402

GITHUB = ["https://github.com/Sentinel6Systems/Sentinel6Radio"]
API = "https://api.github.com/repos/Sentinel6Systems/Sentinel6Radio/releases?per_page=30"


def make(folder, version, variant, built="20261213083629", fill=1, name=None):
    path = Path(folder) / (name or "Sentinel6-UV390-%s-%s.s6fw" % (version, variant))
    package.make(path, bytes([fill]) * 0x2000, version, variant, "S6-" + version, built, sign=signing.sign)
    return path


def mark_test(path):
    """Give the package "test_only": true, as a bench-only package has it."""
    with zipfile.ZipFile(path) as z:
        members = {name: z.read(name) for name in z.namelist()}
    manifest = json.loads(members["manifest.json"])
    manifest.update(test_only=True, test_note="for the bench")
    members["manifest.json"] = json.dumps(manifest).encode()
    members["manifest.sig"] = signing.sign(members["manifest.json"])
    with zipfile.ZipFile(path, "w") as z:
        for name, data in members.items():
            z.writestr(name, data)
    return path


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


class FirmwareList(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.included, self.added, self.other = root / "included", root / "added", root / "other"
        for folder in (self.included, self.added, self.other):
            folder.mkdir()

    def items(self, variant=None):
        return firmware.items(variant, included=self.included, added=self.added)

    def test_the_list(self):
        make(self.included, "1.3.3", "5w")
        make(self.included, "1.3.3", "10w", built="20261213083637")
        make(self.included, "1.10.0", "5w", built="20270101000000")
        make(self.added, "1.3.1", "5w", built="20261212214732")
        make(self.added, "1.3.3", "5w")                                     # the same firmware a second time
        (self.added / "Sentinel6-UV390-9.9.9-5w.s6fw").write_bytes(b"not a package")
        (self.added / "notes.txt").write_text("x")
        found = self.items()
        self.assertEqual([(i.package.version, i.package.variant, i.included) for i in found],
                         [("1.10.0", "5w", True), ("1.3.3", "10w", True), ("1.3.3", "5w", True),
                          ("1.3.1", "5w", False)])                          # by the numbers: 1.10 is newer than 1.3
        self.assertEqual([i.package.version for i in self.items("10w")], ["1.3.3"])
        ident = SimpleNamespace(firmware_version="1.3.3", firmware_built="20261213083629")
        self.assertEqual(words.firmware_rows(found, ident)[2],
                         ("1.3.3  (on the radio)", "UV390 5W", "13 December 2026, 08:36:29", "Included"))
        self.assertEqual(words.firmware_rows(found, ident)[3][3], "Added")
        self.assertIn("UV390 10W", words.firmware_note("10w", 1))
        self.assertIn("There is no firmware in the list for a UV390 5W radio", words.firmware_note("5w", 0))

    def test_import(self):
        source = make(self.other, "1.3.3", "5w", name="my file.s6fw")
        item = firmware.import_file(source, added=self.added)
        self.assertEqual((item.package.path.name, item.included), ("Sentinel6-UV390-1.3.3-5w.s6fw", False))
        self.assertTrue(source.exists())                                    # the file of the operator stays
        again = firmware.import_file(source, added=self.added)
        self.assertEqual(again.package.path, item.package.path)
        other = make(self.other, "1.3.3", "5w", built="20261214000000", fill=2, name="reissue.s6fw")
        self.assertEqual(firmware.import_file(other, added=self.added).package.path.name,
                         "Sentinel6-UV390-1.3.3-5w-20261214000000.s6fw")           # the same version, a different build
        self.assertEqual(len(self.items()), 2)
        bad = self.other / "bad.s6fw"
        bad.write_bytes(b"not a package")
        with self.assertRaises(firmware.FirmwareError) as e:
            firmware.import_file(bad, added=self.added)
        self.assertIn("bad.s6fw is not an update package", str(e.exception))
        self.assertEqual(sorted(p.name for p in self.added.iterdir()),
                         ["Sentinel6-UV390-1.3.3-5w-20261214000000.s6fw", "Sentinel6-UV390-1.3.3-5w.s6fw"])   # nothing is left over

    def test_remove(self):
        source = make(self.other, "1.3.4", "5w", name="my file.s6fw")
        make(self.included, "1.3.3", "5w", built="20261213083000")
        five = firmware.import_file(source, added=self.added)
        ten = firmware.import_file(make(self.other, "1.3.4", "10w", fill=2), added=self.added)
        firmware.remove(five, added=self.added)
        self.assertFalse(five.package.path.exists())
        self.assertTrue(source.exists())                                    # the file of the operator stays
        self.assertTrue(ten.package.path.exists())                          # only the selected Radio Type goes
        self.assertEqual([(i.package.version, i.package.variant) for i in self.items()],
                         [("1.3.4", "10w"), ("1.3.3", "5w")])
        firmware.remove(five, added=self.added)                             # not there now: no error
        included = self.items("5w")[0]
        with self.assertRaises(firmware.FirmwareError) as e:
            firmware.remove(included, added=self.added)
        self.assertEqual(str(e.exception), "Firmware that comes with Sentinel6 CPS stays in the list.")
        self.assertTrue(included.package.path.exists())
        outside = firmware.Item(package.load(source), False, sha(source))   # not in the folder of the added firmware
        with self.assertRaises(firmware.FirmwareError):
            firmware.remove(outside, added=self.added)
        self.assertTrue(source.exists())
        again = firmware.import_file(source, added=self.added)              # it can come back
        self.assertEqual(again.key, five.key)
        self.assertEqual(words.firmware_remove_question(ten), "Remove 1.3.4 (UV390 10W) from the firmware list?")
        self.assertEqual(words.firmware_removed(ten), "1.3.4 was removed from the firmware list.")
        self.assertEqual(words.FIRMWARE_REMOVE_KEEPS, "This does not change the radio or the file you imported.")
        self.assertEqual(words.FIRMWARE_REMOVE_HOW, "To remove it from the list, add --remove.")
        self.assertEqual(words.FIRMWARE_INCLUDED_STAYS, firmware.INCLUDED_STAYS)

    def test_the_test_mark(self):
        mark_test(make(self.added, "1.3.4-TLATE", "5w", built="20261213120000", fill=4))
        make(self.added, "1.3.4", "5w")
        make(self.included, "1.3.3", "5w", built="20261213083000")
        self.assertEqual([i.package.version for i in self.items()],
                         ["1.3.4", "1.3.4-TLATE", "1.3.3"])                 # by its numbers; the plain release first
        self.assertEqual(firmware.number("1.3.4-TLATE"), (1, 3, 4))
        found = self.items()[:2]
        self.assertEqual({i.package.version: i.test for i in found}, {"1.3.4-TLATE": True, "1.3.4": False})
        marked = next(i for i in found if i.test)
        ident = SimpleNamespace(firmware_version="1.3.4-TLATE", firmware_built="20261213120000")
        rows = dict(zip([i.package.version for i in found], words.firmware_rows(found, ident)))
        self.assertEqual(rows["1.3.4-TLATE"][0], "1.3.4-TLATE  (test)  (on the radio)")
        self.assertEqual(rows["1.3.4"][0], "1.3.4")                         # no key in the manifest: not a test
        self.assertEqual(words.firmware_rows(found)[found.index(marked)][0], "1.3.4-TLATE  (test)")
        radio = SimpleNamespace(radio_id=1102, label="A", firmware_version="1.3.3", variant_firmware="5w",
                                firmware_built="20261213083629")
        test_text = words.update_question(radio, marked.package)[1]
        plain_text = words.update_question(radio, next(i for i in found if not i.test).package)[1]
        self.assertTrue(test_text.startswith("This is a test firmware.\n\nThe firmware on the radio is currently"))
        self.assertTrue(plain_text.startswith("The firmware on the radio is currently"))

    def test_the_trash_can_and_its_question(self):
        import os
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:                                    # the same Qt as the window: PySide6, else PyQt6
            from s6cps.ui.qt import BINDING, QtCore, QtWidgets
            QTest = __import__(BINDING + ".QtTest", fromlist=["QTest"]).QTest
            from s6cps.ui import update_dialog
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        Qt = QtCore.Qt
        qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        make(self.included, "1.3.3", "5w", built="20261213083000")
        make(self.added, "1.3.4", "5w")
        with mock.patch.object(firmware, "INCLUDED", self.included), \
                mock.patch.object(firmware, "folder", lambda: self.added):
            dialog = update_dialog.FirmwareDialog(None, "Update Firmware", "5w", None, {"RED": "#c00", "DIM": "#888"})
            self.assertNotIn("Remove Firmware", [b.text() for b in dialog.findChildren(QtWidgets.QPushButton)])
            self.assertEqual([i.included for i in dialog.items], [False, True])
            last = dialog.view.columnCount() - 1
            self.assertEqual(last, 4)                                       # after Source
            self.assertEqual(dialog.view.horizontalHeaderItem(last).text(), "")
            can = dialog.view.cellWidget(0, last)                           # the row of the added firmware
            self.assertIsNone(dialog.view.cellWidget(1, last))              # came with the software: no trash can
            self.assertEqual(dialog.trash, [can])
            self.assertEqual((can.toolTip(), can.accessibleName()), ("Remove from the list",) * 2)
            self.assertFalse(can.icon().isNull())
            self.assertTrue(can.isEnabled())
            dialog.busy(True)                                               # a file is coming from the Internet
            self.assertFalse(can.isEnabled())
            dialog.remove(dialog.items[0])                                  # and the Delete key does nothing then
            self.assertEqual(len(dialog.items), 2)
            dialog.busy(False)
            self.assertTrue(can.isEnabled())
            box, yes, no = dialog.remove_box(dialog.items[0])
            self.assertEqual(box.windowTitle(), "Firmware List")
            self.assertEqual([one.text() for one in box.findChildren(QtWidgets.QLabel)],
                             ["Remove 1.3.4 (UV390 5W) from the firmware list?",
                              "This does not change the radio or the file you imported."])
            self.assertEqual([b.text() for b in box.findChildren(QtWidgets.QPushButton)], ["Cancel", "Remove from List"])
            self.assertTrue(no.isDefault())
            self.assertEqual((no.objectName(), yes.objectName()), ("primary", ""))
            self.assertFalse(yes.isDefault() or yes.autoDefault())
            box.show()
            box.setResult(1)
            yes.setFocus()
            QTest.keyClick(yes, Qt.Key.Key_Return)                          # Enter, even with Remove from List in focus
            self.assertEqual(box.result(), 0)                               # Cancel: nothing is removed
            box.deleteLater()
            answers = [0, 1]                                                # Cancel first, then Remove from List
            with mock.patch.object(QtWidgets.QDialog, "exec", lambda self: answers.pop(0)):
                dialog.view.selectRow(1)
                dialog.remove_selected()                                    # Delete on firmware that came with the software
                self.assertEqual((len(dialog.items), answers), (2, [0, 1]))  # no question, nothing removed
                can.click()
                self.assertEqual(len(dialog.items), 2)                      # Cancel: the firmware stays
                dialog.view.selectRow(0)
                self.assertEqual(dialog.delete_key.key().toString(), "Del")
                dialog.delete_key.activated.emit()                          # the Delete key on the selected row
            self.assertEqual([i.package.version for i in dialog.items], ["1.3.3"])
            self.assertEqual(dialog.message.text(), "1.3.4 was removed from the firmware list.")
            self.assertEqual(dialog.trash, [])                              # only included firmware is left
            self.assertEqual(list(self.added.iterdir()), [])
            dialog.deleteLater()
        del qt

    def test_new_firmware(self):
        have = make(self.included, "1.3.1", "5w", built="20261212214732")
        new5 = make(self.other, "1.3.3", "5w")
        new10 = make(self.other, "1.3.3", "10w", built="20261213083637", fill=3)
        base = "https://github.com/Sentinel6Systems/Sentinel6Radio/releases/download/"
        asset = lambda path, tag, **more: dict(
            {"name": path.name, "size": path.stat().st_size, "browser_download_url": base + tag + "/" + path.name},
            **more)
        releases = [
            {"tag_name": "v2", "assets": [
                asset(new5, "v2", digest="sha256:" + sha(new5)),
                asset(new10, "v2"),                                         # its SHA-256 is in SHA256SUMS
                {"name": "SHA256SUMS", "size": 100, "browser_download_url": base + "v2/SHA256SUMS"},
                {"name": "Sentinel6-CPS-1.0.0-x86_64.AppImage", "size": 5, "browser_download_url": base + "v2/a"}]},
            {"tag_name": "v1", "assets": [asset(have, "v1", digest="sha256:" + sha(have))]},      # in the list already
            {"tag_name": "v0", "assets": [dict(asset(new5, "v0"), name="Sentinel6-UV390-1.2.0-5w.s6fw")]},   # no SHA-256
            {"tag_name": "draft", "draft": True, "assets": [asset(new5, "d", digest="sha256:" + "0" * 64)]},
        ]
        files = {base + "v2/" + new5.name: new5.read_bytes(), base + "v2/" + new10.name: new10.read_bytes(),
                 base + "v2/SHA256SUMS": ("%s  %s\n" % (sha(new10), new10.name)).encode()}
        asked = []

        def get(url, most):
            asked.append(url)
            return json.dumps(releases).encode() if url == API else files[url]

        found = firmware.available(self.items(), get=get, sources=GITHUB)
        self.assertEqual([(e["version"], e["variant"]) for e in found], [("1.3.3", "5w"), ("1.3.3", "10w")])
        self.assertEqual(asked, [API, base + "v2/SHA256SUMS"])   # no firmware file is asked for yet
        item = firmware.get(found[0], added=self.added, get=get, sources=GITHUB)
        self.assertEqual((item.package.version, item.package.variant, item.included), ("1.3.3", "5w", False))
        self.assertEqual(firmware.available(self.items(), get=get, sources=GITHUB), [found[1]])

        files[found[1]["url"]] = new5.read_bytes()                          # not the file that the release names
        with self.assertRaises(firmware.FirmwareError) as e:
            firmware.get(found[1], added=self.added, get=get, sources=GITHUB)
        self.assertIn("the SHA-256 is different", str(e.exception))
        self.assertEqual(len(self.items()), 2)

        with self.assertRaises(firmware.FirmwareError):
            firmware.available(self.items(), get=lambda url, most: b"<html>", sources=GITHUB)
        with self.assertRaises(rs.SourceError) as e:
            rs.fetch("http://example.com/Sentinel6-UV390-1.3.3-5w.s6fw", 100)
        self.assertIn("is not an https address", str(e.exception))

    def test_a_second_build_of_the_same_version(self):
        """A release gets new files with the same names and versions: the program that holds the first build
        finds the second one, both are in the list, and the new one is first. Nothing is mixed."""
        old = make(self.included, "1.5.2", "5w", built="20261227064351")
        new = make(self.other, "1.5.2", "5w", built="20261228000000", fill=2)
        url = "https://github.com/Sentinel6Systems/Sentinel6Radio/releases/download/v/" + new.name
        page = [{"tag_name": "v", "assets": [{"name": new.name, "size": new.stat().st_size, "browser_download_url": url,
                                             "digest": "sha256:" + sha(new)}]}]
        get = lambda asked, most: json.dumps(page).encode() if asked == API else new.read_bytes()
        found = firmware.available(self.items(), get=get, sources=GITHUB)
        self.assertEqual([(e["version"], e["sha256"]) for e in found], [("1.5.2", sha(new))])
        item = firmware.get(found[0], added=self.added, get=get, sources=GITHUB)
        self.assertEqual((item.sha256, item.package.manifest["built"]), (sha(new), "20261228000000"))
        self.assertEqual([i.sha256 for i in self.items("5w")], [sha(new), sha(old)])
        self.assertEqual(firmware.available(self.items(), get=get, sources=GITHUB), [])
        radio = SimpleNamespace(firmware_version="1.5.2", firmware_built="20261227064351")
        self.assertEqual([r[0] for r in words.firmware_rows(self.items(), radio)], ["1.5.2", "1.5.2  (on the radio)"])
        # The new program holds the new build; the user has the first one from a file.
        for path in (old, new):
            path.replace(self.other / ("swap-" + path.name if path == old else path.name))
        for folder in (self.included, self.added):
            for path in folder.iterdir():
                path.unlink()
        (self.included / new.name).write_bytes(new.read_bytes())
        firmware.import_file(self.other / ("swap-" + old.name), added=self.added)
        self.assertEqual([(i.sha256 == sha(new), i.included) for i in self.items()], [(True, True), (False, False)])

    def test_the_words_for_new_firmware(self):
        headline, text, go = words.firmware_found([{"version": "1.3.3", "variant": "10w"}])
        self.assertEqual((headline, go), ("Get the new firmware?", "Get Firmware"))
        self.assertIn("1.3.3, UV390 10W", text)


if __name__ == "__main__":
    unittest.main()
