# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The backup of a radio on a programming cable that still has the firmware of its maker (DM32):
both memory chips whole, each read two times, saved only if the 2 copies are identical.

It is the Pre-S6 Backup of such a radio, in the same place as that of a UV390 (core.oem.folder()).
It holds the maker's firmware with its voice codec, the calibration and all data of the radio:
it is private, and it is key material.

How the chips are read is not here. `reader.read(chip, report)` gives the bytes of "program" or
"data"; report(done) is told the bytes so far. The reader for a DM32 uses the start program of the
radio's processor, where the maker's firmware does not run: that firmware changes some pages at
each power-on, so 2 reads through it are not identical.
"""

import hashlib
import json
import os
import re
from datetime import datetime
from pathlib import Path

from .. import APP_NAME, __version__
from . import oem, oglink, paths, radio_types

FORMAT = "s6cps-stock-backup-1"
DESCRIPTION = "stock-backup.json"
CHIPS = (("program", "program-chip.bin"), ("data", "data-chip.bin"))
DATA_SIZE = 0x1000000               # 16 MB
NOT_IDENTICAL = oem.NOT_IDENTICAL


class StockBackupError(Exception):
    pass


def sizes(variant):
    return {"program": radio_types.TYPES[variant].program[0], "data": DATA_SIZE}


def take(name, variant, reader, root=None, progress=None, now=None):
    """Read each chip two times, compare, save. Returns the folder. Nothing is saved unless all
    copies are complete and identical. Nothing is written to the radio."""
    wrong = oem.name_problem(name)
    if wrong:
        raise StockBackupError(wrong)
    size = sizes(variant)
    # One bar for all: each chip is read, then compared with the radio's check values. That takes about a
    # fifth of the time of the read. The last part of the bar is for the end: it is not full before the backup is saved.
    parts = {chip: size[chip] + size[chip] // 5 for chip in size}
    total, done, kept = 2 * sum(parts.values()) * 100 // 99, 0, {}
    for turn in (1, 2):
        for chip, _ in CHIPS:
            def report(n, checked=None, at=done, turn=turn):
                if progress:
                    progress(at + n + (checked or 0) // 5, total,
                             "Reading radio (%d of 2)" % turn if checked is None else "Checking the radio")
            try:
                data = reader.read(chip, report)
            except (StockBackupError, oglink.Canceled):
                raise
            except Exception as e:
                raise StockBackupError("Unable to read the radio: %s. %s" % (str(e).rstrip("."), oem.NOT_WRITTEN))
            if len(data) != size[chip]:
                raise StockBackupError("Unable to read the radio: the data is not complete. " + oem.NOT_WRITTEN)
            if kept.setdefault(chip, data) != data:
                raise StockBackupError(NOT_IDENTICAL)
            done += parts[chip]
    taken = now or datetime.now()
    root = Path(root) if root else oem.folder()
    paths.make_private_dir(root)
    target = root / ("%s-%s" % (re.sub(r"[^A-Za-z0-9_-]+", "-", name).strip("-") or "radio",
                                taken.strftime("%Y-%m-%d-%H%M%S")))
    partial = target.with_name(target.name + ".partial")
    paths.make_private_dir(partial)
    for chip, file in CHIPS:
        paths.write_private(partial / file, kept[chip])
    description = {
        "format": FORMAT, "program": "%s %s" % (APP_NAME, __version__),
        "taken": taken.isoformat(timespec="seconds"), "name": name, "variant": variant, "read_twice": True,
        "files": [{"name": file, "chip": chip, "size": len(kept[chip]),
                   "sha256": hashlib.sha256(kept[chip]).hexdigest()} for chip, file in CHIPS],
    }
    paths.write_private(partial / DESCRIPTION, json.dumps(description, indent=2).encode("utf-8"))
    os.replace(partial, target)
    return target


def load(target):
    """The description of a saved backup, with its files checked against their checksums."""
    target = Path(target)
    try:
        description = paths.read_json(target / DESCRIPTION)
    except ValueError as e:
        raise StockBackupError("Unable to read the backup %s. %s" % (target, e))
    except OSError as e:
        raise StockBackupError("%s is not a backup of a radio with the firmware of its maker: %s" % (target, e))
    if not isinstance(description, dict) or description.get("format") != FORMAT:
        raise StockBackupError("%s is not a backup of a radio with the firmware of its maker." % target)
    for entry in description.get("files", []):
        try:
            data = (target / entry["name"]).read_bytes()
        except OSError as e:
            raise StockBackupError("The backup %s is not complete: %s" % (target, e))
        if len(data) != entry["size"] or hashlib.sha256(data).hexdigest() != entry["sha256"]:
            raise StockBackupError("The backup %s is damaged: %s is not the file that was saved."
                                   % (target, entry["name"]))
    return description


def add_unit(target, unit, firmware=None):
    """After the first start with the Sentinel6 firmware: the Hardware ID of the radio goes into its
    backup, so that Restore to OEM Firmware finds the backup of the connected radio."""
    target = Path(target)
    description = load(target)
    if description.get("hardware_id"):
        return description
    description["hardware_id"] = unit
    if firmware:
        description["installed"] = firmware
    fresh = target / (DESCRIPTION + ".new")
    fresh.unlink(missing_ok=True)
    paths.write_private(fresh, json.dumps(description, indent=2).encode("utf-8"))
    os.replace(fresh, target / DESCRIPTION)
    return description


def program_of(target):
    """The program chip of a saved backup: the file that holds the voice codec of that radio."""
    load(target)
    return (Path(target) / CHIPS[0][1]).read_bytes()
