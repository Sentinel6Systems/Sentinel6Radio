# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""TYT MD-UV390 Plus on our firmware: what the first 1 MB of the flash holds.

Pure functions on bytes: nothing here talks to a radio, so a saved backup is
listed the same way as a fresh read. Read-only in Phase 2; the encoders that
go the other way come with editing.

Layouts are written from the firmware's data definitions and from what was
proven on the bench. Addresses are addresses in the flash chip.

Key material: the listing gives the key numbers the radio has stored and
which one it transmits with. It never reads or returns key bytes. The radio
keeps the keys themselves wrapped in a table from which a used and an unused
entry cannot be told apart without unwrapping, so that table is not listed.
"""

import struct
from dataclasses import dataclass, field, asdict

from ..core import radio_types

ADDR_RADIO_NAME = 0x00E0
ADDR_RADIO_ID = 0x00E8
ADDR_SETTINGS = 0x604B
ADDR_BOOT_LINES = 0x7540           # two lines of 16 characters

CHANNEL_SIZE = 56
CHANNELS_PER_BANK = 128
BANK_SIZE = 16 + CHANNELS_PER_BANK * CHANNEL_SIZE
ADDR_BANK_FIRST = 0x3780           # 16-byte in-use bitmap, then channels 1 to 128
ADDR_BANK_OTHERS = 0x9B1B0         # the same for channels 129 to 1024, seven banks
CHANNEL_BANKS = 8

ADDR_ZONE_IN_USE = 0x8010          # 32-byte bitmap
ADDR_ZONES = 0x8030
ZONE_SIZE = 16 + 80 * 2
ZONES_MAX = 68

ADDR_CONTACTS = 0xA7620
CONTACT_SIZE = 24
CONTACTS_MAX = 1024

ADDR_GROUP_LENGTHS = 0xAD620       # one byte per receive group list
ADDR_GROUPS = 0xAD6A0
GROUP_SIZE = 80
GROUPS_MAX = 76

ADDR_CUSTOM = 0x20000              # "OpenGD77", then blocks of <type, length, data>
CUSTOM_END = 0x10000
CUSTOM_TYPES = {1: "welcome picture", 2: "welcome tone", 3: "satellite data", 4: "day colors",
                5: "signal log", 6: "night colors", 7: "Keys", 8: "messages",
                9: "message settings", 10: "provisioning", 11: "zone scan", 12: "codeplug record"}
# Zone scan (firmware 1.3.18): block type 11, 416 bytes. Byte 0 the
# version (1), byte 1 the number of entries (69), then 6 bytes per entry: entry n-1 is the zone
# in slot n (gaps included), entry 68 is All Channels. Each entry: P1 (uint16 LE: 0xFFFF
# None, 0x0000 Selected Channel, else a channel number), P2 (not used: 0xFFFF), the Priority Sample Time in
# 250 ms units (0 or 0xFF: 2 s), one byte 0. No block: each zone has the defaults.
CUSTOM_SCAN = 11
SCAN_SIZE = 416
# The codeplug record (firmware 1.3.48/1.3.49, CPS-CONTRACT type 12 row): block type 12, exactly
# 48 bytes. Bytes 0-39 the Codeplug Name (ASCII, 0x00 padded), 40-43 the revision (uint32 LE),
# 44-47 the save date as the number YYYYMMDD (uint32 LE, 0 = none). The radio shows the name and
# the revision on its boot and About screens; the CPS shows all three on Read.
CUSTOM_RECORD = 12
RECORD_SIZE = 48
RECORD_NAME = 40
SCAN_VERSION = 1
SCAN_ENTRIES = 69
SCAN_SELECTED = 0x0000
SCAN_NONE = 0xFFFF
SAMPLE_DEFAULT = 8                      # 2 s
SAMPLE_RANGE = (2, 40)                  # 0.5 s to 10 s
SCAN_DEFAULT = (SCAN_SELECTED, SAMPLE_DEFAULT)        # (P1, Priority Sample Time); P2 is always SCAN_NONE

CALL_TYPES = {0: "group", 1: "private", 2: "all call"}


# Channel Power (firmware 1.3.23): each channel has its own byte 25, 1..9; there is no
# radio-wide TX Power. A byte that is not 1..9 reads as 9, the top level.
POWER_TOP = 9

# The 5 power levels (the firmware byte map): (name, watts, the byte that the CPS writes).
# The bytes are the same on both radio types, so HI stays 5 W wherever a codeplug goes. Only a
# 10 W radio has V-HI: a 5 W radio reads byte 9 as HI.
POWER_LEVELS = {key: list(t.power) for key, t in radio_types.TYPES.items()}


def power_level_of(byte, variant):
    """(name, watts, byte that the CPS writes) of the level that the radio uses for `byte`."""
    return radio_types.power_level(byte, variant)


def power_text(byte, variant="10w"):
    """'LO (500 mW)'. Without the radio type (the command-line listing), all 5 levels."""
    return radio_types.level_text(power_level_of(byte, variant))


@dataclass
class Channel:
    number: int
    name: str
    rx_mhz: float
    tx_mhz: float
    mode: str                   # "FM" (Analog), "DMR" (Digital) or "SPDR"
    power_level: int            # Channel Power, byte 25 (0 or 10..255 read as 9, as the radio does); see POWER_LEVELS
    wide: bool                  # FM: 25 kHz (True) or 12.5 kHz
    rx_only: bool
    talkaround: bool = False    # transmits on the RX frequency; the TX frequency stays (firmware 1.3.27)
    rx_tone: str = None         # FM
    tx_tone: str = None         # FM
    colour_code: int = None     # DMR
    timeslot: int = None        # DMR
    contact: int = None         # DMR: contact number, 0 = none
    group_list: int = None      # DMR: receive group list number, 0 = none
    encryption: str = None      # DMR: "transmit key", "key 3", "clear"
    own_id: bool = False        # DMR: the channel carries its own radio ID
    tot: int = 0                # Time-Out Timer in units of 15 s, 0 = off
    squelch: int = 0            # FM: 0 = the radio's own setting, 1..21 = 0 to 100 % in steps of 5
    zone_skip: bool = False     # left out of a scan of its zone
    admit: int = 0              # Admit Criteria: 0 = Always, 1 = Channel Free, 2 = Color Code Free (DMR only)


@dataclass
class Zone:
    number: int
    name: str
    channels: list


@dataclass
class Contact:
    number: int
    name: str
    call_id: int
    call_type: str


@dataclass
class Listing:
    radio_id: int = None
    radio_name: str = None
    boot_lines: list = field(default_factory=list)
    settings_layout: str = None
    channels: list = field(default_factory=list)
    zones: list = field(default_factory=list)
    contacts: list = field(default_factory=list)
    group_lists: int = 0
    blocks: list = field(default_factory=list)         # [(what, bytes), ...]
    leftovers: dict = field(default_factory=dict)      # entries marked in use that are not ours, by kind
    problems: list = field(default_factory=list)

    def to_dict(self):
        return asdict(self)


# -- small decoders ----------------------------------------------------------

def text(raw):
    """Names are padded with 0xFF (or cut at a zero byte)."""
    return raw.split(b"\x00")[0].split(b"\xff")[0].decode("ascii", "replace").strip()


def readable(raw):
    """True for a name our firmware or this program would have written: plain
    characters, then padding. TYT's font data, which still lies in parts of
    the flash our firmware reads, fails this."""
    body = raw.split(b"\x00")[0].split(b"\xff")[0]
    rest = raw[len(body):]
    return (all(0x20 <= b <= 0x7E for b in body)
            and (rest.count(0xFF) == len(rest) or rest.count(0) == len(rest)))


def digits_le(raw):
    """Decimal digits packed two per byte, lowest byte first. None if not digits."""
    s = "%0*x" % (len(raw) * 2, int.from_bytes(raw, "little"))
    return int(s) if s.isdigit() else None


def digits_be(raw):
    s = raw.hex()
    return int(s) if s.isdigit() else None


def tone(value):
    """A channel's tone field as text, or None for no tone."""
    if value == 0xFFFF:
        return None
    if value & 0xC000:
        return "DCS %03X%s" % (value & 0x0FFF, "I" if value & 0x4000 else "N")
    s = "%04x" % value
    return "%.1f Hz" % (int(s) / 10) if s.isdigit() else "? (0x%04X)" % value


