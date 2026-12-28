# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The four lists of a Template (Channels, Zones, Contacts, RX Group Lists)
for radios on Sentinel6 firmware: out of a codeplug, and into one.

    from_image(image)        the four lists of a codeplug, as plain data
    apply(lists, image)      the codeplug with its four lists replaced
    problems(lists)          what is wrong with the lists, as sentences

A Write changes these four lists and nothing else: apply() starts from the
codeplug of the radio and leaves every other byte as it is (Radio ID, Radio
Alias, settings, key data, calibration).

Each entry carries its record as it was read ("record", hex). Not every byte
of a record is understood, so a record is never built from nothing: a field
is written into a copy of the record, and only if its value changed. An entry
that was not changed therefore gives back the bytes that were read. A new
entry starts as a copy of an existing one, or of the plain records below.

Record layouts are facts from the firmware's codeplug.h (layout only; no code
is taken from it).
"""

import struct

from ..core import model
from . import tyt_og_codeplug as cp

NAME_SIZE = 16
# The radio's Basic menu shows a contact name of 15 characters at most.
CONTACT_NAME_SIZE = 15
# MHz, what the radio can tune: the firmware's hardware band table (RADIO_HARDWARE_FREQUENCY_BANDS,
# functions/trx.c). Outside it the radio cannot tune. The RF parts are made
# for 136-174 and 400-480; outside those, power and sensitivity drop. No licence rule is checked here.
BANDS = ((127.0, 178.0), (190.0, 282.0), (380.0, 564.0))
CANNOT_TUNE = "The radio cannot tune the %s. Use " + ", ".join("%g to %g MHz" % b for b in BANDS[:-1]) \
              + " or %g to %g MHz." % BANDS[-1]
GROUP_CONTACTS_MAX = 32
ZONE_RECORD_CHANNELS = 80      # the radio's zone record has room for 80 channels
# The CPS limits: 32 channels in a zone and 16 zones, so that a codeplug
# fits more radios later. The record format stays; a codeplug over a limit is read and shown,
# and problems() says what to change before a Write or a Save.
ZONE_CHANNELS_MAX = 32
ZONES_MAX = 16
CHANNELS_MAX = cp.CHANNEL_BANKS * cp.CHANNELS_PER_BANK
KINDS = ("channels", "zones", "contacts", "rx_group_lists")
POWER_LEVEL_MAX = cp.POWER_TOP   # Channel Power: byte 25 is 1..9 (see cp.POWER_LEVELS); a new channel has the top level
SQUELCH_MAX = 21                # 0 = the radio's squelch, 1..21 = 0 to 100 % in steps of 5
TOT_STEP = 15                   # seconds

SPDR_NO_KEY = "An SPDR channel must have a key. Select Key 1 to Key 12."
# A channel whose key byte means nothing.
KEY_DAMAGED = "The Encryption setting is damaged. Select Off or Key 1 to Key 12."
KEY_DAMAGED_SPDR = "The Encryption setting is damaged. Select Key 1 to Key 12."
SPDR_RATE_WRONG = "The SPDR Rate setting is not correct."
SPDR_TOT_WRONG = "The Time-Out Timer of an SPDR channel must be from 15 s to 1425 s."

# Plain records for the first entry of a kind, when there is none to copy.
NEW_CONTACT = b"\xff" * 16 + bytes.fromhex("00000001") + bytes([0, 0, 0, 0xFF])
NEW_ZONE = b"\xff" * 16 + bytes(160)
NEW_GROUP = b"\xff" * 16 + bytes(64)
# A channel record for a codeplug that was not read from a radio. Each byte has
# the value that means "off" or "none" to the firmware: no name, no frequency,
# Analog, the top Channel Power, Time-Out Timer off, no location, no RX or TX
# Tone, no encryption, no contact, no RX Group List, the radio's own squelch.
# The other fields are set from the channel (channel_record).
NEW_CHANNEL = (b"\xff" * 16 + bytes(8) + bytes([0, cp.POWER_TOP]) + bytes(6) + b"\xff\xff\xff\xff"
               + bytes(5) + b"\xff" + bytes(14))


# -- small encoders ------------------------------------------------------------

def name16(name):
    return name.encode("ascii").ljust(NAME_SIZE, b"\xff")


def digits_to_le(number, size):
    """The reverse of cp.digits_le: decimal digits, two per byte, lowest byte first."""
    return int("%0*d" % (size * 2, number), 16).to_bytes(size, "little")


def digits_to_be(number, size):
    return bytes.fromhex("%0*d" % (size * 2, number))


def tone_value(text):
    """The reverse of cp.tone: None, '88.5 Hz' or 'DCS 065N' / 'DCS 065I'."""
    if text is None:
        return 0xFFFF
    if text.startswith("DCS "):
        return (0xC000 if text.endswith("I") else 0x8000) | int(text[4:7], 16)
    return int("%04d" % round(float(text.split()[0]) * 10), 16)


def hz(mhz):
    """A frequency as the whole number the record holds (10 Hz steps)."""
    return round(mhz * 100000)


# -- records: a field goes into a copy of the record only if it changed ---------

def channel_record(ch, record):
    """The 56-byte record for channel `ch` (a dict), from the record it had."""
    r = bytearray(record)
    was = cp.channel(0, bytes(r))
    if ch["name"] != was.name:
        r[0:16] = name16(ch["name"])
    if was.rx_mhz is None or hz(ch["rx_mhz"]) != hz(was.rx_mhz):
        r[16:20] = digits_to_le(hz(ch["rx_mhz"]), 4)
    if was.tx_mhz is None or hz(ch["tx_mhz"]) != hz(was.tx_mhz):
        r[20:24] = digits_to_le(hz(ch["tx_mhz"]), 4)
    if ch["mode"] != was.mode:
        r[24] = cp.BYTE_OF_MODE[ch["mode"]]
    if ch["mode"] == "SPDR":                    # an SPDR channel has no Radio ID of its own: on every
        r[38] &= 0x7F                           # write, so a mark left from a Digital channel goes
    if ch["mode"] == "DMR" and r[38] & 0x80:
        # There is no per-channel Radio ID (from firmware 1.3.52 the CPS leaves byte 38 bit 0x80 clear).
        # On every Write the mark goes, and the key moves from byte 42 to byte 41: same key. A damaged
        # byte stays damaged: it does not become Off.
        r[38] &= 0x7F
        r[41] = cp.own_id_key(r[cp.OWN_ID_KEY_BYTE])
        r[cp.OWN_ID_KEY_BYTE] = 0
    if ch["power_level"] != was.power_level:
        r[25] = ch["power_level"]
    if ch["wide"] != was.wide:
        r[51] = (r[51] & ~0x02 & 0xFF) | (0x02 if ch["wide"] else 0)
    if ch["rx_only"] != was.rx_only:
        r[51] = (r[51] & ~0x04 & 0xFF) | (0x04 if ch["rx_only"] else 0)
    if "talkaround" in ch and bool(ch["talkaround"]) != was.talkaround:
        r[51] = (r[51] & ~0x08 & 0xFF) | (0x08 if ch["talkaround"] else 0)
    if "squelch" in ch and ch["squelch"] != was.squelch:
        r[55] = ch["squelch"]
    for field, mask in (("zone_skip", 0x20),):
        if field in ch and bool(ch[field]) != getattr(was, field):
            r[51] = (r[51] & ~mask & 0xFF) | (mask if ch[field] else 0)
    if "admit" in ch:                           # the whole byte; a byte that reads as Always stays as it is
        wanted = cp.admit(ch["admit"], ch["mode"] != "FM")
        if wanted != cp.admit(r[cp.ADMIT_BYTE], ch["mode"] != "FM"):
            r[cp.ADMIT_BYTE] = wanted
    now = cp.channel(0, bytes(r))               # the mode can have changed what the other fields mean
    if "tot" in ch:                             # SPDR reads 0 and 96 to 255 as 95: a new type writes the byte
        if ch["tot"] != (r[27] if ch["mode"] != was.mode else now.tot):
            r[27] = ch["tot"]
    if ch["mode"] == "SPDR":
        r[cp.SPDR_RATE_BYTE] = cp.spdr_rate(ch.get("spdr_rate"))
    if ch["mode"] == "FM":
        # Firmware 1.3.42: an FM channel ignores a key and transmits in the clear. No key is left
        # in it: a real key number in byte 41 (Key 1 to 12) becomes Encryption Off. The other
        # values (0x00 of a clean record, 0xFF) already read as no key and stay, so a codeplug
        # that was not changed comes back byte for byte. A switch from a channel with its own
        # Radio ID clears the mark (byte 38 bit 0x80) and byte 41, which was part of that ID.
        if ch["mode"] != was.mode and was.own_id:
            r[38] &= 0x7F
            r[41] = 0xFF
        elif 1 <= r[41] <= cp.KEYS:
            r[41] = 0xFF
        if ch.get("rx_tone") != now.rx_tone:
            struct.pack_into("<H", r, 32, tone_value(ch.get("rx_tone")))
        if ch.get("tx_tone") != now.tx_tone:
            struct.pack_into("<H", r, 34, tone_value(ch.get("tx_tone")))
    else:
        if ch.get("colour_code") != now.colour_code:
            r[44] = (r[44] & 0xF0) | (ch["colour_code"] & 0x0F)
        if ch.get("timeslot") != now.timeslot:
            r[49] = (r[49] & ~0x40 & 0xFF) | (0x40 if ch["timeslot"] == 2 else 0)
        if (ch.get("contact") or 0) != now.contact:
            struct.pack_into("<H", r, 46, ch.get("contact") or 0)
        if (ch.get("group_list") or 0) != now.group_list:
            r[43] = ch.get("group_list") or 0
        e = ch.get("encryption") or "clear"
        if e != now.encryption:
            r[41] = {"clear": cp.KEY_OFF, cp.DAMAGED: cp.KEY_DAMAGED}.get(e) or int(e.split()[1])
    return bytes(r)


def mark_damaged(channels):
    """The channels of a saved codeplug. CPS 1.5.0 saved a damaged key byte as Off: the record in the file
    still has the byte, so the channel gets its mark back."""
    for c in channels:
        if c.get("mode") in cp.DIGITAL and c.get("encryption") in ("clear", None) and record_damaged(c):
            c["encryption"] = cp.DAMAGED


def settle_damaged(channels):
    """Before a save: a channel for which the operator selected Off or a key gets that in its record
    too, so mark_damaged() does not mark it again."""
    for c in channels:
        if c.get("encryption") != cp.DAMAGED and record_damaged(c):
            c["record"] = channel_record(c, _record(c, cp.CHANNEL_SIZE)).hex()


def record_damaged(entry):
    try:
        record = _record(entry, cp.CHANNEL_SIZE)
    except ValueError:
        return False
    return record is not None and cp.channel(0, record).encryption == cp.DAMAGED


def tone_kept(entry, field):
    """The tone is the one in the channel's own record: a Write puts the same bytes back, also when they
    are not a tone."""
    try:
        record = _record(entry, cp.CHANNEL_SIZE)
    except ValueError:
        return False
    return record is not None and entry.get(field) == getattr(cp.channel(0, record), field)


def zone_record(zone, record=NEW_ZONE):
    r = bytearray(record)
    if zone["name"] != cp.text(r[0:16]):
        r[0:16] = name16(zone["name"])
    members = list(zone["channels"])
    if members != [n for n in struct.unpack_from("<80H", r, 16) if n]:
        struct.pack_into("<80H", r, 16, *(members + [0] * (ZONE_RECORD_CHANNELS - len(members))))
    return bytes(r)


def contact_record(contact, record=NEW_CONTACT):
    r = bytearray(record)
    if contact["name"] != cp.text(r[0:16]):
        r[0:16] = name16(contact["name"])
    if contact["call_id"] != cp.digits_be(r[16:20]):
        r[16:20] = digits_to_be(contact["call_id"], 4)
    if contact["call_type"] != cp.CALL_TYPES.get(r[20]):
        r[20] = {name: number for number, name in cp.CALL_TYPES.items()}[contact["call_type"]]
    return bytes(r)


def group_record(group, record=NEW_GROUP):
    r = bytearray(record)
    if group["name"] != cp.text(r[0:16]):
        r[0:16] = name16(group["name"])
    members = list(group["contacts"])
    if members != group_members(r):
        struct.pack_into("<32H", r, 16, *(members + [0] * (GROUP_CONTACTS_MAX - len(members))))
    return bytes(r)


def group_members(record):
    """The contact numbers of an RX Group List: the list ends at the first zero."""
    out = []
    for n in struct.unpack_from("<32H", record, 16):
        if n == 0:
            break
        out.append(n)
    return out


# -- where the records are -------------------------------------------------------

def bank_base(bank):
    return cp.ADDR_BANK_FIRST if bank == 0 else cp.ADDR_BANK_OTHERS + (bank - 1) * cp.BANK_SIZE


def channel_at(number):
    """Address of the record of channel `number` (from 1)."""
    bank, i = divmod(number - 1, cp.CHANNELS_PER_BANK)
    return bank_base(bank) + 16 + i * cp.CHANNEL_SIZE


# -- out of a codeplug -------------------------------------------------------------

def from_image(image):
    """The four lists of a codeplug. Entries that are not ours (unused factory
    data that the radio counts as programmed) are not taken."""
    channels = []
    for c in cp.channels(image):
        entry = dict(vars(c))
        at = channel_at(c.number)
        entry["record"] = image[at:at + cp.CHANNEL_SIZE].hex()
        channels.append(entry)
    zones = []
    scan = cp.zone_scan(image)
    for z in cp.zones(image):
        at = cp.ADDR_ZONES + (z.number - 1) * cp.ZONE_SIZE
        p1, sample = scan.get(z.number, cp.SCAN_DEFAULT)
        zones.append({"number": z.number, "name": z.name, "channels": list(z.channels),
                      "p1": p1, "sample": sample, "record": image[at:at + cp.ZONE_SIZE].hex()})
    keep_p1_in_zone(zones)
    contacts = []
    for c in cp.contacts(image):
        at = cp.ADDR_CONTACTS + (c.number - 1) * cp.CONTACT_SIZE
        contacts.append({"number": c.number, "name": c.name, "call_id": c.call_id, "call_type": c.call_type,
                         "record": image[at:at + cp.CONTACT_SIZE].hex()})
    groups = []
    for i, n in enumerate(image[cp.ADDR_GROUP_LENGTHS:cp.ADDR_GROUP_LENGTHS + cp.GROUPS_MAX]):
        at = cp.ADDR_GROUPS + i * cp.GROUP_SIZE
        record = image[at:at + cp.GROUP_SIZE]
        if n == 0 or n > GROUP_CONTACTS_MAX + 1 or not cp.readable(record[0:16]) or not cp.text(record[0:16]):
            continue
        groups.append({"number": i + 1, "name": cp.text(record[0:16]), "contacts": group_members(record),
                       "record": record.hex()})
    return {"channels": channels, "zones": zones, "contacts": contacts, "rx_group_lists": groups}


# -- into a codeplug ---------------------------------------------------------------

def _record(entry, size):
    raw = bytes.fromhex(entry["record"]) if entry.get("record") else None
    if raw is not None and len(raw) != size:
        raise ValueError("the record of %r does not have %d bytes" % (entry.get("name"), size))
    return raw


def apply(lists, image):
    """The codeplug `image` with its four lists replaced by `lists`. Every
    other byte stays. Entries of the codeplug that are not in the lists are
    marked unused; unused factory data is marked unused too."""
    found = problems(lists)
    if found:
        raise ValueError(found[0])
    im = bytearray(cp.without_leftovers(image))

    marks = [bytearray(16) for _ in range(cp.CHANNEL_BANKS)]
    for ch in lists["channels"]:
        record = _record(ch, cp.CHANNEL_SIZE)
        if record is None:
            raise ValueError("channel %d has no record to start from" % ch["number"])
        bank, i = divmod(ch["number"] - 1, cp.CHANNELS_PER_BANK)
        marks[bank][i // 8] |= 1 << (i % 8)
        at = channel_at(ch["number"])
        im[at:at + cp.CHANNEL_SIZE] = channel_record(ch, record)
    for bank in range(cp.CHANNEL_BANKS):
        im[bank_base(bank):bank_base(bank) + 16] = marks[bank]

    old = bytes(im[cp.ADDR_ZONE_IN_USE:cp.ADDR_ZONE_IN_USE + 32])
    if lists["zones"] or old != b"\xff" * 32:           # a zone area that was never written stays so
        marks = bytearray(32)
        for z in lists["zones"]:
            i = z["number"] - 1
            marks[i // 8] |= 1 << (i % 8)
            at = cp.ADDR_ZONES + i * cp.ZONE_SIZE
            im[at:at + cp.ZONE_SIZE] = zone_record(z, _record(z, cp.ZONE_SIZE) or NEW_ZONE)
        im[cp.ADDR_ZONE_IN_USE:cp.ADDR_ZONE_IN_USE + 32] = marks

    wanted = {c["number"]: c for c in lists["contacts"]}
    for number in range(1, cp.CONTACTS_MAX + 1):
        at = cp.ADDR_CONTACTS + (number - 1) * cp.CONTACT_SIZE
        if number in wanted:
            c = wanted[number]
            im[at:at + cp.CONTACT_SIZE] = contact_record(c, _record(c, cp.CONTACT_SIZE) or NEW_CONTACT)
        elif im[at] not in (0xFF, 0x00):
            im[at:at + cp.CONTACT_SIZE] = b"\xff" * cp.CONTACT_SIZE

    wanted = {g["number"]: g for g in lists["rx_group_lists"]}
    for number in range(1, cp.GROUPS_MAX + 1):
        at = cp.ADDR_GROUPS + (number - 1) * cp.GROUP_SIZE
        if number in wanted:
            g = wanted[number]
            im[at:at + cp.GROUP_SIZE] = group_record(g, _record(g, cp.GROUP_SIZE) or NEW_GROUP)
            im[cp.ADDR_GROUP_LENGTHS + number - 1] = len(g["contacts"]) + 1
        else:
            im[cp.ADDR_GROUP_LENGTHS + number - 1] = 0
    _put_scan(im, lists["zones"])
    return bytes(im)


# -- zone scan: P1 and the Priority Sample Time of each zone (block type 11) ------
# The block keeps its 416-byte version 1 layout; the P2 field of every entry is 0xFFFF
# (firmware 1.3.23 has P1 only and does not read P2).

SCAN_NO_SPACE = "The zone scan data does not fit in the radio's memory. No data was written to the radio."
SCAN_LIMIT = 0x2F000                    # the block ends before this (0x2F000-0x2F003: the radio's own bytes)


def p1_outside(zone):
    """True: P1 is a channel that is not in the zone. The scan stays in its zone, so P1 is then Selected Channel."""
    p1 = zone.get("p1")
    return p1 not in (None, cp.SCAN_NONE, cp.SCAN_SELECTED) and p1 not in zone.get("channels", ())


def keep_p1_in_zone(zones):
    """For a codeplug that comes from a radio, a backup or a file."""
    for zone in zones:
        if p1_outside(zone):
            zone["p1"] = cp.SCAN_SELECTED


def scan_of(zone):
    """(P1, Priority Sample Time) of a zone, as they are shown and written; a zone without them has the defaults."""
    p1, sample = (zone.get(k, d) for k, d in zip(("p1", "sample"), cp.SCAN_DEFAULT))
    return (cp.SCAN_SELECTED if p1_outside(zone) else p1), sample


def scan_block(zones):
    """The 416 bytes of the zone scan block for these zones. The other entries,
    All Channels included, have the defaults."""
    out = bytearray([cp.SCAN_VERSION, cp.SCAN_ENTRIES]) + bytearray(cp.SCAN_SIZE - 2)
    entries = {z["number"]: scan_of(z) for z in zones}
    for i in range(cp.SCAN_ENTRIES):
        p1, sample = entries.get(i + 1, cp.SCAN_DEFAULT)
        struct.pack_into("<HHBB", out, 2 + 6 * i, p1, cp.SCAN_NONE, sample, 0)
    return bytes(out)


def _put_scan(im, zones):
    """The zone scan block into the custom data area: a block
    that is there gets its data in place; else it is added where the chain ends, with
    0xFF after it. An area with no header gets the header "OpenGD77" FF FF FF FF. With no
    block and all zones at the defaults, nothing is written. Every other byte stays."""
    at_area = cp.ADDR_CUSTOM
    for kind, at, length in cp.custom_blocks(bytes(im)):
        if kind == cp.CUSTOM_SCAN:
            if length != cp.SCAN_SIZE or cp.SCAN_VERSION < im[at] < 0xFF:
                raise ValueError(model.DIFFERENT_LAYOUT)
            im[at:at + length] = scan_block(zones)
            return
    if all(scan_of(z) == cp.SCAN_DEFAULT for z in zones):
        return
    end = cp.chain_end(bytes(im))
    if end is None:                                     # no header: a blank area, or data of another firmware
        im[at_area:at_area + 12] = b"OpenGD77" + b"\xff" * 4
        end = 12
    start = at_area + end
    if start + 8 + cp.SCAN_SIZE + 8 > SCAN_LIMIT:
        raise ValueError(SCAN_NO_SPACE)
    im[start:start + 8] = struct.pack("<LL", cp.CUSTOM_SCAN, cp.SCAN_SIZE)
    im[start + 8:start + 8 + cp.SCAN_SIZE] = scan_block(zones)
    im[start + 8 + cp.SCAN_SIZE:start + 16 + cp.SCAN_SIZE] = b"\xff" * 8     # the chain ends here


# -- the codeplug record: name, revision and save date (block type 12) ------------------

def record_block(name, revision, saved):
    """The 48 bytes of the record. `saved`: the save time "YYYY-MM-DD HH:MM:SS" of the
    codeplug file (the computer's clock, never the radio's), its date as the number YYYYMMDD,
    or None: date 0."""
    raw = name.encode("ascii", "replace")[:cp.RECORD_NAME]
    date = saved if isinstance(saved, int) else int(saved[:10].replace("-", "")) if saved else 0
    return raw + bytes(cp.RECORD_NAME - len(raw)) + struct.pack("<LL", revision, date)


def apply_record(record, image):
    """The codeplug `image` with the record (name, revision, saved) in its custom data area:
    a record block that is there gets the new data; else the block is added where the
    chain ends, like the zone scan block. With no record, or a record block of another
    size, or no space, the image stays as it is: the record is for the display only."""
    if not record:
        return image
    im = bytearray(image)
    data = record_block(*record)
    for kind, at, length in cp.custom_blocks(bytes(im)):
        if kind == cp.CUSTOM_RECORD:
            if length == cp.RECORD_SIZE:
                im[at:at + length] = data
            return bytes(im)
    end = cp.chain_end(bytes(im))
    if end is None:                                     # no header: a blank area
        im[cp.ADDR_CUSTOM:cp.ADDR_CUSTOM + 12] = b"OpenGD77" + b"\xff" * 4
        end = 12
    start = cp.ADDR_CUSTOM + end
    if start + 16 + cp.RECORD_SIZE > SCAN_LIMIT:
        return image
    im[start:start + 8] = struct.pack("<LL", cp.CUSTOM_RECORD, cp.RECORD_SIZE)
    im[start + 8:start + 8 + cp.RECORD_SIZE] = data
    im[start + 8 + cp.RECORD_SIZE:start + 16 + cp.RECORD_SIZE] = b"\xff" * 8   # the chain ends here
    return bytes(im)


def remove_record(image):
    """The codeplug `image` without a record: the block goes out of the chain and the blocks after it
    move up. The radio then shows "No codeplug name"."""
    for kind, at, length in cp.custom_blocks(image):
        if kind == cp.CUSTOM_RECORD:
            im, start, end = bytearray(image), at - 8, cp.ADDR_CUSTOM + cp.chain_end(image)
            if end > SCAN_LIMIT:                        # other data is there: nothing is moved, the record is emptied
                return apply_record(("", 0, None), image)
            rest = bytes(im[at + length:end])
            im[start:end] = rest + b"\xff" * (end - start - len(rest))
            return remove_record(bytes(im))
    return bytes(image)


def encoded(lists):
    """What `lists` puts in a radio: {kind: {number: the bytes of the entry}}.
    2 sets of lists that give the same bytes are the same codeplug, also when
    one was read from a radio and one comes from the Template (each entry
    carries the bytes that it started from, and those can be different)."""
    return {
        "channels": {c["number"]: channel_record(c, _record(c, cp.CHANNEL_SIZE)) for c in lists["channels"]},
        "zones": {z["number"]: (zone_record(z, _record(z, cp.ZONE_SIZE) or NEW_ZONE), scan_of(z))
                  for z in lists["zones"]},
        "contacts": {c["number"]: contact_record(c, _record(c, cp.CONTACT_SIZE) or NEW_CONTACT)
                     for c in lists["contacts"]},
        "rx_group_lists": {g["number"]: (group_record(g, _record(g, cp.GROUP_SIZE) or NEW_GROUP), len(g["contacts"]))
                           for g in lists["rx_group_lists"]},
    }


def same(a, b):
    """True if 2 sets of lists put the same data in a radio."""
    if a == b:
        return True
    try:
        return encoded(a) == encoded(b)
    except (KeyError, TypeError, ValueError, AttributeError, IndexError):
        return False                # lists with a problem: not the same


# -- Radio ID and Radio Alias: the data of one radio ---------------------------------
#
# These are not part of the four lists and not part of a Template. A Write
# keeps what the radio has, unless the operator turns the option on:
# radio = {"radio_id": 1102, "alias": "A", "write": True}.

ALIAS_SIZE = 8
RADIO_ID_MAX = 16776415      # above it: all-call and system addresses (hex FFFCE0 to FFFFFF)


def radio_of(image):
    """The Radio ID and the Radio Alias of a codeplug, with the option off."""
    lst_id = cp.digits_be(image[cp.ADDR_RADIO_ID:cp.ADDR_RADIO_ID + 4])
    return {"radio_id": lst_id, "alias": cp.text(image[cp.ADDR_RADIO_NAME:cp.ADDR_RADIO_NAME + ALIAS_SIZE]),
            "write": False}


def radio_problems(radio):
    """Why the Radio ID or the Radio Alias cannot be written. Empty if the
    option is off or the data is good."""
    out = []
    if not radio or not radio.get("write"):
        return out
    number = radio.get("radio_id")
    if number is None or number == "":
        out.append("Enter a Radio ID.")             # an empty field
    elif not isinstance(number, int) or isinstance(number, bool) or not 1 <= number <= RADIO_ID_MAX:
        out.append("The Radio ID must be a number from 1 to %d." % RADIO_ID_MAX)
    alias = radio.get("alias")
    if not isinstance(alias, str) or len(alias) > ALIAS_SIZE:
        out.append("The Radio Alias must have a maximum of %d characters." % ALIAS_SIZE)
    elif not all(0x20 <= ord(c) <= 0x7E for c in alias) or alias != alias.strip():
        out.append("The Radio Alias must have only letters, digits and signs of the English keyboard, "
                   "with no space at the start or end.")
    return out


def apply_radio(radio, image):
    """`image` with the Radio ID and the Radio Alias of `radio`, if the option is on."""
    if not radio or not radio.get("write"):
        return bytes(image)
    found = radio_problems(radio)
    if found:
        raise ValueError(found[0])
    im = bytearray(image)
    im[cp.ADDR_RADIO_NAME:cp.ADDR_RADIO_NAME + ALIAS_SIZE] = radio["alias"].encode("ascii").ljust(ALIAS_SIZE, b"\xff")
    im[cp.ADDR_RADIO_ID:cp.ADDR_RADIO_ID + 4] = digits_to_be(radio["radio_id"], 4)
    return bytes(im)


# -- checks --------------------------------------------------------------------------

def _name_problem(name, size=NAME_SIZE):
    if not isinstance(name, str) or not 1 <= len(name) <= size:
        return "must have 1 to %d characters" % size
    if not all(0x20 <= ord(c) <= 0x7E for c in name) or name != name.strip():
        return "must have only letters, digits and signs of the English keyboard, with no space at the start or end"
    return None


def _numbers(entries, what, highest, out):
    seen = set()
    for e in entries:
        n = e.get("number")
        if not isinstance(n, int) or not 1 <= n <= highest:
            out.append("%s %r: The number must be from 1 to %d." % (what, n, highest))
        elif n in seen:
            out.append("%s %d is in the list 2 times." % (what, n))
        seen.add(n)
    return seen


def problems(lists):
    """What is wrong with the lists, as sentences for the operator. An empty
    list means that the lists can be written."""
    out = []
    channels, zones = lists.get("channels", []), lists.get("zones", [])
    contacts, groups = lists.get("contacts", []), lists.get("rx_group_lists", [])
    channel_numbers = _numbers(channels, "Channel", CHANNELS_MAX, out)
    zone_numbers = _numbers(zones, "Zone", ZONES_MAX, out)
    contact_numbers = _numbers(contacts, "Contact", cp.CONTACTS_MAX, out)
    group_numbers = _numbers(groups, "RX Group List", cp.GROUPS_MAX, out)
    del zone_numbers

    for kind, what, label, size in ((channels, "Channel", "Channel Name", NAME_SIZE),
                                    (zones, "Zone", "Zone Name", NAME_SIZE),
                                    (contacts, "Contact", "Contact Name", CONTACT_NAME_SIZE),
                                    (groups, "RX Group List", "RX Group List Name", NAME_SIZE)):
        for e in kind:
            wrong = _name_problem(e.get("name"), size)
            if wrong:
                out.append("%s %s: The %s %s." % (what, e.get("number"), label, wrong))

    for c in channels:
        where = "Channel %s" % c.get("number")
        for field, label in (("rx_mhz", "RX Frequency"), ("tx_mhz", "TX Frequency")):
            f = c.get(field)
            if not isinstance(f, (int, float)) or not any(low <= f <= high for low, high in BANDS):
                out.append("%s: %s" % (where, CANNOT_TUNE % label))
        for field, label, lowest, highest in (("power_level", "Channel Power", 1, POWER_LEVEL_MAX),
                                              ("tot", "Time-Out Timer", 0, 255),
                                              ("squelch", "Squelch", 0, SQUELCH_MAX), ("admit", "Admit Criteria", 0, 2)):
            if field in c and (not isinstance(c[field], int) or isinstance(c[field], bool)
                               or not lowest <= c[field] <= highest):
                out.append("%s: The %s setting is not correct." % (where, label))
        if c.get("mode") not in ("FM", "DMR", "SPDR"):
            out.append("%s: The Channel Type must be FM, DMR or SPDR." % where)
        if c.get("mode") == "FM":
            for field, label in (("rx_tone", "RX Tone"), ("tx_tone", "TX Tone")):
                if tone_kept(c, field):
                    continue
                try:
                    if cp.tone(tone_value(c.get(field))) != c.get(field):
                        raise ValueError
                except (ValueError, AttributeError, IndexError):
                    out.append("%s: The %s is not a correct CTCSS frequency or DCS code." % (where, label))
        if c.get("mode") == "SPDR":
            if not (isinstance(c.get("tot"), int) and 1 <= c["tot"] <= cp.SPDR_TOT_MAX):
                out.append("%s: %s" % (where, SPDR_TOT_WRONG))
            if c.get("spdr_rate") is not None and c["spdr_rate"] not in cp.SPDR_RATES:
                out.append("%s: %s" % (where, SPDR_RATE_WRONG))
            if c.get("encryption") in ("clear", None):
                out.append("%s: %s" % (where, SPDR_NO_KEY))
        if c.get("mode") in cp.DIGITAL:
            if c.get("colour_code") not in range(16):
                out.append("%s: The Color Code must be from 0 to 15." % where)
            if c.get("timeslot") not in (1, 2):
                out.append("%s: The Time Slot must be 1 or 2." % where)
            if c.get("contact") and c["contact"] not in contact_numbers:
                out.append("%s: Contact %s is not in the Contacts." % (where, c["contact"]))
            if c.get("group_list") and c["group_list"] not in group_numbers:
                out.append("%s: RX Group List %s is not in the RX Group Lists." % (where, c["group_list"]))
            e = c.get("encryption")
            if e == cp.DAMAGED:
                out.append("%s: %s" % (where, KEY_DAMAGED_SPDR if c["mode"] == "SPDR" else KEY_DAMAGED))
            elif e not in ("clear", None) and not (
                    isinstance(e, str) and e.startswith("key ") and e[4:].isdigit() and 1 <= int(e[4:]) <= cp.KEYS):
                out.append("%s: The Encryption setting is not correct." % where)

    for z in zones:
        members = z.get("channels", [])
        if len(members) > ZONE_CHANNELS_MAX:
            out.append("Zone %s: A zone can have %d channels at most." % (z.get("number"), ZONE_CHANNELS_MAX))
        missing = [n for n in members if n not in channel_numbers]
        if missing:
            out.append("Zone %s: Channel %s is not in the Channels." % (z.get("number"), missing[0]))
        p1, sample = z.get("p1", cp.SCAN_SELECTED), scan_of(z)[1]     # a P1 outside the zone: see scan_of()
        if not (isinstance(p1, int) and not isinstance(p1, bool)
                and (p1 in (cp.SCAN_SELECTED, cp.SCAN_NONE) or 1 <= p1 <= CHANNELS_MAX)):
            out.append("Zone %s: The value of P1 is not permitted." % z.get("number"))
        if not (isinstance(sample, int) and not isinstance(sample, bool)
                and cp.SAMPLE_RANGE[0] <= sample <= cp.SAMPLE_RANGE[1]):
            out.append("Zone %s: The value of the Priority Sample Time is not permitted." % z.get("number"))

    for c in contacts:
        if not isinstance(c.get("call_id"), int) or not 1 <= c["call_id"] <= 16777215:
            out.append("Contact %s: The Call ID must be from 1 to 16777215." % c.get("number"))
        if c.get("call_type") not in cp.CALL_TYPES.values():
            out.append("Contact %s: The Call Type must be Group Call, Private Call or All Call." % c.get("number"))

    for g in groups:
        members = g.get("contacts", [])
        if len(members) > GROUP_CONTACTS_MAX:
            out.append("RX Group List %s: An RX Group List can have %d contacts at most."
                       % (g.get("number"), GROUP_CONTACTS_MAX))
        missing = [n for n in members if n not in contact_numbers]
        if missing:
            out.append("RX Group List %s: Contact %s is not in the Contacts." % (g.get("number"), missing[0]))
    return out


# -- the default codeplug: at the start, and New Codeplug ------------------------

def _channel(number, name, mhz, mode, wide=False, power=cp.POWER_TOP, tx_mhz=None, tone=None, rx_only=False):
    entry = {"number": number, "name": name, "rx_mhz": mhz, "tx_mhz": tx_mhz or mhz, "mode": mode,
             "power_level": power, "wide": wide, "rx_only": rx_only, "talkaround": False,
             "rx_tone": tone, "tx_tone": tone,
             "colour_code": None, "timeslot": None, "contact": None, "group_list": None, "encryption": None,
             "own_id": False, "tot": 0, "squelch": 0, "zone_skip": False, "admit": 0, "spdr_rate": None}
    if mode == "DMR":
        entry.update(colour_code=1, timeslot=1, contact=1, group_list=1, encryption="clear", admit=2)
    entry["record"] = channel_record(entry, NEW_CHANNEL).hex()
    return entry


def plain_channel():
    """The channel that a new channel of an empty codeplug copies: "2M CALL" of the
    default codeplug (Analog, 25 kHz, no tones, the top Channel Power)."""
    return next(c for c in default_lists()["channels"] if c["name"] == "2M CALL")


# Power levels of the default codeplug.
FRS_POWER, FRS_LOW_POWER = 6, 3                     # MED (2 W), LO (500 mW)
GMRS_REPEATER_TONE = "141.3 Hz"


def default_lists():
    """The default codeplug, the only one that comes with the CPS: 4 zones of public simplex,
    repeater and weather channels, so a user has a place to start and can test. No data of any radio is in it: each
    record is made by this program. It carries no Radio ID."""
    channels, zones = [], []

    def zone(name, entries):
        first = len(channels) + 1
        for n, (cname, mhz, mode, extra) in enumerate(entries):
            channels.append(_channel(first + n, cname, mhz, mode, **extra))
        zones.append({"number": len(zones) + 1, "name": name, "channels": list(range(first, len(channels) + 1))})

    wide, narrow = {"wide": True}, {"wide": False}
    gmrs = [("GMRS %d" % (n + 1), round(462.5625 + 0.025 * n, 4), "FM", dict(wide, power=FRS_POWER)) for n in range(7)]
    gmrs += [("GMRS %d" % (n + 8), round(467.5625 + 0.025 * n, 4), "FM", dict(narrow, power=FRS_LOW_POWER))
             for n in range(7)]
    main = [round(462.55 + 0.025 * n, 4) for n in range(8)]
    gmrs += [("GMRS %d" % (n + 15), mhz, "FM", dict(wide, power=FRS_POWER)) for n, mhz in enumerate(main)]
    gmrs += [("GMRS RPT %d" % (n + 15), mhz, "FM", dict(wide, tx_mhz=round(mhz + 5, 4), tone=GMRS_REPEATER_TONE))
             for n, mhz in enumerate(main)]
    zone("GMRS/FRS", gmrs)
    zone("MURS", [("MURS %d" % (n + 1), mhz, "FM", dict(wide if n >= 3 else narrow, power=FRS_POWER))
                  for n, mhz in enumerate((151.82, 151.88, 151.94, 154.57, 154.6))])
    zone("HAM", [("2M CALL", 146.52, "FM", wide), ("2M SPX 146.550", 146.55, "FM", wide),
                 ("70CM CALL", 446.0, "FM", wide), ("70CM SPX 446.025", 446.025, "FM", wide)]
         + [("DMR SPX %.3f" % mhz, mhz, "DMR", {}) for mhz in (441.0, 446.5, 446.075, 145.79)])
    zone("NOAA", [("NOAA WX%d" % (n + 1), mhz, "FM", dict(wide, rx_only=True))
                  for n, mhz in enumerate((162.55, 162.4, 162.475, 162.425, 162.45, 162.5, 162.525))])
    return {
        "channels": channels,
        "zones": zones,
        "contacts": [{"number": 1, "name": "Simplex 99", "call_id": 99, "call_type": "group"}],
        "rx_group_lists": [{"number": 1, "name": "Simplex", "contacts": [1]}],
    }
