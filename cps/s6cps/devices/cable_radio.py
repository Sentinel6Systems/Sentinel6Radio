# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""A DM32 or a DB25 with Sentinel6 firmware on a programming cable.

The codeplug has the layout of the UV390. CableMemory gives the memory of these radios as the
1 MB of a UV390, so Read, Backup, Write and Restore are the same code for all radios:
- the parts of the codeplug, at the place where the radio has them;
- the key table, in the stored form and at the place of a UV390;
- the 2 sectors of the magnetic model;
- each other part is not read and is empty (0xFF), and cannot be written.
"""

import time

from ..core import cablelink, model, oglink, steptime
from ..core.gate import BLOCK
from . import cable_keys, tyt_og, tyt_og_keywrap

KEY_BLOCK = 0xDA000                     # Key 1 to Key 12 of a UV390 are at the start of this block
assert KEY_BLOCK == tyt_og.KEY_TABLE + tyt_og.KEY_ENTRY
MODELS = (0x803000, 0x804000)           # wmm.ADDRESSES: the places on a UV390
OWN_KEYS = (0xE000, 0xF000)             # keys of RadioFoundry: read, never written
# the parts of the first 1 MB that hold the codeplug
CODEPLUG = ((0x000000, 0x010000), (0x020000, 0x030000), (0x09B000, 0x0AF000))
FIRST_MB = tyt_og.FIRST_MB
# The blocks in the order of the question "which blocks are empty" (C C3)
MAP_BLOCKS = tuple(at for start, end in CODEPLUG for at in range(start, end, BLOCK))
MAP_BYTES = (len(MAP_BLOCKS) + 7) // 8
MAP_HEAD = b"C\xc3" + bytes([1, len(MAP_BLOCKS)])
MAP_SECONDS = 3.0


def _gaps():
    """The parts of the first 1 MB that are not read."""
    out, at = [], 0
    for start, end in CODEPLUG + ((KEY_BLOCK, KEY_BLOCK + BLOCK),):
        if at < start:
            out.append((at, start))
        at = end
    return tuple(out + [(at, FIRST_MB)])


NOT_READ = _gaps()


class CableMemory(cablelink.CableLink):
    def _part(self, address):
        """(start, end, where): the part that has this address. `where`: the place in the radio,
        "keys", or None for a part that is not read."""
        radio = self._radio()
        for start, end in CODEPLUG:
            if start <= address < end:
                return start, end, start + radio.offset
        if KEY_BLOCK <= address < KEY_BLOCK + BLOCK:
            return KEY_BLOCK, KEY_BLOCK + BLOCK, "keys"
        for start, place in zip(MODELS, radio.models):
            if start <= address < start + BLOCK:
                return start, start + BLOCK, place
        for start, end in NOT_READ:
            if start <= address < end:
                return start, end, None
        raise ValueError("0x%06x is not a part of the codeplug" % address)

    def _raw(self, place, length):
        """Bytes from a place in the radio."""
        out = b""
        while len(out) < length:
            n = min(oglink.CHUNK, length - len(out))
            part = super().read_once(oglink.AREA_FLASH, place + len(out) - self._radio().offset, n)
            if len(part) != n:
                raise oglink.LinkError("Asked for %d bytes at 0x%06x, got %d." % (n, place + len(out), len(part)))
            out += part
        return out

    def read(self, area, address, length):
        if area != oglink.AREA_FLASH:
            return super().read(area, address, length)
        out = b""
        while len(out) < length:
            at = address + len(out)
            start, end, where = self._part(at)
            n = min(end - at, length - len(out))
            if where is None:
                out += b"\xff" * n
            elif where == "keys":
                out += self._key_block()[at - start:at - start + n]
            else:
                out += self._raw(where + at - start, n)
        return out

    def calibration_page(self, place):
        """The 4 KB of the maker's calibration at this place of the radio. Only read, to know the radio again."""
        return self._raw(place, BLOCK)

    def empty_blocks(self):
        """The codeplug blocks that hold only 0xFF now, as the radio says: a set of addresses. An empty set =
        read everything: no session, a refusal, no answer or a damaged one. The caller uses it for one reading
        and does not keep it."""
        if not self.session:
            return set()
        self.s.timeout = MAP_SECONDS
        try:
            self._send(MAP_HEAD[:2], "empty blocks")
            answer = self._some(1)
            if answer == b"-":
                return set()
            answer += self._some(len(MAP_HEAD) + 2 * MAP_BYTES - 1)
        finally:
            self.s.timeout = cablelink.ANSWER_SECONDS
        bits, copy = answer[len(MAP_HEAD):][:MAP_BYTES], answer[len(MAP_HEAD) + MAP_BYTES:]
        value = int.from_bytes(bits, "little")
        if (answer[:len(MAP_HEAD)] != MAP_HEAD or len(copy) != MAP_BYTES or value >> len(MAP_BLOCKS)
                or bytes(b ^ 0xFF for b in bits) != copy):
            self.wait_quiet()               # what is left of the answer is not the answer to the next request
            return set()
        return {at for n, at in enumerate(MAP_BLOCKS) if value >> n & 1}

    def _key_block(self):
        """The key table of the radio, as a UV390 has it."""
        raw = self._raw(self._radio().keys, cable_keys.ENTRY * cable_keys.KEYS)
        out = b""
        for at in range(0, len(raw), cable_keys.ENTRY):
            found = cable_keys.open_entry(raw[at:at + cable_keys.ENTRY])
            out += b"\xff" * cable_keys.ENTRY if found is None else (
                bytes([found[0]]) + bytes(35) + tyt_og_keywrap.wrap(found[1]) + bytes(32))
        return out + b"\xff" * (BLOCK - len(out))

    def write_block(self, address, data):
        if address % BLOCK or len(data) != BLOCK:
            raise ValueError("whole 4 KB blocks only")
        start, _, where = self._part(address)
        if where is None or OWN_KEYS[0] <= address < OWN_KEYS[1]:
            raise ValueError("0x%06x is not written on this radio" % address)
        if where == "keys":
            self._store_keys(data)
        else:
            super().write_block(where + address - start - self._radio().offset, data)

    def _store_keys(self, data):
        """The key table is not written as a block: each key that is different is sent by itself."""
        now = self._key_block()
        for n in range(cable_keys.KEYS):
            at = n * cable_keys.ENTRY
            wanted = data[at:at + cable_keys.ENTRY]
            if wanted == now[at:at + cable_keys.ENTRY]:
                continue
            if wanted[0] in cable_keys.TYPES:
                self.store_typed_key(n + 1, wanted[0], tyt_og_keywrap.unwrap(wanted[36:68]))
            else:
                remove_keys(self, [n + 1])


