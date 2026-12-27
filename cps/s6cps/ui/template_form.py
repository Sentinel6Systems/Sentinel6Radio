# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Editing a Template, without Qt: what the tables show, what a form offers,
how the text of a form becomes a value, and what a delete takes with it.
The Template page (template_page.py) draws this and holds no rules itself.

The lists are the plain data of devices/tyt_og_template.py. Field names on
the screen follow the names that the radio shows (Channel
Type FM / DMR / SPDR, Color Code, Time Slot, Encryption, CTCSS / DCS).
"""

import copy
import dataclasses
from datetime import datetime

from ..core import radio_types
from ..devices import tyt_og_codeplug as cp, tyt_og_settings as st, tyt_og_template as tp

NONE = "None"
OFF = "Off"
FROM_RADIO = "From Radio"
KEYS_MAX = 12                   # the radio has Key 1 to Key 12
ENCRYPTION = [OFF] + ["Key %d" % n for n in range(1, KEYS_MAX + 1)]     # each channel names its own key
ENCRYPTION_SPDR = ENCRYPTION[1:]                                        # an SPDR channel must have a key
SPDR_RATES = list(cp.SPDR_RATES.values())           # "3200", "2400", "1600", "1200"
POWER_VARIANT = ["5w"]          # the type of radio whose power levels the page shows (the page sets this)


def power_choices():
    """(byte, text) for Channel Power: the levels of this type of radio, 4 on a 5 W radio, 5 on a 10 W radio."""
    return [(level[2], radio_types.level_text(level)) for level in cp.POWER_LEVELS[POWER_VARIANT[0]]]


def power_text(byte):
    return cp.power_text(byte, POWER_VARIANT[0])


def power_shown(byte):
    """The byte of the level that the radio uses for `byte`: the value the form starts with."""
    return cp.power_level_of(byte, POWER_VARIANT[0])[2]


def tot_choices(spdr=False):
    """An SPDR channel: 15 s to 1425 s, no Off."""
    if spdr:
        return [(n, "%d s" % (n * tp.TOT_STEP)) for n in range(1, cp.SPDR_TOT_MAX + 1)]
    return [(0, OFF)] + [(n, "%d s" % (n * tp.TOT_STEP)) for n in range(1, 256)]


def spdr_tot(units):
    """The Time-Out Timer that a channel has when it becomes an SPDR channel: Off becomes
    60 s, and a value over the limit becomes the limit, 1425 s."""
    if not units:
        return cp.SPDR_TOT_DEFAULT
    return min(units, cp.SPDR_TOT_MAX)


def tot_text(units):
    return OFF if not units else "%d s" % (units * tp.TOT_STEP)


def squelch_choices():
    return [(0, FROM_RADIO)] + [(n, "%d %%" % ((n - 1) * 5)) for n in range(1, tp.SQUELCH_MAX + 1)]


def squelch_level_text(level):
    return dict(squelch_choices()).get(level, "Level %s" % level)


def yes_no(value):
    return "Yes" if value else "No"
CHANNEL_TYPES = ["FM", "DMR", "SPDR"]                   # the words of the mode badge
MODE_OF = {"FM": "FM", "DMR": "DMR", "SPDR": "SPDR"}
CALL_TYPES = ["Group Call", "Private Call", "All Call"]
CALL_TYPE_OF = {text: value for value, text in cp.CALL_TYPE.items()}
BANDWIDTHS = ["12.5", "25"]
# None, the CTCSS tones, the DCS codes (N, normal), the DCS codes (I, inverted): the order of the radio's menu.
TONES = [cp.squelch_text(t) for t in [None] + cp.CTCSS_TONES + ["DCS %s%s" % (c, way) for way in "NI" for c in cp.DCS_CODES]]
ADMIT = ["Always", "Channel Free", "Color Code Free"]         # the values 0, 1, 2 of the channel record
ADMIT_NEW = {"FM": 0, "DMR": 2, "SPDR": 2}                               # an imported channel


def admit_text(value):
    return ADMIT[value] if value in (1, 2) else ADMIT[0]


def admit_choices(digital):
    """(value, text): an analog channel has no Color Code."""
    return [(n, text) for n, text in enumerate(ADMIT) if digital or n < 2]

HIGHEST = {"channels": tp.CHANNELS_MAX, "zones": tp.ZONES_MAX, "contacts": cp.CONTACTS_MAX,
           "rx_group_lists": cp.GROUPS_MAX}
WHAT = {"channels": "channel", "zones": "zone", "contacts": "contact", "rx_group_lists": "RX Group List"}


class FormError(Exception):
    """What the operator typed cannot be used. The text says why."""


# -- what the tables show ------------------------------------------------------

CHANNEL_COLUMNS = ["No.", "Channel Name", "Channel Type", "RX Frequency (MHz)", "TX Frequency (MHz)",
                   "Color Code", "Time Slot", "Contact", "Encryption", "SPDR Rate", "RX Tone", "TX Tone",
                   "Bandwidth (kHz)", "RX Only", "Talkaround", "Admit Criteria", "Channel Power", "Squelch", "Time-Out Timer",
                   "Zone Scan Skip"]
# The Channels list shows short column titles; the full name is the hover text of the title.
# CHANNEL_COLUMNS stay the names in the code.
CHANNEL_TITLES = {
    "No.": ("No.", "Channel Number"),
    "Channel Name": ("Name", "Channel Name"),
    "Channel Type": ("Type", "Channel Type: FM (Analog, 25 kHz), FMN (Analog, 12.5 kHz), DMR (Digital), SPDR or SPDR+ (SPDR at 3200)"),
    "RX Frequency (MHz)": ("RX (MHz)", "RX Frequency (MHz)"),
    "TX Frequency (MHz)": ("TX (MHz)", "TX Frequency (MHz)"),
    "Color Code": ("CC", "Color Code"),
    "Time Slot": ("TS", "Time Slot"),
    "Contact": ("Contact", "Contact"),
    "Encryption": ("Key", "Encryption"),
    "SPDR Rate": ("Rate", "SPDR Rate (bits per second)"),
    "RX Tone": ("RX Tone", "RX Tone"),
    "TX Tone": ("TX Tone", "TX Tone"),
    "Bandwidth (kHz)": ("BW (kHz)", "Bandwidth (kHz)"),
    "RX Only": ("RX Only", "RX Only"),
    "Talkaround": ("Talkaround", "Talkaround"),
    "Admit Criteria": ("Admit", "Admit Criteria"),
    "Channel Power": ("Power", "Channel Power"),
    "Squelch": ("Squelch", "Squelch"),
    "Time-Out Timer": ("TOT", "Time-Out Timer"),
    "Zone Scan Skip": ("Zone Skip", "Zone Scan Skip"),
}
CHANNEL_FROZEN = 3          # No., Name and Type stay at the left while the list scrolls sideways
# The Zones, Contacts and RX Group Lists lists follow the Channels list:
# columns as wide as their content, short titles with the full name as the hover text, member
# numbers as ranges, a count of the members, and the mode badges of a zone's channels.
ZONE_COLUMNS = ["No.", "Zone Name", "Modes", "Number of Channels", "Channels", "P1"]
CONTACT_COLUMNS = ["No.", "Contact Name", "Call Type", "Call ID"]
GROUP_COLUMNS = ["No.", "RX Group List Name", "Number of Contacts", "Contacts"]
ZONE_TITLES = {
    "No.": ("No.", "Zone Number"),
    "Zone Name": ("Name", "Zone Name"),
    "Modes": ("Modes", "The modes of the channels in the zone"),
    "Number of Channels": ("Count", "The number of channels in the zone, at most %d" % tp.ZONE_CHANNELS_MAX),
    "Channels": ("Channels", "The channels in the zone, in the order of the channel knob"),
    "P1": ("P1", "P1, the priority channel of the zone scan"),
}
CONTACT_TITLES = {
    "No.": ("No.", "Contact Number"),
    "Contact Name": ("Name", "Contact Name"),
    "Call Type": ("Call Type", "Call Type"),
    "Call ID": ("Call ID", "Call ID"),
}
GROUP_TITLES = {
    "No.": ("No.", "RX Group List Number"),
    "RX Group List Name": ("Name", "RX Group List Name"),
    "Number of Contacts": ("Count", "The number of contacts in the RX Group List, at most %d"
                           % tp.GROUP_CONTACTS_MAX),
    "Contacts": ("Contacts", "The contacts in the RX Group List"),
}
LIST_TITLES = {"channels": CHANNEL_TITLES, "zones": ZONE_TITLES, "contacts": CONTACT_TITLES,
               "rx_group_lists": GROUP_TITLES}


CHANNEL_FIELDS = frozenset(f.name for f in dataclasses.fields(cp.Channel))


def as_channel(entry):
    """A channel of a Template as the object that the listing code uses. A field
    that the CPS does not have (for example one the firmware no longer reads) is not used."""
    return cp.Channel(**{k: v for k, v in entry.items() if k in CHANNEL_FIELDS})


def channel_rows(channels):
    """Rows for CHANNEL_COLUMNS, from channel objects (a backup) or entries (a Template)."""
    rows = []
    for c in channels:
        if isinstance(c, dict):
            c = as_channel(c)
        digital = c.mode in cp.DIGITAL
        rows.append((
            c.number, c.name, cp.CHANNEL_TYPE.get(c.mode, c.mode),
            "%.5f" % c.rx_mhz if c.rx_mhz is not None else "?",
            "%.5f" % c.tx_mhz if c.tx_mhz is not None else "?",
            c.colour_code if digital else "-",
            c.timeslot if digital and not cp.both_slots(c) else "-",
            (c.contact or NONE) if digital else "-",
            cp.privacy_text(c) if digital else "-",
            rate_text(c.spdr_rate) if c.mode == "SPDR" else "-",
            "-" if digital else cp.squelch_text(c.rx_tone),
            "-" if digital else cp.squelch_text(c.tx_tone),
            "-" if digital else ("25" if c.wide else "12.5"),
            yes_no(c.rx_only), yes_no(c.talkaround), admit_text(c.admit), power_text(c.power_level),
            "-" if digital else squelch_level_text(c.squelch), tot_text(c.tot),
            yes_no(c.zone_skip)))
    return rows


def mode_badge(c):
    """The text of the mode badge for a channel: FM (25 kHz), FMN (12.5 kHz), DMR, SPDR or SPDR+ (3200).
    The badge shows the mode only:
    a Digital channel with a key is DMR; its key is in the Encryption column."""
    if isinstance(c, dict):
        c = as_channel(c)
    if c.mode == "SPDR":
        return cp.spdr_badge(c)
    if c.mode in cp.DIGITAL:
        return "DMR"
    return "FM" if c.wide else "FMN"


def numbers(members):
    return ", ".join(map(str, members)) or NONE


def ranges(members):
    """'1-30', '1-5, 8, 10-12': the members in their order, with each run of three or more
    numbers that go up by one as a range."""
    parts, at = [], 0
    while at < len(members):
        end = at
        while end + 1 < len(members) and members[end + 1] == members[end] + 1:
            end += 1
        if end - at >= 2:
            parts.append("%d-%d" % (members[at], members[end]))
        else:
            parts.extend(str(n) for n in members[at:end + 1])
        at = end + 1
    return ", ".join(parts) or NONE


BADGE_ORDER = ("FM", "FMN", "DMR", "SPDR", "SPDR+")


def zone_modes(zone, channels):
    """The mode badges of the channels in the zone, each once, in the order of BADGE_ORDER."""
    by_number = {c["number"]: c for c in channels}
    found = {mode_badge(by_number[n]) for n in zone["channels"] if n in by_number}
    return [b for b in BADGE_ORDER if b in found]


def zone_rows(zones, channels=()):
    names = {c["number"]: c["name"] for c in channels}
    rows = []
    for z in zones:
        p1, _ = tp.scan_of(z)
        rows.append((z["number"], z["name"], " ".join(zone_modes(z, channels)), len(z["channels"]),
                     ranges(z["channels"]), priority_text(p1, names)))
    return rows


# -- zone scan: P1 and the Priority Sample Time (firmware 1.3.23) -------------

def priority_text(value, names=None):
    """'None', 'Selected Channel', or the name of the channel."""
    if value == cp.SCAN_NONE:
        return "None"
    if value == cp.SCAN_SELECTED:
        return "Selected Channel"
    return (names or {}).get(value) or "Channel %s" % value


def priority_choices(zone_channels, names):
    """[(value, text)] for P1: None, Selected Channel, then the zone's channels."""
    return ([(cp.SCAN_NONE, "None"), (cp.SCAN_SELECTED, "Selected Channel")]
            + [(n, names.get(n) or "Channel %d" % n) for n in zone_channels])


