# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for Phase 5, step 1: the four lists of a Template, out of a
codeplug and into one. No radio, no USB."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import copy
import hashlib
import json
import os
import random
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps.devices import tyt_og_codeplug as cp, tyt_og_template as tp     # noqa: E402
from s6cps.devices import tyt_og_settings as st                            # noqa: E402
from s6cps import actions                                                  # noqa: E402
import struct                                                              # noqa: E402
from s6cps.core import backup, oglink, paths, roster, template  # noqa: E402
from s6cps.devices import tyt_og                                           # noqa: E402
from s6cps.ui import template_form as form, words                          # noqa: E402
from test_backup import KEY, UNIT, made_up_image                           # noqa: E402
from test_gate import Bench as GateBench, FakeRadio, FakeSerial, PORT, image_with_leftovers  # noqa: E402
from s6cps.core import gate, model                                         # noqa: E402

# The only parts of a codeplug that a Write may change.
AREAS = ([(tp.bank_base(b), tp.bank_base(b) + cp.BANK_SIZE) for b in range(cp.CHANNEL_BANKS)]
         + [(cp.ADDR_ZONE_IN_USE, cp.ADDR_ZONES + cp.ZONES_MAX * cp.ZONE_SIZE),
            (cp.ADDR_CONTACTS, cp.ADDR_CONTACTS + cp.CONTACTS_MAX * cp.CONTACT_SIZE),
            (cp.ADDR_GROUP_LENGTHS, cp.ADDR_GROUPS + cp.GROUPS_MAX * cp.GROUP_SIZE)])


def changed(a, b):
    return [i for i in range(len(a)) if a[i] != b[i]]


class RoundTrip(unittest.TestCase):
    def test_lists_that_were_not_changed_give_back_the_same_codeplug(self):
        for image in (made_up_image(), image_with_leftovers()):
            lists = tp.from_image(image)
            self.assertEqual(tp.apply(lists, image), cp.without_leftovers(image))

    def test_a_clean_codeplug_is_not_changed_at_all(self):
        clean = cp.without_leftovers(image_with_leftovers())
        self.assertEqual(tp.apply(tp.from_image(clean), clean), clean)

    def test_what_is_taken(self):
        lists = tp.from_image(image_with_leftovers())
        self.assertEqual([c["name"] for c in lists["channels"]], ["ENC", "CLEAR", "Channel575"])
        self.assertEqual(lists["zones"][0]["channels"], [1, 2, 3])
        self.assertEqual((lists["contacts"][0]["name"], lists["contacts"][0]["call_id"]), ("TG 9990", 9990))
        self.assertEqual(lists["rx_group_lists"], [])
        self.assertEqual(tp.problems(lists), [])

    def test_a_bank_with_all_128_channels(self):
        """All 128 marks set are the same 16 bytes as in a bank that was never written: CPS 1.5.0 read
        such a bank as empty, and a Write then removed the 128 channels."""
        image = made_up_image()
        lists = tp.from_image(image)
        base = next(c for c in lists["channels"] if c["mode"] == "FM")
        for numbers in (range(1, 129), range(1, 131), range(129, 257), range(897, 1025), range(1, 1025)):
            full = dict(lists, zones=[], channels=[dict(base, number=n, name="CH %d" % n) for n in numbers])
            written = tp.apply(full, image)
            again = tp.from_image(written)
            self.assertEqual([(c["number"], c["name"]) for c in again["channels"]],
                             [(n, "CH %d" % n) for n in numbers])
            self.assertEqual(cp.without_leftovers(written), written)
            self.assertEqual(tp.apply(again, written), written)         # Read, then Write: nothing goes
        self.assertEqual(cp.listing(written).leftovers, {})

    def test_a_bank_with_all_marks_and_some_records(self):
        image = bytearray(made_up_image())
        for bank in range(cp.CHANNEL_BANKS):                            # a blank memory: marks, but no channels
            start = tp.bank_base(bank)
            image[start:start + 16 + cp.CHANNELS_PER_BANK * cp.CHANNEL_SIZE] = \
                b"\xff" * (16 + cp.CHANNELS_PER_BANK * cp.CHANNEL_SIZE)
        self.assertEqual(cp.channels(bytes(image)), [])
        self.assertEqual(cp.listing(bytes(image)).leftovers["channels"],
                         cp.CHANNEL_BANKS * cp.CHANNELS_PER_BANK)
        one = bytes.fromhex(next(c for c in tp.from_image(made_up_image())["channels"] if c["mode"] == "FM")["record"])
        at = tp.channel_at(130)
        image[at:at + cp.CHANNEL_SIZE] = one
        self.assertEqual([c.number for c in cp.channels(bytes(image))], [130])
        clean = cp.without_leftovers(bytes(image))
        self.assertEqual([c.number for c in cp.channels(clean)], [130])
        self.assertEqual(clean[tp.bank_base(1):tp.bank_base(1) + 16], b"\x02" + bytes(15))
        self.assertEqual(clean[tp.bank_base(0):tp.bank_base(0) + 16], bytes(16))

    def test_tones(self):
        for value in (0xFFFF, 0x0885, 0x1318, 0x8065, 0xC065, 0x8754):
            self.assertEqual(tp.tone_value(cp.tone(value)), value)


class Edits(unittest.TestCase):
    def setUp(self):
        self.image = made_up_image()
        self.lists = tp.from_image(self.image)
        self.clean = cp.without_leftovers(self.image)

    def write(self):
        after = tp.apply(self.lists, self.image)
        for at in changed(self.clean, after):                       # nothing outside the four lists
            self.assertTrue(any(low <= at < high for low, high in AREAS), "0x%06x was changed" % at)
        return after, cp.listing(after)

    def test_edit_a_channel(self):
        ch = self.lists["channels"][1]
        ch.update(name="CLEAR 2", rx_mhz=462.5625, tx_mhz=462.5625, colour_code=7, timeslot=2, encryption="key 5")
        after, lst = self.write()
        got = lst.channels[1]
        self.assertEqual((got.name, got.rx_mhz, got.colour_code, got.timeslot, got.encryption),
                         ("CLEAR 2", 462.5625, 7, 2, "key 5"))
        at = tp.channel_at(2)
        different = [i for i in range(cp.CHANNEL_SIZE) if after[at + i] != self.image[at + i]]
        self.assertTrue(set(different) <= set(range(0, 24)) | {41, 44, 49})     # only the bytes of those fields
        self.assertEqual(lst.channels[0].name, "ENC")

    def test_other_data_of_the_radio_is_kept(self):
        self.lists["channels"][0]["name"] = "NEW NAME"
        after, _ = self.write()
        for low, high in ((0x00E0, 0x00EC), (0x604B, 0x7600), (0x10000, 0x11000), (0x20000, 0x20400)):
            self.assertEqual(after[low:high], self.image[low:high])          # identity, settings, calibration, keys

    def test_add_entries(self):
        new = copy.deepcopy(self.lists["channels"][0])
        new.update(number=130, name="SECOND BANK", group_list=1)
        self.lists["channels"].append(new)
        self.lists["contacts"].append({"number": 2, "name": "Unit 1002", "call_id": 1002, "call_type": "private"})
        self.lists["rx_group_lists"].append({"number": 1, "name": "All", "contacts": [1, 2]})
        self.lists["zones"].append({"number": 2, "name": "Second", "channels": [130, 1]})
        after, lst = self.write()
        self.assertEqual([c.number for c in lst.channels], [1, 2, 3, 130])
        self.assertEqual(lst.channels[3].group_list, 1)
        self.assertEqual([(c.name, c.call_id, c.call_type) for c in lst.contacts],
                         [("TG 9990", 9990, "group"), ("Unit 1002", 1002, "private")])
        self.assertEqual((lst.zones[1].name, lst.zones[1].channels), ("Second", [130, 1]))
        self.assertEqual((lst.group_lists, lst.problems), (1, []))
        again = tp.from_image(after)
        self.assertEqual(again["rx_group_lists"][0]["contacts"], [1, 2])
        self.assertEqual(after[cp.ADDR_GROUP_LENGTHS], 3)                     # the count of contacts, plus 1
        self.assertEqual(tp.apply(again, after), after)                       # and it reads back the same

    def test_delete_entries(self):
        del self.lists["channels"][2]
        self.lists["zones"][0]["channels"] = [1, 2]
        self.lists["contacts"].append({"number": 5, "name": "Gone soon", "call_id": 5, "call_type": "group"})
        with_five = tp.apply(self.lists, self.image)
        del self.lists["contacts"][1]
        after = tp.apply(self.lists, with_five)
        lst = cp.listing(after)
        self.assertEqual([c.name for c in lst.channels], ["ENC", "CLEAR"])
        self.assertEqual(after[tp.bank_base(0)], 0x03)                        # the mark of channel 3 is cleared
        self.assertEqual(lst.zones[0].channels, [1, 2])
        self.assertEqual([c.number for c in lst.contacts], [1])

    def test_change_the_channel_type(self):
        ch = self.lists["channels"][2]                                        # Analog to Digital
        ch.update(mode="DMR", colour_code=1, timeslot=1, contact=1, group_list=0, encryption="key 2",
                  rx_tone=None, tx_tone=None)
        got = self.write()[1].channels[2]
        self.assertEqual((got.mode, got.colour_code, got.contact, got.encryption), ("DMR", 1, 1, "key 2"))
        ch = self.lists["channels"][0]                                        # Digital to Analog
        ch.update(mode="FM", rx_tone="88.5 Hz", tx_tone="DCS 065N", wide=True)
        got = self.write()[1].channels[0]
        self.assertEqual((got.mode, got.rx_tone, got.tx_tone, got.wide), ("FM", "88.5 Hz", "DCS 065N", True))


class Checks(unittest.TestCase):
    def setUp(self):
        self.lists = tp.from_image(made_up_image())

    def test_each_problem(self):
        same = dict(self.lists["contacts"][0])
        for change, problem in (
                (lambda x: x["zones"][0]["channels"].append(9), "Zone 1: Channel 9 is not in the Channels."),
                (lambda x: x["channels"][0].update(name="A name of 17 char"),
                 "Channel 1: The Channel Name must have 1 to 16 characters."),
                (lambda x: x["channels"][0].update(tx_mhz=300.0), "Channel 1: The radio cannot tune the TX Frequency. "
                                                                  "Use 127 to 178 MHz, 190 to 282 MHz or 380 to 564 MHz."),
                (lambda x: x["contacts"].append(same), "Contact 1 is in the list 2 times."),
                (lambda x: x["channels"][0].update(contact=44), "Channel 1: Contact 44 is not in the Contacts.")):
            lists = tp.from_image(made_up_image())
            change(lists)
            self.assertEqual(tp.problems(lists), [problem])

    def test_the_edges_of_the_frequencies(self):
        for mhz in (127.0, 178.0, 220.0, 380.0, 564.0):
            self.lists["channels"][0]["tx_mhz"] = mhz
            self.assertEqual(tp.problems(self.lists), [], mhz)
        for mhz in (126.99, 185.0, 290.0, 600.0):
            self.lists["channels"][0]["tx_mhz"] = mhz
            self.assertTrue(tp.problems(self.lists), mhz)

    def test_lists_with_a_problem_are_not_written(self):
        self.lists["channels"][0]["colour_code"] = 16
        with self.assertRaises(ValueError) as e:
            tp.apply(self.lists, made_up_image())
        self.assertEqual(str(e.exception), "Channel 1: The Color Code must be from 0 to 15.")


class Home(GateBench):
    """The bench of the gate tests, with the folder of the software in a temporary place."""

    def setUp(self):
        super().setUp()
        home = mock.patch.dict(os.environ, {"S6CPS_HOME": self.tmp.name})
        home.start()
        self.addCleanup(home.stop)
        roster.save(self.radios)

    def backup_folder(self):
        return self.run_gate(cp.without_leftovers, write=False).backup_folder

    def write(self, write=True):
        return actions.write_connected(write, radios=self.radios, **self.options())


class NewCodeplug(Home):
    """New Codeplug: a codeplug with no radio, like the one a radio has from the factory."""

    def test_the_records_are_made_by_this_program(self):
        self.assertEqual(len(tp.NEW_CHANNEL), cp.CHANNEL_SIZE)
        blank = cp.channel(0, tp.NEW_CHANNEL)
        self.assertEqual((blank.name, blank.mode, blank.power_level, blank.rx_tone, blank.tx_tone, blank.tot,
                          blank.squelch, blank.admit), ("", "FM", 9, None, None, 0, 0, 0))
        self.assertEqual(tp.NEW_CHANNEL[25], 9)                             # the top Channel Power
        lists = tp.default_lists()
        self.assertEqual(tp.problems(lists), [])
        got = {c["name"]: cp.channel(c["number"], bytes.fromhex(c["record"])) for c in lists["channels"]}
        self.assertEqual(len(got), 50)
        self.assertEqual([(z["name"], len(z["channels"])) for z in lists["zones"]],
                         [("GMRS/FRS", 30), ("MURS", 5), ("HAM", 8), ("NOAA", 7)])
        self.assertEqual(sum((z["channels"] for z in lists["zones"]), []), list(range(1, 51)))
        def row(name):
            c = got[name]
            return (c.mode, c.rx_mhz, c.tx_mhz, c.wide, c.power_level, c.rx_tone, c.tx_tone, c.rx_only)
        self.assertEqual(row("GMRS 1"), ("FM", 462.5625, 462.5625, True, 6, None, None, False))
        self.assertEqual(row("GMRS 14"), ("FM", 467.7125, 467.7125, False, 3, None, None, False))
        self.assertEqual(row("GMRS 22"), ("FM", 462.725, 462.725, True, 6, None, None, False))
        self.assertEqual(row("GMRS RPT 15"), ("FM", 462.55, 467.55, True, 9, "141.3 Hz", "141.3 Hz", False))
        self.assertEqual(row("GMRS RPT 22"), ("FM", 462.725, 467.725, True, 9, "141.3 Hz", "141.3 Hz", False))
        self.assertEqual(row("MURS 3"), ("FM", 151.94, 151.94, False, 6, None, None, False))
        self.assertEqual(row("MURS 5"), ("FM", 154.6, 154.6, True, 6, None, None, False))
        self.assertEqual(row("2M CALL"), ("FM", 146.52, 146.52, True, 9, None, None, False))
        self.assertEqual(row("70CM SPX 446.025"), ("FM", 446.025, 446.025, True, 9, None, None, False))
        self.assertEqual(row("NOAA WX1"), ("FM", 162.55, 162.55, True, 9, None, None, True))
        dmr = got["DMR SPX 441.000"]
        self.assertEqual((dmr.mode, dmr.rx_mhz, dmr.colour_code, dmr.timeslot, dmr.contact, dmr.group_list,
                          dmr.encryption, dmr.own_id, dmr.power_level), ("DMR", 441.0, 1, 1, 1, 1, "clear", False, 9))
        self.assertEqual([n for n in got if n.startswith("DMR")],
                         ["DMR SPX 441.000", "DMR SPX 446.500", "DMR SPX 446.075", "DMR SPX 145.790"])
        self.assertTrue(all(len(n) <= 16 for n in got))
        for c in lists["channels"]:                 # the record says what the entry says
            self.assertEqual(tp.channel_record(c, bytes.fromhex(c["record"])).hex(), c["record"])
        self.assertEqual((lists["contacts"], lists["rx_group_lists"]),
                         ([{"number": 1, "name": "Simplex 99", "call_id": 99, "call_type": "group"}],
                          [{"number": 1, "name": "Simplex", "contacts": [1]}]))
        self.assertNotIn("radio", lists)                                        # no Radio ID

    def test_new_codeplug_needs_no_radio_and_no_saved_file(self):
        self.assertFalse(template.revisions())
        tpl = actions.codeplug_new()
        self.assertEqual((tpl["revision"], tpl["saved"], tpl["source"]), (0, None, {"new": True}))
        self.assertNotIn("radio", tpl)                                          # no Radio ID, no Radio Alias
        self.assertNotIn("settings", tpl)                                       # the settings of the radio stay
        self.assertFalse(template.revisions())                                  # not saved
        self.assertEqual(self.writes_sent(), [])
        saved = actions.template_save_as(tpl, "Fleet North")
        self.assertEqual(saved["revision"], 1)
        self.assertEqual(template.lists_of(actions.template_load()), tp.default_lists())

    def test_a_channel_on_an_empty_codeplug(self):
        lists = {"channels": [], "zones": [], "contacts": [], "rx_group_lists": []}
        entry = form.new_entry(lists, "channels")
        self.assertEqual((entry["number"], entry["name"], entry["mode"]), (1, "Channel 1", "FM"))
        self.assertEqual(len(bytes.fromhex(entry["record"])), cp.CHANNEL_SIZE)

    def test_write_a_new_codeplug(self):
        report, _ = actions.write_connected(True, tpl=actions.codeplug_new(), radios=self.radios, **self.options())
        self.assertTrue(report.done)
        lst = cp.listing(bytes(self.radio.flash[:0x100000]))
        self.assertEqual(len(lst.channels), 50)
        self.assertEqual([(z.name, len(z.channels)) for z in lst.zones],
                         [("GMRS/FRS", 30), ("MURS", 5), ("HAM", 8), ("NOAA", 7)])
        self.assertEqual((len(lst.contacts), lst.group_lists, lst.problems), (1, 1, []))
        self.assertEqual(lst.radio_id, 1102)                                    # the radio keeps its own Radio ID


