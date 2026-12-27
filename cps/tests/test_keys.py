# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for Phase 6: the Encryption Keys, Write Keys and the ledger.
No radio, no USB. The key values here are made up for the tests."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import json
import stat
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps import actions                                                  # noqa: E402
from s6cps.core import keys, roster                                        # noqa: E402
from s6cps.devices import tyt_og_keywrap as keywrap                        # noqa: E402
from s6cps.ui import words                                                 # noqa: E402
from test_backup import UNIT                                               # noqa: E402
from test_gate import FakeRadio, image_with_leftovers                      # noqa: E402
from test_template import Home                                             # noqa: E402

ONE = "0123456789ABCDEF" * 4
TWO = "FEDCBA9876543210" * 4


class KeyRadio(FakeRadio):
    """The test radio, with the key commands of the firmware. `knows_types` False: a
    firmware before 1.3.44, which answers '-' to 'C' 0x87."""
    drops_keys = False
    knows_types = True

    def answer(self, req):
        if req[0:1] == b"C" and req[1] == 0x87:
            self.requests.append(("C", 0x87))
            if not self.knows_types:
                return b"-"
            key_id, kind, value = req[2], req[3], req[4:36]
            good = (1 <= key_id <= 12 and len(value) == 32 and
                    (kind == 0x04 or (kind == 0x10 and value[0] and not any(value[1:]))
                     or (kind == 0x11 and not any(value[5:]) and value[:5] not in (bytes(5), b"\xff" * 5))
                     or (kind == 0x12 and any(value[:2]) and not any(value[2:]))))
            if good and not self.drops_keys:
                entry = bytearray(100)
                entry[0] = kind
                entry[36:68] = keywrap.wrap(value)
                at = 0xD9F9C + 100 * key_id
                self.flash[at:at + 100] = entry
            return b"C" + bytes([0x87, int(good), key_id, kind])
        if req[0:1] == b"C" and req[1] == 0x80:
            self.requests.append(("C", 0x80))
            if not self.drops_keys:
                entry = bytearray(100)
                entry[0] = 0x04
                entry[36:68] = keywrap.wrap(req[3:35])                           # the stored form, not the key
                at = 0xD9F9C + 100 * req[2]
                self.flash[at:at + 100] = entry
            return b"-"
        if req[0:1] == b"C" and req[1] == 0x81:
            self.requests.append(("C", 0x81))
            at = 0x20000 + 12                                                # the key block, behind other blocks
            while struct.unpack_from("<L", self.flash, at)[0] != 7:
                at += 8 + struct.unpack_from("<L", self.flash, at + 4)[0]
            self.flash[at + 8 + 5] = req[2]
            return b"-"
        return super().answer(req)


def table():
    t = keys.empty()
    keys.put(t, 1, "Fleet", ONE)
    keys.put(t, 2, "Spare", TWO)
    return t


class StoredForm(unittest.TestCase):
    def test_aes_is_the_aes_of_the_standard(self):
        key = bytes(range(32))                                               # FIPS-197, appendix C.3
        plain = bytes.fromhex("00112233445566778899aabbccddeeff")
        secret = bytes.fromhex("8ea2b7ca516745bfeafc49904b496089")
        self.assertEqual(keywrap.encrypt_block(key, plain), secret)
        self.assertEqual(keywrap.decrypt_block(key, secret), plain)

    def test_a_key_to_its_stored_form_and_back(self):
        key = bytes.fromhex(ONE)
        stored = keywrap.wrap(key)
        self.assertEqual((len(stored), keywrap.unwrap(stored)), (32, key))
        self.assertNotIn(key[:8], stored)
        self.assertNotEqual(stored, key[::-1])
        self.assertFalse(keywrap.present(keywrap.BLANK))
        self.assertFalse(keywrap.present(bytes(32)))
        self.assertTrue(keywrap.present(key))