def sample_text(units):
    return "%g s" % (units / 4)


def sample_choices():
    return [(u, sample_text(u)) for u in range(cp.SAMPLE_RANGE[0], cp.SAMPLE_RANGE[1] + 1)]


def scan_cleanup(lists):
    """A P1 whose channel is not in its zone goes back to Selected Channel. Returns the
    lines for the status bar. Changes `lists`."""
    said = []
    for z in lists["zones"]:
        value = z.get("p1")
        if value in (None, cp.SCAN_NONE, cp.SCAN_SELECTED) or value in z["channels"]:
            continue
        z["p1"] = cp.SCAN_SELECTED
        said.append("Channel %s is not in zone %d now. P1 of zone %d is now Selected Channel."
                    % (value, z["number"], z["number"]))
    return said


def contact_rows(contacts):
    return [(c["number"], c["name"], cp.CALL_TYPE.get(c["call_type"], c["call_type"]), c["call_id"])
            for c in contacts]


def group_rows(groups):
    return [(g["number"], g["name"], len(g["contacts"]), ranges(g["contacts"])) for g in groups]


def choice_text(entry):
    """'3  Channel575' for a list where the operator selects an entry."""
    return "%d  %s" % (entry["number"], entry["name"])


def choice_number(text):
    return 0 if text == NONE else int(text.split()[0])


