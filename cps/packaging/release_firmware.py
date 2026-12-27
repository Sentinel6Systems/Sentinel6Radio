# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The firmware that goes in a release of the program: one signed update package for each Radio Type, the same
files as on the Releases page. packaging/s6cps.spec stops the build if this is not so.

S6_RELEASE names the folder with the files for the Releases page. A build with no update packages does not need
it: that program has no firmware in its list."""

import hashlib
import io
import json
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from s6cps.core import firmware, package, radio_types       # noqa: E402
from s6cps.devices import tyt_og                            # noqa: E402

INCLUDED = ROOT / "s6cps" / "data" / "firmware"


def about(data):
    """The manifest of an update package, or None if these bytes are something else."""
    if data[:2] != b"PK":
        return None
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            m = json.loads(z.read("manifest.json"))
        return m if {"variant", "version", "built"} <= set(m) else None
    except (KeyError, TypeError, ValueError, zipfile.BadZipFile):
        return None


def line(manifest, data):
    """One update package in words."""
    return "%s %s, built %s, SHA-256 %s" % (radio_types.NAMES.get(manifest["variant"], manifest["variant"]),
                                            manifest["version"], manifest["built"], hashlib.sha256(data).hexdigest())


def listed(manifest):
    """Does the program know this build? A withdrawn build is not in its list."""
    return any(all(b[k] == manifest[k] for k in ("variant", "version", "built")) for b in tyt_og.load_builds())


def one_each(manifests):
    """What is wrong with this set: not exactly one update package for each Radio Type."""
    have = [m["variant"] for m in manifests]
    return ["%d update packages for %s, not 1" % (have.count(v), radio_types.NAMES.get(v, v))
            for v in sorted(set(have) | set(radio_types.OFFERED)) if have.count(v) != 1]


def problems(included=INCLUDED, release=None):
    """What is wrong with the update packages in the source folder, before a build. []: go on."""
    files = {p.name: p for p in sorted(Path(included).iterdir()) if p.suffix.lower() == package.EXT}
    if release is None:
        return ["There are update packages in %s, but S6_RELEASE does not name the release folder" % included] if files else []
    release = Path(release)
    theirs = {p.name: p for p in release.iterdir() if p.suffix.lower() == package.EXT} if release.is_dir() else {}
    found, manifests = [], []
    for name, path in files.items():
        try:
            m = package.load(path).manifest             # complete, and signed by Sentinel6 Systems
        except package.PackageError as e:
            found.append(str(e))
            continue
        manifests.append(m)
        if name != firmware.file_name(m["version"], m["variant"]):
            found.append("%s: holds %s for %s" % (name, m["version"], m["variant"]))
        if m.get("test_only"):
            found.append("%s: a test firmware" % name)
        if not listed(m):
            found.append("%s: the build %s is not in firmware_builds.json" % (name, m["built"]))
        if name not in theirs:
            found.append("%s: not in the release folder" % name)
        elif theirs[name].read_bytes() != path.read_bytes():
            found.append("%s: not the same file as in the release folder" % name)
    found += ["%s: in the release folder, but not in the program" % name for name in sorted(set(theirs) - set(files))]
    return found + one_each(manifests)


def check(release):
    """For the build: stop, or show what goes in."""
    found = problems(release=release or None)
    if found:
        sys.exit("The build stops. The firmware is not correct:\n  " + "\n  ".join(found))
    inside = sorted(INCLUDED.glob("*" + package.EXT))
    print("Firmware in this program: %s" % (len(inside) or "none. This program is not for a release."))
    for path in inside:
        data = path.read_bytes()
        print("  " + line(about(data), data))