def in_use(bitmap):
    """Numbers (from 0) of the bits set, lowest bit of the first byte first."""
    return [i * 8 + b for i, byte in enumerate(bitmap) for b in range(8) if byte >> b & 1]


# -- records -----------------------------------------------------------------

def channel(number, r):
    rx, tx = digits_le(r[16:20]), digits_le(r[20:24])
    flag4 = r[51]
    ch = Channel(number=number, name=text(r[0:16]),
                 rx_mhz=rx / 100000 if rx is not None else None,
                 tx_mhz=tx / 100000 if tx is not None else None,
                 mode=MODE_OF_BYTE.get(r[24], "DMR"),
                 power_level=r[25] if 1 <= r[25] <= POWER_TOP else POWER_TOP, wide=bool(flag4 & 0x02), rx_only=bool(flag4 & 0x04),
                 talkaround=bool(flag4 & 0x08),
                 tot=r[27], squelch=r[55], zone_skip=bool(flag4 & 0x20),
                 admit=admit(r[37], r[24] != 0))
    if ch.mode == "FM":
        ch.rx_tone, ch.tx_tone = (tone(v) for v in struct.unpack_from("<HH", r, 32))
    else:
        ch.colour_code = r[44] & 0x0F
        ch.timeslot = 2 if r[49] & 0x40 else 1
        ch.contact = struct.unpack_from("<H", r, 46)[0]
        ch.group_list = r[43]
        ch.own_id = bool(r[38] & 0x80) and ch.mode == "DMR"
        if ch.mode == "SPDR":
            if not 1 <= ch.tot <= SPDR_TOT_MAX:
                ch.tot = SPDR_TOT_MAX
        if ch.own_id:           # the byte at 41 belongs to that ID: the key of the channel is in another byte
            e = r[OWN_ID_KEY_BYTE]
            ch.encryption = "key %d" % (e - OWN_ID_KEY) if OWN_ID_KEY < e <= OWN_ID_KEY + KEYS else "clear"
        else:
            e = r[41]
            ch.encryption = "key %d" % e if 1 <= e <= KEYS else "clear"
    return ch