def summary(template, changed=False, name=None):
    """'Template revision 2, saved 12 December 2026, 11:30:17'; with a name: 'Fire Department, revision 2, saved ...'"""
    try:
        t = datetime.strptime(template.get("saved") or "", "%Y-%m-%d %H:%M:%S")
        saved = "%d %s, %s" % (t.day, t.strftime("%B %Y"), t.strftime("%H:%M:%S"))
    except ValueError:
        saved = "not saved"
    title = ("Codeplug revision %s" if not name or name == "Template" else name + ", revision %s") % template.get("revision", 0)
    text = "%s, saved %s" % (title, saved)
    return text + ". There are changes that are not saved." if changed else text


# -- text of a form to a value ---------------------------------------------------

def is_number(text):
    """A whole number in the digits 0 to 9 (str.isdigit alone also accepts digits that int() refuses)."""
    return text.isascii() and text.isdigit()


def frequency(text, label):
    try:
        value = float(text.replace(",", ".").replace("MHz", "").strip())
    except ValueError:
        raise FormError("The %s must be a number in MHz, for example 462.5625." % label)
    return round(value, 5)


def tone_value(text):
    """A line of the RX Tone or TX Tone list to the value that a channel holds."""
    return None if text == NONE else text.removeprefix("CTCSS ")