class Rules(unittest.TestCase):
    def test_a_key_value_that_is_wrong(self):
        for text, why in (("12AB", "It has 4 characters."), ("G" * 64, "hexadecimal"), ("0" * 64, "same character")):
            with self.assertRaises(keys.KeysError) as e:
                keys.clean_value(text)
            self.assertIn(why, str(e.exception))
            self.assertNotIn(text, str(e.exception) if len(text) > 8 else "")   # the value is not repeated
        self.assertEqual(keys.clean_value(" 0123456789abcdef " * 4), ONE)
        self.assertEqual(len(keys.generate()), 64)
        self.assertNotEqual(keys.generate(), keys.generate())

    def test_the_list(self):
        t = table()
        self.assertEqual(keys.rows(t), [(1, keys.HIDDEN, keys.check_value(ONE), "Fleet"),
                                        (2, keys.HIDDEN, keys.check_value(TWO), "Spare")])
        self.assertEqual(keys.rows(t, values=True)[0][1], ONE)              # Show Key Values on
        self.assertEqual(len(keys.check_value(ONE)), 12)
        self.assertNotIn(keys.check_value(ONE), ONE)
        with self.assertRaises(keys.KeysError) as e:
            keys.put(t, 2, "Again", ONE)
        self.assertEqual(str(e.exception), "Key 2 is in the list already.")
        with self.assertRaises(keys.KeysError):
            keys.put(t, 3, "No value")
        keys.put(t, 5, "Fleet 2", None, was=1)                               # a new Key ID, the value is kept
        self.assertEqual((t["keys"][1]["key_id"], t["keys"][1]["value"]), (5, ONE))
        keys.remove(t, 5)
        self.assertEqual([k["key_id"] for k in t["keys"]], [2])
        self.assertEqual(keys.problems(t), [])

    def test_export_and_import(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "fleet.s6keys"
            t = table()
            keys.export_file(t, path, "correct horse battery", iterations=1000)
            text = path.read_text()
            for secret in (ONE, TWO, "Fleet", "Spare", keys.check_value(ONE)):
                self.assertNotIn(secret.upper(), text.upper())                # all of the list is encrypted
            if sys.platform != "win32":
                self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o600)
            back = keys.import_file(path, "correct horse battery")
            self.assertTrue(keys.same(back, t))
            self.assertNotIn("tx_key_id", back)

            with self.assertRaises(keys.KeysError) as e:
                keys.import_file(path, "correct horse batterx")
            self.assertEqual(str(e.exception), "The passphrase is not correct, or the file is damaged.")
            record = json.loads(text)
            record["data"] = record["data"][:-2] + ("00" if record["data"][-2:] != "00" else "01")
            path.write_text(json.dumps(record))                              # one byte of the file changed
            with self.assertRaises(keys.KeysError) as e:
                keys.import_file(path, "correct horse battery")
            self.assertEqual(str(e.exception), "The passphrase is not correct, or the file is damaged.")

            record = json.loads(text)
            record["iterations"] = 4000000000                                 # a count that takes hours
            path.write_text(json.dumps(record))
            with self.assertRaises(keys.KeysError) as e:
                keys.import_file(path, "correct horse battery")
            self.assertIn("is not a Sentinel6 CPS file of Encryption Keys", str(e.exception))

            keys.export_file(t, path, "correct horse battery", iterations=1000)
            again = path.read_text()
            self.assertNotEqual(json.loads(again)["data"], json.loads(text)["data"])   # a new salt each time

            with self.assertRaises(keys.KeysError) as e:
                keys.export_file(t, path, "short")
            self.assertEqual(str(e.exception), "The passphrase must have a minimum of 10 characters.")
            path.write_text("not a keys file")
            with self.assertRaises(keys.KeysError) as e:
                keys.import_file(path, "correct horse battery")
            self.assertEqual(str(e.exception), "The file is empty or damaged.")
            path.write_text("{}")
            with self.assertRaises(keys.KeysError) as e:
                keys.import_file(path, "correct horse battery")
            self.assertIn("is not a Sentinel6 CPS file of Encryption Keys.", str(e.exception))

    def test_the_fleet_list(self):
        t = table()
        has = {str(n): c for n, c in keys.shown(t).items()}
        radios = {"aa": {"label": "A", "variant": "5w", "keys": has},
                  "bb": {"label": "B", "variant": "5w", "keys": has},
                  "cc": {"label": "C", "variant": "10w"}}
        rows = words.fleet_rows(radios, t)
        self.assertEqual([row[6] for row in rows], ["Current", "Current", "Not written"])
        radios["aa"]["keys_written"] = "2026-12-12"                          # no list to compare with
        self.assertEqual(words.fleet_rows(radios, keys.empty())[0][6], "Written 2026-12-12")
        self.assertEqual(words.FLEET_COLUMNS[6], "Keys")
        self.assertNotIn(ONE, repr(rows))