# Each encrypted channel names its own key: Key 1 to Key 12 (byte 41: 1 to 12, 0xFF Encryption
# Off). A channel with its own Radio ID has its key in byte 42: 0xA1 to 0xAC are Key 1 to Key 12,
# 0xAF is Encryption Off. Any other value reads as Encryption Off. There is no radio-wide TX Key.
KEYS = 12
OWN_ID_KEY_BYTE, OWN_ID_KEY, OWN_ID_CLEAR = 42, 0xA0, 0xAF

# Channel Type, byte 24: 0 Analog, 1 Digital, 2 SPDR (firmware 1.3.33). Any other value reads as Digital.
MODE_OF_BYTE = {0: "FM", 1: "DMR", 2: "SPDR"}
BYTE_OF_MODE = {mode: byte for byte, mode in MODE_OF_BYTE.items()}
DIGITAL = ("DMR", "SPDR")       # both have the Color Code, Time Slot, Contact and RX Group List

# An SPDR channel: a key is required (byte 41, Key 1 to Key 12), it has no Radio ID of its own
# (byte 38 bit 0x80 is cleared). SPDR is 1200 only: a Write puts 3 in byte
# 42, for a radio with firmware before 1.3.65, and the byte is not read. Its Time-Out Timer is 1 to 95 units (15 s to 1425 s):
# 0 and 96 to 255 read as 95, as the radio reads them.
SPDR_RATE_BYTE = 42
SPDR_RATE_1200 = 3
SPDR_TOT_MAX = 95
SPDR_TOT_DEFAULT = 4             # 60 s: a channel that becomes SPDR with the Time-Out Timer Off (operator)


ADMIT_BYTE = 37                 # firmware 1.2.0 and later; firmware before it does not read the byte


def admit(value, digital):
    """The Admit Criteria as the radio reads the byte: only 1 and 2 are settings, each other
    value (0, 0xFF in a record that was never written) is Always. Analog: 2 acts as Channel Free."""
    if value not in (1, 2):
        return 0
    return value if digital else 1


def is_channel(r):
    rx, tx = digits_le(r[16:20]), digits_le(r[20:24])
    return (readable(r[0:16]) and rx is not None and tx is not None
            and 10000000 <= rx <= 60000000 and 10000000 <= tx <= 60000000)     # 100 to 600 MHz


