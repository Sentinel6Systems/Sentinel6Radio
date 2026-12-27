# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Restore to OEM Firmware: a radio with the Sentinel6 firmware gets the TYT
firmware again, and then its Pre-S6 Backup (the copy of its whole memory chip
that core.oem made before the first install).

The checks, all before anything is sent to the radio:
  - the Pre-S6 Backup is complete and not damaged (its checksums);
  - its factory data (768 bytes, read by the Sentinel6 firmware at the first
    start) is identical to the factory data that the radio gives now. No
    firmware writes these registers, and they are different on each radio;
  - the Radio Type of the Radio Profile, of the backup and of the TYT
    firmware file is the same;
  - the TYT firmware file is one that this program knows (its SHA-256).

In Firmware Update mode, before anything is erased, the radio's loader gives
its a2 07 block (see core.oem and core.fwlink); it must be the block in the
backup. After the TYT firmware is sent, the radio starts with it in normal
mode. Then its a2 07 block must again be the block in the backup, before any
byte of the backup is written. The radio's chip is read 2 times; the 64 KB
sectors that are not as in the backup are erased and written; the whole chip
is read again and must be identical to the backup.

TYT firmware files are never in this program: the user selects the file.
Only their SHA-256 values are here. A file is an "OutSecurityBin" container:
a 0x100-byte header, region 1 (fonts, for the memory chip), region 2 (the
application). Region 2 is sent as it is stored; the radio's own loader
deciphers it. With a Pre-S6 Backup, the fonts come back with the backup.

