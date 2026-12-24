# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""TYT MD-UV390 Plus (5 W and 10 W) on our firmware: identify, read-only.

Layouts written from what was proven on the bench with the test script
(radio ID, name) and from reading the firmware's data definitions (radio
info reply, settings location, the 10 W marker). No firmware code is used.
"""

import hashlib
import json
import struct
from pathlib import Path

from ..core import model, oglink, radio_types

ADDR_RADIO_NAME = 0x00E0          # 8 characters, unused ones 0xFF
ADDR_RADIO_ID = 0x00E8            # 4 bytes, decimal digits packed two per byte, high first
ADDR_SETTINGS = 0x604B            # saved settings; the first 4 bytes are the layout's magic number
INFO_FORMAT = "<LL16s16sLH"       # version, type, revision, build time, flash id, features
INFO_SIZE = struct.calcsize(INFO_FORMAT)
INFO_WITH_TIME = 4                # from this version of the reply: the radio's clock follows, 4 bytes, UTC seconds

# The flash chip's third security register holds factory data. A comment in
# the firmware's start-up code says offset 0x1C is 0xF4 on a 10 W radio. Our
# 10 W radio reads 0xFF there, like the 5 W ones: not a dependable mark.
MARK_OFFSET, MARK_10W = 0x1C, 0xF4
# Offset 0x35 reads 03 on two 5 W radios and 01 on a
# 10 W radio. It may mark the type or only the production run: a hint.
HINT_OFFSET, HINT_SEEN = 0x35, {0x03: "5w", 0x01: "10w"}
WORDS = model.RADIO_TYPE             # "UV390 5W"

FIRST_MB = 0x100000               # codeplug, settings, contacts and the key table all lie in it
FULL_CHIP = 0x1000000             # the whole 16 MB flash chip
LAST_HEARD = (0x810000, 0x81FFFF)  # the Last Heard ring (firmware 1.3.62): never readable over USB, and
                                   # it holds other people's positions

BUILDS_FILE = Path(__file__).resolve().parent.parent / "data" / "firmware_builds.json"


def load_builds(path=BUILDS_FILE, learned=None):
    """The firmware releases that are recognized: the list that comes with
    this software, then the releases learned from update packages."""
    builds = json.loads(Path(path).read_text(encoding="utf-8"))["builds"]
    from ..core import paths
    learned = paths.releases_file() if learned is None else Path(learned)
    try:
        builds += json.loads(learned.read_text(encoding="utf-8"))["builds"]
    except (OSError, ValueError, KeyError):
        pass
    return builds


def learn_build(entry, learned=None):
    """Add a release from an update package to the learned list (once)."""
    from ..core import paths
    learned = paths.releases_file() if learned is None else Path(learned)
    try:
        known = json.loads(learned.read_text(encoding="utf-8"))["builds"]
    except (OSError, ValueError, KeyError):
        known = []
    if entry not in known:
        known.append(entry)
        paths.make_private_dir(learned.parent)
        learned.write_text(json.dumps({"builds": known}, indent=2, sort_keys=True) + "\n", encoding="utf-8")


def unpack_digits(raw):
    """b'\\x00\\x00\\x11\\x02' -> 1102. None if a nibble is not a digit."""
    n = 0
    for b in raw:
        hi, lo = b >> 4, b & 15
        if hi > 9 or lo > 9:
            return None
        n = n * 100 + hi * 10 + lo
    return n


def text_field(raw):
    return raw.split(b"\x00")[0].rstrip(b"\xff").decode("ascii", "replace").strip()


FEATURE_10W = 0x08                  # firmware 1.1.0 and later: set by a 10 W build
FEATURE_LOCKED = 0x10               # firmware 1.3.5 and later: the radio was wiped and has no codeplug


def match_build(builds, platform_code, revision, built, features=0):
    """(variant, version, confirmed, note) for what the firmware reported.
    From firmware 1.1.0 the revision text is "S6-<version>" for the 5 W and
    the 10 W build, and a bit of the features says which of the 2 it is."""
    same = [b for b in builds if b["platform_code"] == platform_code and b["revision"] == revision]
    if not same:
        return None, None, False, None
    if revision.startswith("S6-"):
        # The features bit decides, before the date: the 5 W and the 10 W build of one
        # release can have the same revision and the same built date (1.3.31).
        variant = "10w" if features & FEATURE_10W else "5w"
        mine = [b for b in same if b["variant"] == variant]
        for b in mine:
            if b.get("built") and b["built"] == built:
                return variant, b["version"], True, None
        pending = [b for b in mine if not b.get("built")]
        if pending:
            return variant, pending[0]["version"], False, pending[0].get("note")
        versions = {b["version"] for b in same}
        return variant, versions.pop() if len(versions) == 1 else None, False, None
    for b in same:
        if b.get("built") and b["built"] == built:
            return b["variant"], b["version"], True, None
    variants = {b["variant"] for b in same}
    variant = variants.pop() if len(variants) == 1 else None
    pending = [b for b in same if not b.get("built")]
    if pending:
        return variant, pending[0]["version"], False, pending[0].get("note")
    return variant, None, False, None


def read_security_registers(link):
    """The three 256-byte security registers, or None. The firmware takes a
    START REGISTER (0 to 2) where other areas take an address, and fills
    (length / 256 + 1 - start) registers: start 0 with 512 gives registers 1
    and 2, start 2 with 512 gives register 3 in the first 256 bytes. Any
    other request can overrun the firmware's buffer (seen on a radio),
    so these two are the only ones this program ever sends."""
    first_two = link.read_once(oglink.AREA_SECURITY, 0, 512)
    third = link.read_once(oglink.AREA_SECURITY, 2, 512)
    if len(first_two) < 512 or len(third) < 256:
        return None
    return first_two[:512] + third[:256]


def backup_parts(link, full=False):
    """The parts of a backup of this radio type, for core.backup.take()."""
    from ..core.backup import BackupError, Part

    size = FULL_CHIP if full else FIRST_MB

    skip = (LAST_HEARD,) if full else ()

    def read_flash(report):
        out = bytearray()
        while len(out) < size:
            gap = next((r for r in skip if r[0] <= len(out) <= r[1]), None)
            if gap:                                     # not read: 0xFF, as an erased flash
                out += b"\xff" * (gap[1] + 1 - len(out))
            else:
                end = min((r[0] for r in skip if r[0] > len(out)), default=size)
                out += link.read(oglink.AREA_FLASH, len(out), min(oglink.CHUNK, end - len(out)))
            report(len(out))
        return bytes(out)

    def read_factory(report):
        data = read_security_registers(link)
        if data is None:
            raise BackupError("The radio sent only a part of its factory data. No backup was saved.")
        return data

    return [
        Part("flash-full.bin" if full else "flash-first-1mb.bin",
             "all memory" if full else "codeplug", size, read_flash, not_read=skip),
        Part("factory-data.bin", "factory data", 768, read_factory, identity=True),
    ]


def looks_like_text(ident):
    """The warning for a radio whose factory data suggests the other type than
    its firmware. A weak clue (three radios on the bench), so it is a note."""
    if not ident.looks_like or not ident.variant_firmware:
        return ""
    return ("This radio looks like a %s radio, but it has the %s firmware on it. "
            "Check the label before you transmit." % (WORDS[ident.looks_like], WORDS[ident.variant_firmware]))


# -- Encryption Keys ---------------------------------------------------------------
#
# The firmware keeps each key in a table in the flash, in a stored form
# (tyt_og_keywrap). The table is not part of the four lists of a codeplug.

KEY_TABLE = 0xD9F9C
KEY_ENTRY = 100
KEY_TYPE_AES256 = (0x04, 0x07)
KEY_TYPE_CODES = {"AES-256": 0x04}
KEY_TYPES_OLD = (0x10, 0x11, 0x12)      # firmware before 1.3.65; a slot of these types is not a key


def key_kind(code):
    """"AES-256", or None: the slot with this type byte is not a key."""
    return "AES-256" if code in KEY_TYPE_AES256 else None


def key_bytes(kind, value):
    """The 32 bytes that the radio keeps for a key value of the list."""
    return bytes.fromhex(value)


def key_value(kind, raw):
    """The key value of the list for the 32 bytes of a slot, or None: not a key."""
    return bytes(raw).hex().upper() if kind == "AES-256" else None


KEY_ID_MAX = 15
KEYS_USED = 12              # Key 1 to Key 12; the firmware does not load 13 to 15
ADDR_CUSTOM_DATA = 0x20000
CUSTOM_DATA_SIZE = 0x10000
# The parts of the flash that hold the keys. A Restore that
# writes here changes the keys of the radio.
KEY_AREAS = ((ADDR_CUSTOM_DATA, ADDR_CUSTOM_DATA + CUSTOM_DATA_SIZE),
             (KEY_TABLE // 4096 * 4096, (KEY_TABLE + KEY_ENTRY * (KEY_ID_MAX + 1)) // 4096 * 4096 + 4096))


def _slot_key(entry):
    """(Encryption Type, key value) of one 100-byte slot, or None."""
    from . import tyt_og_keywrap
    kind = key_kind(entry[0]) if len(entry) == KEY_ENTRY else None
    if kind is None:
        return None
    raw = tyt_og_keywrap.unwrap(entry[36:68])
    if not tyt_og_keywrap.present(raw):
        return None
    value = key_value(kind, raw)
    return (kind, value) if value is not None else None


def key_of(link, key_id):
    """(Encryption Type, key value) that the radio has for this Key, or None."""
    return _slot_key(link.read(oglink.AREA_FLASH, KEY_TABLE + KEY_ENTRY * key_id, KEY_ENTRY))


def all_keys(link):
    """{Key: (Encryption Type, key value)} of the connected radio."""
    found = {n: key_of(link, n) for n in range(1, KEYS_USED + 1)}
    return {n: key for n, key in found.items() if key is not None}


def store_key(link, key_id, kind, value):
    """The radio stores a key: 'C' 0x80."""
    link.store_key(key_id, key_bytes(kind, value))


def remove_keys(link, key_ids):
    """The radio has no command for this: the block of the key table is written with these entries
    empty, as a Restore does. A key of an older type goes too. Its other bytes stay."""
    at = KEY_TABLE + KEY_ENTRY                      # Key 1 is at the start of a block
    block = bytearray(link.read(oglink.AREA_FLASH, at, 4096))
    before = bytes(block)
    for n in range(1, KEYS_USED + 1):
        if n in key_ids or block[(n - 1) * KEY_ENTRY] in KEY_TYPES_OLD:
            block[(n - 1) * KEY_ENTRY:n * KEY_ENTRY] = b"\xff" * KEY_ENTRY
    if block == before:
        return
    link.write_block(at, bytes(block))
    if link.read(oglink.AREA_FLASH, at, 4096) != block:
        raise oglink.LinkError("The radio rejected the command (key).")


def keys_in(image):
    """{Key: Encryption Type} of the keys that the radio of this codeplug has."""
    found = {}
    for key_id in range(1, KEY_ID_MAX + 1):
        key = _slot_key(image[KEY_TABLE + KEY_ENTRY * key_id:KEY_TABLE + KEY_ENTRY * (key_id + 1)])
        if key is not None:
            found[key_id] = key[0]
    return found


def gate_rules(release=None):
    """What the write gate may and may not do on this radio type. `release`: one more
    release to recognize, for the check after an update; it is not kept."""
    from ..core.gate import Rules
    return Rules(
        size=FIRST_MB,
        off_limits=(
            # The firmware does not write this block as it is sent: it routes it to its
            # calibration store. Calibration is never this program's to change.
            (0x10000, 0x11000, "Calibration"),
            # Writing here makes the firmware rebuild its ID database on the next close.
            (0x30000, 0x31000, "ID database"),
        ),
        factory_data=read_security_registers,
        always_kept=((0x7524, 0x7538),),      # quick keys: the firmware drops writes to them
        # Bytes that the radio can set by itself (gate.Rules.radio_owned): kept and not compared
        # only where the new data is empty there, so a Restore still writes and checks them.
        radio_owned=(
            # VFO A and VFO B: the firmware writes them at a start with
            # a VFO out of band (TYT data after an install) and at each power-off. A read of
            # the whole block in a session gives the radio's RAM copy of them, not the flash.
            (0x7590, 0x7600),
            # After each restart the radio has one bit set in
            # the byte at 0x2F003, in a block that was sent blank. The firmware source names no
            # writer (possibly the TYT bootloader). The first Write after an
            # install never completed for it.
            (0x2F000, 0x2F004)),
        parts=backup_parts,
        identify=identify if release is None else lambda link: identify(link, load_builds() + [release]),
        radio_time=radio_time,
    )


def radio_time(link):
    """The radio's clock in seconds since 1970, UTC, or None if this firmware
    does not say it. Reads only."""
    info = link.read_once(oglink.AREA_RADIO_INFO, 0, 64)
    if len(info) < INFO_SIZE + 4 or struct.unpack_from("<L", info)[0] < INFO_WITH_TIME:
        return None
    return struct.unpack_from("<L", info, INFO_SIZE)[0]


def identify(link, builds=None):
    """Ask a radio on our firmware what it is. `link` needs read() and
    read_once() as in core.oglink.OgLink. Reads only."""
    builds = load_builds() if builds is None else builds
    ident = model.Identity()

    info = link.read_once(oglink.AREA_RADIO_INFO, 0, 64)
    if len(info) < INFO_SIZE:
        ident.problems.append("The radio information has %d bytes. The correct size is %d bytes."
                              % (len(info), INFO_SIZE))
    else:
        _, code, revision, built, _, features = struct.unpack(INFO_FORMAT, info[:INFO_SIZE])
        ident.platform_code = code
        ident.locked = bool(features & FEATURE_LOCKED)
        ident.firmware_revision = text_field(revision)
        ident.firmware_built = text_field(built)
        variant, version, confirmed, note = match_build(
            builds, code, ident.firmware_revision, ident.firmware_built, features)
        ident.variant_firmware = variant
        ident.firmware_version = version
        ident.firmware_confirmed = confirmed
        if variant is None:
            ident.problems.append("This firmware is not recognized (type number %d, revision %s)."
                                  % (code, ident.firmware_revision or "none"))
        elif not confirmed and version:
            ident.notes.append("The Firmware Version is not confirmed. The date of this firmware is not recognized."
                               + (" " + note if note else ""))
        elif not confirmed:
            ident.notes.append("This firmware (%s) is not a recognized release. It is possibly a development version."
                               % (ident.firmware_built or "no build date"))

    if not ident.locked:                # a wiped radio holds random data there: nothing to read
        head = link.read(oglink.AREA_FLASH, ADDR_RADIO_NAME, 12)
        ident.radio_name = text_field(head[:8]) or None
        ident.radio_id = unpack_digits(head[8:12])
        if ident.radio_id is None:
            ident.problems.append("The radio has no Radio ID (the radio holds %s)." % head[8:12].hex())

        magic = struct.unpack("<L", link.read(oglink.AREA_FLASH, ADDR_SETTINGS, 4))[0]
        ident.settings_layout = "0x%04X" % magic
        if head == b"\xff" * 12 and magic == 0xFFFFFFFF:
            # No Radio ID, no Radio Alias and no settings: the radio has no codeplug, also if
            # its firmware does not say so. It gets no backup, and a Write gives it a codeplug.
            ident.locked = True
            ident.radio_id = None
            ident.problems = [p for p in ident.problems if not p.startswith("The radio has no Radio ID")]

    try:
        registers = read_security_registers(link)
    except oglink.LinkError as e:
        registers = None
        ident.notes.append("Unable to read the factory data: %s" % e)
    if registers is None or registers.count(0xFF) == len(registers) or registers.count(0) == len(registers):
        ident.notes.append("The factory data is empty. This radio has no Hardware ID.")
    else:
        ident.unit = hashlib.sha256(registers).hexdigest()[:12]
        mark = registers[512 + MARK_OFFSET]
        # Two 5 W radios read 0xFF here, and so does a 10 W
        # radio. So the mark is only evidence when it IS set; its absence
        # says nothing, and the type then rests on the firmware image.
        if mark == MARK_10W:
            ident.variant_hardware = "10w"
            ident.notes.append("The factory data shows that this radio is a %s radio." % WORDS["10w"])
        seen = HINT_SEEN.get(registers[512 + HINT_OFFSET])
        if seen and ident.variant_firmware and seen != ident.variant_firmware:
            ident.looks_like = seen
            ident.notes.append(looks_like_text(ident))

    fw, hw = ident.variant_firmware, ident.variant_hardware
    if fw and hw:
        ident.variants_agree = (fw == hw)
        if fw == hw:
            ident.radio_type = radio_types.TYPES[fw].radio_type
        else:
            ident.problems.append(
                "Wrong firmware. This radio is a %s radio. It has the %s firmware. "
                "Do not transmit. Update the radio with the %s firmware."
                % (WORDS[hw], WORDS[fw], WORDS[hw]))
    elif fw:
        ident.radio_type = radio_types.TYPES[fw].radio_type
        ident.notes.append("The radio type is from the firmware. The radio cannot confirm it.")
    return ident