def channels(image, leftovers=None):
    out = []
    for bank in range(CHANNEL_BANKS):
        base = ADDR_BANK_FIRST if bank == 0 else ADDR_BANK_OTHERS + (bank - 1) * BANK_SIZE
        if image[base:base + 16] == b"\xff" * 16:    # never written: the radio reads it as 128 channels
            if leftovers is not None:
                leftovers["channels"] = leftovers.get("channels", 0) + CHANNELS_PER_BANK
            continue
        for i in in_use(image[base:base + 16]):
            at = base + 16 + i * CHANNEL_SIZE
            if not is_channel(image[at:at + CHANNEL_SIZE]):
                if leftovers is not None:
                    leftovers["channels"] = leftovers.get("channels", 0) + 1
                continue
            out.append(channel(bank * CHANNELS_PER_BANK + i + 1, image[at:at + CHANNEL_SIZE]))
    return out


def zones(image):
    out = []
    if image[ADDR_ZONE_IN_USE:ADDR_ZONE_IN_USE + 32] == b"\xff" * 32:
        return out                                     # never written
    for i in in_use(image[ADDR_ZONE_IN_USE:ADDR_ZONE_IN_USE + 32]):
        if i >= ZONES_MAX:
            break
        at = ADDR_ZONES + i * ZONE_SIZE
        members = [n for n in struct.unpack_from("<80H", image, at + 16) if n]
        out.append(Zone(i + 1, text(image[at:at + 16]), members))
    return out


def contacts(image, leftovers=None):
    out = []
    for i in range(CONTACTS_MAX):
        at = ADDR_CONTACTS + i * CONTACT_SIZE
        r = image[at:at + CONTACT_SIZE]
        if r[0] in (0xFF, 0x00):
            continue
        number = digits_be(r[16:20])
        if number is None or r[20] not in CALL_TYPES or not readable(r[0:16]):
            if leftovers is not None:       # this area held TYT's fonts before our firmware
                leftovers["contacts"] = leftovers.get("contacts", 0) + 1
            continue
        out.append(Contact(i + 1, text(r[0:16]), number, CALL_TYPES[r[20]]))
    return out


