# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Import Channels: a list file of a repeater directory becomes channels."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
sys.path.insert(0, str(Path(__file__).resolve().parent))

from s6cps.core import channel_import as ci                              # noqa: E402
from s6cps.devices import tyt_og_codeplug as cp, tyt_og_template as tp   # noqa: E402
from s6cps.ui import template_form as form                               # noqa: E402
from test_backup import made_up_image                                    # noqa: E402

REPEATERBOOK = '''Output Freq,Input Freq,Offset,Uplink Tone,Downlink Tone,Call,"Location",County,State,Modes,Digital Access
147.105000,147.70500,+,D432,D432,AA1AAA,"Hill Town - Mt One",Some,Some State,FM Fusion ,
927.120000,902.12000,-,CSQ,,BB2BBB,"Hill Town - Mt One",Some,Some State,FM ,
446.325000,441.32500,-,141.3,,CC3CCC,"Hill Town - Mt One",Some,Some State,FM ,
448.425000,443.42500,-,,,DD4DDD,"Bridge Town",Other,Some State,DMR ,1
145.310000,144.71000,-,,,EE5EEE,"Mart Town",Other,Some State,DSTAR ,

'''

CHIRP = '''Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,Mode,TStep
0,RPT ONE,146.730000,-,0.600000,Tone,100.0,88.5,023,NN,FM,5.00
1,RPT TWO,442.850000,+,5.000000,TSQL,88.5,123.0,023,NN,NFM,5.00
2,RPT 3,145.370000,split,144.770000,DTCS,88.5,88.5,65,NI,FM,5.00
3,WX,162.550000,off,0.000000,,88.5,88.5,023,NN,FM,5.00
4,SSB,144.200000,,0.000000,,88.5,88.5,023,NN,USB,5.00
'''


CHIRP_FROM_REPEATERBOOK = '''Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,Mode,TStep,Comment,RxDtcsCode,CrossMode
1,AA1AAA,147.105000,+,0.6,Cross,88.5,88.5,432,NN,FM,5,"Hill Town, Mt One",023,DTCS->
2,CC3CCC,446.325000,-,5,Tone,141.3,88.5,023,NN,FM,5,"Hill Town, Mt One",023,Tone->Tone
3,DD4DDD,448.425000,-,5,,88.5,88.5,023,NN,DIG,5,Bridge Town,023,Tone->Tone
4,FF6FFF,447.225000,-,5,,88.5,88.5,023,NN,P25,5,"Mount Town",023,Tone->Tone
5,GG7GGG,146.520000,,0,Cross,100.0,123.0,023,NN,FM,5,,065,Tone->DTCS
'''


class ReadAFile(unittest.TestCase):
    def test_chirp_as_repeaterbook_makes_it(self):
        kind, rows = ci.rows_of(CHIRP_FROM_REPEATERBOOK)
        self.assertEqual(kind, "CHIRP")
        cross, tone, dig, p25, both = rows
        self.assertEqual((cross["name"], cross["tx_mhz"], cross["tx_tone"], cross["rx_tone"]),
                         ("AA1AAA Hill Town", 147.705, "DCS 432N", None))           # the comment is the location
        self.assertEqual((tone["tx_mhz"], tone["tx_tone"], tone["rx_tone"]), (441.325, "141.3 Hz", None))
        self.assertIn("does not say which digital mode", dig["note"])               # no Color Code in the file
        self.assertIn("only FM and DMR", p25["note"])
        self.assertEqual((both["tx_tone"], both["rx_tone"]), ("100.0 Hz", "DCS 065N"))

    def test_repeaterbook(self):
        kind, rows = ci.rows_of(REPEATERBOOK)
        self.assertEqual(kind, "RepeaterBook")
        self.assertEqual(len(rows), 5)                                   # the empty line is not a channel
        fm = rows[0]
        self.assertEqual((fm["name"], fm["mode"], fm["rx_mhz"], fm["tx_mhz"]),
                         ("AA1AAA Hill Town", "FM", 147.105, 147.705))  # receives on the output frequency
        self.assertEqual((fm["tx_tone"], fm["rx_tone"]), ("DCS 432N", "DCS 432N"))
        self.assertEqual((rows[1]["tx_tone"], rows[1]["rx_tone"]), (None, None))         # CSQ
        self.assertEqual((rows[2]["tx_tone"], rows[2]["rx_tone"]), ("141.3 Hz", None))   # uplink only
        self.assertEqual((rows[3]["mode"], rows[3]["colour_code"], rows[3]["note"]), ("DMR", 1, None))
        self.assertIn("only FM and DMR", rows[4]["note"])                # D-STAR

    def test_chirp(self):
        kind, rows = ci.rows_of(CHIRP)
        self.assertEqual(kind, "CHIRP")
        one, two, three, wx, ssb = rows
        self.assertEqual((one["rx_mhz"], one["tx_mhz"], one["tx_tone"], one["rx_tone"], one["wide"]),
                         (146.73, 146.13, "100.0 Hz", None, True))
        self.assertEqual((two["tx_mhz"], two["tx_tone"], two["rx_tone"], two["wide"]),
                         (447.85, "123.0 Hz", "123.0 Hz", False))
        self.assertEqual((three["tx_mhz"], three["tx_tone"], three["rx_tone"]), (144.77, "DCS 065N", "DCS 065I"))
        self.assertTrue(wx["rx_only"])
        self.assertIn("only FM and DMR", ssb["note"])

    def test_chirp_gives_no_color_code(self):
        kind, rows = ci.rows_of(CHIRP.replace("NN,NFM,5.00", "NN,DMR,5.00"))
        dmr = rows[1]
        self.assertEqual((dmr["mode"], dmr["colour_code"], dmr["note"]), ("DMR", 1, None))   # the line can be used
        self.assertIn("Color Code 1 is used", form.import_row(dmr)[-1])                      # and the Note says so
        self.assertEqual(form.import_row(rows[0])[-1], "")

    def test_a_number_in_a_form(self):
        self.assertEqual([form.is_number(t) for t in ("1102", "", "210\u00b2", "21 02", "-1")],
                         [True, False, False, False, False])

    def test_a_file_that_is_not_a_channel_list(self):
        with self.assertRaises(ci.ImportProblem):
            ci.rows_of("a,b,c\n1,2,3\n")
        with self.assertRaises(ci.ImportProblem):
            ci.rows_of(REPEATERBOOK.splitlines()[0] + "\n")