class TemplateFile(Home):
    def test_make_the_template_from_a_backup(self):
        with self.assertRaises(actions.ActionError) as e:
            actions.template_load()
        self.assertIn("There is no saved codeplug.", str(e.exception))
        tpl = actions.template_new(self.backup_folder())
        self.assertEqual((tpl["revision"], [c["name"] for c in tpl["channels"]]), (1, ["ENC", "CLEAR", "Channel575"]))
        self.assertEqual(tpl["source"]["radio_id"], 1102)
        self.assertEqual(actions.template_load(), tpl)
        text = template.file().read_text()
        self.assertEqual(template.file(), template.path_of("Template"))      # the first save: "Template"
        self.assertNotIn("radio_alias", text)
        self.assertNotIn(KEY.hex()[:24], text)                                # no key data in the file

    def test_save_as_replaces_a_saved_codeplug(self):
        """Save Codeplug As lists the saved codeplugs; one of them is replaced."""
        tpl = actions.template_new(self.backup_folder())                     # "Template", revision 1
        tpl["channels"][0]["name"] = "FLEET"
        actions.template_save_as(copy.deepcopy(tpl), "Fleet")                # "Fleet", revision 1
        actions.template_save(copy.deepcopy(tpl))                            # "Fleet", revision 2
        self.assertEqual(template.revisions(), {"Template": 1, "Fleet": 2})
        other = actions.template_load()
        other["channels"][0]["name"] = "OTHER"
        saved = actions.template_replace(copy.deepcopy(other), "template")  # case is not compared
        self.assertEqual(saved["revision"], 2)                               # the next revision of "Template"
        self.assertEqual(template.file(), template.path_of("Template"))      # and it is the current one now
        self.assertEqual(template.revisions(), {"Template": 2, "Fleet": 2})
        self.assertTrue((template.folder() / "template-history" / "Template-r0001.json").exists())
        with self.assertRaises(actions.ActionError):
            actions.template_replace(copy.deepcopy(other), "Nothing")
        # 99 revisions at most: then a new name.
        last = json.loads(template.path_of("Fleet").read_text())
        last["revision"] = 99
        template.path_of("Fleet").write_text(json.dumps(last))
        with self.assertRaises(actions.ActionError) as e:
            actions.template_replace(copy.deepcopy(other), "Fleet")
        self.assertEqual(str(e.exception), actions.REVISION_LIMIT % ("Fleet", 99))
        template.set_current(template.path_of("Fleet"))
        with self.assertRaises(actions.ActionError):
            actions.template_save(copy.deepcopy(other))
        self.assertEqual(json.loads(template.path_of("Fleet").read_text())["revision"], 99)   # nothing saved
        last["revision"] = 2
        template.path_of("Fleet").write_text(json.dumps(last))
        template.set_current(template.path_of("Template"))
        self.assertEqual(words.REPLACE_LINE % (3, "Fleet"),
                         "The displayed codeplug becomes revision 3 of Fleet. The earlier revisions are kept.")

    def test_save_as_uses_the_file_window(self):
        """The file window of the system, as for Open Codeplug."""
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui import template_page
            from s6cps.ui.qt import QtWidgets
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        from test_channel_order import Host
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        host = Host()
        host.template_saved = lambda: None
        asked = []
        host.confirm = lambda question, *_a, **_k: asked.append(question) or True
        page = template_page.TemplatePage(host)
        self.addCleanup(page.deleteLater)

        def save(*paths_):
            answers = [(str(p), "") for p in paths_]
            with mock.patch.object(template_page.QtWidgets.QFileDialog, "getSaveFileName", side_effect=answers):
                return page.save_as()
        folder = template.folder()
        self.assertFalse(save(""))                                           # Cancel
        self.assertIsNone(page.saved)
        self.assertTrue(save(folder / "Fleet"))                              # the ending is added
        self.assertEqual((template.revisions(), asked), ({"Fleet": 1}, []))
        self.assertTrue(save(folder / "Fleet.s6template"))                   # the file window asked already
        self.assertEqual((template.revisions(), asked), ({"Fleet": 2}, []))
        self.assertTrue(save(folder / "fleet"))                              # it did not: the CPS asks
        self.assertEqual((template.revisions(), asked), ({"Fleet": 3}, [words.REPLACE_QUESTION % "Fleet"]))
        with mock.patch.object(template_page.QtWidgets.QMessageBox, "warning") as warning:
            self.assertFalse(save(folder / "Fl#et", ""))                     # a wrong name: the window opens again
            warning.assert_called_once()
        other = Path(self.tmp.name) / "stick"
        other.mkdir()
        self.assertTrue(save(other / "North"))                               # a copy there, the open file here
        self.assertEqual(template.file(), template.path_of("North"))
        self.assertEqual((other / "North.s6template").read_bytes(), template.path_of("North").read_bytes())

    def test_a_saved_template_loads_with_every_field(self):
        import dataclasses
        tpl = actions.template_new(self.backup_folder())
        back = actions.template_load()
        fields = {f.name for f in dataclasses.fields(cp.Channel)} | {"record"}
        for c in back["channels"]:
            self.assertEqual(set(c), fields, c["number"])                     # nothing is filled in on load
        self.assertTrue(all({"p1", "sample"} <= set(z) for z in back["zones"]))
        self.assertEqual(back, tpl)
        self.assertEqual(tp.problems(template.lists_of(back)), [])

    def test_a_field_the_cps_does_not_have_is_not_used(self):
        tpl = actions.template_new(self.backup_folder())
        entry = dict(tpl["channels"][0], vox=True, header_info=1)            # in a file of an earlier CPS
        self.assertEqual(form.as_channel(entry), form.as_channel(tpl["channels"][0]))
        self.assertEqual(form.channel_rows([entry]), form.channel_rows([tpl["channels"][0]]))

    def test_a_template_is_not_replaced_without_the_word(self):
        folder = self.backup_folder()
        actions.template_new(folder)
        with self.assertRaises(actions.ActionError) as e:
            actions.template_new(folder)
        self.assertEqual(str(e.exception), "A saved codeplug exists already. It was not changed.")
        self.assertEqual(actions.template_new(folder, replace=True)["revision"], 2)

    def test_each_save_is_a_new_revision_and_the_one_before_is_kept(self):
        tpl = actions.template_new(self.backup_folder())
        tpl["channels"][0]["name"] = "RENAMED"
        self.assertEqual(actions.template_save(tpl)["revision"], 2)
        kept = json.loads((template.folder() / "template-history" / "Template-r0001.json").read_text())
        self.assertEqual(kept["channels"][0]["name"], "ENC")
        self.assertEqual(actions.template_load()["channels"][0]["name"], "RENAMED")

    def test_named_templates(self):
        """More than one Template: one file each, its own revisions; the one opened or saved last is current."""
        tpl = actions.template_new(self.backup_folder())                      # the first Template
        self.assertEqual((template.name(), tpl["revision"]), ("Template", 1))
        self.assertEqual((template.name(), actions.template_load()["revision"]), ("Template", 1))
        fire = actions.template_save_as(copy.deepcopy(tpl), "Fire Department")
        self.assertEqual((template.name(), fire["revision"]), ("Fire Department", 1))
        fire["channels"][0]["name"] = "FIRE 1"
        self.assertEqual(actions.template_save(fire)["revision"], 2)         # Save Template: the open one
        self.assertTrue((template.folder() / "template-history" / "Fire Department-r0001.json").exists())
        self.assertEqual(template.revisions(), {"Template": 1, "Fire Department": 2})
        with self.assertRaises(actions.ActionError) as e:
            actions.template_save_as(copy.deepcopy(tpl), "fire department")
        self.assertEqual(str(e.exception),
                         "A saved codeplug with the name fire department exists already. Enter a different name.")
        for bad in ("", " x", "a/b", "x" * 41, "..\\x"):
            with self.assertRaises(actions.ActionError):
                actions.template_save_as(copy.deepcopy(tpl), bad)
        first = actions.template_open(template.path_of("Template"))
        self.assertEqual((template.name(), first["channels"][0]["name"]), ("Template", tpl["channels"][0]["name"]))
        radios = {"aa": {"label": "A", "variant": "5w", "template_revision": 2, "template_name": "Fire Department"},
                  "bb": {"label": "B", "variant": "5w", "template_revision": 1, "template_name": "Fire Department"},
                  "cc": {"label": "C", "variant": "10w", "template_revision": 1},       # from before there were names
                  "dd": {"label": "D", "variant": "5w", "template_revision": 1, "template_name": "Gone"}}
        self.assertEqual([row[4] for row in words.fleet_rows(radios)],
                         ["Fire Department 2", "Fire Department 1", "1", "Gone 1"])
        self.assertEqual(actions.template_of(template.lists_of(tpl)), ("Template", 1))     # the open one first
        self.assertEqual(actions.template_of(template.lists_of(fire)), ("Fire Department", 2))
        old = copy.deepcopy(fire)
        old["channels"][0]["name"] = "FIRE 2"
        self.assertIsNone(actions.template_of(template.lists_of(old)))      # not a saved revision
        self.assertEqual(words.outcome(words.WRITE, 2, "Fire Department"),
                         "Write successful and verified. The radio has Fire Department, revision 2.")
        self.assertEqual(words.template_title("Template", 3), "revision 3")

    def test_templates_stay_in_their_folder(self):
        import os
        import stat
        import tempfile
        tpl = actions.template_new(self.backup_folder())
        fire = actions.template_save_as(copy.deepcopy(tpl), "Fire")
        fire["channels"][0]["name"] = "FIRE 1"
        actions.template_save(fire)                                           # Fire revision 2
        actions.template_save(actions.template_open(template.path_of("Template")))      # Template revision 2
        # The open Template's file is gone: then "Template" is the current one.
        actions.template_open(template.path_of("Fire"))
        template.path_of("Fire").unlink()
        self.assertEqual((template.name(), actions.template_load()["revision"]), ("Template", 2))
        self.assertEqual(template.revisions(), {"Template": 2})
        # A file from another folder is copied in; that folder is not changed.
        with tempfile.TemporaryDirectory() as outside:
            os.chmod(outside, 0o755)
            other = Path(outside) / "Events.s6template"
            other.write_text(json.dumps(tpl), encoding="utf-8")
            opened = actions.template_open(other)
            self.assertEqual((template.name(), template.current()), ("Events", template.path_of("Events")))
            self.assertEqual(actions.template_save(opened)["revision"], 2)
            self.assertEqual(json.loads(other.read_text())["revision"], 1)   # the file outside is as it was
            self.assertEqual(sorted(p.name for p in Path(outside).iterdir()), ["Events.s6template"])
            self.assertEqual(stat.S_IMODE(os.stat(outside).st_mode), 0o755)
            with self.assertRaises(actions.ActionError) as e:
                actions.template_open(other)                                  # the name is taken now
            self.assertIn("A saved codeplug with the name Events exists already", str(e.exception))
            bad = Path(outside) / "a.b.s6template"
            bad.write_text(json.dumps(tpl), encoding="utf-8")
            with self.assertRaises(actions.ActionError):
                actions.template_open(bad)
        self.assertEqual(stat.S_IMODE(os.stat(template.path_of("Template")).st_mode), 0o600)

    def test_a_template_with_a_problem_is_not_saved(self):
        tpl = actions.template_new(self.backup_folder())
        tpl["zones"][0]["channels"].append(77)
        with self.assertRaises(actions.ActionError) as e:
            actions.template_save(tpl)
        self.assertEqual(str(e.exception), "Zone 1: Channel 77 is not in the Channels.")
        self.assertEqual(actions.template_load()["revision"], 1)