def encryption_value(text):
    return {OFF: "clear", cp.DAMAGED_TEXT: cp.DAMAGED}.get(text) or text.replace("Key ", "key ")


def rate_text(rate):
    return cp.SPDR_RATES[cp.spdr_rate(rate)]


def rate_value(text):
    return next(n for n, t in cp.SPDR_RATES.items() if t == text)


def channel_values(entry):
    """The values that the channel form starts with, as the text that it shows."""
    c = as_channel(entry)
    digital = c.mode in cp.DIGITAL
    return {
        "number": c.number, "name": c.name, "type": cp.CHANNEL_TYPE[c.mode],
        "rx": "%.5f" % c.rx_mhz, "tx": "%.5f" % c.tx_mhz, "rx_only": c.rx_only, "talkaround": c.talkaround,
        "colour_code": c.colour_code if digital and c.colour_code is not None else 1,
        "slot": str(c.timeslot if digital and c.timeslot else 1),
        "contact": c.contact if digital and c.contact else 0,
        "group_list": c.group_list if digital and c.group_list else 0,
        # An FM channel shows Off, but a damaged key byte below it is damaged again on DMR or SPDR.
        "encryption": cp.privacy_text(c) if digital else cp.DAMAGED_TEXT if tp.record_damaged(entry) else OFF,
        "rx_tone": cp.squelch_text(None if digital else c.rx_tone),
        "tx_tone": cp.squelch_text(None if digital else c.tx_tone),
        "bandwidth": "25" if c.wide else "12.5",
        "power": power_shown(c.power_level), "tot": c.tot, "squelch": c.squelch,
        "zone_skip": c.zone_skip, "admit": c.admit, "spdr_rate": rate_text(c.spdr_rate),
    }


def channel_from(entry, values):
    """The channel `entry` with the values of the form. Raises FormError."""
    new = copy.deepcopy(entry)
    new["number"] = int(values["number"])
    power = int(values["power"])
    if power_shown(power) == power_shown(entry["power_level"]):
        power = entry["power_level"]            # the operator did not change the power: nothing to write
    new.update(power_level=power, tot=int(values["tot"]), zone_skip=bool(values["zone_skip"]),
               admit=cp.admit(int(values.get("admit", new.get("admit", 0))), MODE_OF[values["type"]] != "FM"))
    new["name"] = values["name"].strip()
    new["mode"] = MODE_OF[values["type"]]
    new["spdr_rate"] = rate_value(values["spdr_rate"]) if new["mode"] == "SPDR" else None
    new["rx_mhz"] = frequency(values["rx"], "RX Frequency")
    new["tx_mhz"] = frequency(values["tx"], "TX Frequency")
    new["rx_only"] = bool(values["rx_only"])
    new["talkaround"] = bool(values["talkaround"])
    if new["mode"] in cp.DIGITAL:
        new.update(colour_code=int(values["colour_code"]), timeslot=int(values["slot"]),
                   contact=int(values["contact"]), group_list=int(values["group_list"]),
                   rx_tone=None, tx_tone=None)
        new["encryption"] = encryption_value(values["encryption"])
        if new["mode"] == "SPDR":
            if new["encryption"] == "clear":
                raise FormError(tp.SPDR_NO_KEY)
            new.update(own_id=False, tot=spdr_tot(new["tot"]))
    else:
        new.update(rx_tone=tone_value(values["rx_tone"]),
                   tx_tone=tone_value(values["tx_tone"]),
                   wide=values["bandwidth"] == "25", squelch=int(values["squelch"]),
                   colour_code=None, timeslot=None, contact=None, group_list=None, encryption=None)
    return new


# -- a change in one cell of the Channels table -------------------------------------

YES_NO = ["Yes", "No"]
# The column, and the value of the channel form that it changes.
CELL_FIELDS = {"Channel Name": "name", "Channel Type": "type", "RX Frequency (MHz)": "rx",
               "TX Frequency (MHz)": "tx", "Color Code": "colour_code", "Time Slot": "slot",
               "Contact": "contact", "Encryption": "encryption", "SPDR Rate": "spdr_rate",
               "RX Tone": "rx_tone", "TX Tone": "tx_tone", "Bandwidth (kHz)": "bandwidth",
               "RX Only": "rx_only", "Talkaround": "talkaround", "Admit Criteria": "admit",
               "Channel Power": "power", "Squelch": "squelch", "Time-Out Timer": "tot",
               "Zone Scan Skip": "zone_skip"}
