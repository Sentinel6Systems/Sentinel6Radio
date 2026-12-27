# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The firmware that Update Firmware and Recover can use: the update packages
(core/package.py) that came with the software, and those that the operator
added.

    included   s6cps/data/firmware/*.s6fw, part of the software
    added      <data folder>/firmware/*.s6fw: imported from a file, or got
               from the Internet (core/release_sources.py: the list of the sources)

Nothing here talks to a radio. The Internet is used only by available() and
get(), and only when the operator asks. The sources are tried in order. A file
from the Internet is used only if its SHA-256 is the one that the release
gives, and only if it is a complete update package that Sentinel6 Systems
signed (core/signature.py). A bad copy: the next source is tried.
"""

import hashlib
import os
import re
from dataclasses import dataclass
from pathlib import Path

from . import package, paths, radio_types
from . import release_sources as rs

INCLUDED = Path(__file__).resolve().parent.parent / "data" / "firmware"
FILE_MAX = 4 * 1024 * 1024          # one update package
INCLUDED_STAYS = "Firmware that comes with Sentinel6 CPS stays in the list."
NAMES = {"5w": "Sentinel6-UV390-%s-5w", "10w": "Sentinel6-UV390-%s-10w", "dm32": "Sentinel6-DM32-%s"}    # the file names


def file_name(version, variant, built=None):
    """The file name of an update package. `built`: for a second build of the same version."""
    return NAMES[variant] % version + ("-%s" % built if built else "") + package.EXT


def named(name):
    """(version, Radio Type) of the file name of a release, or None."""
    for variant in radio_types.OFFERED:
        front, _, back = NAMES[variant].partition("%s")
        found = re.fullmatch(re.escape(front) + r"(\d+(?:\.\d+){1,3})" + re.escape(back + package.EXT), name)
        if found:
            return found.group(1), variant
    return None


DIFFERENT = "%s is not the file that the release gives: the SHA-256 is different. The file is not used."


class FirmwareError(Exception):
    pass


@dataclass
class Item:
    package: object                 # core.package.Package
    included: bool                  # came with the software
    sha256: str                     # of the file

    @property
    def key(self):
        m = self.package.manifest
        return m["variant"], m["version"], m["built"]

    @property
    def test(self):
        """A test firmware: the manifest has "test_only": true. No key: not a test."""
        return self.package.manifest.get("test_only") is True


def folder():
    return paths.home() / "firmware"


def number(version):
    """'1.10.2' to (1, 10, 2), so that versions sort by their numbers. A mark
    after a '-' is not part of the numbers: '1.3.4-TLATE' is (1, 3, 4) too."""
    return tuple(int(part) if part.isdigit() else 0 for part in str(version).split("-")[0].split("."))


def plain(version):
    """A release with no mark after its numbers: it comes before '1.3.4-TLATE'."""
    return "-" not in str(version)


def _files(where):
    try:
        return sorted(p for p in Path(where).iterdir() if p.suffix == package.EXT and p.is_file())
    except OSError:
        return []


def items(variant=None, included=None, added=None):
    """The firmware that can be used, newest first. `variant`: only for this
    Radio Type ("5w" or "10w"). A file that is not a complete update package
    is left out. The same firmware in both folders is given one time."""
    found = {}
    for where, is_included in ((INCLUDED if included is None else included, True),
                               (folder() if added is None else added, False)):
        for path in _files(where):
            try:
                pkg = package.load(path)
            except package.PackageError:
                continue
            item = Item(pkg, is_included, hashlib.sha256(path.read_bytes()).hexdigest())
            found.setdefault(item.key, item)
    return sorted((i for i in found.values() if variant in (None, i.package.variant)),
                  key=lambda i: (number(i.package.version), plain(i.package.version),
                                 i.package.manifest["built"], i.package.variant),
                  reverse=True)


def _keep(data, name, added=None, expected=None):
    """Put the bytes of an update package in the folder of the added firmware. Returns the Item.
    `expected`: the (version, Radio Type) that it must have: a source on the Internet cannot give
    an older firmware under the name of a newer one."""
    where = paths.make_private_dir(folder() if added is None else added)
    tmp = where / (name + ".tmp")
    try:
        tmp.write_bytes(data)
        pkg = package.load(tmp)                     # complete, for a radio that is supported, checksum correct
        m = pkg.manifest
        if expected not in (None, (m["version"], m["variant"])):
            raise FirmwareError(DIFFERENT % name)
        for item in items(included=None, added=where):
            if item.key == (m["variant"], m["version"], m["built"]):
                return item                         # this firmware is in the list already
        final = where / file_name(m["version"], m["variant"])
        if final.exists():                          # the same version, a different build
            final = where / file_name(m["version"], m["variant"], m["built"])
        os.replace(tmp, final)
        return Item(package.load(final), False, hashlib.sha256(data).hexdigest())
    except package.PackageError as e:
        raise FirmwareError(str(e).replace(name + ".tmp", name))
    except OSError as e:
        raise FirmwareError("The firmware cannot be saved in %s: %s" % (where, e))
    finally:
        try:
            tmp.unlink()
        except OSError:
            pass


def import_file(path, added=None):
    """Import Firmware: an update package from a file of the operator. Returns the Item."""
    path = Path(path)
    try:
        data = path.read_bytes()
    except OSError as e:
        raise FirmwareError("%s cannot be opened: %s" % (path.name, e))
    return _keep(data, path.name, added)


def remove(item, added=None):
    """Remove Firmware: delete the copy of one added update package. The file
    that the operator imported from is a different file and stays. Firmware
    that came with the software is refused."""
    where = folder() if added is None else Path(added)
    path = Path(item.package.path)
    try:
        ours = path.parent.resolve() == where.resolve()
    except OSError:
        ours = False
    if item.included or not ours:
        raise FirmwareError(INCLUDED_STAYS)
    try:
        path.unlink()
    except FileNotFoundError:
        pass                                        # not there now: the result is the same
    except OSError as e:
        raise FirmwareError("The firmware cannot be removed from %s: %s" % (where, e))


# -- new firmware from the Internet ----------------------------------------------------

def _packages(source, get):
    """The update packages of one source: [{"name", "version", "variant", "url", "sha256", "size",
    "source"}]. A file with no SHA-256 in its release is left out."""
    out = []
    for files in rs.releases(source, get):
        given = {}
        if any(named(f["name"]) and not f["digest"] for f in files):
            for f in files:
                if f["name"] == rs.SUMS:
                    given = rs.sums(get(f["url"], rs.LIST_MAX).decode("utf-8", "replace"))
        for f in files:
            match, sha = named(f["name"]), f["digest"] or given.get(f["name"])
            if match and sha and (f["size"] is None or 0 < f["size"] <= FILE_MAX):
                out.append({"name": f["name"], "version": match[0], "variant": match[1], "url": f["url"],
                            "sha256": sha, "size": f["size"], "source": source})
    return out


def available(have=None, get=rs.fetch, sources=None):
    """Check for New Firmware: the update packages that are not in the list, newest first, from the first
    source that has update packages. If no source has one: [] when one answered, else FirmwareError."""
    have = items() if have is None else have
    mine = {i.sha256 for i in have}
    errors, empty = [], False
    for source in rs.sources() if sources is None else sources:
        try:
            found = _packages(source, get)
        except rs.NoFiles as e:
            errors.append(e)
            continue
        except rs.SourceError as e:
            errors.append(e)
            continue
        if found:
            new = {}
            for entry in found:
                if entry["sha256"] not in mine:
                    new.setdefault(entry["sha256"], entry)
            return sorted(new.values(), key=lambda e: (number(e["version"]), e["variant"]), reverse=True)
        empty = True
    if empty and all(isinstance(e, rs.NoFiles) for e in errors):
        return []
    raise FirmwareError(rs.problem(errors))


def get(entry, added=None, get=rs.fetch, sources=None):
    """Get one update package that available() gave, and put it in the list. Returns the Item. If its source
    does not give a good copy, the other sources are asked for the file with the same name."""
    first = None
    for one in _copies(entry, get, rs.sources() if sources is None else sources):
        try:
            data = get(one["url"], FILE_MAX)
            if hashlib.sha256(data).hexdigest() != one["sha256"]:
                raise FirmwareError(DIFFERENT % one["name"])
            return _keep(data, one["name"], added, (entry["version"], entry["variant"]))
        except (rs.SourceError, FirmwareError) as e:
            first = first or e
    raise FirmwareError(str(first))


def _copies(entry, get, sources):
    """The entry, then the entries of the other sources for the same file. They are asked only when needed."""
    yield entry
    for source in sources:
        if source != entry.get("source"):
            try:
                found = _packages(source, get)
            except rs.SourceError:
                continue
            yield from (e for e in found if e["name"] == entry["name"])
