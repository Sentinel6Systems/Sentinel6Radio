# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Backups: every part is read from the radio twice, the two reads are
compared, and only identical reads are saved.

A backup is a folder:
    <backups>/id-<radio id>-<unit>/<date>-<time>/
        backup.json          what was read, from which radio, with checksums
        flash-first-1mb.bin  (or flash-full.bin)
        factory-data.bin

The files hold the radio's stored keys in wrapped form, so they are private:
readable by their owner only, and never shown or put in a repository.

This module knows nothing about a radio type. The device layer hands it a
list of parts, each with a function that reads it.
"""

import hashlib
import json
import os
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path

from .. import APP_NAME, __version__
from . import model, paths

MANIFEST = "backup.json"


class BackupError(Exception):
    pass


@dataclass
class Part:
    name: str            # file name
    what: str            # plain description
    size: int            # bytes
    read: object         # read(report) -> bytes; report(bytes_done) is optional to call
    start: int = 0       # address in the radio the part starts at
    identity: bool = False   # True: this part is what the unit fingerprint is made of
    not_read: tuple = ()     # address ranges (first, last) the radio never gives: 0xFF in the file


@dataclass
class Result:
    folder: Path
    manifest: dict
    data: dict           # file name -> bytes, as saved
    out_of_service: bool = False    # True: the backup is complete, but the radio did not get the end of the session


def differences(a, b, block=4096):
    """Address ranges (start, end) in which two reads differ, in whole blocks."""
    out = []
    for at in range(0, max(len(a), len(b)), block):
        if a[at:at + block] != b[at:at + block]:
            if out and out[-1][1] == at:
                out[-1] = (out[-1][0], at + block)
            else:
                out.append((at, at + block))
    return out


def folder_name(ident):
    return "id-%s-%s" % (ident.radio_id if ident.radio_id is not None else "none",
                         ident.unit or "nounit")


def take(ident, parts, root=None, kind="first-1mb", progress=None, now=None):
    """Read every part twice, compare, save. Returns a Result.

    progress(done, total, text) is called often; done and total are bytes
    over both reads. Nothing is saved unless every part read the same twice
    and the factory data still gives the fingerprint the radio was
    identified with (so the radio was not swapped on the way)."""
    if getattr(ident, "locked", False):         # a wiped radio holds random data: not a backup
        raise BackupError(model.NO_CODEPLUG)
    root = Path(root) if root else paths.backups()
    total = 2 * sum(p.size for p in parts)
    done = 0
    data = {}

    def reader(part, pass_no):
        def report(n):
            if progress:
                progress(done + n, total, "Reading %s, copy %d of 2" % (part.what, pass_no))
        return report

    for part in parts:
        reads = []
        for pass_no in (1, 2):
            got = part.read(reader(part, pass_no))
            if len(got) != part.size:
                raise BackupError("%s: %d bytes were read, but %d bytes are necessary. No backup was saved."
                                  % (part.what, len(got), part.size))
            done += part.size
            if progress:
                progress(done, total, "Reading %s, copy %d of 2" % (part.what, pass_no))
            reads.append(got)
        if reads[0] != reads[1]:
            ranges = differences(reads[0], reads[1])
            where = ", ".join("0x%06x-0x%06x" % (part.start + a, part.start + b - 1) for a, b in ranges[:4])
            raise BackupError("Verification failed (%s). The 2 copies are not identical (%d place%s: %s%s). "
                              "No backup was saved. Make sure that the programming cable is connected. Then perform the "
                              "Backup again."
                              % (part.what, len(ranges), "" if len(ranges) == 1 else "s", where,
                                 ", ..." if len(ranges) > 4 else ""))
        if part.identity and ident.unit:
            if hashlib.sha256(reads[0]).hexdigest()[:len(ident.unit)] != ident.unit:
                raise BackupError("This radio is not the radio that was identified. Do not connect a "
                                  "different radio during a backup. No backup was saved.")
        data[part.name] = reads[0]

    now = now or datetime.now()
    manifest = {
        "format": 1,
        "program": "%s %s" % (APP_NAME, __version__),
        "taken": now.isoformat(timespec="seconds"),
        "kind": kind,
        "read_twice": True,
        "radio": {k: v for k, v in ident.to_dict().items() if k not in ("notes", "problems")},
        "files": [dict({"name": p.name, "what": p.what, "start": p.start, "bytes": p.size,
                        "sha256": hashlib.sha256(data[p.name]).hexdigest()},
                       **({"not_read": ["0x%06X-0x%06X" % r for r in p.not_read]} if p.not_read else {}))
                  for p in parts],
    }

    target = root / folder_name(ident) / now.strftime("%Y-%m-%d-%H%M%S")
    first, n = target, 1
    while target.exists():                 # a second backup in the same second: -2, -3, ...
        n += 1
        target = first.with_name("%s-%d" % (first.name, n))
    partial = target.with_name(target.name + ".partial")
    paths.make_private_dir(root)
    paths.make_private_dir(partial.parent)
    paths.make_private_dir(partial)
    try:
        for p in parts:
            paths.write_private(partial / p.name, data[p.name])
        paths.write_private(partial / MANIFEST,
                            (json.dumps(manifest, indent=2) + "\n").encode("utf-8"))
        os.replace(partial, target)       # a folder without ".partial" is a complete backup
    except OSError as e:
        raise BackupError("Unable to save the backup in %s: %s" % (target, e))
    return Result(target, manifest, data)


def read_once(parts, progress=None):
    """Read the parts of the radio's memory one time, to display them.
    Nothing is saved. The factory data is not read: it is not displayed.
    Returns {name of the part: its bytes}."""
    parts = [p for p in parts if not p.identity]
    total = sum(p.size for p in parts)
    done = 0
    data = {}
    for part in parts:
        def report(n, part=part, done=done):
            if progress:
                progress(done + n, total, "Reading %s" % part.what)
        got = part.read(report)
        if len(got) != part.size:
            raise BackupError("%s: %d bytes were read, but %d bytes are necessary. Make sure that the "
                              "programming cable is connected. Then read the radio again."
                              % (part.what, len(got), part.size))
        done += part.size
        data[part.name] = got
    return data


def load(folder):
    """A saved backup, checked against its own checksums."""
    folder = Path(folder)
    try:
        manifest = paths.read_json(folder / MANIFEST)
    except ValueError as e:
        raise BackupError("Unable to read the backup %s. %s" % (folder, e))
    except OSError as e:
        raise BackupError("%s is not a Sentinel6 CPS backup: %s" % (folder, e))
    data = {}
    for f in manifest.get("files", []):
        try:
            raw = (folder / f["name"]).read_bytes()
        except OSError as e:
            raise BackupError("The backup does not contain %s: %s" % (f["name"], e))
        if len(raw) != f["bytes"] or hashlib.sha256(raw).hexdigest() != f["sha256"]:
            raise BackupError("This backup is damaged: %s does not match its checksum." % f["name"])
        data[f["name"]] = raw
    return Result(folder, manifest, data)


def find(root=None, unit=None):
    """Complete backups, newest first. With `unit`, of that radio only."""
    root = Path(root) if root else paths.backups()
    out = []
    if not root.is_dir():
        return out
    for manifest in root.glob("*/*/" + MANIFEST):
        if manifest.parent.name.endswith(".partial"):
            continue
        try:
            m = json.loads(manifest.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            continue
        if unit is None or m.get("radio", {}).get("unit") == unit:
            out.append((m.get("taken", ""), manifest.parent, m))
    out.sort(key=lambda t: t[0], reverse=True)
    return [(folder, m) for _, folder, m in out]
