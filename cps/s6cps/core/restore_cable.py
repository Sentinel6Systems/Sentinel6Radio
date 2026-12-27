# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Restore to OEM Firmware for a radio on a programming cable (DM32). The steps are those of
core.restore for the UV390; this file has the rules that are different.

What Sentinel6 changes in a DM32: the firmware in the program chip (from 0xC000; never the boot
loader before it), and the part 0x700000-0xF23FFF of the data chip, with the codeplug, the
Encryption Keys, Last Heard and two counters. The counters (from 0xF20000) stay in the radio. All other data stays in the radio: the maker's
codeplug and the calibration are still there. So the way back is:

  1. the maker's firmware, from the Pre-S6 Backup of the radio or from the maker's file, through
     the maker's update loader (core.loaderlink);
  2. the part of Sentinel6 as it was before the install (core.stubwrite): from the Pre-S6 Backup,
     or empty.

The checks before anything is sent:
  - the Pre-S6 Backup has both chips complete and is not damaged (its checksums);
  - its Hardware ID and its Radio Type are those of the radio;
  - the calibration page of the radio is the page in the backup;
  - a file: it holds firmware that this program knows (its SHA-256).
Before step 2 writes anything, the radio is off and on again, so it is checked again: the Hardware
ID from the chip itself, and the calibration page. After the write, all the other sectors of the data
chip must have the check values that they had before it.

The maker's firmware is never in this program. Only its SHA-256 is here.
"""

import hashlib
import json
import zlib
from pathlib import Path

from . import cablelink, oem, package, radio_types, stockbackup, stubwrite
from .restore import (DAMAGED, NOT_SAME_RADIO, NOT_THIS_RADIO, RestoreError, TytFile)
from .stublink import CHIPS, SECTOR

# SHA-256 of the maker's firmware without its header and without the empty end: (version, Radio Type).
MAKER_FIRMWARE = {
    "7f795a6edb3b11cfbbb0fdd145ff35b8d0d0fea0088125b88af575f7622de089": ("050", "dm32"),
}
CALIBRATION_IN = (0x1000, 0xC9000)      # the calibration is one page of this part ...
CALIBRATION_MARK = 2                    # ... the page whose last byte is this
NOT_COMPLETE = "The radio does not have the complete %s firmware."


def trimmed(firmware):
    """The firmware without the empty end, in whole sectors."""
    size = len(firmware.rstrip(b"\xff"))
    size += -size % SECTOR
    return bytes(firmware[:size]).ljust(size, b"\xff")


def known(firmware):
    """(version, Radio Type) of the maker's firmware, or None."""
    return MAKER_FIRMWARE.get(hashlib.sha256(firmware.rstrip(b"\xff")).hexdigest())


def maker_file(data, variant):
    """The maker's firmware file for a radio of this Radio Type, or RestoreError."""
    radio = radio_types.TYPES[variant]
    firmware = package.maker_firmware(data, variant) if data[:len(radio.loader)] == radio.loader else None
    found = known(firmware) if firmware else None
    if found is None or found[1] != variant:
        raise RestoreError("This file is not a known %s firmware file. Select a %s firmware file for the %s."
                           % (radio.maker[0], radio.maker[0], radio.name))
    return TytFile(found[0], variant, hashlib.sha256(data).hexdigest(), trimmed(firmware))


def calibration_at(chip):
    """The address of the calibration page in a data chip, or None if there is not exactly one."""
    found = [at for at in range(*CALIBRATION_IN, SECTOR) if chip[at + SECTOR - 1] == CALIBRATION_MARK]
    return found[0] if len(found) == 1 else None


def backups_for(unit, root=None):
    """The Pre-S6 Backups of the radio with this Hardware ID, newest first: [(folder, description)]."""
    root, found = Path(root) if root else oem.folder(), []
    if not root.is_dir():
        return found
    for folder in root.iterdir():
        if folder.name.endswith(".partial") or not (folder / stockbackup.DESCRIPTION).is_file():
            continue
        try:
            about = json.loads((folder / stockbackup.DESCRIPTION).read_text(encoding="utf-8"))
        except (OSError, ValueError):
            continue
        if isinstance(about, dict) and about.get("format") == stockbackup.FORMAT and about.get("hardware_id") == unit:
            found.append((folder, about))
    return sorted(found, key=lambda item: item[1].get("taken", ""), reverse=True)