# -- the Encryption Keys, one by one -------------------------

def _key(raw):
    found = cable_keys.open_entry(raw)
    if found is None or not tyt_og_keywrap.present(found[1]):
        return None
    kind = tyt_og.key_kind(found[0])
    value = tyt_og.key_value(kind, found[1])
    return None if value is None else (kind, value)


def key_of(link, key_id):
    """(Encryption Type, key value) that the radio has for this Key, or None."""
    if not 1 <= key_id <= cable_keys.KEYS:
        return None
    return _key(link._raw(link._radio().keys + (key_id - 1) * cable_keys.ENTRY, cable_keys.ENTRY))


def all_keys(link):
    """{Key: (Encryption Type, key value)} of the connected radio."""
    raw = link._raw(link._radio().keys, cable_keys.KEYS * cable_keys.ENTRY)
    found = {n + 1: _key(raw[n * cable_keys.ENTRY:(n + 1) * cable_keys.ENTRY]) for n in range(cable_keys.KEYS)}
    return {n: key for n, key in found.items() if key is not None}


def store_key(link, key_id, kind, value):
    """Each Encryption Type goes with 'C' 0x87: only this command says if the key was stored."""
    link.store_typed_key(key_id, tyt_og.KEY_TYPE_CODES[kind], tyt_og.key_bytes(kind, value))