class IntoACodeplug(unittest.TestCase):
    def setUp(self):
        self.image = made_up_image()
        self.lists = tp.from_image(self.image)
        _, self.rows = ci.rows_of(REPEATERBOOK)
        form.import_notes(self.lists, self.rows)

    def usable(self):
        return [r for r in self.rows if not r["note"]]

    def test_the_notes(self):
        notes = [r["note"] for r in self.rows]
        self.assertEqual(notes[0], None)
        self.assertEqual(notes[1], "The radio cannot tune this frequency.")              # 900 MHz
        self.assertEqual(len(self.usable()), 3)

    def test_channels_are_added_and_can_be_written(self):
        before = len(self.lists["channels"])
        lists, added = form.add_channels(self.lists, self.usable(), None, "Repeaters")
        self.assertEqual(len(lists["channels"]), before + 3)
        self.assertEqual(len(self.lists["channels"]), before)            # the lists that were given are not changed
        self.assertEqual(tp.problems(lists), [])
        self.assertEqual(lists["zones"][-1]["name"], "Repeaters")
        self.assertEqual(lists["zones"][-1]["channels"], added)
        after = cp.listing(tp.apply(lists, self.image))
        by_number = {c.number: c for c in after.channels}
        fm, dmr = by_number[added[0]], by_number[added[2]]
        self.assertEqual((fm.name, fm.mode, fm.rx_mhz, fm.tx_mhz, fm.tx_tone, fm.wide),
                         ("AA1AAA Hill Town", "FM", 147.105, 147.705, "DCS 432N", True))
        self.assertEqual((dmr.mode, dmr.colour_code, dmr.timeslot, dmr.contact), ("DMR", 1, 1, 0))
        self.assertEqual((fm.power_level, fm.squelch, fm.zone_skip), (9, 0, False))
        self.assertEqual((fm.admit, dmr.admit), (0, 2))             # analog: Always; digital: Color Code Free

    def test_a_second_import_adds_nothing(self):
        lists, _ = form.add_channels(self.lists, self.usable())
        _, again = ci.rows_of(REPEATERBOOK)
        form.import_notes(lists, again)
        self.assertEqual([r for r in again if not r["note"]], [])
        self.assertEqual(again[0]["note"], "The channel is in the codeplug already.")

    def test_more_channels_than_the_codeplug_has_space_for(self):
        many = self.usable() * (tp.CHANNELS_MAX // 3 + 1)
        with self.assertRaises(form.FormError):
            form.add_channels(self.lists, many)

    def test_the_table_text(self):
        self.assertEqual(form.import_row(self.rows[2]),
                         ("CC3CCC Hill Town", "FM", "446.32500", "441.32500", "None", "CTCSS 141.3 Hz", "-", ""))
        self.assertEqual(form.import_row(self.rows[3])[4:7], ("-", "-", 1))


if __name__ == "__main__":
    unittest.main()
