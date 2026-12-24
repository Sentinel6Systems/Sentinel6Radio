# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""A codeplug file of the TYT CPS (.rdt, MD-UV380 / MD-UV390) as a Sentinel6 codeplug.

    read(path)      the parts of the file that are used, {address: bytes}
    convert(parts)  a Result: the four lists, the settings, the Radio ID and
                    Alias, and what was left out

Encryption keys are never read: read() reads only the parts in PARTS, and the
keys of the file are in none of them. Of a channel, only the mark "encryption
on" is used, so that the user can be told which channels had it.

The file is a header, the first 256 KB of the TYT codeplug, 16 bytes, and the
other 576 KB. The addresses here are those of the TYT codeplug.

Nothing here writes to a radio or to a file.
"""

import struct
from dataclasses import dataclass, field

from . import tyt_og_codeplug as cp, tyt_og_template as tp
from ..core.channel_import import ImportProblem, name16

FILE_SIZE = 852533
FIRST, FIRST_AT = 0x40000, 0x225            # the first part ends at this address; where it starts in the file
SECOND_AT = 0x235                           # an address in the second part + this = the place in the file
MODEL_AT, MODEL_SIZE = 0x125, 16            # in the file: the model of the radio
MODELS = ("MD-UV380", "MD-UV390")

GENERAL, BUTTONS = 0x2040, 0x2100
GROUPS, GROUP_SIZE, GROUPS_MAX = 0xEC20, 96, 250
ZONES, ZONE_SIZE, ZONES_MAX = 0x149E0, 64, 250
ZONES_MORE, ZONE_MORE_SIZE = 0x31000, 224   # the other channels of each zone
CHANNELS, CHANNEL_SIZE, CHANNELS_MAX = 0x40000, 64, 3000
CONTACTS, CONTACT_SIZE, CONTACTS_MAX = 0x70000, 36, 10000

PARTS = ((GENERAL, 0xB0), (BUTTONS, 0x40),
         (GROUPS, GROUP_SIZE * GROUPS_MAX), (ZONES, ZONE_SIZE * ZONES_MAX),
         (ZONES_MORE, ZONE_MORE_SIZE * ZONES_MAX), (CHANNELS, CHANNEL_SIZE * CHANNELS_MAX),
         (CONTACTS, CONTACT_SIZE * CONTACTS_MAX))
KEYS = (0x59C0, 0x5A70)                     # where the TYT codeplug has its keys: no part is here (a test checks it)

NOT_TYT = "This is not a codeplug file of the TYT CPS for the MD-UV380 or MD-UV390."
OTHER_MODEL = "This file is for the %s. Only files for the MD-UV380 and MD-UV390 can be imported."
EMPTY = "The file has no channels."

# Low, Middle, High: the levels LO, MED and the top level of the radio
POWER = {0: 3, 2: 6}
CALL_TYPES = {1: "group", 2: "private", 3: "all call"}
# The functions of the side buttons that both have
SHORT_PRESS = {0: 0, 13: 3, 14: 2}
LONG_PRESS = {0: 0, 5: 1, 13: 3, 14: 2}


@dataclass
class Result:
    lists: dict
    settings: dict
    radio: dict
    encrypted: list = field(default_factory=list)       # names of the channels that had encryption
    no_tune: list = field(default_factory=list)         # names of the channels that the radio cannot tune
    no_room: dict = field(default_factory=dict)         # {kind: names}: more than a codeplug can have
    renamed: int = 0                                    # names that had to change


def read(path):
    """The parts of a TYT CPS file. Raises ImportProblem."""
    try:
        with open(path, "rb") as f:
            start = f.read(5)
            size = f.seek(0, 2)
            if start != b"DfuSe" or size != FILE_SIZE:
                raise ImportProblem(NOT_TYT)
            f.seek(MODEL_AT)
            model = f.read(MODEL_SIZE).split(b"\x00")[0].split(b"\xff")[0].decode("ascii", "replace").strip()
            if model and model not in MODELS:
                raise ImportProblem(OTHER_MODEL % model if model.isprintable() and model.isascii() else NOT_TYT)
            parts = {}
            for at, length in PARTS:
                f.seek(at + (FIRST_AT if at < FIRST else SECOND_AT))
                parts[at] = f.read(length)
            return parts
    except OSError as e:
        raise ImportProblem("The file cannot be opened: %s" % (e.strerror or e))


# -- small decoders ----------------------------------------------------------------

def _text(raw):
    return raw.decode("utf-16-le", "replace").split("\x00")[0].split("￿")[0]


def _records(part, size):
    """(number from 1, record) of each entry of a list, used or not."""
    return ((at // size + 1, part[at:at + size]) for at in range(0, len(part), size))


def _numbers(raw):
    """The numbers of the entries of a list: it ends at the first zero."""
    out = []
    for n in struct.unpack("<%dH" % (len(raw) // 2), raw):
        if n in (0, 0xFFFF):
            break
        out.append(n)
    return out


def _tone(value):
    """The tone of a channel; one that the radio cannot have is no tone."""
    tone = cp.tone(value)
    try:
        return tone if tone is None or tp.tone_value(tone) == value else None
    except (ValueError, IndexError):
        return None


class _Names:
    """Names as the radio can show them; counts those that are different from the file."""

    def __init__(self):
        self.changed = 0

    def of(self, raw, what, number, size=tp.NAME_SIZE):
        text = _text(raw).strip()
        name = name16(text)[:size].strip() or "%s %d" % (what, number)
        self.changed += name != text
        return name


# -- the conversion ------------------------------------------------------------------

def convert(parts):
    """The parts of a TYT CPS file as a Result. Raises ImportProblem."""
    names, out = _Names(), Result({}, settings(parts), radio(parts))

    records = [(n, r) for n, r in _records(parts[CHANNELS], CHANNEL_SIZE) if _text(r[32:64]).strip()]
    in_groups = [(n, r) for n, r in _records(parts[GROUPS], GROUP_SIZE) if _text(r[:32]).strip()]
    groups = _limit(in_groups, cp.GROUPS_MAX, out, "rx_group_lists", 0, 32)
    group_of = {n: i for i, (n, _) in enumerate(groups, 1)}

    # A file can have 10000 contacts. Those that a channel or a list uses come first.
    used = {struct.unpack_from("<H", r, 6)[0] for _, r in records if r[0] & 3 == 2}
    used.update(c for _, r in groups for c in _numbers(r[32:96]))
    contacts = [(n, r) for n, r in _records(parts[CONTACTS], CONTACT_SIZE)
                if _text(r[4:36]).strip() and r[3] & 3 in CALL_TYPES
                and 1 <= int.from_bytes(r[:3], "little") <= 0xFFFFFF]
    first = [c for c in contacts if c[0] in used] + [c for c in contacts if c[0] not in used]
    contacts = sorted(_limit(first, cp.CONTACTS_MAX, out, "contacts", 4, 36), key=lambda c: c[0])
    contact_of = {n: i for i, (n, _) in enumerate(contacts, 1)}

    channels, channel_of = [], {}
    tuned = []
    for n, r in records:
        rx, tx = _mhz(r[16:20]), _mhz(r[20:24])
        if r[1] & 2 and not _tunes(tx):                 # receive only: the TX frequency is not used
            tx = rx
        if r[0] & 3 not in (1, 2) or not (_tunes(rx) and _tunes(tx)):
            out.no_tune.append(_text(r[32:64]).strip())
        else:
            tuned.append((n, r, rx, tx))
    for n, r, rx, tx in _limit(tuned, tp.CHANNELS_MAX, out, "channels", 32, 64):
        number = channel_of[n] = len(channels) + 1
        entry = _channel(number, names.of(r[32:64], "Channel", number), r, rx, tx, contact_of, group_of)
        if entry["mode"] == "DMR" and r[5] & 4:
            out.encrypted.append(entry["name"])
        channels.append(entry)
    if not channels and not out.no_tune:
        raise ImportProblem(EMPTY)

    out.lists = {
        "channels": channels,
        "zones": _zones(parts, channel_of, names, out),
        "contacts": [{"number": contact_of[n], "name": names.of(r[4:36], "Contact", contact_of[n], tp.CONTACT_NAME_SIZE),
                      "call_id": int.from_bytes(r[:3], "little"), "call_type": CALL_TYPES[r[3] & 3]}
                     for n, r in contacts],
        "rx_group_lists": [{"number": group_of[n], "name": names.of(r[:32], "List", group_of[n]),
                            "contacts": [contact_of[c] for c in _numbers(r[32:96]) if c in contact_of]}
                           for n, r in groups]}
    out.renamed = names.changed
    wrong = tp.problems(out.lists)
    if wrong:
        raise ImportProblem(wrong[0])
    return out


def _limit(entries, most, out, kind, start, end):
    """The entries that a codeplug has room for. The names of the others go into the result."""
    if len(entries) > most:
        out.no_room[kind] = [_text(e[1][start:end]).strip() for e in entries[most:]]
    return entries[:most]


def _mhz(raw):
    digits = cp.digits_le(raw)
    return None if digits is None else digits / 100000


def _tunes(mhz):
    return mhz is not None and any(low <= mhz <= high for low, high in tp.BANDS)


def _channel(number, name, r, rx, tx, contact_of, group_of):
    digital, admit = r[0] & 3 == 2, r[4] >> 6
    entry = {"number": number, "name": name, "rx_mhz": rx, "tx_mhz": tx, "mode": "DMR" if digital else "FM",
             "power_level": POWER.get(r[30] & 3, cp.POWER_TOP), "wide": not digital and r[0] >> 2 & 3 != 0,
             "rx_only": bool(r[1] & 2), "talkaround": False, "rx_tone": None, "tx_tone": None,
             "colour_code": None, "timeslot": None, "contact": None, "group_list": None, "encryption": None,
             "own_id": False, "tot": r[8] & 0x3F, "squelch": 0, "zone_skip": False}
    if digital:
        entry.update(colour_code=r[1] >> 4, timeslot=2 if r[1] & 0x0C == 8 else 1,
                     contact=contact_of.get(struct.unpack_from("<H", r, 6)[0], 0), group_list=group_of.get(r[12], 0),
                     encryption="clear", admit={1: 1, 3: 2}.get(admit, 0))      # Channel Free, Color Code Free
    else:
        rx_tone, tx_tone = struct.unpack_from("<HH", r, 24)
        entry.update(rx_tone=_tone(rx_tone), tx_tone=_tone(tx_tone), admit=1 if admit in (1, 2) else 0)
    entry["record"] = tp.channel_record(entry, tp.NEW_CHANNEL).hex()
    return entry


def _zones(parts, channel_of, names, out):
    """The zones. A TYT zone has a list for the upper and one for the lower line of the display:
    here they are one list. A zone with more channels than fit becomes several zones. The scan
    lists of the file are not used: a Sentinel6 radio scans a zone."""
    zones = []
    for n, r in _records(parts[ZONES], ZONE_SIZE):
        if not _text(r[:32]).strip():
            continue
        more = parts[ZONES_MORE][(n - 1) * ZONE_MORE_SIZE:n * ZONE_MORE_SIZE]
        both = _numbers(r[32:64] + more[:96]) + _numbers(more[96:])
        members = list(dict.fromkeys(channel_of[c] for c in both if c in channel_of))
        name = names.of(r[:32], "Zone", len(zones) + 1)
        for part in range(0, max(len(members), 1), tp.ZONE_CHANNELS_MAX):
            tail = " %d" % (part // tp.ZONE_CHANNELS_MAX + 1) if part else ""
            zones.append({"name": name[:tp.NAME_SIZE - len(tail)].strip() + tail,
                          "channels": members[part:part + tp.ZONE_CHANNELS_MAX]})
    if len(zones) > tp.ZONES_MAX:
        out.no_room["zones"] = [z["name"] for z in zones[tp.ZONES_MAX:]]
    p1, sample = cp.SCAN_DEFAULT
    return [dict(z, number=i, p1=p1, sample=sample) for i, z in enumerate(zones[:tp.ZONES_MAX], 1)]


def settings(parts):
    """The radio settings that both have. A setting that is not here stays as the radio has it."""
    g, b = parts[GENERAL], parts[BUTTONS]
    at = lambda address: g[address - GENERAL]
    out = {"write": False, "leds": bool(at(0x2080) & 0x04)}
    if not at(0x2082) & 0x10:                           # the text at the start, not the picture
        out["welcome_1"], out["welcome_2"] = (name16(_text(g[i:i + 20])) for i in (0, 20))
    if at(0x2095) <= 3:
        out["backlight_timeout"] = at(0x2095) * 5       # 0: always on
    if at(0x20AB) >> 3 <= 24:
        out["time_zone"] = 64 + ((at(0x20AB) >> 3) - 12) * 4
    if at(0x2081) & 0x04:
        out["tx_beep"] = 1 if at(0x2081) >> 6 else 0    # the talk permit tone
    else:                                               # all tones off
        out.update(key_beep=False, tx_beep=0, rx_beep=0, timeout_beep=0)
    for name, place, functions in (("sb1_short", 2, SHORT_PRESS), ("sb1_long", 3, LONG_PRESS),
                                   ("sb2_short", 4, SHORT_PRESS), ("sb2_long", 5, LONG_PRESS)):
        if b[place] in functions:
            out[name] = functions[b[place]]
    return out


def radio(parts):
    """The Radio ID and the Radio Alias, with the option off."""
    g = parts[GENERAL]
    number = struct.unpack_from("<L", g, 0x2084 - GENERAL)[0]
    return {"radio_id": number if 1 <= number <= tp.RADIO_ID_MAX else None,
            "alias": name16(_text(g[0x20B0 - GENERAL:0x20D0 - GENERAL]))[:tp.ALIAS_SIZE].strip(), "write": False}