Factory Defaults (no backup): the loader gets region 1 too, as stored, the way
TYT's own tool sends it, so the fonts come from the file. In normal mode the
sectors 0x000000-0x05FFFF (the codeplug, the settings and the Sentinel6 key
area at 0x020000) are erased; the loader erased 0x060000-0x0FFFFF before it
wrote the fonts (with the Sentinel6 key areas 0x0D9000 and 0x0DA000). Then
0x000000-0x0FFFFF is read back: all FF, except the fonts, whose SHA-256 must
be the one below. The radio's a2 07 block in normal mode must be the block
its loader gave. The user then programs the radio with TYT's own CPS.
"""

import hashlib
import json
import struct
from dataclasses import dataclass, field
from pathlib import Path

from . import fwlink, oem
from .model import RADIO_TYPE

# SHA-256 of the file: (TYT firmware version, Radio Type). Checked on the bench.
TYT_FILES = {
    "c99a13b4e0ababe534eafa23fafca636fe1d87187ec3ef49360ddcf7f2f5f657": ("S119.038", "5w"),
    "bf58116bcd695d8b14634fbffab7cd33ba9bcd1325b92179ef6bf94d380d2151": ("S219.074", "5w"),
    "6825fc129cc4720a1f493dae388cc4a50b5f40b876e02235044a5e28df6fcdb9": ("S219.043", "10w"),
    "e6c696a3f1a6ac3d622559d7422efc97399b748aac8923a7440239b28c03a5c1": ("S219.074", "10w"),
}
# Region 1 (the fonts) is the same in all four files: SHA-256 of the deciphered bytes on the
# chip.
FONTS_SHA256 = "c3cc831f637cab63e8b1e64bb6177285206891160ec2bee9f3b3bb1671b7f508"
FONTS_LENGTH = 0x5D400
FRESH_ERASE = [n * 0x10000 for n in range(6)]       # 0x000000-0x05FFFF, in normal mode
FRESH_END = 0x100000                                # Factory Defaults reads 0x000000-0x0FFFFF back

MAGIC = b"OutSecurityBin\x00\x00"
END_MARK = b"OutputBinDataEnd"
HEADER = 0x100
COUNT_AT, TABLE_AT = 0x7C, 0x80
SECTOR = 0x10000                    # the memory chip is erased in 64 KB sectors

NOT_SENT = "No data was sent to the radio."
NO_BACKUP = "There is no Pre-S6 Backup of this radio."
NOT_THIS_RADIO = "This Pre-S6 Backup is not from this radio. " + NOT_SENT
DAMAGED = "The Pre-S6 Backup is damaged. " + NOT_SENT
NO_UNIT_BLOCK = "The radio did not answer the identity check. " + NOT_SENT
NOT_SAME_RADIO = ("The connected radio is not the radio that got the TYT firmware. "
                  "No data was written to the radio.")


class RestoreError(Exception):
    pass


@dataclass
class TytFile:
    version: str
    variant: str
    sha256: str
    application: bytes = field(repr=False)
    fonts: bytes = field(default=b"", repr=False)       # region 1, as stored in the file


def unknown_file(variant):
    return "This file is not a known TYT firmware file. Select a TYT firmware file for the %s." % RADIO_TYPE[variant]


def wrong_file(file_variant, radio_name, variant):
    return ("This TYT firmware file is for the %s. Radio %s is a %s. Select a file for the %s."
            % (RADIO_TYPE[file_variant], radio_name, RADIO_TYPE[variant], RADIO_TYPE[variant]))


def tyt_file(data, variant, known=None):
    """The TYT firmware file for a radio of this Radio Type, or RestoreError."""
    known = TYT_FILES if known is None else known
    digest = hashlib.sha256(data).hexdigest()
    if digest not in known:
        raise RestoreError(unknown_file(variant))
    version, file_variant = known[digest]
    fonts, app = regions(data)
    return TytFile(version, file_variant, digest, app, fonts)


def application(data):
    """Region 2 of an OutSecurityBin file, as it is stored."""
    return regions(data)[1]


def regions(data):
    """(region 1, region 2) of an OutSecurityBin file, as they are stored."""
    if len(data) < HEADER or data[:len(MAGIC)] != MAGIC:
        raise RestoreError("This file is not a TYT firmware file.")
    count = struct.unpack_from("<L", data, COUNT_AT)[0]
    if count != 2:
        raise RestoreError("This TYT firmware file has %d parts. A file with 2 parts is necessary." % count)
    table = [struct.unpack_from("<LL", data, TABLE_AT + 8 * n) for n in range(count)]
    (fonts_at, fonts_length), (address, length) = table
    at = HEADER + fonts_length
    if address != fwlink.BASE or not 0 < length <= fwlink.END - fwlink.BASE or at + length > len(data):
        raise RestoreError("This TYT firmware file is not complete.")
    if fonts_at != fwlink.FONTS_AT or not 0 < fonts_length <= fwlink.FONTS_END - fwlink.FONTS_AT:
        raise RestoreError("This TYT firmware file is not complete.")
    if not data.rstrip(b"\x00").endswith(END_MARK):
        raise RestoreError("This TYT firmware file is not complete.")
    return bytes(data[HEADER:at]), bytes(data[at:at + length])


def fingerprint(block):
    """A short fingerprint of a unit block (hex): kept instead of the block itself."""
    return hashlib.sha256(bytes.fromhex(block)).hexdigest()[:12] if block else None


def check_loader_unit(block, about):
    """In Firmware Update mode, before anything is erased: is the radio's
    loader answer (`block`, hex) the block in the Pre-S6 Backup? None: the
    backup has no block, or the loader gave none."""
    kept = oem.unit_block(about)
    if kept is None or block is None:
        return None
    if block != kept:
        raise RestoreError(NOT_THIS_RADIO)
    return True


# -- the Pre-S6 Backups ----------------------------------------------------------------

def backups_for(unit, root=None):
    """The Pre-S6 Backups of the radio with this Hardware ID, newest first:
    [(folder, description)]. Read only; the checksums are checked later."""
    root = Path(root) if root else oem.folder()
    found = []
    if not root.is_dir():
        return found
    for folder in root.iterdir():
        if folder.name.endswith(".partial") or not (folder / oem.DESCRIPTION).is_file():
            continue
        try:
            about = json.loads((folder / oem.DESCRIPTION).read_text(encoding="utf-8"))
        except (OSError, ValueError):
            continue
        if about.get("format") == oem.FORMAT and about.get("hardware_id") == unit:
            found.append((folder, about))
    return sorted(found, key=lambda item: item[1].get("taken", ""), reverse=True)


def check_backup(folder, registers, variant, tyt, radio_name):
    """All the checks before anything is sent. `registers`: the factory data
    that the radio gives now; `variant`: the Radio Type of its Radio Profile;
    `tyt`: the TytFile. Returns (description, chip)."""
    try:
        about = oem.load(folder)
    except oem.OemError:
        raise RestoreError(DAMAGED)
    names = [entry["name"] for entry in about["files"]]
    if oem.CHIP_FILE not in names or oem.FACTORY_FILE not in names:
        raise RestoreError(DAMAGED)
    folder = Path(folder)
    if registers is None or (folder / oem.FACTORY_FILE).read_bytes() != bytes(registers):
        raise RestoreError(NOT_THIS_RADIO)
    if about.get("variant") not in (None, variant):
        raise RestoreError(NOT_THIS_RADIO)
    if tyt.variant != variant:
        raise RestoreError(wrong_file(tyt.variant, radio_name, variant))
    return about, (folder / oem.CHIP_FILE).read_bytes()     # its checksum was checked by oem.load


def check_unit(blocks, about):
    """In TYT normal mode: is this the radio of the backup? True: the a2 07
    blocks agree. None: the backup has no a2 07 block (made before it was
    kept), so the operator must say. Raises if they do not agree."""
    kept = oem.unit_block(about)
    if kept is None:
        return None
    if (blocks or {}).get(oem.UNIT_BLOCK) != kept:
        raise RestoreError(NOT_THIS_RADIO)
    return True


def fresh_problem(memory):
    """None if `memory` (0x000000-0x0FFFFF of the chip) is as Factory Defaults
    leaves it: all FF, except the TYT fonts. Else what is wrong."""
    end = fwlink.FONTS_AT + FONTS_LENGTH
    if len(memory) != FRESH_END:
        return "length"
    if memory[:fwlink.FONTS_AT].count(0xFF) != fwlink.FONTS_AT:
        return "codeplug area"
    if hashlib.sha256(memory[fwlink.FONTS_AT:end]).hexdigest() != FONTS_SHA256:
        return "fonts"
    if memory[end:].count(0xFF) != FRESH_END - end:
        return "after the fonts"
    return None


def sectors_that_differ(now, wanted):
    """The start addresses of the 64 KB sectors where `now` is not `wanted`."""
    return [at for at in range(0, len(wanted), SECTOR) if now[at:at + SECTOR] != wanted[at:at + SECTOR]]


READS_DIFFER = ("Both reads of the radio must be the same, and they were not. No data was written to the radio. "
                "Click Restore to OEM Firmware again.")
VERIFY_FAILED = ("The data on the radio is not identical to the Pre-S6 Backup. Click Restore to OEM Firmware again. "
                 "The radio keeps the TYT firmware, and only the Pre-S6 Backup is written again.")
VERIFY_FAILED_FRESH = ("The memory of the radio is not as expected. Click Restore to OEM Firmware again. "
                       "The radio keeps the TYT firmware, and its memory is erased again.")
UNIT_UNKNOWN = ("It is not possible to check that this is the radio of the Pre-S6 Backup. "
                "No data was written to the radio.")
STOPPED_FRESH = ("The erase stopped: %s. Click Restore to OEM Firmware again. "
                 "The radio keeps the TYT firmware, and its memory is erased again.")
STOPPED = ("The write stopped: %s. Click Restore to OEM Firmware again. The radio keeps the TYT firmware, "
           "and only the Pre-S6 Backup is written again.")


@dataclass
class Ticket:
    """What the first steps established, carried through the others.
    `identity` and `usb_port` have the names that core.update.find() reads."""
    identity: object
    usb_port: str
    folder: object                      # the Pre-S6 Backup
    about: dict
    tyt: TytFile
    backup_folder: object = None        # the backup of the radio with the Sentinel6 firmware, before the restore
    not_in_mode: bool = False           # as in core.update.Ticket


@dataclass
class Outcome:
    written: list = field(default_factory=list)     # the 64 KB sectors that were erased and written
    unit_checked: bool = False


def write_back(link, chip, about, progress=None, verifying=None, unit_unknown_ok=False, **timing):
    """In TYT normal mode, after the TYT firmware is on the radio: write the
    Pre-S6 Backup. `link` is a core.oem.OemLink. The chip is read 2 times; the
    sectors that are not as in the backup are erased and written; then the
    whole chip is read again and compared. `unit_unknown_ok`: the backup has
    no a2 07 block and the radio was identified in another way (its factory
    data, a short time before)."""
    size = len(chip)
    note = progress or (lambda *a: None)
    outcome = Outcome()
    try:
        try:
            link.start(**timing)
            checked = check_unit(link.blocks, about)
            if checked is None and not unit_unknown_ok:
                raise RestoreError(UNIT_UNKNOWN)
            outcome.unit_checked = bool(checked)
            first = link.read(0, size, progress, 0, size * 2, "Reading radio (1 of 2)")
            second = link.read(0, size, progress, size, size * 2, "Reading radio (2 of 2)")
            note(size * 2, size * 2, "Comparing")
            if first != second:
                raise RestoreError(READS_DIFFER)
            outcome.written = sectors_that_differ(first, chip)
            if not outcome.written:
                return outcome
            pieces = [at + i for at in outcome.written for i in range(0, SECTOR, oem.PIECE)
                      if chip[at + i:at + i + oem.PIECE] != b"\xff" * oem.PIECE]      # an erased piece is all FF
            link.begin_write(**timing)
            for n, at in enumerate(outcome.written):
                note(n, len(outcome.written), "Erasing")
                link.erase(at, **timing)
            link.address_zero(**timing)
            for n, at in enumerate(pieces, 1):
                link.write(at, chip[at:at + oem.PIECE], **timing)
                if n % 64 == 0 or n == len(pieces):
                    note(n, len(pieces), "Writing the Pre-S6 Backup")
            link.address_zero(**timing)
            if verifying:
                verifying()
            after = link.read(0, size, progress, 0, size, "Verifying")
        finally:
            link.end()
    except (RestoreError, oem.OemError):
        raise
    except Exception as e:
        raise RestoreError(STOPPED % e)
    if after != chip:
        raise RestoreError(VERIFY_FAILED)
    return outcome


def erase_fresh(link, unit, progress=None, verifying=None, **timing):
    """Factory Defaults, in TYT normal mode, after the TYT firmware and the fonts
    are on the radio: the radio's a2 07 block must have the fingerprint `unit`
    (from its loader); then 0x000000-0x05FFFF is erased, and 0x000000-0x0FFFFF
    is read back and checked. `link` is a core.oem.OemLink."""
    note = progress or (lambda *a: None)
    try:
        try:
            link.start(**timing)
            if not unit or fingerprint(link.blocks.get(oem.UNIT_BLOCK)) != unit:
                raise RestoreError(NOT_SAME_RADIO)
            link.begin_write(**timing)
            for n, at in enumerate(FRESH_ERASE):
                note(n, len(FRESH_ERASE), "Erasing")
                link.erase(at, **timing)
            note(len(FRESH_ERASE), len(FRESH_ERASE), "Erasing")
            link.address_zero(**timing)
            if verifying:
                verifying()
            memory = link.read(0, FRESH_END, progress, 0, FRESH_END, "Verifying")
        finally:
            link.end()
    except (RestoreError, oem.OemError):
        raise
    except Exception as e:
        raise RestoreError(STOPPED_FRESH % e)
    if fresh_problem(memory):
        raise RestoreError(VERIFY_FAILED_FRESH)
    return Outcome(list(FRESH_ERASE), True)