class WriteTemplate(Home):
    def setUp(self):
        super().setUp()
        tpl = actions.template_new(self.backup_folder())
        tpl["channels"][1]["name"] = "CLEAR 2"
        new = copy.deepcopy(tpl["channels"][0])
        new.update(number=4, name="FOURTH")
        tpl["channels"].append(new)
        tpl["zones"][0]["channels"].append(4)
        self.template = actions.template_save(tpl)                           # revision 2

    def test_looking_first_writes_nothing(self):
        saved = len(backup.find(self.root))
        report, tpl = self.write(write=False)
        self.assertTrue(report.to_write)
        self.assertEqual((report.backup_folder, len(backup.find(self.root))), (None, saved))   # a Write saves nothing
        self.assertEqual(self.writes_sent(), [])
        self.assertNotIn("template_revision", roster.load()[UNIT])

    def test_write(self):
        identity = bytes(self.radio.flash[0x00E0:0x00EC])
        end = cp.chain_end(bytes(self.radio.flash))                          # the key block ends there
        keys = bytes(self.radio.flash[0x20000:0x20000 + end])
        saved = len(backup.find(self.root))
        report, tpl = self.write()
        self.assertTrue(report.done)
        self.assertEqual((report.backup_folder, len(backup.find(self.root))), (None, saved))   # a Write saves nothing
        lst = cp.listing(bytes(self.radio.flash))
        self.assertEqual([c.name for c in lst.channels], ["ENC", "CLEAR 2", "Channel575", "FOURTH"])
        self.assertEqual((lst.zones[0].channels, lst.leftovers, lst.problems), ([1, 2, 3, 4], {}, []))
        self.assertEqual(bytes(self.radio.flash[0x00E0:0x00EC]), identity)    # Radio Alias and Radio ID
        self.assertEqual(bytes(self.radio.flash[0x20000:0x20000 + end]), keys)   # a Write keeps the key block
        self.assertEqual(roster.load()[UNIT]["template_revision"], 2)
        # The codeplug record (1.3.46): name, revision and save date, after the blocks that were there.
        from s6cps.core import template
        date = int(self.template["saved"][:10].replace("-", ""))
        self.assertEqual(cp.record_of(bytes(self.radio.flash)), (template.name(), 2, date))

        self.radio.requests.clear()
        radios = roster.load()
        radios[UNIT].update(template_written="2020-01-01", template_revision=roster.NOT_SAVED)
        roster.save(radios)
        report, tpl = self.write()                                            # the radio has the Template now
        self.assertEqual((report.to_write, self.writes_sent()), ([], []))
        entry = roster.load()[UNIT]                                           # no data was written: the date stays
        self.assertEqual((entry["template_revision"], entry["template_written"]), (2, "2020-01-01"))

    def test_the_display_name_goes_to_the_radio(self):
        from s6cps.core import template
        tpl = actions.template_load()
        tpl["display_name"] = "North Ops"
        saved = actions.template_save(tpl)                                  # saved with the codeplug
        self.assertEqual(actions.template_load()["display_name"], "North Ops")
        self.write()
        date = int(saved["saved"][:10].replace("-", ""))
        self.assertEqual(cp.record_of(bytes(self.radio.flash)), ("North Ops", saved["revision"], date))
        self.assertEqual(roster.load()[UNIT]["template_name"], "North Ops")   # the Fleet view shows the radio's name
        # The line after a Read.
        import types
        read = types.SimpleNamespace(data={"flash-first-1mb.bin": bytes(self.radio.flash)})
        self.assertEqual(actions.radio_record(read), ("North Ops", saved["revision"], date))
        self.assertEqual(words.read_record_line(("Fleet", 13, 20261220)),
                         "The radio has Fleet, revision 13, saved 20 December 2026.")
        self.assertEqual(words.read_record_line(("Fleet", 13, 0)), "The radio has Fleet, revision 13.")
        self.assertEqual(words.read_record_line(None), "")

    def test_write_sends_changes_that_are_not_saved_and_saves_nothing(self):
        tpl = copy.deepcopy(self.template)
        tpl["channels"][0]["name"] = "NOT SAVED"
        report, _ = actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        self.assertEqual(cp.listing(bytes(self.radio.flash)).channels[0].name, "NOT SAVED")
        self.assertEqual(actions.template_load(), self.template)             # the file is as it was: revision 2
        self.assertEqual(roster.load()[UNIT]["template_revision"], roster.NOT_SAVED)
        self.assertEqual(words.fleet_rows(roster.load())[0][4], "Not a saved revision")
        self.assertEqual(words.fleet_rows(roster.load())[0][7:], ("Not read", "-"))      # never connected
        from datetime import date
        self.assertTrue(roster.note_firmware(UNIT, "1.1.0", today=date(2026, 12, 12)))
        self.assertFalse(roster.note_firmware(UNIT, "1.1.0", today=date(2026, 12, 12)))     # nothing new: no save
        self.assertEqual(words.fleet_rows(roster.load())[0][7:], ("1.1.0", "2026-12-12"))
        self.assertTrue(roster.note_firmware(UNIT, None, today=date(2026, 12, 13)))         # not a known release
        self.assertEqual(words.fleet_rows(roster.load())[0][7:], ("Not known", "2026-12-13"))
        self.assertFalse(roster.note_firmware("no such radio", "1.1.0"))
        self.assertEqual(words.outcome(words.WRITE, None),
                         "Write successful and verified. The codeplug is not saved.")

    def test_the_radio_id_and_the_radio_alias_are_written_only_with_the_option(self):
        tpl = copy.deepcopy(self.template)
        tpl["radio"] = {"radio_id": 1003, "alias": "B3", "write": False}
        actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        lst = cp.listing(bytes(self.radio.flash))
        self.assertEqual((lst.radio_id, lst.radio_name), (1102, "A"))         # the option is off: kept
        self.assertEqual(roster.load()[UNIT]["template_revision"], 2)         # the lists are those of revision 2

        tpl["radio"]["write"] = True
        with self.assertRaises(actions.ActionError):                          # a change of the Radio ID: asked first
            actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        from s6cps.core import model
        change = actions.radio_id_change(tpl, model.Identity(unit=UNIT, radio_id=1102))
        report, _ = actions.write_connected(True, tpl=tpl, radio_change=change, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        lst = cp.listing(bytes(self.radio.flash))
        self.assertEqual((lst.radio_id, lst.radio_name), (1003, "B3"))
        self.assertEqual([c.name for c in lst.channels], ["ENC", "CLEAR 2", "Channel575", "FOURTH"])
        self.assertEqual(roster.load()[UNIT]["radio_id"], 1003)               # the Radio Profile is in step
        self.assertNotIn("radio", actions.template_load())                    # never in the Template

    def test_a_radio_id_that_is_wrong_is_not_written(self):
        for radio, why in (({"radio_id": 0, "alias": "A", "write": True}, "The Radio ID must be a number from 1"),
                           ({"radio_id": "x", "alias": "A", "write": True}, "The Radio ID must be a number from 1"),
                           ({"radio_id": 5, "alias": "NINE CHAR", "write": True}, "a maximum of 8 characters")):
            tpl = dict(copy.deepcopy(self.template), radio=radio)
            with self.assertRaises(actions.ActionError) as e:
                actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
            self.assertIn(why, str(e.exception))
        self.assertEqual(self.writes_sent(), [])
        self.assertEqual(tp.radio_problems({"radio_id": 0, "alias": "", "write": False}), [])

    def test_a_read_becomes_the_codeplug_of_the_window(self):
        from types import SimpleNamespace
        read = SimpleNamespace(data={"flash-first-1mb.bin": bytes(self.radio.flash)},
                               manifest={"taken": "2026-12-12T14:05:00", "radio": {"radio_id": 1102, "unit": UNIT}})
        codeplug = actions.codeplug_of(read)
        self.assertEqual([c["name"] for c in codeplug["channels"]], ["ENC", "CLEAR", "Channel575"])
        self.assertEqual(codeplug["radio"], {"radio_id": 1102, "alias": "A", "write": False})
        saved = actions.template_save(codeplug)                              # Save Template: revision 3
        self.assertEqual((saved["revision"], "radio" in saved), (3, False))
        self.assertEqual(tp.apply_radio(codeplug["radio"], bytes(self.radio.flash)), bytes(self.radio.flash))

    def test_a_read_of_a_radio_that_has_the_template_is_the_template(self):
        from types import SimpleNamespace
        self.write()                                                          # the radio has revision 2
        read = SimpleNamespace(data={"flash-first-1mb.bin": bytes(self.radio.flash)},
                               manifest={"taken": "2026-12-12T14:05:00", "radio": {"radio_id": 1102, "unit": UNIT}})
        codeplug = actions.codeplug_of(read)
        from s6cps.core import template
        mine, saved = template.lists_of(codeplug), template.lists_of(self.template)
        self.assertNotEqual(mine, saved)                                      # the bytes they started from differ
        self.assertTrue(tp.same(mine, saved))                                 # what they put in a radio does not
        roster.note_template(UNIT, roster.NOT_SAVED)
        actions.write_connected(True, tpl=codeplug, radios=self.radios, **self.options())
        self.assertEqual(roster.load()[UNIT]["template_revision"], 2)
        mine["channels"][0]["name"] = "OTHER"
        self.assertFalse(tp.same(mine, saved))
        self.assertFalse(tp.same(mine, {"channels": [{}], "zones": [], "contacts": [], "rx_group_lists": []}))

    def test_a_write_that_keeps_the_record_of_the_radio(self):
        """A codeplug as it was read, with a new Radio Alias: the UV390 and its Radio Profile keep the record."""
        from s6cps.devices import tyt_og_codeplug as cp
        image = tp.apply_record(("Fleet", 12, "2026-12-20 10:00:00"), bytes(self.radio.flash[:0x100000]))
        self.radio.flash[:0x100000] = image
        codeplug = dict(template.new(tp.from_image(image), "test"), radio=dict(tp.radio_of(image), alias="E", write=True))
        report, _ = actions.write_connected(True, tpl=codeplug, record=actions.KEEP_RECORD, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        after = bytes(self.radio.flash[:0x100000])
        self.assertEqual((tp.radio_of(after)["alias"], cp.record_of(after)), ("E", ("Fleet", 12, 20261220)))
        entry = roster.load()[UNIT]
        self.assertEqual((entry["template_revision"], entry["template_name"]), (12, "Fleet"))

    def test_the_settings_are_written_only_if_the_option_is_on(self):
        from types import SimpleNamespace
        from s6cps.devices import tyt_og_settings as st
        record = bytearray(self.radio.flash[st.ADDR:st.ADDR + st.SIZE])       # a radio with permitted values
        for field in st.FIELDS:
            if field[3] not in ("text", "pin", "table"):
                st._put(record, field[3], field[4], st.allowed(field)[0])
        self.radio.flash[st.ADDR:st.ADDR + st.SIZE] = record
        read = SimpleNamespace(data={"flash-first-1mb.bin": bytes(self.radio.flash)},
                               manifest={"taken": "2026-12-12T14:05:00", "radio": {"radio_id": 1102, "unit": UNIT}})
        codeplug = actions.codeplug_of(read)
        settings = codeplug["settings"]
        self.assertFalse(settings["write"])
        self.radio.flash[st.ADDR_BUTTONS + 5] = 0           # Side Button 2, Hold + Knob: an empty byte is set (test_buttons)
        self.radio.flash[st.ADDR_STAR_LONG] = 4             # as the * key
        self.assertEqual(st.apply_settings(dict(settings, write=True), bytes(self.radio.flash)),
                         bytes(self.radio.flash))                             # the same values: the same bytes
        before = bytearray(self.radio.flash[st.ADDR:st.ADDR + st.SIZE])
        before[0x24] &= 0xEF                                # each Write clears the "Settings Updated" bit (1.3.10)
        before = bytes(before)
        settings.update(brightness_day=70, key_beep=False)
        actions.write_connected(True, tpl=codeplug, radios=self.radios, **self.options())
        self.assertEqual(bytes(self.radio.flash[st.ADDR:st.ADDR + st.SIZE]), before)     # the option is off
        settings["write"] = True
        report, _ = actions.write_connected(True, tpl=codeplug, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        after = bytes(self.radio.flash[st.ADDR:st.ADDR + st.SIZE])
        now = st.settings_of(bytes(self.radio.flash))
        self.assertTrue(st.same(now, settings))
        changed = {i for i in range(st.SIZE) if after[i] != before[i]}
        self.assertTrue(changed <= {36, 37, 38, 39, 78}, changed)      # no other byte of the record
        self.assertNotIn("tx_power", now)                                   # byte 70: not used (firmware 1.3.23)
        settings["welcome_1"] = "SENTINEL6"
        actions.write_connected(True, tpl=codeplug, radios=self.radios, **self.options())
        self.assertEqual(bytes(self.radio.flash[0x7540:0x7550]), b"SENTINEL6" + b"\xff" * 7)
        settings["welcome_2"] = "more than 16 characters"
        with self.assertRaises(actions.ActionError):
            actions.write_connected(True, tpl=codeplug, radios=self.radios, **self.options())
        settings["welcome_2"] = ""
        # No Advanced menu: the CPS does not write 0x7538 or option bit 23.
        self.radio.flash[0x7538:0x7540] = b"9999" + b"\xff" * 4
        level = self.radio.flash[st.ADDR + 38] & 0x80                         # option bit 23
        settings["units"] = True
        actions.write_connected(True, tpl=codeplug, radios=self.radios, **self.options())
        self.assertEqual(bytes(self.radio.flash[0x7538:0x7540]), b"9999" + b"\xff" * 4)
        self.assertEqual(self.radio.flash[st.ADDR + 38] & 0x80, level)
        self.assertTrue(self.radio.flash[st.ADDR + 37] & 1)                   # option bit 8: Units
        settings["beep_volume"] = 11
        with self.assertRaises(actions.ActionError):
            actions.write_connected(True, tpl=codeplug, radios=self.radios, **self.options())

    def test_buttons(self):
        """The button table at 0x7560: a byte that is not valid is the standard of its press."""
        from s6cps.devices import tyt_og_settings as st
        image = bytearray(self.radio.flash)
        image[st.ADDR_BUTTONS:st.ADDR_BUTTONS + 10] = b"\xff" * 10
        got = st.settings_of(bytes(image))
        self.assertEqual({n: got[n] for n in st.BUTTON_STANDARD}, st.BUTTON_STANDARD)
        self.assertEqual((got["sb1_short"], got["sb2_long"], got["sb2_knob"], got["sb1_knob"],
                          got["updown_short"], got["updown_long"]), (2, 1, 0, 2, 1, 1))
        # Scan On/Off, Monitor, Unassigned, TX Power, Zone Up/Down, Squelch Up/Down
        image[st.ADDR_BUTTONS + 8:st.ADDR_BUTTONS + 10] = bytes([2, 9])         # 9: out of range
        got = st.settings_of(bytes(image))
        self.assertEqual((got["updown_short"], got["updown_long"]), (1, 1))     # 2: the old Talkgroup / Squelch
        keys = {"write": True, "updown_short": 1}                               # written as Zone Up/Down
        self.assertEqual(st.apply_settings(keys, bytes(image))[st.ADDR_BUTTONS + 8], 1)
        fields = {f[0]: f for f in st.FIELDS}
        self.assertIn(1, st.allowed(fields["sb1_long"]))                    # Monitor: a Long Press of a side button
        for name in ("sb1_short", "sb2_short", "hash_long"):
            self.assertNotIn(1, st.allowed(fields[name]))
        self.assertEqual(st.allowed(fields["sb1_knob"]), [0, 1, 2])
        self.assertEqual(st.allowed(fields["sb2_knob"]), [0, 1, 2])             # no Talkgroup
        for name in ("sb1_short", "sb1_long", "sb2_short", "sb2_long", "hash_long"):
            self.assertIn(8, st.allowed(fields[name]))                          # VFO/Channel Mode
            self.assertEqual(st.value_text(fields[name], 9), "Backlight")
            self.assertNotEqual(st.BUTTON_STANDARD[name], 8)                     # never a standard
        image[st.ADDR_BUTTONS:st.ADDR_BUTTONS + 8] = bytes([1, 9, 2, 0, 4, 2, 0xFF, 7])
        got = st.settings_of(bytes(image))
        self.assertEqual([got[n] for n in ("sb1_short", "sb1_long", "sb2_short", "sb2_long", "sb1_knob", "sb2_knob",
                                           "hash_long")], [0, 9, 2, 0, 2, 2, 7])
        image[st.ADDR_BUTTONS + 4:st.ADDR_BUTTONS + 6] = bytes([3, 4])           # the old Talkgroup; 4 reads as the standard
        got = st.settings_of(bytes(image))
        self.assertEqual((got["sb1_knob"], got["sb2_knob"]), (0, 0))
        knobs = {"write": True, "sb1_knob": 0, "sb2_knob": 0}
        after = st.apply_settings(knobs, bytes(image))                          # written as Unassigned
        self.assertEqual(after[st.ADDR_BUTTONS + 4:st.ADDR_BUTTONS + 6], bytes([0, 0]))
        blank = bytearray(self.radio.flash)
        blank[st.ADDR_BUTTONS:st.ADDR_BUTTONS + 10] = b"\xff" * 10
        record = bytearray(blank[st.ADDR:st.ADDR + st.SIZE])                 # a radio with permitted values
        for field in st.FIELDS:
            if field[3] not in ("text", "pin", "table"):
                st._put(record, field[3], field[4], st.allowed(field)[0])
        blank[st.ADDR:st.ADDR + st.SIZE] = record
        same = dict(st.settings_of(bytes(blank)), write=True)
        expected = bytearray(blank)                 # the standards: the bytes stay 0xFF, but not the knob of Side
        expected[st.ADDR_BUTTONS + 5] = 0           # Button 2: older firmware reads 0xFF as Talkgroup
        expected[st.ADDR_STAR_LONG] = 4             # and the * key: always Keypad Lock
        self.assertEqual(st.apply_settings(same, bytes(blank)), bytes(expected))
        other = bytearray(blank)
        for at in (82, 83, 90, 96, 97, 98):     # reserved bytes, and Bearing and Coordinate Format at a value
                                                # that reads as their standard: a Write keeps them
            other[st.ADDR + at] = 0x5A
        other[st.ADDR + st.BITS] ^= 1 << 3                                  # option bit 3, the old Battery Display
        after = st.apply_settings(same, bytes(other))
        self.assertEqual([after[st.ADDR + at] for at in (82, 83, 90, 96, 97, 98)], [0x5A] * 6)
        self.assertEqual(after[st.ADDR + st.BITS] & 8, other[st.ADDR + st.BITS] & 8)
        same.update(sb2_long=0, sb1_short=3, sb1_knob=1, updown_long=0)
        after = st.apply_settings(same, bytes(blank))
        self.assertEqual(after[st.ADDR_BUTTONS:st.ADDR_BUTTONS + 10],
                         bytes([3, 0xFF, 0xFF, 0, 1, 0, 4, 0xFF, 0xFF, 0]))
        self.assertEqual({i for i in range(len(after)) if after[i] != blank[i]},
                         {st.ADDR_BUTTONS, st.ADDR_BUTTONS + 3, st.ADDR_BUTTONS + 4, st.ADDR_BUTTONS + 5,
                          st.ADDR_STAR_LONG, st.ADDR_BUTTONS + 9})
        same["sb1_short"] = 1                                               # Monitor is not for a Short Press
        self.assertEqual(st.problems(same), ["The value of the setting Side Button 1, Short Press is not permitted."])

    def test_only_the_star_key_locks(self):
        """Keypad Lock is always the long press of the * key and no choice. Each other press that has it is Unassigned."""
        from s6cps.devices import tyt_og_settings as st
        presses = {"sb1_short": 0, "sb1_long": 1, "sb2_short": 2, "sb2_long": 3, "hash_long": 7}
        self.assertNotIn("star_long", st.NAMES)
        for field in st.FIELDS:
            self.assertNotIn("Keypad Lock", [text for _, text in field[5]] if isinstance(field[5], list) else [])
        image = bytearray(self.radio.flash)
        for star in (0, 2, 4, 0xFF):
            for at in presses.values():
                image[st.ADDR_BUTTONS + at] = 4
            image[st.ADDR_STAR_LONG] = star
            got = st.settings_of(bytes(image))
            self.assertEqual([got[name] for name in presses], [0] * 5)
            after = st.apply_settings(dict({name: got[name] for name in presses}, write=True), bytes(image))
            self.assertEqual([after[st.ADDR_BUTTONS + at] for at in presses.values()], [0] * 5)
            self.assertEqual(after[st.ADDR_STAR_LONG], 4)
        # A saved codeplug that has it
        codeplug = template.new(tp.from_image(bytes(self.radio.flash)), "test")
        codeplug["settings"] = dict(got, star_long=2, **dict.fromkeys(presses, 4))
        with tempfile.TemporaryDirectory() as folder:
            template.save(codeplug, Path(folder) / "lock.json")
            settings = template.load(Path(folder) / "lock.json")["settings"]
        self.assertEqual([settings[name] for name in presses], [0] * 5)
        self.assertNotIn("star_long", settings)
        self.assertEqual(st.problems(dict({name: settings[name] for name in presses}, write=True)), [])

    def test_each_setting_has_a_hint(self):
        from s6cps.devices import tyt_og_settings as st
        self.assertEqual(sorted(st.HINTS), sorted(st.NAMES))
        for name, hint in st.HINTS.items():
            self.assertTrue(hint.endswith(".") and len(hint) > 20, name)

    def test_settings_of_an_unknown_layout_are_not_read_or_written(self):
        from s6cps.devices import tyt_og_settings as st
        image = bytearray(self.radio.flash)
        image[st.ADDR:st.ADDR + 4] = (0x4782).to_bytes(4, "little")
        self.assertIsNone(st.settings_of(bytes(image)))
        with self.assertRaises(ValueError):
            st.apply_settings({"write": True, "brightness_day": 50}, bytes(image))
        self.assertEqual(st.apply_settings({"write": False, "brightness_day": 50}, bytes(image)), bytes(image))

    def test_a_second_read_that_differs_stops_the_write(self):
        """No backup is taken, so each part that will be written is read a second time."""
        answer, whole = self.radio.answer, []

        def wrong_after_the_first_read(req):
            out = answer(req)
            if req[0:1] == b"R" and req[1] == oglink.AREA_FLASH:
                address, length = struct.unpack(">LH", req[2:8])
                if whole:
                    out = out[:3] + bytes([out[3] ^ 0x01]) + out[4:]
                elif address + length >= tyt_og.FIRST_MB:
                    whole.append(True)
            return out

        self.radio.answer = wrong_after_the_first_read
        with self.assertRaises(actions.ActionError) as e:
            self.write()
        self.assertIn("2 reads of the radio", str(e.exception))
        self.assertIn("No data was written to the radio.", str(e.exception))
        self.assertEqual(self.writes_sent(), [])

    def test_the_next_radio_keeps_its_own_radio_id(self):
        other = bytes(767) + b"\x02"
        unit = hashlib.sha256(other).hexdigest()[:12]
        image = bytearray(made_up_image())
        image[0x00E0:0x00EC] = b"B\xff\xff\xff\xff\xff\xff\xff" + bytes.fromhex("00001002")
        image[0x3780] = 0x01                                                  # this radio has 1 channel only
        self.radio = FakeRadio(bytes(image), registers=other)
        self.radios[unit] = {"variant": "5w", "label": "B"}
        roster.save(self.radios)
        report, tpl = self.write()
        lst = cp.listing(bytes(self.radio.flash))
        self.assertEqual((lst.radio_id, lst.radio_name), (1002, "B"))
        self.assertEqual([c.name for c in lst.channels], ["ENC", "CLEAR 2", "Channel575", "FOURTH"])
        self.assertEqual(roster.load()[unit]["template_revision"], 2)

    def test_a_radio_with_no_radio_profile_is_refused(self):
        self.radios.clear()
        with self.assertRaises(actions.ActionError) as e:
            self.write()
        self.assertIn("has no Radio Profile", str(e.exception))
        self.assertEqual(self.writes_sent(), [])


class ZoneScan(unittest.TestCase):
    """P1 and the Priority Sample Time of each zone: block type 11 of the custom data
    (firmware 1.3.23: P1 only; P2 of every entry is 0xFFFF)."""

    def setUp(self):
        self.image = made_up_image()
        self.lists = tp.from_image(self.image)
        self.zone = self.lists["zones"][0]

    def blocks(self, image):
        return [(kind, length) for kind, _, length in cp.custom_blocks(image)]

    def test_no_block_and_the_defaults_write_nothing(self):
        self.assertEqual(tp.scan_of(self.zone), (0x0000, 8))                   # P1 Selected Channel, 2 s
        self.assertNotIn("p2", self.zone)
        after = tp.apply(self.lists, self.image)
        self.assertEqual(after[0x20000:0x30000], cp.without_leftovers(self.image)[0x20000:0x30000])

    def test_the_block_is_added_where_the_chain_ends(self):
        before = cp.without_leftovers(self.image)
        end = cp.chain_end(before)
        self.zone.update(p1=2, sample=4)
        after = tp.apply(self.lists, self.image)
        self.assertEqual(self.blocks(after), self.blocks(before) + [(11, 416)])
        self.assertEqual(after[0x20000:0x20000 + end], before[0x20000:0x20000 + end])     # the chain before it stays
        block = 0x20000 + end + 8
        self.assertEqual(after[block:block + 2], bytes([1, 69]))
        self.assertEqual(after[block + 2:block + 8], bytes.fromhex("0200ffff0400"))     # P1 2, P2 not used, 1 s
        self.assertEqual(after[block + 8:block + 14], bytes.fromhex("0000ffff0800"))    # zone 2: the defaults
        self.assertEqual(after[block + 416:block + 424], b"\xff" * 8)              # the chain ends there
        self.assertEqual(cp.zone_scan(after)[1], (2, 4))
        self.assertEqual(tp.scan_of(tp.from_image(after)["zones"][0]), (2, 4))
        self.assertTrue(tp.same(tp.from_image(after), self.lists))
        # A second Write puts the data in the same place: nothing moves.
        self.zone.update(p1=0xFFFF, sample=40)
        again = tp.apply(self.lists, after)
        self.assertEqual(self.blocks(again), self.blocks(after))
        self.assertEqual([i for i in range(0x20000, 0x30000) if again[i] != after[i]], [block + 2, block + 3, block + 6])
        self.assertFalse(tp.same(tp.from_image(after), self.lists))

    def test_a_p2_in_the_radio_is_not_read_and_a_write_clears_it(self):
        self.zone["p1"] = 2
        after = bytearray(tp.apply(self.lists, self.image))
        block = 0x20000 + cp.chain_end(cp.without_leftovers(self.image)) + 8
        after[block + 4:block + 6] = bytes([3, 0])                             # a P2 of 3
        self.assertEqual(cp.zone_scan(bytes(after))[1], (2, 8))
        again = tp.apply(self.lists, bytes(after))
        self.assertEqual(again[block + 4:block + 6], b"\xff\xff")

    def test_a_blank_area_gets_the_header(self):
        image = bytearray(self.image)
        image[0x20000:0x30000] = b"\xff" * 0x10000
        self.zone["sample"] = 12
        after = tp.apply(self.lists, bytes(image))
        self.assertEqual(after[0x20000:0x2000C], b"OpenGD77" + b"\xff" * 4)
        self.assertEqual(self.blocks(after), [(11, 416)])
        self.assertEqual(cp.zone_scan(after)[1], (0, 12))

    def test_a_block_of_another_size_or_no_room(self):
        self.zone["p1"] = 2
        image = bytearray(cp.without_leftovers(self.image))
        end = cp.chain_end(bytes(image))
        image[0x20000 + end:0x20000 + end + 8] = struct.pack("<LL", 11, 100)
        with self.assertRaises(ValueError) as e:
            tp.apply(self.lists, bytes(image))
        self.assertEqual(str(e.exception), "The firmware on this radio needs a newer version of Sentinel6 CPS. "
                                           "Update Sentinel6 CPS. No data was written to the radio.")
        image = bytearray(cp.without_leftovers(self.image))
        image[0x20000 + end:0x20000 + end + 8] = struct.pack("<LL", 9, 0xF000 - end - 8 - 100)   # a large block
        with self.assertRaises(ValueError) as e:
            tp.apply(self.lists, bytes(image))
        self.assertEqual(str(e.exception), "The zone scan data does not fit in the radio's memory. "
                                           "No data was written to the radio.")

    def test_values_that_are_not_permitted(self):
        for key, value in (("p1", 2000), ("p1", -1), ("sample", 1), ("sample", 41), ("p1", True)):
            lists = copy.deepcopy(self.lists)
            lists["zones"][0][key] = value
            self.assertTrue(any(p.startswith("Zone 1: The value of") for p in tp.problems(lists)), (key, value))

    def test_a_p1_outside_the_zone_is_selected_channel(self):
        """The scan stays in the zone. A codeplug that has such a P1: from a radio, from a file, and in a Write."""
        outside = self.zone["channels"].pop()
        inside = self.zone["channels"][0]
        self.zone.update(p1=inside, sample=4)
        image = bytearray(tp.apply(self.lists, self.image))
        at = next(at for kind, at, _ in cp.custom_blocks(bytes(image)) if kind == cp.CUSTOM_SCAN)
        struct.pack_into("<H", image, at + 2, outside)
        self.assertEqual(cp.zone_scan(bytes(image))[1][0], outside)
        read = tp.from_image(bytes(image))
        self.assertEqual((read["zones"][0]["p1"], read["zones"][0]["sample"]), (0, 4))
        self.zone["p1"] = outside
        self.assertEqual(tp.problems(self.lists), [])
        self.assertEqual(tp.scan_of(self.zone), (0, 4))                         # shown and written
        self.assertEqual(cp.zone_scan(tp.apply(self.lists, bytes(image)))[1], (0, 4))
        zones = copy.deepcopy(self.lists["zones"])
        tp.keep_p1_in_zone(zones)                                               # template.load()
        self.assertEqual(zones[0]["p1"], 0)
        codeplug = template.new(copy.deepcopy(self.lists), "test")
        with tempfile.TemporaryDirectory() as folder:
            template.save(codeplug, Path(folder) / "p1.json")
            self.assertEqual(template.load(Path(folder) / "p1.json")["zones"][0]["p1"], 0)
        for value in (inside, 0, 0xFFFF):
            zones[0]["p1"] = value
            tp.keep_p1_in_zone(zones)
            self.assertEqual(zones[0]["p1"], value)

    def test_the_window_rules(self):
        names = {c["number"]: c["name"] for c in self.lists["channels"]}
        self.assertEqual(form.priority_choices([2, 3], names)[:2], [(0xFFFF, "None"), (0, "Selected Channel")])
        self.assertEqual([v for v, _ in form.priority_choices([2, 3], names)[2:]], [2, 3])
        self.assertEqual([t for _, t in form.sample_choices()][:3] + [form.sample_text(40)], ["0.5 s", "0.75 s", "1 s", "10 s"])
        self.zone.update(p1=2)
        form.put(self.lists, "channels", dict(self.lists["channels"][1], number=9), was=2)    # renumbered: followed
        self.assertEqual(self.zone["p1"], 9)
        self.assertEqual(form.scan_cleanup(self.lists), [])
        form.remove(self.lists, "channels", 9)
        self.assertEqual(form.scan_cleanup(self.lists),
                         ["Channel 9 is not in zone 1 now. P1 of zone 1 is now Selected Channel."])
        self.assertEqual(tp.scan_of(self.zone), (0, 8))
        self.assertEqual(form.new_entry(self.lists, "zones"), {"number": 2, "name": "Zone 2", "channels": [],
                                                                "p1": 0, "sample": 8})
        self.assertEqual(form.ZONE_COLUMNS[-1], "P1")


class CodeplugRecord(unittest.TestCase):
    """The codeplug record in the radio (block type 12, firmware 1.3.48/1.3.49)."""

    def test_the_block(self):
        data = tp.record_block("Fleet North", 13, "2026-12-20 18:05:00")
        self.assertEqual(len(data), 48)
        self.assertEqual(data[:11], b"Fleet North")
        self.assertEqual(data[11:40], bytes(29))
        self.assertEqual(struct.unpack("<LL", data[40:]), (13, 20261220))
        self.assertEqual(tp.record_block("X" * 50, 1, None)[:40], b"X" * 40)   # cut at 40; no date: 0
        self.assertEqual(tp.record_block("X", 1, None)[44:], bytes(4))

    def test_added_then_replaced(self):
        image = bytearray(b"\xff" * 0x30000)
        image[0x20000:0x2000C] = b"OpenGD77" + b"\xff" * 4
        once = tp.apply_record(("Fleet", 3, "2026-12-20 10:00:00"), bytes(image))
        self.assertEqual(cp.record_of(once), ("Fleet", 3, 20261220))
        self.assertEqual([(k, n) for k, _, n in cp.custom_blocks(once)], [(12, 48)])
        twice = tp.apply_record(("Fleet", 4, "2026-12-21 10:00:00"), once)
        self.assertEqual(cp.record_of(twice), ("Fleet", 4, 20261221))
        self.assertEqual([(k, n) for k, _, n in cp.custom_blocks(twice)], [(12, 48)])   # in place, not a second one
        self.assertEqual(tp.apply_record(None, bytes(image)), bytes(image))
        self.assertEqual(tp.remove_record(bytes(image)), bytes(image))          # no record: nothing changes
        from s6cps.devices import tyt_og_codeplug as c
        one = bytearray(tp.apply_record(("Fleet", 3, "2026-12-20 10:00:00"), bytes(image)))
        end = c.ADDR_CUSTOM + c.chain_end(bytes(one))                           # a block after the record moves up
        one[end:end + 16] = struct.pack("<LL", 99, 8) + b"12345678"
        gone = tp.remove_record(bytes(one))
        self.assertIsNone(c.record_of(gone))
        self.assertEqual([(k, gone[at:at + n]) for k, at, n in c.custom_blocks(gone)],
                         [(k, bytes(one[at:at + n])) for k, at, n in c.custom_blocks(bytes(one)) if k != c.CUSTOM_RECORD])
        self.assertEqual(len(gone), len(image))
        self.assertIsNone(cp.record_of(bytes(image)))

    def test_the_display_name(self):
        """Codeplug Display Name: empty uses the Codeplug Name, cut to 26."""
        from s6cps.core import template
        self.assertEqual(template.display_name({}, "Fleet"), "Fleet")
        self.assertEqual(template.display_name({"display_name": ""}, "F" * 40), "F" * 21)   # 21 + "  R99" = 26
        self.assertEqual(template.display_name({"display_name": "North Ops"}, "Fleet"), "North Ops")
        self.assertEqual(template.display_name({"display_name": "Süd"}, "Fleet"), "S?d")   # only what the radio shows
        self.assertEqual(words.DISPLAY_NAME, "Codeplug Display Name")
        self.assertEqual(words.DISPLAY_NAME_HINT,
                         "The name the radio shows at power-on and in About. 21 characters at most.")

    def test_99_revisions_at_most(self):
        self.assertEqual((template.DISPLAY_MAX, template.REVISION_MAX), (21, 99))
        self.assertEqual(actions.REVISION_LIMIT % ("Fleet", 99), "Fleet has revision 99, the last one. Use Save "
                                                                 "Codeplug As to save the codeplug under a new name.")

    def test_names_are_plain_ascii(self):
        from s6cps.core import template
        self.assertIsNone(template.name_problem("Fleet North (2)"))
        self.assertIsNotNone(template.name_problem("Flotte Süd"))


class Settings146(unittest.TestCase):
    """1.3.46: Channel Knob When Locked, Beep Volume in 6 dB steps, Prompt removed, the beep hints."""

    def field(self, key):
        return next((f for f in st.FIELDS if f[0] == key), None)

    def test_the_settings(self):
        knob = self.field("knob_when_locked")
        self.assertEqual(knob[1:5], ("Buttons and Keypad", "Channel Knob When Locked", "bit", 29))
        self.assertEqual(knob[5], [(False, "Locked"), (True, "Free")])
        self.assertEqual([f[0] for f in st.FIELDS].index("knob_when_locked"),
                         [f[0] for f in st.FIELDS].index("auto_lock") + 1)        # after Keypad Auto Lock
        self.assertEqual(st.HINTS["knob_when_locked"],
                         "With Free, a turn of the channel knob still changes the channel while the keypad is locked.")
        volume = dict(self.field("beep_volume")[5])
        self.assertEqual((volume[0], volume[4], volume[10]), ("0 dB", "-24 dB", "-60 dB"))
        self.assertIsNone(self.field("prompt"))
        self.assertNotIn("prompt", st.HINTS)
        self.assertEqual(st.HINTS["rx_beep"],
                         "Beeps when a signal starts and ends (Carrier), or when a caller starts and stops (Talker).")
        self.assertEqual(st.HINTS["talker_beep"], "Beeps when a caller stops, or when a caller starts and stops.")
        self.assertEqual(self.field("rx_beep")[2], "RX Beep")
        self.assertIn(("Noto Sans, by the Noto Project Authors",
                       "the letters of the Sentinel6 Systems logo (SIL Open Font License 1.1)", None),
                      words.BUILT_WITH[0][2])


class ChannelPower(unittest.TestCase):
    """Channel Power: byte 25 of the channel, 5 levels (4 on a 5 W radio), no radio-wide TX Power."""

    def setUp(self):
        self.addCleanup(form.POWER_VARIANT.__setitem__, 0, form.POWER_VARIANT[0])

    def test_the_levels(self):
        # every byte reads as its level
        levels = {1: "V-LO", 3: "LO", 6: "MED", 8: "HI"}
        for byte in range(256):                                              # any other byte: the top level
            self.assertEqual(cp.power_level_of(byte, "5w")[0], levels.get(byte, "HI"), byte)
            self.assertEqual(cp.power_level_of(byte, "10w")[0], levels.get(byte, "V-HI"), byte)
        self.assertEqual(cp.power_text(9), "V-HI (10 W)")                         # the command-line listing
        self.assertEqual(cp.power_text(3), "LO (500 mW)")
        self.assertEqual(cp.power_text(8, "10w"), "HI (5 W)")
        # what the radio reads
        self.assertNotIn("From Radio", [t for _, t in form.power_choices()])
        lists = tp.from_image(made_up_image())
        record = bytearray.fromhex(lists["channels"][0]["record"])
        for raw, shown in ((0, 9), (1, 1), (9, 9), (10, 9), (255, 9)):
            record[25] = raw
            self.assertEqual(cp.channel(1, bytes(record)).power_level, shown, raw)
        ch = dict(lists["channels"][0], power_level=0)
        self.assertTrue(any("Channel Power" in p for p in tp.problems(dict(lists, channels=[ch] + lists["channels"][1:]))))
        # the levels of each radio type
        form.POWER_VARIANT[0] = "5w"
        self.assertEqual(form.power_choices(), [(1, "V-LO (50 mW)"), (3, "LO (500 mW)"), (6, "MED (2 W)"), (8, "HI (5 W)")])
        form.POWER_VARIANT[0] = "10w"
        self.assertEqual(form.power_choices(), [(1, "V-LO (50 mW)"), (3, "LO (500 mW)"), (6, "MED (2 W)"), (8, "HI (5 W)"),
                                                (9, "V-HI (10 W)")])

    def test_the_byte_is_written_only_when_the_level_changes(self):
        lists = tp.from_image(made_up_image())
        entry = lists["channels"][2]
        record = bytearray.fromhex(entry["record"])
        for variant in ("5w", "10w"):
            form.POWER_VARIANT[0] = variant
            for byte in (0, 1, 3, 6, 8, 9, 10, 255):
                record[25] = byte
                old = dict(vars(cp.channel(3, bytes(record))), record=bytes(record).hex())
                values = form.channel_values(old)
                self.assertIn(values["power"], [b for b, _ in form.power_choices()])  # the form shows a level
                self.assertEqual(tp.channel_record(form.channel_from(old, values), bytes(record)), bytes(record))
                for wanted, _ in form.power_choices():
                    new = tp.channel_record(form.channel_from(old, dict(values, power=wanted)), bytes(record))
                    changed_level = form.power_shown(wanted) != form.power_shown(old["power_level"])
                    self.assertEqual(new[25], wanted if changed_level else byte, (variant, byte, wanted))
                    self.assertLessEqual(set(changed(new, bytes(record))), {25})

    def test_the_top_step(self):
        # new channels have the top step
        self.assertEqual(tp.plain_channel()["power_level"], 9)
        self.assertEqual(cp.channel(0, tp.NEW_CHANNEL).power_level, 9)
        self.assertNotIn("tx_power", [f[0] for f in st.FIELDS])
        # a byte the radio reads as the top step stays
        image = made_up_image()
        lists = tp.from_image(image)
        record = bytearray.fromhex(lists["channels"][0]["record"])
        record[25] = 0
        lists["channels"][0]["record"] = bytes(record).hex()
        lists["channels"][0]["power_level"] = 9
        self.assertEqual(tp.channel_record(lists["channels"][0], bytes(record))[25], 0)   # unchanged: stays 0
        lists["channels"][0]["power_level"] = 3
        self.assertEqual(tp.channel_record(lists["channels"][0], bytes(record))[25], 3)


class NotRead(unittest.TestCase):
    def test_settings_the_firmware_does_not_read_are_not_shown(self):
        names = {f[0] for f in st.FIELDS}
        places = {f[4] for f in st.FIELDS if f[3] == "byte"} | {f[4][0] for f in st.FIELDS if f[3] == "part"}
        self.assertFalse(names & {"header_info", "vox_threshold", "vox_tail", "band_limits",
                                  "contact_lines", "header_voltage"})
        self.assertFalse(places & {82, 83, 96, 97, 98})
        self.assertNotIn(3, {f[4] for f in st.FIELDS if f[3] in ("bit", "clear")})

    def test_a_press_set_to_the_old_vox_value_shows_as_unassigned(self):
        for values in (st._PRESS, st._LONG):
            self.assertNotIn("VOX On/Off", dict(values).values())
        for name in ("sb1_short", "sb2_long", "hash_long"):
            values = {f[0]: f[5] for f in st.FIELDS}[name]
            self.assertEqual(st._table_byte(name, values, st.PRESS_RESERVED), 0)
        self.assertEqual(st._table_byte("sb2_knob", st._KNOB, 6), st.STANDARD["sb2_knob"])   # not a press: the standard


class Form(unittest.TestCase):
    """The rules of the Template page, without a window."""

    def setUp(self):
        self.lists = tp.from_image(made_up_image())

    def test_values_tables_and_words(self):
        # a form that was not changed changes nothing
        for entry in self.lists["channels"]:
            self.assertEqual(form.channel_from(entry, form.channel_values(entry)), entry)
        # a frequency that is not a number
        self.assertEqual(form.frequency(" 462,5625 MHz", "RX Frequency"), 462.5625)
        with self.assertRaises(form.FormError) as e:
            form.frequency("four", "RX Frequency")
        self.assertEqual(str(e.exception), "The RX Frequency must be a number in MHz, for example 462.5625.")
        # tables and words
        rows = form.channel_rows(self.lists["channels"])
        self.assertEqual(rows[0][:3], (1, "ENC", "DMR"))
        self.assertEqual(form.zone_rows(self.lists["zones"]), [(1, "Test", "", 3, "1-3", "Selected Channel")])
        self.assertEqual(form.zone_rows(self.lists["zones"], self.lists["channels"])[0][2:4],
                         (" ".join(form.zone_modes(self.lists["zones"][0], self.lists["channels"])), 3))
        self.assertEqual(form.summary({"revision": 2, "saved": "2026-12-12 11:30:17"}, changed=True),
                         "Codeplug revision 2, saved 12 December 2026, 11:30:17. "
                         "There are changes that are not saved.")
        radios = {"bb": {"label": "B", "variant": "5w", "radio_id": 1002, "template_revision": 1,
                         "template_written": "2026-12-12"},
                  "aa": {"label": "A", "variant": "5w", "radio_id": 1102, "template_revision": 2},
                  "cc": {"label": "C", "variant": "10w", "radio_id": 1101}}
        self.assertEqual([row[4] for row in words.fleet_rows(radios)], ["2", "1", "Not written"])
        self.assertNotIn("current", repr(words.fleet_rows(radios)).lower().replace("not written", ""))
        # the words after a write
        from types import SimpleNamespace
        window = (Path(words.__file__).parent / "app.py").read_text(encoding="utf-8")
        self.assertIn("confirm=question()", window)  # asks first
        self.assertIn("actions.template_save(copy.deepcopy(to_write))", window)                  # saves before the Write
        self.assertEqual(words.write_outcome(SimpleNamespace(to_write=[1], warnings=[], clock=None), None, 3),
                         ["Write successful and verified. The radio has revision 3."])
        self.assertEqual(words.outcome(words.WRITE, 3),
                         "Write successful and verified. The radio has revision 3.")
        self.assertEqual(words.nothing_to_do(words.WRITE),
                         "The radio and the codeplug are identical. No data was written to the radio.")

    def test_the_tone_list(self):
        self.assertEqual((form.TONES[0], form.TONES[1], form.TONES[39], form.TONES[40], form.TONES[122],
                          form.TONES[123], form.TONES[-1]),
                         ("None", "CTCSS 67.0 Hz", "CTCSS 250.3 Hz", "DCS 023N", "DCS 754N", "DCS 023I", "DCS 754I"))
        self.assertEqual(len(form.TONES), 1 + 39 + 2 * 83)
        self.assertEqual(len(set(form.TONES)), len(form.TONES))
        self.assertIn("DCS 346N", form.TONES)
        self.assertNotIn("DCS 345N", form.TONES)                # in the radio's menu, but the radio has no signal for it
        entry = self.lists["channels"][2]
        for text in form.TONES:                                 # each line goes to the radio and comes back
            for column, at in (("RX Tone", 32), ("TX Tone", 34)):
                new = form.channel_cell(entry, column, text)
                self.assertEqual(tp.problems(dict(self.lists, channels=[new], zones=[])), [])
                raw = tp.channel_record(new, bytes.fromhex(entry["record"]))
                self.assertEqual(form.cell_text(self.lists, dict(vars(cp.channel(3, raw))), column), text)
                self.assertEqual(struct.unpack_from("<H", raw, at)[0], tp.tone_value(form.tone_value(text)))

    def test_a_tone_that_the_list_does_not_have_stays(self):
        """150.0 Hz, 206.5 Hz (in the menu of the radio), DCS 345N, DCS 036I, an inverted code without the DCS bit, 0, and bytes that are no tone."""
        for value in (0x1500, 0x2065, 0x8345, 0xC036, 0x4065, 0x0000, 0x1ABC, 0x3FFF):
            image = bytearray(made_up_image())
            at = tp.channel_at(3) + 32
            struct.pack_into("<HH", image, at, value, value)
            lists = tp.from_image(bytes(image))
            entry = lists["channels"][2]
            text = form.cell_text(lists, entry, "RX Tone")
            self.assertEqual(text, cp.squelch_text(cp.tone(value)))
            self.assertEqual(form.channel_from(entry, form.channel_values(entry)), entry)
            changed_name = form.channel_cell(entry, "Channel Name", "NEW NAME")
            one_tone = form.channel_cell(entry, "TX Tone", "CTCSS 88.5 Hz")
            for new, tones in ((entry, (value, value)), (changed_name, (value, value)), (one_tone, (value, 0x0885))):
                form.put(lists, "channels", new, was=3)
                self.assertEqual(tp.problems(lists), [], hex(value))
                self.assertEqual(struct.unpack_from("<HH", tp.apply(lists, bytes(image)), at), tones, hex(value))
        wrong = dict(entry, rx_tone="? (0x1ABC)")               # not a tone, and not what the record has
        self.assertIn("The RX Tone is not a correct CTCSS frequency or DCS code.",
                      " ".join(tp.problems(dict(lists, channels=[wrong], zones=[]))))

    def test_edit_through_the_form(self):
        entry = self.lists["channels"][2]                                     # Analog
        values = form.channel_values(entry)
        self.assertEqual((values["type"], values["rx_tone"], values["bandwidth"]), ("FM", "DCS 065N", "25"))
        self.assertEqual((values["power"], values["tot"], values["squelch"]), (8, 0, 0))   # byte 9 shows as HI (8)
        self.assertEqual(form.channel_from(entry, values)["power_level"], 9)          # OK with no change keeps 9
        self.assertNotIn("vox", values)
        values.update(name=" GMRS 15 ", tx_tone="CTCSS 100.0 Hz", bandwidth="12.5", rx_only=True,
                      power=3, tot=4, squelch=7, zone_skip=True, talkaround=True, admit=2)
        form.put(self.lists, "channels", form.channel_from(entry, values), was=3)
        self.assertEqual(tp.problems(self.lists), [])
        record = bytearray.fromhex(entry["record"])
        for at in (0, 0x08):                                                  # Talkaround: byte 51, bit 0x08
            record[51] = (record[51] & ~0x08) | at
            self.assertEqual(cp.channel(3, bytes(record)).talkaround, bool(at))
            entry_t = dict(self.lists["channels"][2], record=bytes(record).hex(), talkaround=not at)
            self.assertEqual(tp.channel_record(entry_t, bytes(record))[51] & 0x08, 0x08 if not at else 0)
        for mask in (0x10, 0x40):                                             # old All Skip and VOX bits: kept
            for bit in (0, mask):
                record[51] = (record[51] & ~mask) | bit
                self.assertEqual(tp.channel_record(self.lists["channels"][2], bytes(record))[51] & mask, bit)
        got = cp.listing(tp.apply(self.lists, made_up_image())).channels[2]
        self.assertEqual((got.name, got.rx_tone, got.tx_tone, got.wide, got.rx_only),
                         ("GMRS 15", "DCS 065N", "100.0 Hz", False, True))
        self.assertEqual((got.power_level, got.tot, got.squelch, got.zone_skip), (3, 4, 7, True))
        row = form.channel_rows([got])[0]
        self.assertEqual(row[14:], ("Yes", "Channel Free", "LO (500 mW)", "30 %", "60 s", "Yes"))   # analog: no Color Code
        self.assertEqual((got.talkaround, got.tx_mhz), (True, cp.listing(made_up_image()).channels[2].tx_mhz))
        self.assertEqual(form.CHANNEL_COLUMNS[13:15], ["RX Only", "Talkaround"])
        self.assertEqual(got.admit, 1)

    def test_admit_criteria(self):
        """Byte 37 of the record: 1 and 2 are settings, each other value is Always (firmware 1.2.0)."""
        self.assertEqual([cp.admit(v, True) for v in (0, 1, 2, 3, 0xFF)], [0, 1, 2, 0, 0])
        self.assertEqual([cp.admit(v, False) for v in (0, 1, 2, 3, 0xFF)], [0, 1, 1, 0, 0])
        self.assertEqual(form.admit_choices(False), [(0, "Always"), (1, "Channel Free")])
        self.assertEqual(len(form.admit_choices(True)), 3)
        digital = next(c for c in self.lists["channels"] if c["mode"] == "DMR")
        self.assertEqual(form.channel_values(digital)["admit"], 0)
        record = bytes.fromhex(digital["record"])
        for wanted in (2, 1, 0):
            entry = dict(digital, admit=wanted)
            new = tp.channel_record(entry, record)
            self.assertEqual(new[37], wanted)
            self.assertLessEqual({i for i in range(56) if new[i] != record[i]}, {37})      # no other byte changes
            record = bytes(new)
        never = bytearray(record)
        never[37] = 0xFF                                    # reads as Always: Always does not change the byte
        self.assertEqual(tp.channel_record(dict(digital, admit=0), bytes(never))[37], 0xFF)
        self.assertEqual(tp.channel_record(dict(digital, admit=1), bytes(never))[37], 1)
        bad = copy.deepcopy(self.lists)
        bad["channels"][0] = dict(bad["channels"][0], admit=3)
        self.assertTrue(any("Admit Criteria" in p for p in tp.problems(bad)))

    def test_new_entries(self):
        # new entries of the other kinds
        self.assertEqual(form.new_entry(self.lists, "zones")["number"], 2)
        self.assertEqual(form.new_entry(self.lists, "contacts"),
                         {"number": 2, "name": "Contact 2", "call_id": 1, "call_type": "group"})
        self.assertEqual(form.new_entry(self.lists, "rx_group_lists")["number"], 1)
        # a new channel is a copy
        new = form.new_entry(self.lists, "channels", like=self.lists["channels"][1])
        self.assertEqual((new["number"], new["name"]), (4, "Channel 4"))
        self.assertEqual(new["record"], self.lists["channels"][1]["record"])
        form.put(self.lists, "channels", new)
        with self.assertRaises(form.FormError) as e:
            form.put(self.lists, "channels", dict(new))
        self.assertEqual(str(e.exception), "Number 4 is in the list already.")
        self.lists["channels"] = []                 # an empty codeplug: the plain channel, top power, no tones
        new = form.new_entry(self.lists, "channels")
        self.assertEqual(new["record"], tp.plain_channel()["record"])
        self.assertEqual((new["power_level"], new["rx_tone"], new["mode"]), (9, None, "FM"))

    def test_a_delete_takes_the_entry_out_of_the_lists_that_use_it(self):
        form.put(self.lists, "rx_group_lists", {"number": 1, "name": "All", "contacts": [1]})
        self.lists["channels"][0]["group_list"] = 1
        self.assertEqual(form.uses(self.lists, "channels", 2), "The channel is removed from 1 zone.")
        self.assertEqual(form.uses(self.lists, "contacts", 1),
                         "2 channels then have no contact and the contact is removed from 1 RX Group List.")
        self.assertEqual(form.uses(self.lists, "rx_group_lists", 1), "1 channel then has no RX Group List.")
        self.assertIsNone(form.uses(self.lists, "zones", 1))
        form.remove(self.lists, "channels", 2)
        form.remove(self.lists, "contacts", 1)
        form.remove(self.lists, "rx_group_lists", 1)
        self.assertEqual(self.lists["zones"][0]["channels"], [1, 3])
        self.assertEqual([(c["contact"], c["group_list"]) for c in self.lists["channels"] if c["mode"] == "DMR"],
                         [(0, 0)])
        self.assertEqual(tp.problems(self.lists), [])

    def test_a_changed_number_is_followed(self):
        entry = dict(self.lists["channels"][0], number=9)
        form.put(self.lists, "channels", entry, was=1)
        self.assertEqual(self.lists["zones"][0]["channels"], [9, 2, 3])
        contact = dict(self.lists["contacts"][0], number=5)
        form.put(self.lists, "contacts", contact, was=1)
        self.assertEqual({c["contact"] for c in self.lists["channels"] if c["mode"] == "DMR"}, {5})
        self.assertEqual(tp.problems(self.lists), [])


class NameLimits(unittest.TestCase):
    """Channel, Zone and RX Group List names: 1 to 16 characters, the codeplug field. Contact
    names: 1 to 15, the most that the radio's menu shows."""

    def test_16_characters_and_15_for_a_contact(self):
        # 16 characters
        self.assertEqual(tp.NAME_SIZE, 16)
        self.assertIsNone(tp._name_problem("A" * 16))
        self.assertEqual(tp._name_problem("A" * 17), "must have 1 to 16 characters")
        self.assertEqual(tp._name_problem(""), "must have 1 to 16 characters")
        source = (Path(form.__file__).parent / "template_page.py").read_text(encoding="utf-8")
        self.assertIn("box.setMaxLength(max(size, len(value", source)    # no box takes one more
        self.assertIn("CONTACT_NAME_HINT", source)
        self.assertIn("CHANNEL_NAME_HINT", source)
        # 15 characters for a contact
        self.assertEqual(tp.CONTACT_NAME_SIZE, 15)
        lists = tp.from_image(made_up_image())
        for name, wrong in (("C" * 15, []), ("C" * 16, ["Contact 1: The Contact Name must have 1 to 15 characters."])):
            lists["contacts"][0]["name"] = name
            self.assertEqual([p for p in tp.problems(lists) if p.startswith("Contact 1:")], wrong, name)
        lists["channels"][0]["name"] = "N" * 16                                # a channel keeps 16
        self.assertEqual([p for p in tp.problems(lists) if p.startswith("Channel 1:")], [])
        source = (Path(form.__file__).parent / "template_page.py").read_text(encoding="utf-8")
        self.assertIn('self.name_box(entry["name"], tp.CONTACT_NAME_SIZE)', source)


class Spdr(unittest.TestCase):
    """The SPDR Channel Type (firmware 1.3.33): byte 24 = 2, Key 1 to Key 12 required (byte 41),
    SPDR Rate in byte 42, Time-Out Timer 1 to 95 units, no Radio ID of its own."""

    def setUp(self):
        self.image = bytearray(made_up_image())
        self.lists = tp.from_image(bytes(self.image))
        self.digital = next(c for c in self.lists["channels"] if c["mode"] == "DMR")
        self.analog = next(c for c in self.lists["channels"] if c["mode"] == "FM")
        self.at = tp.channel_at(self.digital["number"])

    def record(self, **byte):
        r = bytearray.fromhex(self.digital["record"])
        for at, value in byte.items():
            r[int(at[1:])] = value
        return bytes(r)

    def spdr(self, **byte):
        """An SPDR record with Key 3; the bytes the test names win."""
        return self.record(**dict({"b24": 2, "b41": 3, "b42": 3}, **byte))

    def test_every_type_key_and_timer_byte(self):
        # byte 24
        for value in range(256):
            mode = cp.channel(1, self.record(b24=value)).mode
            self.assertEqual(mode, {0: "FM", 2: "SPDR"}.get(value, "DMR"), value)
        self.assertEqual(cp.CHANNEL_TYPE["SPDR"], "SPDR")
        self.assertEqual(form.CHANNEL_TYPES, ["FM", "DMR", "SPDR"])          # the badge words
        self.assertEqual(set(form.CHANNEL_TYPES), set(cp.CHANNEL_TYPE.values()))
        self.assertEqual(form.MODE_OF, {"FM": "FM", "DMR": "DMR", "SPDR": "SPDR"})
        # every key byte
        for value in range(256):
            record = self.spdr(b41=value)
            c = cp.channel(1, record)
            self.assertEqual(c.encryption, "clear" if value in (0, 0xFF) else "key %d" % value if value <= 12 else "damaged", value)
            self.assertEqual(tp.channel_record(dict(vars(c)), record), record)
        # every tot byte reads as the radio does and comes back unchanged
        for value in range(256):
            record = self.spdr(b27=value)
            c = cp.channel(1, record)
            self.assertEqual(c.tot, value if 1 <= value <= 95 else 95, value)
            self.assertEqual(tp.channel_record(dict(vars(c)), record), record)
        self.assertEqual(form.tot_choices(spdr=True)[0], (1, "15 s"))
        self.assertEqual(form.tot_choices(spdr=True)[-1], (95, "1425 s"))
        self.assertEqual(len(form.tot_choices(spdr=True)), 95)
        self.assertEqual([form.spdr_tot(u) for u in (0, 1, 95, 96, 255)], [4, 1, 95, 95, 95])       # Off: 60 s

    def test_every_rate_byte(self):
        # every byte 42
        # 1, 2, 3 and 4 are the SPDR Rate and stay; any other value is 1600, and a Write puts 2 in the radio.
        for value in range(256):
            record = self.spdr(b42=value)
            c = cp.channel(1, record)
            rate = value if value in (1, 2, 3, 4) else 2
            self.assertEqual(c, cp.channel(1, self.spdr(b42=rate)))
            self.assertEqual(c.spdr_rate, rate)
            entry = dict(vars(c), record=record.hex())
            new = tp.channel_record(entry, record)
            self.assertEqual((new[42], [n for n in changed(new, record) if n != 42]), (rate, []))
            self.assertEqual(form.channel_from(entry, form.channel_values(entry)), entry)
        # a changed rate is written and nothing else
        for old in (1, 2, 3, 4):
            record = self.spdr(b42=old)
            entry = dict(vars(cp.channel(1, record)), record=record.hex())
            for text, byte in (("3200", 4), ("2400", 1), ("1600", 2), ("1200", 3)):
                new = tp.channel_record(form.channel_cell(entry, "SPDR Rate", text), record)
                self.assertEqual((new[42], set(changed(new, record)) - {42}), (byte, set()))

    def test_an_spdr_channel_has_no_radio_id_of_its_own(self):
        # a switch from own id digital to spdr clears the key mark
        # A Digital channel with its own Radio ID keeps its key in byte 42 (0xA3 = Key 3).
        record = self.record(b38=0x80, b42=0xA3)
        self.assertTrue(cp.channel(1, record).own_id)
        for rate, byte in ((1, 1), (2, 2), (3, 3), (4, 4), (None, 2)):              # no rate given: 1600
            entry = dict(vars(cp.channel(1, record)), mode="SPDR", encryption="key 1", spdr_rate=rate, tot=8, own_id=False)
            new = tp.channel_record(entry, record)
            self.assertEqual((new[42], new[38] & 0x80), (byte, 0), rate)
            self.assertEqual(cp.channel(1, new).spdr_rate, byte)
        # an spdr record with the own id mark loses it at the next write
        record = self.spdr(b38=0x80)
        entry = dict(vars(cp.channel(1, record)))
        new = tp.channel_record(entry, record)
        self.assertEqual(changed(new, record), [38])
        self.assertEqual(new[38] & 0x80, 0)

    def test_a_saved_codeplug_keeps_the_rate_and_one_without_a_rate_is_1600(self):
        home = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, home)
        folder = mock.patch.dict(os.environ, S6CPS_HOME=str(home))
        folder.start()
        self.addCleanup(folder.stop)
        entry = dict(self.digital, mode="SPDR", encryption="key 1", tot=8, own_id=False)
        for rate in (1, 2, 3, 4, "none"):
            c = dict(entry, spdr_rate=rate)
            if rate == "none":                                               # as CPS 1.5.0 saved it
                del c["spdr_rate"]
            path = home / ("rate-%s.s6template" % rate)
            template.save(dict(template.new({kind: [] for kind in template.KINDS}, "test"),
                               channels=[c, {k: v for k, v in self.analog.items() if k != "spdr_rate"}]), path)
            spdr, analog = template.load(path)["channels"]
            self.assertEqual((spdr["spdr_rate"], analog["spdr_rate"]), (2 if rate == "none" else rate, None))
            record = bytes.fromhex(spdr["record"])
            self.assertEqual(tp.channel_record(spdr, record)[42], spdr["spdr_rate"])

    def test_the_channel_window(self):
        # the channel window
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui import template_page, theme
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        window = template_page.ChannelDialog(None, copy.deepcopy(self.digital), self.lists, lambda entry: "", theme.DAY)
        self.addCleanup(window.deleteLater)
        self.assertFalse(window.form.isRowVisible(window.spdr_rate))
        window.type.setCurrentText("SPDR")
        self.assertTrue(window.form.isRowVisible(window.spdr_rate))
        self.assertEqual([window.spdr_rate.itemText(n) for n in range(window.spdr_rate.count())],
                         ["3200", "2400", "1600", "1200"])
        self.assertEqual((window.spdr_rate.currentText(), window.read()["spdr_rate"]), ("1600", 2))
        window.spdr_rate.setCurrentText("2400")
        self.assertEqual(window.read()["spdr_rate"], 1)
        window.type.setCurrentText("DMR")                                   # the rate is of an SPDR channel only
        self.assertFalse(window.form.isRowVisible(window.spdr_rate))
        self.assertIsNone(window.read()["spdr_rate"])
        # the channel window at 3200 has no time slot
        entry = dict(self.digital, mode="SPDR", encryption="key 1", tot=8, own_id=False, spdr_rate=4, timeslot=2)
        window = template_page.ChannelDialog(None, copy.deepcopy(entry), self.lists, lambda entry: "", theme.DAY)
        self.addCleanup(window.deleteLater)
        shown = lambda: window.form.isRowVisible(window.slot)
        self.assertFalse(shown())
        self.assertEqual((window.read()["spdr_rate"], window.read()["timeslot"]), (4, 2))
        for rate in ("2400", "1600", "1200"):
            window.spdr_rate.setCurrentText(rate)
            self.assertTrue(shown())
            self.assertEqual(window.slot.currentText(), "2")                 # the stored slot is back
            window.spdr_rate.setCurrentText("3200")
            self.assertFalse(shown())
        window.type.setCurrentText("DMR")
        self.assertTrue(shown())
        window.type.setCurrentText("FM")
        self.assertFalse(shown())
        window.type.setCurrentText("SPDR")
        self.assertFalse(shown())

    def test_3200_in_the_list_shows_no_time_slot_and_keeps_the_stored_one(self):
        at = form.CHANNEL_COLUMNS.index("Time Slot")
        for slot, bit in ((1, 0), (2, 0x40)):
            record = bytearray(self.spdr(b42=4))
            record[49] = record[49] & ~0x40 & 0xFF | bit
            record = bytes(record)
            entry = dict(vars(cp.channel(1, record)), record=record.hex())
            self.assertEqual(form.channel_rows([entry])[0][at], "-")
            self.assertIsNone(form.cell_choices(self.lists, entry, "Time Slot"))
            self.assertNotIn("Time Slot", cp.channel_details(form.as_channel(entry)))
            self.assertEqual(tp.channel_record(entry, record), record)       # the slot stays in the record
            back = form.channel_cell(entry, "SPDR Rate", "1200")
            self.assertEqual(form.channel_rows([back])[0][at], slot)
            self.assertEqual(form.cell_choices(self.lists, back, "Time Slot"), ["1", "2"])
            self.assertIn("Time Slot %d" % slot, cp.channel_details(form.as_channel(back)))
            self.assertEqual(changed(tp.channel_record(back, record), record), [42])
            # A digital channel is not an SPDR channel, whatever byte 42 holds.
            self.assertEqual(form.channel_rows([cp.channel(1, record[:24] + b"\x01" + record[25:])])[0][at], slot)

    def test_a_digital_channel_loses_its_own_radio_id_mark(self):
        # a digital channel loses its own radio id mark and keeps its key
        # Firmware 1.3.52: every
        # Write clears byte 38 bit 0x80 and moves the key from byte 42 to byte 41.
        record = self.record(b38=0x80 | 0x15, b41=0x22, b42=0xA3)            # Key 3, other bits of 38 stay
        new = tp.channel_record(dict(vars(cp.channel(1, record))), record)
        self.assertEqual((new[38], new[41], new[42]), (0x15, 3, 0))
        self.assertEqual(set(changed(new, record)), {38, 41, 42})
        self.assertEqual((cp.channel(1, new).own_id, cp.channel(1, new).encryption), (False, "key 3"))
        self.assertEqual(tp.channel_record(dict(vars(cp.channel(1, new))), new), new)   # the next Write: no change
        # a clear digital channel loses its own radio id mark and stays clear
        record = self.record(b38=0x80, b41=0x22, b42=0xAF)                  # the one value that is Off
        new = tp.channel_record(dict(vars(cp.channel(1, record))), record)
        self.assertEqual((new[38] & 0x80, new[41], new[42]), (0, 0xFF, 0))
        self.assertEqual(cp.channel(1, new).encryption, "clear")
        changed_key = tp.channel_record(dict(vars(cp.channel(1, record)), encryption="key 9"), record)
        self.assertEqual((changed_key[38] & 0x80, changed_key[41], changed_key[42]), (0, 9, 0))

    def test_an_fm_channel_has_no_key(self):
        # a switch to fm leaves no key
        # Firmware 1.3.42: an FM channel ignores a key. A switch to FM, from a keyed DMR channel
        # or from an own-ID DMR channel, leaves byte 41 at Encryption Off and no Radio ID mark.
        for record in (self.record(b41=3), self.record(b38=0x80, b42=0xA3), self.spdr()):
            entry = dict(vars(cp.channel(1, record)), mode="FM", rx_tone=None, tx_tone=None, encryption=None)
            new = tp.channel_record(entry, record)
            self.assertEqual((new[24], new[41], new[38] & 0x80), (0, 0xFF, 0))
            self.assertEqual(cp.channel(1, new).mode, "FM")
            back = tp.channel_record(dict(vars(cp.channel(1, new))), new)
            self.assertEqual(back, new)                                     # the next write changes nothing
        # an fm record with a stale key loses it at the next write
        record = self.record(b24=0, b41=5)
        new = tp.channel_record(dict(vars(cp.channel(1, record))), record)
        self.assertEqual(new[41], 0xFF)
        for clean in (0x00, 0xFF):                                         # no key already: not written
            record = self.record(b24=0, b41=clean)
            self.assertEqual(tp.channel_record(dict(vars(cp.channel(1, record))), record), record, clean)
        # the fm window offers no key
        self.assertIn("encryption", form.DIGITAL_ONLY)                     # no Key cell on an FM row
        fm = dict(vars(cp.channel(1, self.record(b24=0))))
        self.assertIsNone(form.channel_from(fm, form.channel_values(fm))["encryption"])

    def test_digital_to_spdr(self):
        record = self.record(b24=1, b27=0, b38=0x80 | 0x15, b41=0x22, b42=0xA5)      # its own Radio ID, Key 5
        entry = dict(vars(cp.channel(1, record)), record=record.hex())
        self.assertEqual((entry["own_id"], entry["encryption"], entry["tot"]), (True, "key 5", 0))
        values = form.channel_values(entry)
        values.update(type="SPDR", encryption="Key 7")
        new_entry = form.channel_from(entry, values)
        self.assertEqual((new_entry["mode"], new_entry["own_id"], new_entry["tot"], new_entry["spdr_rate"]),
                         ("SPDR", False, 4, 2))                                  # Off becomes 60 s
        new = tp.channel_record(new_entry, record)
        self.assertEqual((new[24], new[27], new[38], new[41], new[42]), (2, 4, 0x15, 7, 2))
        self.assertLessEqual(set(changed(new, record)), {24, 27, 38, 41, 42})
        self.assertEqual(cp.channel(1, new).encryption, "key 7")
        values.update(encryption="Off")
        with self.assertRaises(form.FormError) as e:
            form.channel_from(entry, values)
        self.assertEqual(str(e.exception), "An SPDR channel must have a key. Select Key 1 to Key 12.")

    def test_spdr_to_digital_and_analog(self):
        record = self.spdr(b27=0)                                         # TOT byte 0 reads as 1425 s
        entry = dict(vars(cp.channel(1, record)), record=record.hex())
        values = form.channel_values(entry)
        self.assertEqual((values["type"], values["tot"], values["encryption"]), ("SPDR", 95, "Key 3"))
        values.update(type="DMR")
        digital = form.channel_from(entry, values)
        self.assertEqual((digital["mode"], digital["spdr_rate"], digital["encryption"]), ("DMR", None, "key 3"))
        new = tp.channel_record(digital, record)
        self.assertEqual((new[24], new[27], new[41], new[42]), (1, 95, 3, 3))       # the key stays, 1425 s is written
        values.update(type="FM")
        analog = tp.channel_record(form.channel_from(entry, values), record)
        self.assertEqual((analog[24], cp.channel(1, analog).mode), (0, "FM"))

    def test_digital_and_analog_records_do_not_change(self):
        for entry in (self.digital, self.analog):
            record = bytes.fromhex(entry["record"])
            for value in range(256):
                r = bytearray(record)
                r[42] = value
                c = dict(vars(cp.channel(1, bytes(r))), spdr_rate=1)              # a rate on a channel that is not SPDR
                self.assertEqual(tp.channel_record(c, bytes(r)), bytes(r))
            self.assertEqual(form.channel_from(entry, form.channel_values(entry)), entry)

    def test_a_codeplug_with_spdr_channels_comes_back_unchanged(self):
        for tot in range(256):
            image = bytearray(self.image)
            image[self.at:self.at + 56] = self.spdr(b27=tot)
            lists = tp.from_image(bytes(image))
            self.assertEqual(tp.apply(lists, bytes(image)), cp.without_leftovers(bytes(image)))
            self.assertEqual(tp.problems(lists), [])

    def test_checks(self):
        lists = tp.from_image(bytes(self.image))
        n = self.digital["number"]
        good = dict(self.digital, mode="SPDR", encryption="key 1", tot=95, own_id=False)
        for change, problem in (({}, None), ({"spdr_rate": 1}, None), ({"spdr_rate": 3}, None),
                                ({"spdr_rate": 4}, None), ({"spdr_rate": 5}, "The SPDR Rate setting is not correct."),
                                ({"encryption": "clear"}, "An SPDR channel must have a key. Select Key 1 to Key 12."),
                                ({"tot": 0}, "The Time-Out Timer of an SPDR channel must be from 15 s to 1425 s."),
                                ({"tot": 96}, "The Time-Out Timer of an SPDR channel must be from 15 s to 1425 s."),
                                ({"mode": "P25"}, "The Channel Type must be FM, DMR or SPDR.")):
            lists["channels"] = [dict(good, **change) if c["number"] == n else c for c in self.lists["channels"]]
            self.assertEqual(tp.problems(lists), [] if problem is None else ["Channel %d: %s" % (n, problem)])

    def test_what_the_list_shows(self):
        c = dict(self.digital, mode="SPDR", encryption="key 4", tot=8, spdr_rate=2)
        row = form.channel_rows([c])[0]
        at = form.CHANNEL_COLUMNS.index
        self.assertEqual((row[at("Channel Type")], row[at("Encryption")], row[at("Time-Out Timer")]),
                         ("SPDR", "Key 4", "120 s"))
        self.assertEqual(row[at("SPDR Rate")], "1600")
        self.assertEqual([form.channel_rows([e])[0][at("SPDR Rate")] for e in (self.digital, self.analog)], ["-", "-"])
        self.assertIn(", SPDR Rate 1600", cp.channel_details(form.as_channel(c)))
        self.assertNotIn("Rate", cp.channel_details(form.as_channel(self.digital)))
        self.assertEqual(form.ENCRYPTION_SPDR, ["Key %d" % n for n in range(1, 13)])
        tpl = {"channels": [c]}
        self.assertEqual(actions.missing_keys(tpl, set()), [(c["number"], 4)])


class TableCells(unittest.TestCase):
    """A change in one cell of the Channels table goes through the rules of the channel form."""

    def setUp(self):
        self.lists = tp.from_image(made_up_image())
        self.addCleanup(form.POWER_VARIANT.__setitem__, 0, form.POWER_VARIANT[0])
        form.POWER_VARIANT[0] = "5w"
        self.analog = next(c for c in self.lists["channels"] if c["mode"] == "FM")
        self.clear = next(c for c in self.lists["channels"] if c["mode"] == "DMR" and c["encryption"] == "clear")

    def test_every_cell_with_its_own_text_changes_nothing(self):
        spdr = dict(self.clear, mode="SPDR", encryption="key 2", spdr_rate=1, tot=8, own_id=False)
        for entry in self.lists["channels"] + [spdr]:
            for column in form.CHANNEL_COLUMNS:
                choices = form.cell_choices(self.lists, entry, column)
                if choices is None:
                    continue
                text = form.cell_text(self.lists, entry, column)
                if choices is not form.TYPED:
                    self.assertIn(text, choices, (entry["name"], column))
                self.assertEqual(form.channel_cell(entry, column, text), entry, (entry["name"], column))

    def test_cells_that_open_the_edit_window(self):
        cells = lambda entry: [c for c in form.CHANNEL_COLUMNS if form.cell_choices(self.lists, entry, c) is None]
        self.assertEqual(cells(self.analog), ["No.", "Color Code", "Time Slot", "Contact", "Encryption", "SPDR Rate"])
        self.assertEqual(cells(self.clear), ["No.", "SPDR Rate", "RX Tone", "TX Tone", "Bandwidth (kHz)", "Squelch"])
        self.assertIs(form.cell_choices(self.lists, self.analog, "Channel Name"), form.TYPED)
        self.assertEqual(form.cell_choices(self.lists, self.analog, "RX Only"), ["Yes", "No"])
        self.assertEqual(form.cell_choices(self.lists, self.clear, "Contact")[0], "None")

    def test_changes(self):
        new = form.channel_cell(self.analog, "Channel Power", "LO (500 mW)")
        self.assertEqual(new["power_level"], 3)
        self.assertEqual(form.channel_cell(self.analog, "RX Only", "Yes")["rx_only"], True)
        self.assertEqual(form.channel_cell(self.analog, "Channel Name", " NOAA 1 ")["name"], "NOAA 1")
        self.assertEqual(form.channel_cell(self.analog, "TX Tone", "CTCSS 141.3 Hz")["tx_tone"], "141.3 Hz")
        self.assertEqual(form.channel_cell(self.clear, "Contact", "None")["contact"], 0)
        self.assertEqual(form.channel_cell(self.clear, "Color Code", "7")["colour_code"], 7)
        with self.assertRaises(form.FormError):
            form.channel_cell(self.analog, "RX Frequency (MHz)", "abc")
        record = bytes.fromhex(self.analog["record"])
        written = tp.channel_record(new, record)
        self.assertEqual(changed(written, record), [25])                     # only the power byte

    def test_a_new_channel_type_in_a_cell(self):
        spdr = form.channel_cell(dict(self.clear, tot=0), "Channel Type", "SPDR")
        self.assertEqual((spdr["mode"], spdr["encryption"], spdr["tot"], spdr["spdr_rate"]), ("SPDR", "key 1", 4, 2))
        self.assertEqual(form.cell_choices(self.lists, spdr, "SPDR Rate"), ["3200", "2400", "1600", "1200"])
        self.assertEqual(form.cell_choices(self.lists, spdr, "Encryption"), ["Key %d" % n for n in range(1, 13)])
        analog = form.channel_cell(self.clear, "Channel Type", "FM")
        self.assertEqual((analog["mode"], analog["rx_tone"], analog["encryption"]), ("FM", None, None))
        lists = copy.deepcopy(self.lists)
        form.put(lists, "channels", spdr, was=spdr["number"])
        self.assertEqual(tp.problems(lists), [])


class ModeBadges(unittest.TestCase):
    """The mode badge and colour in the Channels list (theme.MODE_COLOURS): the mode only,
    no ENC badge; the key is in the Encryption column."""

    def test_the_badge_of_each_kind_of_channel(self):
        lists = tp.from_image(made_up_image())
        analog = next(c for c in lists["channels"] if c["mode"] == "FM")
        clear = next(c for c in lists["channels"] if c["mode"] == "DMR" and c["encryption"] == "clear")
        cases = ((dict(analog, wide=True), "FM"), (dict(analog, wide=False), "FMN"), (clear, "DMR"),
                 (dict(clear, encryption="key 1"), "DMR"), (dict(clear, encryption="key 12"), "DMR"),   # mode only
                 (dict(clear, mode="SPDR", encryption="key 2"), "SPDR"),
                 *((dict(clear, mode="SPDR", encryption="key 2", spdr_rate=n), "SPDR") for n in (1, 2, 3)),
                 (dict(clear, mode="SPDR", encryption="key 2", spdr_rate=4), "SPDR+"),
                 (dict(clear, spdr_rate=4), "DMR"))
        for entry, badge in cases:
            self.assertEqual(form.mode_badge(entry), badge)
            self.assertEqual(form.mode_badge(form.as_channel(entry)), badge)       # a backup's channel object too

    def test_the_colours_are_the_radio_colours(self):
        from s6cps.ui import theme
        self.assertEqual(theme.MODE_COLOURS["day"],
                         {"FM": "#35D07F", "FMN": "#35D07F", "DMR": "#3BA7FF", "SPDR": "#C040FF",
                          "SPDR+": "#C040FF"})       # no ENC
        self.assertEqual(theme.MODE_COLOURS["night"],
                         {"FM": "#C00000", "FMN": "#C00000", "DMR": "#903000", "SPDR": "#B00040",
                          "SPDR+": "#B00040"})
        self.assertEqual((theme.mode_colour(theme.DAY, "SPDR"), theme.mode_colour(theme.NIGHT, "SPDR")),
                         ("#C040FF", "#B00040"))
        self.assertIsNone(theme.mode_colour(theme.DAY, "KEY?"))                  # the CPS never shows KEY?


class OwnKeys(Home):
    """Each encrypted channel names its own key, Key 1 to Key 12. There is no radio-wide TX Key."""

    def follower(self, number, own_id=False, byte=0):
        """Make channel `number` of the radio a digital channel with byte 41 (or its own Radio ID) at `byte`."""
        at = tp.channel_at(number)
        self.radio.flash[at + 24] = 1                                         # Digital
        if own_id:
            self.radio.flash[at + 38] |= 0x80                                 # its own Radio ID in 39 to 41
            self.radio.flash[at + 39:at + 42] = bytes([1, 2, 3])
            self.radio.flash[at + cp.OWN_ID_KEY_BYTE] = byte
        else:
            self.radio.flash[at + 38] &= 0x7F
            self.radio.flash[at + 41] = byte
        return at

    def codeplug(self):
        return {"channels": tp.from_image(bytes(self.radio.flash))["channels"]}

    def test_the_choices_of_a_channel(self):
        self.assertEqual(form.ENCRYPTION, ["Off"] + ["Key %d" % n for n in range(1, 13)])
        self.assertEqual((form.encryption_value("Off"), form.encryption_value("Key 12")), ("clear", "key 12"))

    def test_a_byte_that_means_nothing_is_damaged_and_not_off(self):
        at = self.follower(2)
        record = lambda: bytes(self.radio.flash[at:at + 56])
        for byte, reads in ((1, "key 1"), (12, "key 12"), (0xFF, "clear"), (0, "clear"), (13, "damaged"), (200, "damaged"), (0xFE, "damaged")):
            self.radio.flash[at + 41] = byte
            self.assertEqual(cp.channel(2, record()).encryption, reads, byte)
        self.radio.flash[at + 41] = 0
        entry = tp.from_image(bytes(self.radio.flash))["channels"][1]
        self.assertEqual(entry["encryption"], "clear")
        self.assertEqual(tp.channel_record(entry, record()), record())          # not changed: the byte stays

    def damaged(self):
        """The 2 kinds of damaged channel of the made-up radio, one after the other: (name, address)."""
        for own_id, byte in ((False, 13), (False, 0xFE), (True, 0x00), (True, 0xA0), (True, 0xAD), (True, 0xFF)):
            yield "own ID %s, byte %02x" % (own_id, byte), self.follower(2, own_id=own_id, byte=byte)

    def test_a_damaged_channel_is_shown_and_blocks_the_write(self):
        for name, at in self.damaged():
            with self.subTest(name):
                before = bytes(self.radio.flash)
                tpl = template.new(tp.from_image(bytes(self.radio.flash)), {})
                entry = tpl["channels"][1]
                self.assertEqual(entry["encryption"], cp.DAMAGED)
                self.assertEqual(form.channel_values(entry)["encryption"], "Damaged")
                self.assertIn("Damaged", form.channel_rows(tpl["channels"])[1])
                self.assertIn("Encryption Damaged", cp.channel_details(cp.channel(2, before[at:at + 56])))
                self.assertEqual(tp.problems(tpl), ["Channel 2: " + tp.KEY_DAMAGED])
                with self.assertRaises(actions.ActionError) as e:
                    actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
                self.assertIn("Channel 2: " + tp.KEY_DAMAGED, str(e.exception))
                self.assertEqual(bytes(self.radio.flash), before)             # nothing was written

    def test_the_operator_selects_off_or_a_key_for_a_damaged_channel(self):
        for name, at in self.damaged():
            for text, byte in (("Off", 0xFF), ("Key 5", 5)):
                with self.subTest("%s: %s" % (name, text)):
                    self.follower(2, own_id="True" in name, byte=int(name[-2:], 16))
                    tpl = template.new(tp.from_image(bytes(self.radio.flash)), {})
                    tpl["channels"][1] = form.channel_cell(tpl["channels"][1], "Encryption", text)
                    self.assertEqual(tp.problems(tpl), [])
                    report, _ = actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
                    self.assertTrue(report.done)
                    self.assertEqual((self.radio.flash[at + 38] & 0x80, self.radio.flash[at + 41]), (0, byte))

    def test_no_edit_makes_a_damaged_channel_off_or_gives_it_a_key(self):
        for name, at in self.damaged():
            with self.subTest(name):
                entry = tp.from_image(bytes(self.radio.flash))["channels"][1]
                lists = {"channels": [entry], "contacts": []}
                self.assertNotIn("Damaged", form.cell_choices(lists, entry, "Encryption"))
                self.assertEqual(form.cell_text(lists, entry, "Encryption"), "Damaged")
                values = form.channel_values(entry)
                copy_ = form.new_entry({"channels": [entry]}, "channels", like=entry)
                for new, record in ((form.channel_cell(entry, "Channel Name", "NEW"), entry["record"]),
                                    (form.channel_from(entry, dict(values, admit=1)), entry["record"]),
                                    (form.channel_cell(entry, "Channel Type", "SPDR"), entry["record"]),
                                    (copy_, tp.NEW_CHANNEL.hex())):           # also onto another record
                    self.assertEqual(new["encryption"], cp.DAMAGED)
                    written = tp.channel_record(new, bytes.fromhex(record))
                    self.assertEqual(cp.channel(1, written).encryption, cp.DAMAGED)
                    self.assertGreater(written[41], 12)
                    self.assertNotEqual(written[41], 0xFF)
                for start in (entry, copy_):            # through FM and back
                    fm = form.channel_cell(start, "Channel Type", "FM")
                    self.assertIsNone(fm["encryption"])
                    self.assertEqual(tp.problems({"channels": [fm]}), [])           # an FM channel has no key
                    for back in ("DMR", "SPDR"):
                        self.assertEqual(form.channel_cell(fm, "Channel Type", back)["encryption"], cp.DAMAGED)
        sound = form.channel_cell(dict(entry, record=tp.NEW_CHANNEL.hex(), encryption="key 5"), "Channel Type", "FM")
        self.assertEqual(form.channel_cell(sound, "Channel Type", "DMR")["encryption"], "clear")     # as before
        spdr = form.channel_cell(entry, "Channel Type", "SPDR")
        self.assertIn("Channel 2: " + tp.KEY_DAMAGED_SPDR,
                      tp.problems({"channels": [dict(spdr, contact=0, group_list=0)]}))

    def test_a_damaged_channel_and_the_saved_revisions(self):
        """Which revision has a radio: a file of CPS 1.5.0 says Off for a damaged channel."""
        for name, at in self.damaged():
            with self.subTest(name):
                damaged = tp.from_image(bytes(self.radio.flash))
                tpl = template.new(copy.deepcopy(damaged), {})
                tpl["revision"], tpl["channels"][1]["encryption"] = 1, "clear"
                template.file().parent.mkdir(parents=True, exist_ok=True)
                template.file().write_text(json.dumps(tpl), encoding="utf-8")
                self.assertEqual(actions.template_of(damaged)[1], 1)
                off = copy.deepcopy(damaged)
                off["channels"][1]["encryption"] = "clear"
                self.assertIsNone(actions.template_of(off))

    def test_a_codeplug_file_of_cps_1_5_0_with_a_damaged_channel(self):
        """CPS 1.5.0 saved the channel as Off. The record in the file still has the damaged byte."""
        path = Path(self.tmp.name) / "old.json"
        for name, at in self.damaged():
            with self.subTest(name):
                tpl = template.new(tp.from_image(bytes(self.radio.flash)), {})
                tpl["channels"][1]["encryption"] = "clear"
                path.write_text(json.dumps(tpl), encoding="utf-8")
                opened = template.load(path)
                self.assertEqual([c["encryption"] for c in opened["channels"]][1], cp.DAMAGED)
                opened["channels"][1] = form.channel_cell(opened["channels"][1], "Encryption", "Off")
                template.save(opened, path)
                self.assertEqual(template.load(path)["channels"][1]["encryption"], "clear")  # selected: it stays Off

    def test_a_write_gives_the_channel_its_key(self):
        at = self.follower(2)
        tpl = actions.template_new(self.backup_folder())
        tpl["channels"][1]["encryption"] = "key 3"
        report, _ = actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        self.assertEqual(self.radio.flash[at + 41], 3)                        # Key 3, by its number

    def test_a_channel_with_its_own_radio_id(self):
        at = self.follower(2, own_id=True, byte=0xA5)
        record = lambda: bytes(self.radio.flash[at:at + 56])
        self.assertEqual(cp.channel(2, record()).encryption, "key 5")
        for byte, reads in ((0xA1, "key 1"), (0xAC, "key 12"), (0xAF, "clear"),
                            (0x00, "damaged"), (0xFF, "damaged"), (0xA0, "damaged"), (0xAD, "damaged"),
                            (0xAE, "damaged"), (0x05, "damaged")):
            self.radio.flash[at + cp.OWN_ID_KEY_BYTE] = byte
            self.assertEqual(cp.channel(2, record()).encryption, reads, hex(byte))
        self.radio.flash[at + cp.OWN_ID_KEY_BYTE] = 0xA3
        entry = tp.from_image(bytes(self.radio.flash))["channels"][1]
        self.assertEqual((entry["own_id"], entry["encryption"]), (True, "key 3"))
        self.assertEqual(form.channel_values(entry)["encryption"], "Key 3")   # the form offers the same list
        # Firmware 1.3.52: no per-channel Radio ID. A Write clears the mark and puts the key in byte 41.
        for wanted, byte in (("key 7", 7), ("key 12", 12), ("clear", 0xFF)):
            new = tp.channel_record(dict(entry, encryption=wanted), record())
            self.assertEqual((new[38] & 0x80, new[41], new[cp.OWN_ID_KEY_BYTE]), (0, byte, 0))
            self.assertEqual(new[39:41], bytes([1, 2]))                       # not read by the firmware: they stay
            self.assertEqual([i for i in range(56) if new[i] != record()[i]], [38, 41, cp.OWN_ID_KEY_BYTE])
            self.assertEqual(cp.channel(2, new).encryption, wanted)
        lists = tp.from_image(bytes(self.radio.flash))
        lists["channels"][1]["encryption"] = "key 13"                         # the firmware has Key 1 to Key 12 here
        self.assertEqual(tp.problems(lists), ["Channel 2: The Encryption setting is not correct."])

    def test_write_gives_a_channel_with_its_own_radio_id_its_key(self):
        at = self.follower(2, own_id=True, byte=0xAF)
        tpl = actions.template_new(self.backup_folder())
        tpl["channels"][1]["encryption"] = "key 3"
        report, _ = actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        self.assertEqual((self.radio.flash[at + 38] & 0x80, self.radio.flash[at + 41],
                          self.radio.flash[at + cp.OWN_ID_KEY_BYTE]), (0, 3, 0))     # firmware 1.3.52: no own ID

    def test_a_key_that_the_radio_does_not_have(self):
        tpl = actions.template_new(self.backup_folder())                      # channel 1 uses Key 3
        tpl["channels"][1].update(encryption="key 7")
        report, _ = actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        self.assertTrue(report.done)                                          # a warning: the Write is done
        self.assertEqual(report.warnings, [(1, 3), (2, 7)])
        self.assertEqual(words.after_lines(report), ["Channel 1 uses Key 3. The radio has no Key 3.",
                                                     "Channel 2 uses Key 7. The radio has no Key 7."])
        self.assertTrue(words.outcome(words.WRITE, 2, None, report).endswith(
            " Channel 1 uses Key 3. The radio has no Key 3. Channel 2 uses Key 7. The radio has no Key 7."))
        self.assertEqual(actions.missing_keys(tpl, {3, 7}), [])
        self.assertEqual(actions.missing_keys(tpl, {7}), [(1, 3)])

    def test_the_views_do_not_name_the_tx_key(self):
        root = Path(tp.__file__).resolve().parent.parent
        for name in ("ui/keys_page.py", "ui/template_form.py", "data/guide/USER-GUIDE.md"):
            self.assertNotIn("TX Key", (root / name).read_text(encoding="utf-8"), name)
        lst = cp.listing(bytes(self.radio.flash))
        self.assertEqual(cp.key_text(lst),
                         "A backup contains the keys of the radio. Keep it in a safe place.")

    def test_the_operator_sees_codeplug_not_template(self):
        root = Path(tp.__file__).resolve().parent.parent
        guide = (root / "data/guide/USER-GUIDE.md").read_text(encoding="utf-8")
        self.assertNotIn("Template", guide)
        self.assertIn("A saved codeplug does not contain the Radio ID, the Radio Alias or the Encryption Keys.", guide)
        self.assertIn("Only a Backup keeps them", guide)
        self.assertEqual(words.FLEET_COLUMNS[4], "Codeplug")
        self.assertEqual(words.template_title("Fire Department", 3), "Fire Department, revision 3")
        app = (root / "ui/app.py").read_text(encoding="utf-8")
        for command in ('"Open Codeplug…"', '"Save Codeplug"', '"Save Codeplug As…"'):
            self.assertIn(command, app)


class Wiped(Home):
    """A wiped radio (firmware 1.3.5): the first 1 MB reads as empty, the
    calibration copy excepted, and the radio information has a mark."""

    def setUp(self):
        super().setUp()
        self.radios[UNIT]["radio_id"] = 1102
        roster.save(self.radios)
        self.folder = self.backup_folder()                  # a backup from before the wipe
        self.template = actions.template_new(self.folder)
        self.good = bytes(self.radio.flash[:0x100000])
        empty = bytearray(b"\xff" * 0x100000)
        empty[0x10000:0x11000] = self.good[0x10000:0x11000]
        self.radio.flash[:0x100000] = empty
        self.radio.settings_default = self.good[0x604B:0x604B + 0x74]     # what the firmware makes at a start
        self.radio.locked = True

    def link(self):
        return gate._WriteLink(PORT, connection=FakeSerial(self.radio))

    def test_the_radio_is_identified_from_its_profile(self):
        ident = roster.check(tyt_og.identify(self.link()), self.radios)
        self.assertTrue(ident.locked)
        self.assertEqual((ident.radio_id, ident.radio_name, ident.unit, ident.problems), (1102, None, UNIT, []))
        with self.assertRaises(backup.BackupError) as e:    # an empty radio is not a backup
            backup.take(ident, tyt_og.backup_parts(self.link()), root=self.root)
        self.assertEqual(str(e.exception), "The radio has no codeplug. Perform a Write or a Restore first.")
        with self.assertRaises(actions.ActionError) as e:
            actions.read_keys_connected(radios=self.radios, **self.options())
        self.assertEqual(str(e.exception), model.NO_CODEPLUG)
        self.assertEqual(self.writes_sent(), [])

    def test_a_radio_that_has_the_codeplug_already(self):
        # Writes that stopped at the last check had sent all the data. The next
        # Write found nothing to send ("identical"), and the radio stayed "no codeplug yet": a
        # Read showed an empty codeplug. A Write that finds all of the codeplug counts.
        junk = bytearray(random.Random(9).randbytes(0x100000))
        junk[0x10000:0x11000] = self.good[0x10000:0x11000]
        junk[0x604B:0x604B + 0x74] = self.good[0x604B:0x604B + 0x74]
        self.radio.flash[:0x100000] = junk
        self.radio.locked = False
        self.radios[UNIT].update(radio_id=None, first_install=True)
        roster.save(self.radios)
        tpl = copy.deepcopy(self.template)
        tpl["radio"] = {"radio_id": 1002, "alias": "", "write": True}
        first, _ = actions.write_connected(True, tpl=copy.deepcopy(tpl), radios=self.radios, **self.options())
        self.assertTrue(first.done)
        self.radios[UNIT]["first_install"] = True           # as if that Write had stopped at its last check
        roster.save(self.radios)
        again, _ = actions.write_connected(True, tpl=copy.deepcopy(tpl), radios=self.radios, **self.options())
        self.assertEqual(again.to_write, [])
        self.assertFalse(roster.load()[UNIT].get("first_install"))
        self.assertFalse(roster.check(tyt_og.identify(self.link()), roster.load()).locked)

    def test_a_read_shows_an_empty_codeplug(self):
        # A Read always works. After a first install the radio holds the data
        # of the other firmware; the Read shows an empty codeplug and the settings of the firmware.
        from types import SimpleNamespace
        junk = bytearray(random.Random(9).randbytes(0x100000))
        junk[0x604B:0x604B + 0x74] = self.good[0x604B:0x604B + 0x74]
        junk[0x6000:0x6004] = b"LUCZ"                                         # the header of the record
        image = actions.empty_codeplug(bytes(junk))
        self.assertEqual(image[0x6000:0x60BF], bytes(junk[0x6000:0x60BF]))   # the whole settings record
        self.assertEqual(image[0x60BF:0x7000], b"\xff" * (0x7000 - 0x60BF))
        read = SimpleNamespace(data={"flash-first-1mb.bin": image}, empty=True,
                               manifest={"taken": "2026-12-15T21:00:00",
                                         "radio": {"radio_id": None, "unit": UNIT, "label": "B"}})
        codeplug = actions.codeplug_of(read)
        self.assertEqual([codeplug[k] for k in ("channels", "zones", "contacts", "rx_group_lists")],
                         [[], [], [], []])
        self.assertIn("settings", codeplug)

    def test_restore(self):
        saved = len(backup.find(self.root))
        report = actions.restore_connected(self.folder, True, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        self.assertFalse(self.radio.locked)
        self.assertEqual(len(backup.find(self.root)), saved)                  # no backup of the empty radio
        blank = b"\xff" * 4096
        used = [at for at in range(0, 0x100000, 4096) if self.good[at:at + 4096] != blank]
        self.assertEqual(sorted(report.written), [at for at in used if at not in (0x10000, 0x30000)])
        self.assertIn(0x3000, report.written)                                 # the channels in use: the radio needs them
        self.assertNotIn(0x10000, self.radio.blocks_written)                  # Calibration: never
        now, want = bytearray(self.radio.flash[:0x100000]), bytearray(self.good)
        now[0x7524:0x7538] = want[0x7524:0x7538]            # the radio keeps these bytes for itself
        now[0x7590:0x7600] = want[0x7590:0x7600]            # and its VFO records
        want[0x606F] &= 0xEF                                # the "Settings Updated" bit is not restored (1.3.12)
        want[0x30000:0x31000] = b"\xff" * 4096              # not sent: the radio made it empty
        self.assertEqual(bytes(now), bytes(want))

    def test_the_firmware_sets_its_own_bytes(self):
        # "The data in the radio at 0x007000 is not the data that was sent". On a
        # radio with no codeplug the firmware puts its own bytes in the quick keys while the block
        # is written. Those bytes are not compared.
        junk = bytearray(random.Random(9).randbytes(0x100000))              # as after a first install
        junk[0x10000:0x11000] = self.good[0x10000:0x11000]
        junk[0x604B:0x604B + 0x74] = self.good[0x604B:0x604B + 0x74]
        junk[0x606F] |= 0x10                    # the firmware restored its defaults: "Settings Updated"
        self.radio.flash[:0x100000] = junk
        self.radio.locked = False
        self.radios[UNIT].update(radio_id=None, first_install=True)
        roster.save(self.radios)
        self.radio.own_quick_keys = bytes(range(100, 120))
        self.radio.own_vfos = bytes(range(112))
        self.radio.own_mark = True
        self.radio.flash[0x2F003] = 0x01
        tpl = copy.deepcopy(self.template)
        tpl["radio"] = {"radio_id": 1002, "alias": "", "write": True}
        report, _ = actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        self.assertIn(0x7000, report.written)
        self.assertEqual(bytes(self.radio.flash[0x7524:0x7538]), bytes(range(100, 120)))
        self.assertEqual(bytes(self.radio.flash[0x7590:0x7600]), bytes(range(112)))
        self.assertFalse((paths.home() / "write-check.log").exists())       # no block failed
        self.assertEqual(self.radio.flash[0x2F003], 0x01)                    # the radio's own byte: kept, not compared
        self.assertFalse(roster.load()[UNIT].get("first_install"))           # the radio has a codeplug now
        self.assertEqual(self.radio.flash[0x606F] & 0x10, 0)                 # no "Settings Updated" at the next start
        self.assertEqual(bytes(self.radio.flash[0x604B:0x604F]), b"\x81\x47\x00\x00")

    def test_the_install_gives_a_radio_id(self):
        # The last step of an install writes an empty codeplug with the
        # Radio ID (1234 if none was entered). The radio is not a radio with no codeplug then.
        from types import SimpleNamespace
        junk = bytearray(random.Random(9).randbytes(0x100000))              # as after a first install
        junk[0x10000:0x11000] = self.good[0x10000:0x11000]
        junk[0x604B:0x604B + 0x74] = self.good[0x604B:0x604B + 0x74]
        self.radio.flash[:0x100000] = junk
        self.radio.locked = False
        self.radios[UNIT].update(radio_id=None, first_install=True)
        roster.save(self.radios)
        outcome = SimpleNamespace(identity=SimpleNamespace(unit=UNIT))
        report = actions._install_codeplug(None, outcome, 1234, None, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        image = bytes(self.radio.flash[:0x100000])
        self.assertEqual(tp.radio_of(image)["radio_id"], 1234)
        entry = roster.load()[UNIT]
        self.assertEqual((entry.get("radio_id"), bool(entry.get("first_install"))), (1234, False))
        ident = roster.check(tyt_og.identify(self.link()), roster.load())
        self.assertEqual((ident.locked, ident.radio_id), (False, 1234))
        lists = tp.from_image(image)
        self.assertEqual([lists[k] for k in ("channels", "zones", "contacts", "rx_group_lists")], [[], [], [], []])

    def test_write(self):
        self.radios[UNIT]["radio_id"] = 1103                # the Radio ID of the Radio Profile
        import shutil
        shutil.rmtree(self.root)                            # no backup of this radio is necessary
        tpl = copy.deepcopy(self.template)
        tpl["channels"][1]["name"] = "AFTER WIPE"
        restarts = self.radio.restarts
        report, _ = actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        self.assertFalse(self.radio.locked)
        self.assertEqual((report.backup_folder, self.radio.restarts), (None, restarts + 1))
        image = bytes(self.radio.flash[:0x100000])
        lst = cp.listing(image)
        self.assertEqual([c.name for c in lst.channels], ["ENC", "AFTER WIPE", "Channel575"])
        self.assertEqual(lst.radio_id, 1103)
        self.assertEqual(roster.load()[UNIT]["radio_id"], 1103)
        self.assertEqual(tyt_og.keys_in(image), {})      # a Write has no keys: Write Keys comes after it
        self.assertNotIn(KEY, image)
        self.assertEqual(report.warnings, [(1, 3)])
        self.assertNotIn(0x10000, self.radio.blocks_written)

    def test_the_first_write_after_an_install(self):
        """The firmware is new on the radio: the memory holds the data of the
        other firmware, and the radio does not say that it has no codeplug."""
        import random
        junk = bytearray(random.Random(9).randbytes(0x100000))
        junk[0x10000:0x11000] = self.good[0x10000:0x11000]                    # the calibration copy
        junk[0x604B:0x604B + 0x74] = self.good[0x604B:0x604B + 0x74]          # the firmware made its settings
        self.radio.flash[:0x100000] = junk
        self.radio.locked = False
        self.radios[UNIT].update(radio_id=None, first_install=True)
        roster.save(self.radios)
        ident = roster.check(tyt_og.identify(self.link()), self.radios)
        self.assertEqual((ident.locked, ident.fresh, ident.radio_id, ident.problems), (True, True, None, []))
        with self.assertRaises(actions.ActionError) as e:                     # the junk is not a codeplug to read
            actions.read_keys_connected(radios=self.radios, **self.options())
        self.assertEqual(str(e.exception), model.NO_CODEPLUG)
        tpl = copy.deepcopy(self.template)
        tpl["radio"] = {"radio_id": 1105, "alias": "NEW", "write": True}
        report, _ = actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        image = bytes(self.radio.flash[:0x100000])
        lst = cp.listing(image)
        self.assertEqual((lst.radio_id, len(lst.channels)), (1105, 3))
        # Each block was sent, the calibration copy and the ID database block excepted: no data
        # of the other firmware stays in the codeplug.
        sent = set(report.written)
        self.assertEqual(sent, set(range(0, 0x100000, 4096)) - {0x10000, 0x30000})
        self.assertNotIn(0x10000, self.radio.blocks_written)
        for at in range(0, 0x100000, 4096):
            if at not in (0x10000, 0x30000, 0x7000):
                self.assertNotEqual(image[at:at + 4096], bytes(junk[at:at + 4096]), hex(at))
        kept = bytearray(self.good[0x604B:0x604B + 0x74])
        kept[0x24] &= 0xEF                                  # only the "Settings Updated" bit goes (1.3.10)
        self.assertEqual(image[0x604B:0x604B + 0x74], bytes(kept))
        self.assertEqual(tyt_og.keys_in(image), {})
        self.assertNotIn("first_install", roster.load()[UNIT])                # a normal radio from now on
        self.assertEqual(roster.load()[UNIT]["radio_id"], 1105)
        self.assertFalse(roster.check(tyt_og.identify(self.link()), roster.load()).locked)

    def test_a_wiped_radio_with_a_different_layout(self):
        """The mark is there only after the first start with a codeplug: the Write stops then, and says it."""
        self.radio.settings_default = b"\x82\x47\x00\x00" + bytes(self.good[0x604F:0x60BF])
        tpl = copy.deepcopy(self.template)
        tpl["radio"] = {"radio_id": 1104, "alias": "", "write": True}
        tpl["settings"] = {"write": True, "dmr_position": False}
        with self.assertRaises(actions.ActionError) as e:
            actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        self.assertEqual(str(e.exception), model.DIFFERENT_LAYOUT_WRITTEN)
        self.assertTrue(e.exception.report.writing_started)

    def test_the_settings_step_stops(self):
        """The codeplug is in the radio: the text and the Radio Profile say so, and no other radio gets the settings."""
        other = bytearray(self.radio.registers)
        other[5] ^= 1
        tpl = copy.deepcopy(self.template)
        tpl["radio"] = {"radio_id": 1104, "alias": "", "write": True}
        tpl["settings"] = {"write": True, "dmr_position": False}
        blocks = []

        def stage(name):
            if name == "settings":
                blocks.extend(self.radio.blocks_written)
                self.radio.registers = bytes(other)             # a different radio is connected now
        with self.assertRaises(actions.ActionError) as e:
            actions.write_connected(True, tpl=tpl, radios=self.radios, stage=stage, **self.options())
        self.assertIn("The codeplug was written to the radio. The settings were not written.", str(e.exception))
        self.assertNotIn("No data was written", str(e.exception))
        self.assertTrue(e.exception.report.written)
        self.assertEqual(self.radio.blocks_written, blocks)
        self.assertEqual(roster.load()[UNIT]["radio_id"], 1104)

    def test_write_with_the_radio_id_and_the_settings_of_the_codeplug(self):
        from s6cps.devices import tyt_og_settings as st
        tpl = copy.deepcopy(self.template)
        tpl["radio"] = {"radio_id": 1104, "alias": "WIPED", "write": True}
        tpl["settings"] = {"write": True, "dmr_position": False}
        restarts = self.radio.restarts
        report, _ = actions.write_connected(True, tpl=tpl, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        lst = cp.listing(bytes(self.radio.flash[:0x100000]))
        self.assertEqual((lst.radio_id, lst.radio_name), (1104, "WIPED"))
        # The radio makes its General Settings when it starts. A second Write, in the same command, sets them.
        self.assertEqual((self.radio.flash[st.ADDR + 87], self.radio.restarts), (0xD0, restarts + 2))
        self.assertIn(0x3000, report.written)

    def test_write_with_no_radio_id(self):
        del self.radios[UNIT]["radio_id"]
        roster.save(self.radios)
        with self.assertRaises(actions.ActionError) as e:
            actions.write_connected(True, tpl=self.template, radios=self.radios, **self.options())
        self.assertIn("The codeplug cannot be written. Enter a Radio ID.", str(e.exception))
        self.assertEqual(self.writes_sent(), [])
        self.assertTrue(self.radio.locked)

    def test_a_radio_that_is_slow_after_the_reset(self):
        # The radio cleaned its memory and started, and did not answer the first request.
        self.radio.quiet_reset = True                       # no answer to the reset command
        self.radio.slow_start = 2                           # and none to the first 2 requests after it
        paused = []
        report, _ = actions.write_connected(True, tpl=self.template, radios=self.radios, pause=paused.append,
                                            **self.options())
        self.assertTrue(report.done)
        self.assertFalse(self.radio.locked)
        self.assertEqual(paused.count(gate.AFTER_RESTART_PAUSE), 2)
        self.assertEqual(gate.WIPED_RESTART, 180)
        stopped = gate.Report()
        stopped.writing_started = True
        self.assertEqual(words.stopped("Why.", stopped, words.WRITE),
                         "Write failed. The radio has only a part of the data. Why. Perform the Write again.")

    def test_a_radio_with_no_codeplug_and_no_mark(self):
        self.radio.locked = False                           # the firmware does not say it, but the radio is empty
        ident = roster.check(tyt_og.identify(self.link()), self.radios)
        self.assertEqual((ident.locked, ident.radio_id, ident.problems), (True, 1102, []))
        with self.assertRaises(backup.BackupError):         # no backup of an empty radio
            backup.take(ident, tyt_og.backup_parts(self.link()), root=self.root)
        report, _ = actions.write_connected(True, tpl=self.template, radios=self.radios, **self.options())
        self.assertTrue(report.done)
        self.assertEqual(cp.listing(bytes(self.radio.flash[:0x100000])).radio_id, 1102)

    def test_a_radio_that_does_not_accept_the_codeplug(self):
        self.radio.accepts_codeplug = False
        with self.assertRaises(actions.ActionError) as e:
            actions.restore_connected(self.folder, True, radios=self.radios, **self.options())
        self.assertIn("The radio did not accept the codeplug.", str(e.exception))
        self.assertNotIn("The radio has no codeplug.", str(e.exception))
        self.assertTrue(self.radio.locked)

    def test_send_position_on_dmr(self):
        from s6cps.devices import tyt_og_settings as st
        image = bytearray(self.good)
        at = st.ADDR + 87
        for held, shown in ((0, True), (2, True), (0xD0, False)):
            image[at] = held
            self.assertEqual(st.settings_of(bytes(image))["dmr_position"], shown)
        self.assertNotIn("hotspot", st.settings_of(bytes(image)))
        off = {"write": True, "dmr_position": False}            # the other settings stay as the radio has them
        self.assertEqual(st.apply_settings(off, self.good)[at], 0xD0)
        image[at] = 0xD0
        on = {"write": True, "dmr_position": True}
        self.assertEqual(st.apply_settings(on, bytes(image))[at], 0)
        image[at] = 2                                           # a value that is On already stays
        self.assertEqual(st.apply_settings(dict(on), bytes(image))[at], 2)

    def test_display_mode_is_day_or_night_and_auto_night_is_gone(self):
        from s6cps.devices import tyt_og_settings as st
        field = next(f for f in st.FIELDS if f[0] == "display_mode")
        self.assertEqual([st.value_text(field, v) for v in st.allowed(field)], ["Day", "Night"])
        self.assertNotIn("auto_night", st.NAMES)
        at, image = st.ADDR + st.BITS, bytearray(self.good)
        other = struct.unpack_from("<L", image, at)[0] & ~(7 << 15)
        for held, shown in ((0, 1), (4, 1), (2, 1), (6, 2), (1, 1), (7, 2)):    # option bits 15, 16 and 17
            struct.pack_into("<L", image, at, other | held << 15)
            self.assertEqual(st.settings_of(bytes(image))["display_mode"], shown, held)
            for wanted, bits in ((1, 2), (2, 6)):                               # bit 15 stays as the radio has it
                after = st.apply_settings({"write": True, "display_mode": wanted}, bytes(image))
                self.assertEqual(struct.unpack_from("<L", after, at)[0], other | (bits | held & 1) << 15)

    def test_a_codeplug_file_with_the_old_display_mode(self):
        from s6cps.devices import tyt_og_settings as st
        lists = {kind: [] for kind in template.KINDS}
        for held, shown in ((0, 1), (1, 1), (2, 2)):
            tpl = dict(template.new(lists, "test"), settings={"write": True, "display_mode": held, "auto_night": True})
            path = self.root / ("old%d.s6template" % held)
            template.save(tpl, path)
            got = template.load(path)["settings"]
            self.assertEqual(got, {"write": True, "display_mode": shown})
            self.assertEqual(st.problems(got), [])

    def test_backlight_mode_squelch_and_manual_and_main_screen_are_gone(self):
        from s6cps.devices import tyt_og_settings as st
        field = next(f for f in st.FIELDS if f[0] == "backlight_mode")
        self.assertEqual([st.value_text(field, v) for v in st.allowed(field)], ["Auto", "Buttons", "None"])
        self.assertNotIn("classic_screen", st.NAMES)
        image = bytearray(self.good)
        image[st.ADDR + st.BITS + 2] |= 0x10                    # option bit 20
        for held, shown in ((0, 0), (1, 0), (2, 0), (3, 3), (4, 4), (0xFF, 0)):
            image[st.ADDR + 75] = held
            got = st.settings_of(bytes(image))
            self.assertEqual(got["backlight_mode"], shown, held)
            after = st.apply_settings({"write": True, "backlight_mode": shown}, bytes(image))
            self.assertEqual(after[st.ADDR + 75], shown)        # today's firmware still knows 1 and 2: it gets the 0
            self.assertTrue(after[st.ADDR + st.BITS + 2] & 0x10)
        for held, shown in ((1, 0), (2, 0), (3, 3), (4, 4)):
            path = self.root / ("light%d.s6template" % held)
            template.save(dict(template.new({kind: [] for kind in template.KINDS}, "test"),
                               settings={"write": True, "classic_screen": True, "backlight_mode": held, "header_time": True,
                                         "time_zone": 44, "local_time": 0x80}), path)
            self.assertEqual(template.load(path)["settings"], {"write": True, "backlight_mode": shown})

    def test_scan_dwell_time_is_standard_or_90_to_480_ms(self):
        from s6cps.devices import tyt_og_settings as st
        field = next(f for f in st.FIELDS if f[0] == "scan_step")
        self.assertEqual([(v, st.value_text(field, v)) for v in st.allowed(field)],
                         [(0, "Standard")] + [(v, "%d ms" % (30 * v + 30)) for v in range(2, 16)])
        self.assertEqual(st.value_text(field, 2), "90 ms")
        self.assertEqual(st.value_text(field, 15), "480 ms")
        image = bytearray(self.good)
        for held in range(256):
            shown = held if 2 <= held <= 15 else 0
            image[st.ADDR + 88] = held
            got = st.settings_of(bytes(image))
            self.assertEqual(got["scan_step"], shown, held)
            after = st.apply_settings({"write": True, "scan_step": shown}, bytes(image))
            self.assertEqual(after[st.ADDR + 88], shown)
        for held in range(20):                                  # a saved codeplug with an old value
            path = self.root / ("dwell%d.s6template" % held)
            template.save(dict(template.new({kind: [] for kind in template.KINDS}, "test"),
                               settings={"write": True, "scan_step": held}), path)
            settings = template.load(path)["settings"]
            self.assertEqual(settings["scan_step"], held if 2 <= held <= 15 else 0)
            self.assertEqual(st.problems(settings), [])

    def test_the_clock_settings_are_gone_and_keep_their_bytes(self):
        from s6cps.devices import tyt_og_settings as st
        self.assertFalse({"header_time", "time_zone", "local_time"} & set(st.NAMES))
        image = bytearray(self.good)
        for zone, bit in ((0x40, 0), (0xAC, 4)):                # byte 12, and option bit 26
            image[st.ADDR + 12] = zone
            image[st.ADDR + st.BITS + 3] = image[st.ADDR + st.BITS + 3] & ~4 | bit
            wanted = {f[0]: st.allowed(f)[-1] for f in st.FIELDS if f[3] != "text" and f[0] != "brightness_min"}
            after = st.apply_settings(dict(wanted, write=True), bytes(image))
            self.assertEqual((after[st.ADDR + 12], after[st.ADDR + st.BITS + 3] & 4), (zone, bit))

    def test_a_codeplug_file_with_the_old_talkgroup_functions(self):
        from s6cps.devices import tyt_og_settings as st
        lists = {kind: [] for kind in template.KINDS}
        path = self.root / "knob.s6template"
        template.save(dict(template.new(lists, "test"), settings={"write": True, "sb1_knob": 3, "sb2_knob": 2,
                                                                      "updown_short": 2}), path)
        got = template.load(path)["settings"]
        self.assertEqual(got, {"write": True, "sb1_knob": 0, "sb2_knob": 2, "updown_short": 1})
        self.assertEqual(st.problems(got), [])

    def test_a_codeplug_file_with_an_old_battery_saver_level(self):
        for held, shown in ((0, 0), (1, 1), (2, 1), (4, 1)):
            path = self.root / ("saver%d.s6template" % held)
            template.save(dict(template.new({kind: [] for kind in template.KINDS}, "test"),
                               settings={"write": True, "eco_level": held}), path)
            self.assertEqual(template.load(path)["settings"]["eco_level"], shown)

    def test_batt_saver_is_off_or_on(self):
        from s6cps.devices import tyt_og_settings as st
        field = next(f for f in st.FIELDS if f[0] == "eco_level")
        self.assertEqual([st.value_text(field, v) for v in st.allowed(field)], ["Off", "On"])
        self.assertEqual(st.allowed(field), [0, 1])
        image = bytearray(self.good)
        for held, shown in ((0, 0), (1, 1), (2, 1), (4, 1), (5, 1), (255, 1)):     # as the radio reads it
            image[st.ADDR + 105] = held
            self.assertEqual(st.settings_of(bytes(image))["eco_level"], shown)
        self.assertEqual(st.apply_settings({"write": True, "eco_level": 1}, bytes(image))[st.ADDR + 105], 1)
        self.assertFalse({"safe_power_on", "satellite_auto"} & {f[0] for f in st.FIELDS})


if __name__ == "__main__":
    unittest.main()