class WriteKeys(Home):
    def setUp(self):
        super().setUp()
        self.radio = KeyRadio(image_with_leftovers())
        self.table = table()

    def write(self, t=None):
        return actions.write_keys_connected(table=self.table if t is None else t, radios=self.radios, **self.options())

    def sent(self):
        return [r for r in self.radio.requests if r in (("C", 0x80), ("C", 0x81), ("C", 0x87))]

    def test_write_keys(self):
        codeplug = bytes(self.radio.flash[:0x20000])
        result = self.write()
        self.assertEqual((result.done, result.written, result.identical), (True, [1, 2], []))
        self.assertEqual(self.radio.flash[0xD9F9C + 100], 0x04)
        self.assertNotIn(("C", 0x81), self.radio.requests)                   # no TX Key command
        self.assertEqual(bytes(self.radio.flash[:0x20000]), codeplug)         # the codeplug is not changed
        self.assertEqual((self.radio.restarts, self.writes_sent()), (1, []))
        entry = roster.load()[UNIT]
        self.assertEqual(entry["keys"], {"1": keys.check_value(ONE), "2": keys.check_value(TWO)})
        self.assertNotIn("tx_key_id", entry)
        self.assertEqual(keys.state(entry, self.table), "Current")
        self.assertEqual(words.keys_outcome(result),
                         "Write Keys successful and verified. Key 1, 2 written.")

        # No key value in the Radio Profiles or the ledger; the file of the keys is private.
        ledger = keys.ledger_file().read_text()
        self.assertIn("1:%s 2:%s" % (keys.check_value(ONE), keys.check_value(TWO)), ledger)
        for text in (ledger, roster.load().__repr__()):
            self.assertNotIn(ONE, text.upper())
            self.assertNotIn(TWO, text.upper())
        for path in Path(self.tmp.name).rglob("*"):                          # Write Keys saves no key on this computer
            if path.is_file():
                self.assertNotIn(ONE.encode(), path.read_bytes().upper())

        self.assertEqual([n for letter, n in self.radio.requests if letter == "C" and n < 7], [0, 6, 0, 5])
        self.radio.requests.clear()                                          # the radio has the keys now
        result = self.write()
        self.assertEqual((result.written, result.identical, self.sent()), ([], [1, 2], []))
        self.assertEqual(words.keys_outcome(result),
                         "The radio and the list are identical. No keys were written to the radio.")

    def test_read_keys(self):
        table_, identity = actions.read_keys_connected(radios=self.radios, **self.options())
        self.assertEqual(table_["keys"], [])
        self.assertEqual(keys.problems(table_), [])
        with self.assertRaises(actions.ActionError):                         # a list with no keys is not written
            self.write(table_)
        self.write()
        self.radio.requests.clear()
        known = keys.empty()
        keys.put(known, 7, "Fleet", ONE)                                     # the same key under a different Key ID
        table_, identity = actions.read_keys_connected(known, radios=self.radios, **self.options())
        self.assertEqual([(k["key_id"], k["alias"], k["value"]) for k in table_["keys"]],
                         [(1, "Fleet", ONE), (2, "", TWO)])
        self.assertEqual(identity.radio_id, 1102)
        self.assertEqual([r for r in self.radio.requests if r[0] in "XC" and r not in (("C", 0xC0), ("C", 7))],
                         [("C", 0), ("C", 5)])                               # reads only, in one session
        self.assertEqual(words.keys_read(table_, identity), "Keys read from radio 1102: 2 keys.")
        self.assertEqual(keys.problems(table_), [])

    def test_a_key_that_is_not_in_the_list_is_removed(self):
        """The keys are written all together; an unused Key is empty in the radio."""
        self.write()
        memory = bytes(self.radio.flash)
        only = keys.empty()
        keys.put(only, 2, "", TWO)
        result = self.write(only)
        self.assertEqual((result.done, result.removed, result.written, result.identical), (True, [1], [], [2]))
        table_, _ = actions.read_keys_connected(radios=self.radios, **self.options())
        self.assertTrue(keys.same(table_, only))
        after = bytes(self.radio.flash)
        self.assertEqual(after[0xDA000:0xDA064], b"\xff" * 100)
        self.assertEqual((after[:0xDA000], after[0xDA064:]), (memory[:0xDA000], memory[0xDA064:]))    # nothing else
        self.assertEqual(keys.state(roster.load()[UNIT], only), "Current")

    def test_read_keys_of_a_radio_with_no_radio_profile(self):
        self.write()
        table_, _ = actions.read_keys_connected(radios={}, **self.options())
        self.assertEqual(len(table_["keys"]), 2)

    def test_a_restore_removes_the_record_of_the_keys(self):
        folder = self.backup_folder()                                        # a backup with no keys
        self.write()
        self.assertEqual(keys.state(roster.load()[UNIT], self.table), "Current")
        report = actions.restore_connected(folder, True, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        self.assertNotIn("keys", roster.load()[UNIT])
        self.assertEqual(roster.load()[UNIT]["template_revision"], roster.NOT_SAVED)   # and of the lists
        self.assertEqual(keys.state(roster.load()[UNIT], self.table), "Not written")
        table_, _ = actions.read_keys_connected(radios=self.radios, **self.options())
        self.assertEqual(table_["keys"], [])

    def test_a_changed_key_is_written_and_the_others_are_not(self):
        self.write()
        keys.put(self.table, 2, "Spare", "A5" + ONE[2:], was=2)
        self.radio.requests.clear()
        result = self.write()
        self.assertEqual((result.written, result.identical, self.sent()), ([2], [1], [("C", 0x80)]))
        self.assertEqual(keys.state(roster.load()[UNIT], table()), "Not current")

    def test_a_radio_that_does_not_take_a_key(self):
        self.radio.drops_keys = True
        with self.assertRaises(actions.ActionError) as e:
            self.write()
        self.assertEqual(str(e.exception), "Write failed. The key in the radio for Key 1 is not the key "
                                           "that was sent. Write the keys again.")
        self.assertNotIn("keys", roster.load()[UNIT])
        self.assertFalse(keys.ledger_file().exists())

    def test_a_radio_with_a_different_key(self):
        self.write()
        self.radio.flash[0xD9F9C + 100 + 36] ^= 0xFF                         # not the key of the list
        self.radio.drops_keys = True                                         # and the radio keeps what it has
        with self.assertRaises(actions.ActionError) as e:
            self.write()
        self.assertIn("The key in the radio for Key 1 is not the key that was sent.", str(e.exception))
        self.assertEqual(self.radio.restarts, 2)                             # the radio is reset after a failure too

    def test_a_radio_with_no_radio_profile(self):
        self.radios = {}
        with self.assertRaises(actions.ActionError) as e:
            self.write()
        self.assertEqual(str(e.exception), "This radio has no Radio Profile. Save the Radio Profile first. "
                                           "No keys were written to the radio.")
        self.assertEqual(self.sent(), [])

    def test_no_keys(self):
        with self.assertRaises(actions.ActionError) as e:
            self.write(keys.empty())
        self.assertEqual(str(e.exception), "There are no Encryption Keys. Add a key first.")



OLD_TYPES = {0x10: bytes([7]) + bytes(31), 0x11: bytes.fromhex("0123456789") + bytes(27), 0x12: b"\x1a\x2b" + bytes(30)}


class AesOnly(Home):
    """Every key is AES-256 (firmware 1.3.65)."""

    def setUp(self):
        super().setUp()
        self.radio = KeyRadio(image_with_leftovers())

    def old_slots(self):
        """Key 5, 6 and 7 as firmware before 1.3.65 stored the older types."""
        for n, (code, value) in enumerate(OLD_TYPES.items(), 5):
            at = 0xD9F9C + 100 * n
            self.radio.flash[at:at + 100] = bytes([code]) + bytes(35) + keywrap.wrap(value) + bytes(32)

    def test_a_slot_of_an_older_type_is_empty(self):
        from s6cps.devices import tyt_og
        self.old_slots()
        found, _ = actions.read_keys_connected(None, radios=self.radios, **self.options())
        self.assertEqual(found["keys"], [])
        self.assertEqual(tyt_og.keys_in(bytes(self.radio.flash[:tyt_og.FIRST_MB])), {})
        self.assertEqual([tyt_og.key_kind(code) for code in (0x04, 0x07, 0x10, 0x11, 0x12, 0x05)],
                         [keys.AES, keys.AES, None, None, None, None])

    def test_write_keys_clears_the_older_slots(self):
        self.old_slots()
        result = actions.write_keys_connected(table=table(), radios=self.radios, **self.options())
        self.assertEqual((result.done, result.written, result.removed), (True, [1, 2], []))
        self.assertEqual(bytes(self.radio.flash[0xD9F9C + 500:0xD9F9C + 800]), b"\xff" * 300)
        self.assertNotIn(("C", 0x87), self.radio.requests)              # only 'C' 0x80

    def test_a_file_with_an_older_key(self):
        """Such a key is not a key: it is left out."""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "fleet.s6keys"
            t = table()
            real = json.dumps
            def older(value, **kw):
                if "keys" in value:
                    value = {"keys": value["keys"] + [{"key_id": 3, "alias": "Old", "type": "TYT Basic", "value": "1A2B"}]}
                return real(value, **kw)
            with mock.patch.object(keys.json, "dumps", older):
                keys.export_file(t, path, "correct horse battery", iterations=1000)
            self.assertTrue(keys.same(keys.import_file(path, "correct horse battery"), t))

    def test_texts(self):
        self.assertEqual(keys.COLUMNS, ["Key", "Key Value", "Check Value", "Key Alias"])
        guide = (Path(words.__file__).parent.parent / "data" / "guide" / "USER-GUIDE.md").read_text(encoding="utf-8")
        for gone in ("Encryption Type", "MOTOTRBO", "Vertex", "TYT Basic", "General Settings"):
            self.assertNotIn(gone, guide)


class KeysList(unittest.TestCase):
    """The Encryption Keys list: Show Key Values and a change in a cell."""

    def setUp(self):
        import os
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui.keys_page import KeysPage
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        from test_channel_order import Host
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.QtWidgets = QtWidgets
        self.page = KeysPage(Host())
        self.page.take(table())
        self.addCleanup(self.page.deleteLater)

    def cell(self, row, column):
        return self.page.view.item(row, keys.COLUMNS.index(column))

    def settle(self):
        for _ in range(3):
            self.QtWidgets.QApplication.processEvents()

    def test_values_only_when_shown(self):
        self.assertFalse(self.page.show_values.isChecked())                  # off at the start
        self.assertEqual(self.cell(0, "Key Value").text(), keys.HIDDEN)
        self.page.show_values.setChecked(True)
        self.assertEqual(self.cell(1, "Key Value").text(), TWO)

    def test_a_change_in_a_cell(self):
        """Like the Channels list: a click opens an editor in the cell."""
        Q = self.QtWidgets
        self.page.edit_cell(1, keys.COLUMNS.index("Key Value"))
        self.assertIsNone(self.page.view.cellWidget(1, keys.COLUMNS.index("Key Value")))   # values not shown
        self.page.show_values.setChecked(True)
        self.page.edit_cell(1, keys.COLUMNS.index("Key Value"))
        box = self.page.view.cellWidget(1, keys.COLUMNS.index("Key Value"))
        self.assertIsInstance(box, Q.QLineEdit)
        self.assertEqual(box.text(), TWO)
        new = "A5" + TWO[2:]
        self.page.save_cell(1, "Key Value", new)
        self.settle()
        self.assertEqual(self.page.keys["keys"][1]["value"], new)
        self.page.save_cell(1, "Key Value", "300")
        self.settle()
        self.assertEqual(self.page.keys["keys"][1]["value"], new)
        self.assertIn("The key value must have 64 hexadecimal characters", self.page.message.text())
        self.page.save_cell(1, "Key Alias", "Hills")
        self.settle()
        self.assertEqual(self.page.keys["keys"][1]["alias"], "Hills")
        for name in ("Key", "Check Value"):                                 # no editor
            self.page.edit_cell(0, keys.COLUMNS.index(name))
            self.assertIsNone(self.page.view.cellWidget(0, keys.COLUMNS.index(name)))

    def test_fields_block_wrong_typing(self):
        from s6cps.ui.keys_page import KeyDialog
        Q, QTest = self.QtWidgets, __import__(
            __import__("s6cps.ui.qt", fromlist=["BINDING"]).BINDING + ".QtTest", fromlist=["QTest"]).QTest
        self.page.show_values.setChecked(True)
        self.page.edit_cell(1, keys.COLUMNS.index("Key Value"))
        window = KeyDialog(self.page, self.page.keys, 2, self.page.host.colours, True)
        self.addCleanup(window.deleteLater)
        self.assertEqual(window.value.text(), TWO)
        for box in (self.page.view.cellWidget(1, keys.COLUMNS.index("Key Value")), window.value):
            box.blockSignals(True)
            self.assertEqual(box.maxLength(), 64)
            box.clear()
            QTest.keyClicks(box, "12G34")
            self.assertEqual(box.text(), "1234")                            # "G" is blocked
        self.assertFalse(window.findChildren(Q.QComboBox)[1:])              # the Key number only: no type to select


if __name__ == "__main__":
    unittest.main()