def remove_keys(link, key_ids):
    for n in key_ids:
        link.store_typed_key(n, cable_keys.REMOVE, bytes(32))


def identify(link):
    """Ask the radio on a cable what it is. `link`: a CableMemory."""
    info = link.find()
    key = info.radio.key
    ident = model.Identity(platform_code=info.radio.number, radio_type=info.radio.radio_type,
                           variant_firmware=key, unit=info.unit, locked=info.locked,
                           gps=model.gps_of(info.features))
    ident.firmware_revision = tyt_og.text_field(info.revision)
    ident.firmware_built = tyt_og.text_field(info.built)
    if model.is_sentinel6(ident.firmware_revision):
        ident.firmware_version = ident.firmware_revision[3:]
    else:
        ident.problems.append(model.NOT_SENTINEL6)
    if ident.unit is None:
        ident.notes.append("The factory data is empty. This radio has no Hardware ID.")
    if not ident.locked:
        head = link.read(oglink.AREA_FLASH, tyt_og.ADDR_RADIO_NAME, 12)
        ident.radio_name = tyt_og.text_field(head[:8]) or None
        ident.radio_id = tyt_og.unpack_digits(head[8:12])
        ident.settings_layout = tyt_og.layout_mark(link)
        if ident.radio_id is None:
            # The usual state after the first install once a setting was changed on the radio. A Write
            # that gives it a Radio ID is permitted (gate.run, gives_radio_id).
            ident.no_radio_id = "The radio has no Radio ID (the radio holds %s)." % head[8:12].hex()
            ident.problems.append(ident.no_radio_id)
    return ident


def backup_parts(link, full=False):
    """The parts of a backup, for core.backup.take(). There is no backup of the whole memory over
    the cable: the first backup of a radio is made with the tools of the firmware side."""
    from ..core.backup import BackupError, Part

    if full:
        raise BackupError("A full backup is not available for this radio.")

    def read_codeplug(report):
        out, began = b"", time.monotonic()
        empty = link.empty_blocks()         # asked for each reading: the answer is of this moment
        while len(out) < FIRST_MB:
            _, end, where = link._part(len(out))
            n = end - len(out) if where is None else min(BLOCK, end - len(out))
            out += b"\xff" * n if len(out) in empty else link.read(oglink.AREA_FLASH, len(out), n)
            report(len(out))
        steptime.note("read the codeplug, %d of %d blocks empty" % (len(empty), len(MAP_BLOCKS)),
                      time.monotonic() - began)
        return out

    return [
        Part("flash-first-1mb.bin", "codeplug", FIRST_MB, read_codeplug,
             not_read=tuple((a, b - 1) for a, b in NOT_READ)),
        Part("hardware-id.bin", "factory data", 16, lambda report: link.ask().hardware_id, identity=True),
    ]


def radio_time(link):
    return link.ask().clock or None


def gate_rules():
    """What the write gate may and may not do on these radios."""
    from ..core.gate import Rules
    return Rules(
        size=FIRST_MB,
        off_limits=(OWN_KEYS + ("Data of the firmware",),) + tuple((a, b, "Not used") for a, b in NOT_READ),
        # The quick keys, and the two VFO records (the second is not used): the radio gives its live VFO there, and it does not
        # take each record. They stay as they are and are not compared.
        always_kept=((0x7524, 0x7538), (0x7590, 0x7600)),
        parts=backup_parts,
        identify=identify,
        radio_time=radio_time,
        marks=(tyt_og.KNOWN_MARK, tyt_og.NO_MARK),
        kind=model.CABLE,
        verify_written_only=True,
    )