def without_leftovers(image):
    """The image with every entry that is marked in use but is not ours marked
    unused: channel marks cleared, contact slots emptied, group list lengths
    set to none. Real entries are untouched. Used through the write gate."""
    im = bytearray(image)
    for bank in range(CHANNEL_BANKS):
        base = ADDR_BANK_FIRST if bank == 0 else ADDR_BANK_OTHERS + (bank - 1) * BANK_SIZE
        if image[base:base + 16] == b"\xff" * 16:
            im[base:base + 16] = bytes(16)             # never written: mark the whole bank unused
            continue
        for i in in_use(image[base:base + 16]):
            at = base + 16 + i * CHANNEL_SIZE
            if not is_channel(image[at:at + CHANNEL_SIZE]):
                im[base + i // 8] &= ~(1 << (i % 8)) & 0xFF
    for i in range(CONTACTS_MAX):
        at = ADDR_CONTACTS + i * CONTACT_SIZE
        r = image[at:at + CONTACT_SIZE]
        if r[0] in (0xFF, 0x00):
            continue
        if digits_be(r[16:20]) is None or r[20] not in CALL_TYPES or not readable(r[0:16]):
            im[at:at + CONTACT_SIZE] = b"\xff" * CONTACT_SIZE
    for i, n in enumerate(image[ADDR_GROUP_LENGTHS:ADDR_GROUP_LENGTHS + GROUPS_MAX]):
        if n == 0:
            continue
        name = image[ADDR_GROUPS + i * GROUP_SIZE:ADDR_GROUPS + i * GROUP_SIZE + 16]
        if not (n <= 33 and readable(name) and text(name)):
            im[ADDR_GROUP_LENGTHS + i] = 0
    return bytes(im)


def custom_blocks(image):
    """[(type number, address of the data, length), ...] of the extra data blocks."""
    out = []
    if image[ADDR_CUSTOM:ADDR_CUSTOM + 8] != b"OpenGD77":
        return out
    at = 12
    while at < CUSTOM_END:
        kind, length = struct.unpack_from("<LL", image, ADDR_CUSTOM + at)
        if length in (0, 0xFFFFFFFF) or kind == 0xFFFFFFFF:
            break
        out.append((kind, ADDR_CUSTOM + at + 8, length))
        at += 8 + length
    return out


def record_of(image):
    """(Codeplug Name, revision, save date YYYYMMDD or 0) from the codeplug record
    block, or None: the radio has none."""
    for kind, at, length in custom_blocks(image):
        if kind == CUSTOM_RECORD and length == RECORD_SIZE:
            data = bytes(image[at:at + RECORD_SIZE])
            name = data[:RECORD_NAME].split(b"\0", 1)[0].decode("ascii", "replace")
            revision, date = struct.unpack_from("<LL", data, RECORD_NAME)
            return name, revision, date
    return None


def chain_end(image):
    """The offset in the custom data area where the chain of blocks ends (where a
    new block goes), or None if the area has no "OpenGD77" header. The walk is the
    firmware's: from offset 12, <type, length>, the next block at +8+length; it
    stops at a length of 0 or 0xFFFFFFFF, or a type of 0xFFFFFFFF."""
    if image[ADDR_CUSTOM:ADDR_CUSTOM + 8] != b"OpenGD77":
        return None
    at = 12
    while at + 8 <= CUSTOM_END:
        kind, length = struct.unpack_from("<LL", image, ADDR_CUSTOM + at)
        if length in (0, 0xFFFFFFFF) or kind == 0xFFFFFFFF:
            break
        at += 8 + length
    return at


def zone_scan(image):
    """{zone number: (P1, Priority Sample Time)} from the zone scan block; the
    zones without an entry, or a radio with no block that the firmware accepts, are
    not in it (they have SCAN_DEFAULT). A Sample Time of 0 or 0xFF reads as 2 s.
    The P2 field of each entry is not used (firmware 1.3.23 has P1 only)."""
    for kind, at, length in custom_blocks(image):
        if kind != CUSTOM_SCAN:
            continue
        data = image[at:at + length]
        if length != SCAN_SIZE or data[0] != SCAN_VERSION:
            return {}
        out = {}
        for i in range(min(data[1], SCAN_ENTRIES - 1)):        # the zones; entry 68 is All Channels
            p1, _, sample = struct.unpack_from("<HHB", data, 2 + 6 * i)
            out[i + 1] = (p1, SAMPLE_DEFAULT if sample in (0, 0xFF) else sample)
        return out
    return {}


def listing(image):
    """Everything the first 1 MB says, as a Listing."""
    if len(image) < 0x100000:
        raise ValueError("The listing needs the first 1 MB of the flash; %d bytes given." % len(image))
    out = Listing()
    out.radio_name = text(image[ADDR_RADIO_NAME:ADDR_RADIO_NAME + 8]) or None
    out.radio_id = digits_be(image[ADDR_RADIO_ID:ADDR_RADIO_ID + 4])
    out.settings_layout = "0x%04X" % struct.unpack_from("<L", image, ADDR_SETTINGS)[0]
    out.boot_lines = [text(image[ADDR_BOOT_LINES + n:ADDR_BOOT_LINES + n + 16]) for n in (0, 16)]

    out.channels = channels(image, out.leftovers)
    out.zones = zones(image)
    out.contacts = contacts(image, out.leftovers)
    for i, n in enumerate(image[ADDR_GROUP_LENGTHS:ADDR_GROUP_LENGTHS + GROUPS_MAX]):
        if n == 0:
            continue
        name = image[ADDR_GROUPS + i * GROUP_SIZE:ADDR_GROUPS + i * GROUP_SIZE + 16]
        if n <= 33 and readable(name) and text(name):
            out.group_lists += 1
        else:
            out.leftovers["RX Group Lists"] = out.leftovers.get("RX Group Lists", 0) + 1

    for kind, at, length in custom_blocks(image):
        out.blocks.append((CUSTOM_TYPES.get(kind, "type %d" % kind), length))

    names = {c.number for c in out.channels}
    for z in out.zones:
        missing = [n for n in z.channels if n not in names]
        if missing:
            out.problems.append("Zone %d “%s” contains channel%s %s that %s not exist."
                                % (z.number, z.name, "" if len(missing) == 1 else "s",
                                   ", ".join(map(str, missing)), "does" if len(missing) == 1 else "do"))
    contact_numbers = {c.number for c in out.contacts}
    for c in out.channels:
        if c.mode in DIGITAL and c.contact and c.contact not in contact_numbers:
            out.problems.append("Channel %d “%s” uses contact %d that does not exist."
                                % (c.number, c.name, c.contact))
    return out


# The words the operator sees. The values inside a Listing
# stay as they are; these give them their names on the screen.
# The Channel Type as shown: the words of the mode badge.
CHANNEL_TYPE = {"FM": "FM", "DMR": "DMR", "SPDR": "SPDR"}
CALL_TYPE = {"group": "Group Call", "private": "Private Call", "all call": "All Call"}


def squelch_text(tone):
    """'CTCSS 88.5 Hz', 'DCS 065N' or 'None' for a channel's tone."""
    if not tone:
        return "None"
    return tone if tone.startswith("DCS ") else "CTCSS " + tone


def privacy_text(c):
    e = c.encryption or "clear"
    return "Off" if e == "clear" else e.replace("key ", "Key ")


def channel_details(c):
    """The fields of a channel that have no column of their own."""
    if c.mode in DIGITAL:
        text = "Color Code %d, Time Slot %d, Contact %s, Encryption %s" % (
            c.colour_code, c.timeslot, c.contact or "None", privacy_text(c))
    else:
        text = "Bandwidth %s kHz, RX Tone %s, TX Tone %s" % (
            "25" if c.wide else "12.5", squelch_text(c.rx_tone), squelch_text(c.tx_tone))
    text += ", Channel Power %s" % power_text(c.power_level)
    if c.rx_only:
        text += ", RX Only"
    if c.talkaround:
        text += ", Talkaround"
    return text


def count(n, word):
    """'1 zone', '3 channels'"""
    return "%d %s%s" % (n, word, "" if n == 1 else "s")


def lines(lst):
    """The listing as plain text lines, for the command line."""
    out = ["Radio ID %s, Radio Alias %s" % (lst.radio_id if lst.radio_id is not None else "not programmed",
                                            lst.radio_name or "-")]
    if any(lst.boot_lines):
        out.append("Welcome Text: %s" % " / ".join(repr(b) for b in lst.boot_lines))
    out.append("")
    out.append(count(len(lst.channels), "channel"))
    for c in lst.channels:
        out.append("  %4d  %-16s %-7s RX %s  TX %s  %s" % (
            c.number, c.name, CHANNEL_TYPE.get(c.mode, c.mode),
            "%.5f" % c.rx_mhz if c.rx_mhz is not None else "?",
            "%.5f" % c.tx_mhz if c.tx_mhz is not None else "?", channel_details(c)))
    out.append("")
    out.append(count(len(lst.zones), "zone"))
    for z in lst.zones:
        out.append("  %4d  %-16s channels %s" % (z.number, z.name, ", ".join(map(str, z.channels)) or "None"))
    out.append("")
    out.append(count(len(lst.contacts), "contact"))
    for c in lst.contacts[:40]:
        out.append("  %4d  %-16s %-12s %d" % (c.number, c.name, CALL_TYPE.get(c.call_type, c.call_type), c.call_id))
    if len(lst.contacts) > 40:
        out.append("  ... and %d more" % (len(lst.contacts) - 40))
    out.append("")
    out.append(count(lst.group_lists, "RX Group List"))
    out.append("Encryption: " + key_text(lst))
    if lst.blocks:
        out.append("Other data: %s" % ", ".join("%s (%d bytes)" % b for b in lst.blocks))
    if lst.leftovers:
        out.append("")
        out.append(leftover_text(lst))
    for p in lst.problems:
        out.append("PROBLEM: " + p)
    return out


def key_text(lst):
    """What the listing of a backup says about keys. The keys are in the
    backup too (Read Keys shows them from a radio), so a backup must be kept
    as safe as the keys."""
    return "A backup contains the keys of the radio. Keep it in a safe place."


def leftover_text(lst):
    """One plain sentence about entries that are marked in use but are not ours."""
    if not lst.leftovers:
        return ""
    return ("Not shown: %s. This is unused factory data. The radio counts it as "
            "programmed data. The next Write removes it."
            % ", ".join("%d %s" % (n, kind) for kind, n in sorted(lst.leftovers.items())))