TYPED = ("name", "rx", "tx")
DIGITAL_ONLY = ("colour_code", "slot", "contact", "encryption")
ANALOG_ONLY = ("rx_tone", "tx_tone", "bandwidth", "squelch")
BOOLEANS = ("rx_only", "talkaround", "zone_skip")


def _picks(field, entry):
    """(value, text) of a field whose value is not the text itself."""
    mode = entry["mode"]
    return {"power": power_choices(), "tot": tot_choices(mode == "SPDR"), "squelch": squelch_choices(),
            "admit": admit_choices(mode in cp.DIGITAL), "colour_code": [(n, str(n)) for n in range(16)]}.get(field)


def cell_choices(lists, entry, column):
    """What a cell of the Channels table offers: a list of texts, TYPED for a cell
    where the operator types, or None for a cell that has no edit (the number, or a
    field that the Channel Type does not have: the edit window opens)."""
    field = CELL_FIELDS.get(column)
    mode = entry["mode"]
    if (field is None or (field in DIGITAL_ONLY and mode not in cp.DIGITAL)
            or (field in ANALOG_ONLY and mode in cp.DIGITAL) or (field == "spdr_rate" and mode != "SPDR")
            or (field == "slot" and cp.both_slots(as_channel(entry)))):
        return None
    if field in TYPED:
        return TYPED
    picks = _picks(field, entry)
    if picks:
        return [text for _, text in picks]
    return {"type": CHANNEL_TYPES, "slot": ["1", "2"], "bandwidth": BANDWIDTHS, "spdr_rate": SPDR_RATES,
            "rx_tone": TONES, "tx_tone": TONES,
            "encryption": ENCRYPTION_SPDR if mode == "SPDR" else ENCRYPTION,
            "contact": [NONE] + [choice_text(c) for c in lists["contacts"]]}.get(field, YES_NO)


def cell_text(lists, entry, column):
    """The text that the editor of a cell starts with."""
    field = CELL_FIELDS[column]
    values = channel_values(entry)
    picks = _picks(field, entry)
    if picks:
        return dict(picks).get(values[field], "")
    if field in BOOLEANS:
        return YES_NO[0] if values[field] else YES_NO[1]
    if field == "contact":
        return next((choice_text(c) for c in lists["contacts"] if c["number"] == values["contact"]), NONE)
    return str(values[field])


def channel_cell(entry, column, text):
    """The channel `entry` with the text of one cell, through the same rules as the
    channel form. A new Channel Type works as it does in the form: an SPDR channel
    gets Key 1 if Encryption was Off. Raises FormError."""
    field = CELL_FIELDS[column]
    values = channel_values(entry)
    picks = _picks(field, entry)
    if picks:
        values[field] = next(value for value, t in picks if t == text)
    elif field in BOOLEANS:
        values[field] = text == YES_NO[0]
    elif field == "contact":
        values[field] = choice_number(text)
    else:
        values[field] = text
    if field == "type" and text == "SPDR" and values["encryption"] == OFF:     # a damaged key stays damaged
        values["encryption"] = ENCRYPTION_SPDR[0]
    return channel_from(entry, values)


# -- changes to the lists ----------------------------------------------------------

def next_number(entries, highest):
    used = {e["number"] for e in entries}
    for n in range(1, highest + 1):
        if n not in used:
            return n
    raise FormError("The list is full.")


def new_entry(lists, kind, like=None):
    """A new entry with the next free number. A channel is a copy of `like`
    (or of the first channel, or of the plain Analog channel of the default codeplug)."""
    number = next_number(lists[kind], HIGHEST[kind])
    if kind == "channels":
        source = like or (lists["channels"][0] if lists["channels"] else None)
        if source is None:                  # an empty codeplug: top power, no tones
            source = tp.plain_channel()
        entry = copy.deepcopy(source)
        entry.update(number=number, name=("Channel %d" % number))
        return entry
    if kind == "zones":
        p1, sample = cp.SCAN_DEFAULT
        return {"number": number, "name": "Zone %d" % number, "channels": [], "p1": p1, "sample": sample}
    if kind == "contacts":
        return {"number": number, "name": "Contact %d" % number, "call_id": 1, "call_type": "group"}
    return {"number": number, "name": "List %d" % number, "contacts": []}


# -- channels from a list file (core/channel_import.py) ---------------------------

IMPORT_COLUMNS = ["Channel Name", "Channel Type", "RX Frequency (MHz)", "TX Frequency (MHz)",
                  "RX Tone", "TX Tone", "Color Code", "Note"]


