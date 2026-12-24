# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The firmware that Update Firmware and Recover can use: the update packages
(core/package.py) that came with the software, and those that the operator
added.

    included   s6cps/data/firmware/*.s6fw, part of the software
    added      <data folder>/firmware/*.s6fw: imported from a file, or got
               from the releases of the Sentinel6 Systems repository on GitHub

Nothing here talks to a radio. The Internet is used only by available() and
get(), and only when the operator asks: one request for the list of releases,
then one for each file. A file from the Internet is used only if its SHA-256
is the one that the release gives, and only if it is a complete update package
that Sentinel6 Systems signed (core/signature.py).
"""

import hashlib
import json
import os
import re
import urllib.error
import urllib.request
from dataclasses import dataclass
from pathlib import Path

from . import package, paths, radio_types

REPOSITORY = "Sentinel6Systems/Sentinel6Radio"      # its releases hold the update packages
RELEASES = "https://api.github.com/repos/%s/releases?per_page=30" % REPOSITORY
HOSTS = ("https://api.github.com/", "https://github.com/")
INCLUDED = Path(__file__).resolve().parent.parent / "data" / "firmware"
LIST_MAX = 2 * 1024 * 1024          # the list of releases
FILE_MAX = 4 * 1024 * 1024          # one update package
SUMS = "SHA256SUMS"
INCLUDED_STAYS = "Firmware that comes with Sentinel6 CPS stays in the list."
NAME = re.compile(r"^Sentinel6-UV390-(\d+(?:\.\d+){1,3})-(%s)\.s6fw$" % "|".join(radio_types.OFFERED))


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


def _keep(data, name, added=None):
    """Put the bytes of an update package in the folder of the added firmware. Returns the Item."""
    where = paths.make_private_dir(folder() if added is None else added)
    tmp = where / (name + ".tmp")
    try:
        tmp.write_bytes(data)
        pkg = package.load(tmp)                     # complete, for a radio that is supported, checksum correct
        m = pkg.manifest
        for item in items(included=None, added=where):
            if item.key == (m["variant"], m["version"], m["built"]):
                return item                         # this firmware is in the list already
        final = where / ("Sentinel6-UV390-%s-%s%s" % (m["version"], m["variant"], package.EXT))
        if final.exists():                          # the same version, a different build
            final = where / ("Sentinel6-UV390-%s-%s-%s%s" % (m["version"], m["variant"], m["built"], package.EXT))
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


# -- new firmware from the releases on GitHub ------------------------------------------

def fetch(url, most):
    """The bytes at this address. Only the addresses of GitHub are permitted."""
    if not url.startswith(HOSTS):
        raise FirmwareError("The address %s is not an address of GitHub." % url)
    request = urllib.request.Request(url, headers={"User-Agent": "Sentinel6-CPS",
                                                   "Accept": "application/vnd.github+json, application/octet-stream"})
    try:
        with urllib.request.urlopen(request, timeout=20) as reply:
            data = reply.read(most + 1)
    except (urllib.error.URLError, OSError, ValueError) as e:
        raise FirmwareError("GitHub did not answer: %s" % getattr(e, "reason", e))
    if len(data) > most:
        raise FirmwareError("The answer from GitHub is too large.")
    return data


def _sums(text):
    """{file name: sha256} from the text of a SHA256SUMS file."""
    found = {}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 2 and re.fullmatch(r"[0-9a-fA-F]{64}", parts[0]):
            found[parts[1].lstrip("*")] = parts[0].lower()
    return found


def available(have=None, get=fetch):
    """Check for New Firmware: the update packages in the releases on GitHub
    that are not in the list. Each is {"name", "version", "variant", "url",
    "sha256", "size"}, newest first. A file with no SHA-256 in its release is
    left out."""
    have = items() if have is None else have
    mine = {i.sha256 for i in have}
    try:
        releases = json.loads(get(RELEASES, LIST_MAX).decode("utf-8"))
        if not isinstance(releases, list):
            raise ValueError
    except (ValueError, UnicodeDecodeError):
        raise FirmwareError("The answer from GitHub is not a list of releases.")
    found = {}
    for release in releases:
        if not isinstance(release, dict) or release.get("draft"):
            continue
        assets = [a for a in release.get("assets") or [] if isinstance(a, dict)]
        sums = {}
        for asset in assets:
            if asset.get("name") == SUMS and asset.get("browser_download_url"):
                sums = _sums(get(asset["browser_download_url"], LIST_MAX).decode("utf-8", "replace"))
        for asset in assets:
            name, url = str(asset.get("name") or ""), asset.get("browser_download_url")
            match = NAME.match(name)
            digest = str(asset.get("digest") or "")
            sha = digest[7:].lower() if digest.startswith("sha256:") else sums.get(name)
            if not match or not url or not sha or sha in mine or sha in found:
                continue
            if not isinstance(asset.get("size"), int) or not 0 < asset["size"] <= FILE_MAX:
                continue
            found[sha] = {"name": name, "version": match.group(1), "variant": match.group(2), "url": url,
                          "sha256": sha, "size": asset["size"]}
    return sorted(found.values(), key=lambda e: (number(e["version"]), e["variant"]), reverse=True)


def get(entry, added=None, get=fetch):
    """Get one update package that available() gave, and put it in the list. Returns the Item."""
    data = get(entry["url"], FILE_MAX)
    if hashlib.sha256(data).hexdigest() != entry["sha256"]:
        raise FirmwareError("%s is not the file that the release gives: the SHA-256 is different. "
                            "The file is not used." % entry["name"])
    return _keep(data, entry["name"], added)