class Before:
    """What the radio had before the install, from its Pre-S6 Backup. With no backup: nothing."""

    def __init__(self, folder=None, unit=None, variant=None):
        self.unit, self.data, self.firmware, self.calibration = unit, None, None, None
        if folder is None:
            return
        try:
            self.about = stockbackup.load(folder)
            chips = {entry["chip"]: (Path(folder) / entry["name"]).read_bytes() for entry in self.about["files"]}
            program, self.data = chips["program"], chips["data"]
        except (stockbackup.StockBackupError, OSError, KeyError):
            raise RestoreError(DAMAGED)
        if any(len(data) != CHIPS[chip][2] for chip, data in chips.items()):
            raise RestoreError(DAMAGED)
        if self.about.get("hardware_id") != unit or self.about.get("variant") != variant:
            raise RestoreError(NOT_THIS_RADIO)
        firmware = package.maker_firmware(program, variant)
        at = calibration_at(self.data)
        if not firmware or firmware[:16] in (bytes(16), b"\xff" * 16) or at is None:
            raise RestoreError(DAMAGED)
        self.firmware = trimmed(firmware)
        self.calibration = (at, self.data[at:at + SECTOR])

    def file(self, variant):
        """The maker's firmware of the backup, in the form of a file that was selected."""
        version = (known(self.firmware) or ("", None))[0]
        return TytFile(version, variant, "", self.firmware)

    def sector(self, address):
        return b"\xff" * SECTOR if self.data is None else self.data[address:address + SECTOR]


def check_calibration(before, page):
    """`page`: the calibration page that the radio has at the place of the backup."""
    if before.calibration and page != before.calibration[1]:
        raise RestoreError(NOT_THIS_RADIO)


def put_back(writer, before, variant, progress=None, verifying=None):
    """Step 2: the part of Sentinel6 as `before` has it, then the check. `writer`: a
    stubwrite.StubWriter. Only the sectors that are different are written, so it can be done again
    after a stop. Returns the number of sectors that were written."""
    if cablelink.unit_of(writer.hardware_id()) != before.unit:
        raise RestoreError(NOT_SAME_RADIO)
    if before.calibration and writer.sector("data", before.calibration[0]) != before.calibration[1]:
        raise RestoreError(NOT_SAME_RADIO)
    places = stubwrite.own_sectors()
    want = {at: zlib.crc32(before.sector(at)) for at in places}
    others = stubwrite.other_sectors()
    checks = len(places) + len(others)

    def bar(text, whole, done=0):               # it is not full before the step is complete
        return lambda n: progress and progress(done + n, whole * 100 // 99 + 1, text)

    # The write of a sector takes much longer than its check: a fifth of the bar is for the checks.
    now = writer.sums("data", places, bar("Checking the radio", 5 * checks))        # the radio gives checksums, no data
    todo = [at for at in places if now[at] != want[at]]
    if not todo:
        others = []
    kept = writer.sums("data", others, bar("Checking the radio", 5 * checks, len(places)))
    written = bar("Writing radio", 5 * checks, checks)
    for n, at in enumerate(todo, 1):
        writer.write_sector(at, before.sector(at))
        written(n * 4 * checks // len(todo))
    if verifying:
        verifying()
    start = radio_types.TYPES[variant].program[1]
    firmware = range(start, start + len(before.firmware or b""), SECTOR)
    whole = len(places) + len(others) + len(firmware)
    now = writer.sums("data", places, bar("Verifying", whole))
    wrong = [at for at in places if now[at] != want[at]]
    now = writer.sums("data", others, bar("Verifying", whole, len(places)))
    wrong += [at for at in others if now[at] != kept[at]]
    if wrong:
        raise RestoreError("Verification failed at address 0x%06X. Restore the radio again." % wrong[0])
    if before.firmware:
        now = writer.sums("program", firmware, bar("Verifying", whole, len(places) + len(others)))
        if any(value != zlib.crc32(before.firmware[at - start:at - start + SECTOR]) for at, value in now.items()):
            raise RestoreError(NOT_COMPLETE % radio_types.TYPES[variant].maker[0])
    return len(todo)