def import_notes(lists, rows):
    """Examines the rows against the codeplug: a row that cannot become a
    channel gets a note (the radio's bands, a channel that is there already)."""
    there = {(c["mode"], tp.hz(c["rx_mhz"]), tp.hz(c["tx_mhz"])) for c in lists["channels"]
             if c.get("rx_mhz") is not None and c.get("tx_mhz") is not None}
    for row in rows:
        if row["note"]:
            continue
        if not all(any(low <= f <= high for low, high in tp.BANDS) for f in (row["rx_mhz"], row["tx_mhz"])):
            row["note"] = "The radio cannot tune this frequency."
            continue
        key = (row["mode"], tp.hz(row["rx_mhz"]), tp.hz(row["tx_mhz"]))
        row["note"] = "The channel is in the codeplug already." if key in there else None
        there.add(key)
    return rows


def import_row(row):
    """A row as the text for IMPORT_COLUMNS."""
    digital, known = row["mode"] == "DMR", row["mode"] is not None
    mhz = lambda f: "%.5f" % f if f is not None else "?"
    return (row["name"], cp.CHANNEL_TYPE.get(row["mode"], "-"), mhz(row["rx_mhz"]), mhz(row["tx_mhz"]),
            "-" if digital or not known else cp.squelch_text(row["rx_tone"]),
            "-" if digital or not known else cp.squelch_text(row["tx_tone"]),
            row["colour_code"] if digital else "-", row["note"] or row.get("remark") or "")


def add_channels(lists, rows, like=None, zone_name=""):
    """The lists with a new channel for each row, and the channel numbers.
    Each channel is a copy of `like` (or of the first channel) with the values
    of its row. With a zone name, the channels also go into new zones of that
    name. Raises FormError."""
    lists = copy.deepcopy(lists)
    free = HIGHEST["channels"] - len(lists["channels"])
    if len(rows) > free:
        raise FormError("The codeplug has space for %s more. The selection has %d."
                        % (cp.count(free, "channel"), len(rows)))
    added = []
    for row in rows:
        entry = new_entry(lists, "channels", like)
        entry.update(name=row["name"].strip(), mode=row["mode"], rx_mhz=row["rx_mhz"], tx_mhz=row["tx_mhz"],
                     rx_only=bool(row["rx_only"]), talkaround=False, power_level=cp.POWER_TOP, squelch=0, zone_skip=False,
                     admit=ADMIT_NEW[row["mode"]], spdr_rate=None)
        if row["mode"] == "DMR":
            entry.update(colour_code=row["colour_code"], timeslot=1, contact=0, group_list=0,
                         rx_tone=None, tx_tone=None)
            entry["encryption"] = "clear"
        else:
            entry.update(rx_tone=row["rx_tone"], tx_tone=row["tx_tone"], wide=bool(row["wide"]),
                         colour_code=None, timeslot=None, contact=None, group_list=None, encryption=None)
        put(lists, "channels", entry)
        added.append(entry["number"])
    zone_name = zone_name.strip()
    needed = -(-len(added) // tp.ZONE_CHANNELS_MAX) if zone_name else 0
    room = tp.ZONES_MAX - len(lists["zones"])
    if needed > room:
        raise FormError("There is only room for %s." % cp.count(room, "more zone"))
    for part in range(0, len(added) if zone_name else 0, tp.ZONE_CHANNELS_MAX):
        zone = new_entry(lists, "zones")
        tail = " %d" % (part // tp.ZONE_CHANNELS_MAX + 1) if part else ""
        zone.update(name=zone_name[:tp.NAME_SIZE - len(tail)].strip() + tail,
                    channels=added[part:part + tp.ZONE_CHANNELS_MAX])
        put(lists, "zones", zone)
    return lists, added


# -- the two-list picker: channels into a zone, contacts into an RX Group List -----

ZONE_FULL = "The zone is full."


def room_text(room, word="channels"):
    return "There is only room for %d %s." % (room, word)


def channel_choice(entry):
    """'3  Channel575   446.00625' for the zone picker."""
    mhz = entry.get("rx_mhz")
    return "%d  %s   %s" % (entry["number"], entry["name"], "%.5f" % mhz if mhz is not None else "")


def channel_matches(entry, text):
    """The search of the zone picker: any part of the Channel Name (upper or
    lower case), or the start of the RX frequency."""
    text = text.strip()
    if not text:
        return True
    mhz = entry.get("rx_mhz")
    return text.casefold() in entry["name"].casefold() or (mhz is not None and ("%.5f" % mhz).startswith(text))


def contact_choice(entry):
    """'5  Local Group   ID 91' for the RX Group List picker."""
    return "%d  %s   ID %s" % (entry["number"], entry["name"], entry.get("call_id", ""))


def contact_matches(entry, text):
    """Any part of the Contact Name (upper or lower case), or the start of the Call ID."""
    text = text.strip()
    return (not text or text.casefold() in entry["name"].casefold()
            or str(entry.get("call_id", "")).startswith(text))


# What each picker shows.
PICKS = {
    "zones": {"source": "channels", "most": tp.ZONE_CHANNELS_MAX, "left": "Available Channels",
              "right": "In This Zone: %d of %d", "search": "Search name or frequency",
              "full": ZONE_FULL, "word": "channels",
              "text": channel_choice, "match": channel_matches},
    "rx_group_lists": {"source": "contacts", "most": tp.GROUP_CONTACTS_MAX, "left": "Available Contacts",
                       "right": "In This List: %d of %d", "search": "Search name or ID",
                       "full": "The list is full.", "word": "contacts",
                       "text": contact_choice, "match": contact_matches},
}


def joined(members, new, pick=None):
    """The members with `new` added at the end: (members, the number of new
    entries that were in the list already). Raises FormError when they do
    not all fit; then nothing is added. `pick` is an entry of PICKS (zones
    if None)."""
    pick = pick or PICKS["zones"]
    fresh = [n for n in dict.fromkeys(new) if n not in members]
    room = pick["most"] - len(members)
    if fresh and room <= 0:
        raise FormError(pick["full"])
    if len(fresh) > room:
        raise FormError(room_text(room, pick["word"]))
    return list(members) + fresh, len(new) - len(fresh)


def moved(members, chosen, by):
    """Move Up (by -1) or Move Down (by 1): the chosen channels move one place
    together; a channel at the end of the list stays there."""
    out = list(members)
    order = range(len(out)) if by < 0 else range(len(out) - 1, -1, -1)
    for i in order:
        j = i + by
        if out[i] in chosen and 0 <= j < len(out) and out[j] not in chosen:
            out[i], out[j] = out[j], out[i]
    return out


def add_to_zone(lists, zone_number, numbers):
    """Add to Zone: the lists with the channels `numbers` at the end of that zone. Raises FormError."""
    lists = copy.deepcopy(lists)
    zone = next(z for z in lists["zones"] if z["number"] == zone_number)
    zone["channels"], _ = joined(zone["channels"], numbers)
    return lists


def new_zone_with(lists, name, numbers):
    """New Zone…: the lists with a new zone that holds the channels, and its number. Raises FormError."""
    lists = copy.deepcopy(lists)
    name = name.strip()
    wrong = tp._name_problem(name)
    if wrong:
        raise FormError("The Zone Name %s." % wrong)
    zone = new_entry(lists, "zones")
    zone.update(name=name, channels=joined([], numbers)[0])
    put(lists, "zones", zone)
    return lists, zone["number"]


def zones_full(lists):
    return len(lists["zones"]) >= tp.ZONES_MAX


ZONES_FULL_TIP = "There are %d zones. This is the most that the radio can have." % tp.ZONES_MAX


def put(lists, kind, entry, was=None):
    """Add `entry`, or put it in the place of the entry with number `was`.
    A changed number is followed in the lists that use the entry."""
    entries = lists[kind]
    others = [e for e in entries if e["number"] != was]
    if any(e["number"] == entry["number"] for e in others):
        raise FormError("Number %d is in the list already." % entry["number"])
    if was is not None and was != entry["number"]:
        _renumber(lists, kind, was, entry["number"])
    lists[kind] = sorted(others + [entry], key=lambda e: e["number"])


def _renumber(lists, kind, old, new):
    if kind == "channels":
        for z in lists["zones"]:
            z["channels"] = [new if n == old else n for n in z["channels"]]
            if z.get("p1") == old:
                z["p1"] = new
    elif kind == "contacts":
        for c in lists["channels"]:
            if c.get("contact") == old:
                c["contact"] = new
        for g in lists["rx_group_lists"]:
            g["contacts"] = [new if n == old else n for n in g["contacts"]]
    elif kind == "rx_group_lists":
        for c in lists["channels"]:
            if c.get("group_list") == old:
                c["group_list"] = new


def uses(lists, kind, number):
    """Where an entry is used, as a sentence for the question before a delete; None if nowhere."""
    if kind == "channels":
        n = sum(1 for z in lists["zones"] if number in z["channels"])
        return "The channel is removed from %s." % cp.count(n, "zone") if n else None
    if kind == "contacts":
        channels = sum(1 for c in lists["channels"] if c.get("contact") == number)
        groups = sum(1 for g in lists["rx_group_lists"] if number in g["contacts"])
        parts = []
        if channels:
            parts.append("%s then %s no contact" % (cp.count(channels, "channel"), "has" if channels == 1 else "have"))
        if groups:
            parts.append("the contact is removed from %s" % cp.count(groups, "RX Group List"))
        return (" and ".join(parts) + ".") if parts else None
    if kind == "rx_group_lists":
        n = sum(1 for c in lists["channels"] if c.get("group_list") == number)
        return ("%s then %s no RX Group List." % (cp.count(n, "channel"), "has" if n == 1 else "have")
                ) if n else None
    return None


def remove(lists, kind, number):
    """Delete an entry and take it out of the lists that use it."""
    lists[kind] = [e for e in lists[kind] if e["number"] != number]
    if kind == "channels":
        for z in lists["zones"]:
            z["channels"] = [n for n in z["channels"] if n != number]
    elif kind == "contacts":
        for c in lists["channels"]:
            if c.get("contact") == number:
                c["contact"] = 0
        for g in lists["rx_group_lists"]:
            g["contacts"] = [n for n in g["contacts"] if n != number]
    elif kind == "rx_group_lists":
        for c in lists["channels"]:
            if c.get("group_list") == number:
                c["group_list"] = 0


# -- the Channels list: Duplicate, sort, Move Up / Move Down, drag, Renumber (CPS 1.3.44) ----

DUPLICATE = "Duplicate"
DUPLICATE_TIP = "Makes a copy of each selected channel, at the next free number."
MOVE_UP, MOVE_DOWN = "Move Up", "Move Down"
RENUMBER = "Renumber in This Order"
MOVE_ONLY_IN_ORDER = "To move channels, show them in channel number order. Click the No. heading."

# The columns that a click on the heading sorts by; ties stay in channel number order.
_TYPE_ORDER = {badge: n for n, badge in enumerate(BADGE_ORDER)}
SORT_KEYS = {
    "No.": lambda c: 0,
    "Channel Name": lambda c: c["name"].casefold(),
    "Channel Type": lambda c: _TYPE_ORDER.get(mode_badge(c), 9),
    "RX Frequency (MHz)": lambda c: c.get("rx_mhz") or 0,
    "TX Frequency (MHz)": lambda c: c.get("tx_mhz") or 0,
}


def sorted_channels(channels, column=None, descending=False):
    """The channels as the list shows them: by `column` (a name of SORT_KEYS), or in
    channel number order. Only the view: no channel gets another number."""
    if column is None or column == "No.":
        return sorted(channels, key=lambda c: c["number"], reverse=bool(column and descending))
    key = SORT_KEYS[column]
    return sorted(channels, key=lambda c: (key(c), c["number"]), reverse=descending)


def duplicate_name(name, used):
    """The name of a copy: a name that ends in a number
    gets the next number that no channel has ("Rptr 1" -> "Rptr 2", "Ch 07" -> "Ch 08");
    another name gets " 2" (then " 3" ...). A name that gets too long loses characters
    before the number, never the number."""
    digits = len(name) - len(name.rstrip("0123456789"))
    if digits:
        base, n, width = name[:-digits], int(name[-digits:]) + 1, digits
    else:
        base, n, width = name + " ", 2, 1
    while True:
        tail = str(n).zfill(width)
        new = base[:tp.NAME_SIZE - len(tail)] + tail
        if new not in used:
            return new
        n += 1


def duplicate_channels(lists, numbers):
    """Duplicate: a copy of each channel `numbers` at the next free number, in that order.
    The copies are in no zone. Returns (lists, the numbers of the copies). Raises FormError
    before anything is added when the codeplug has no room for all."""
    lists = copy.deepcopy(lists)
    free = HIGHEST["channels"] - len(lists["channels"])
    if len(numbers) > free:
        raise FormError("The codeplug has space for %s more. The selection has %d."
                        % (cp.count(free, "channel"), len(numbers)))
    by_number = {c["number"]: c for c in lists["channels"]}
    used = {c["name"] for c in lists["channels"]}
    added = []
    for n in numbers:
        entry = copy.deepcopy(by_number[n])
        entry["number"] = next_number(lists["channels"], HIGHEST["channels"])
        entry["name"] = duplicate_name(by_number[n]["name"], used)
        used.add(entry["name"])
        put(lists, "channels", entry)
        added.append(entry["number"])
    return lists, added


def renumber_channels(lists, order):
    """The channels in `order` (all channel numbers, in the new order) get the numbers in
    use, from the lowest: the number is the place in the list. Gaps stay where they are.
    Every zone and every P1 follows in the same step, so each zone keeps the same
    channels in the same order. Returns (lists, {old number: new number})."""
    lists = copy.deepcopy(lists)
    numbers = sorted(c["number"] for c in lists["channels"])
    if sorted(order) != numbers:
        raise ValueError("the order must hold each channel one time")
    new_of = dict(zip(order, numbers))
    for c in lists["channels"]:
        c["number"] = new_of[c["number"]]
    lists["channels"].sort(key=lambda c: c["number"])
    for z in lists["zones"]:
        z["channels"] = [new_of.get(n, n) for n in z["channels"]]
        if z.get("p1") in new_of:              # SCAN_SELECTED (0) and SCAN_NONE (0xFFFF) are no channel
            z["p1"] = new_of[z["p1"]]
    return lists, new_of


def dropped(order, chosen, before):
    """A drag: the `chosen` channels, in their order, go in front of channel `before`
    (None: at the end). Returns the new order."""
    moving = [n for n in order if n in chosen]
    if before in chosen:
        return list(order)
    rest = [n for n in order if n not in chosen]
    at = rest.index(before) if before is not None else len(rest)
    return rest[:at] + moving + rest[at:]
