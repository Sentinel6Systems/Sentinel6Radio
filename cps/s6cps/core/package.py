# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The update package: one file that holds a Sentinel6 firmware release, ready
to send to a radio in Firmware Update mode.

A package is a zip file (extension .s6fw) with three members:

    manifest.json   what the firmware is (see FIELDS)
    manifest.sig    the signature of Sentinel6 Systems, 64 bytes (core/signature.py)
    firmware.bin    the firmware exactly as the radio receives it

A package with no correct signature is refused, wherever it comes from.

It is made on the firmware side, where the firmware is enciphered. This
software holds no cipher key and no voice codec.

Format 2 is a package with no voice codec in it. firmware.bin has zeros where
the codec goes, and the manifest has one more field and the zip one more member:

    "codec": {"offset", "bytes"     the area in firmware.bin
              "donor_sha256"        the file of the radio manufacturer that holds the codec
              "donor_offset"}       where the codec is in that file
    codec-mask.bin                  MASK bytes: the codec bytes of that file, each
                                    combined (XOR) with the mask byte of its place in
                                    firmware.bin, are the bytes that the radio receives

"sha256" and "bytes" are those of the complete firmware, so with_codec() can
verify the result to the last bit. core/codec.py finds the file.

Format 1 is a package that is complete as it is. It holds the manufacturer's
codec in enciphered form, so it is private, like a backup.
"""

import hashlib
import json
import zipfile
from dataclasses import dataclass
from pathlib import Path

from . import radio_types, signature
from .model import RADIO_TYPE as WORDS     # "UV390 5W"

EXT = ".s6fw"
FORMAT = 2                         # what make() writes for a package with no codec
FORMATS = (1, 2)
MASK = 1024
CODEC_FIELDS = ("offset", "bytes", "donor_sha256", "donor_offset")
FIRMWARE = "Sentinel6 firmware"
BASE = 0x0800C000                  # where the firmware starts in the radio's processor
LIMIT = 0x08100000 - BASE          # the largest firmware that fits
VARIANTS = radio_types.OFFERED
FIELDS = ("format", "firmware", "version", "variant", "radio_type", "platform_code",
          "revision", "built", "base", "bytes", "sha256")


class PackageError(Exception):
    pass


@dataclass
class Package:
    path: Path
    manifest: dict
    data: bytes                    # firmware.bin; the complete firmware only if `complete`
    mask: bytes = None             # codec-mask.bin (format 2)
    complete: bool = True          # False until with_codec() added the voice codec

    @property
    def codec(self):
        """Where the voice codec goes and which file it comes from; None for format 1."""
        return self.manifest.get("codec")

    def with_codec(self, donor):
        """This package with the voice codec from `donor` (the bytes of the
        file that the manifest names). The result is verified."""
        if self.complete:
            return self
        c = self.codec
        if hashlib.sha256(donor).hexdigest() != c["donor_sha256"] or len(donor) < c["donor_offset"] + c["bytes"]:
            raise PackageError("The voice codec file is not the file that %s names." % self.path.name)
        start, source, mask = c["offset"], c["donor_offset"], self.mask
        part = bytes(donor[source + j] ^ mask[(start + j) % MASK] for j in range(c["bytes"]))
        data = self.data[:start] + part + self.data[start + c["bytes"]:]
        if hashlib.sha256(data).hexdigest() != self.manifest["sha256"]:
            raise PackageError("The firmware in %s with the voice codec does not match its checksum. "
                               "The firmware is not used." % self.path.name)
        return Package(self.path, self.manifest, data, mask, True)

    @property
    def variant(self):
        return self.manifest["variant"]

    @property
    def version(self):
        return self.manifest["version"]

    @property
    def text(self):
        """'Sentinel6 firmware 1.0.0, UV390 5W'"""
        return "%s %s, %s" % (FIRMWARE, self.version, WORDS[self.variant])

    def build_entry(self):
        """This release, in the form the list of known releases uses."""
        m = self.manifest
        return {"platform_code": m["platform_code"], "revision": m["revision"], "variant": m["variant"],
                "version": m["version"], "built": m["built"]}


def manifest_for(data, version, variant, revision, built, platform_code=6):
    if variant not in VARIANTS:
        raise PackageError("The Firmware Type must be 5w or 10w.")
    return {"format": 1, "firmware": FIRMWARE, "version": version, "variant": variant,
            "radio_type": radio_types.TYPES[variant].radio_type, "platform_code": platform_code,
            "revision": revision, "built": built, "base": BASE, "bytes": len(data),
            "sha256": hashlib.sha256(data).hexdigest()}


def _write_manifest(z, manifest, sign):
    """manifest.json and, with `sign` (bytes -> signature), manifest.sig."""
    text = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8")
    z.writestr("manifest.json", text)
    if sign is not None:
        z.writestr("manifest.sig", sign(text))


def make(path, data, version, variant, revision, built, platform_code=6, sign=None):
    """Write a package. Used by the tests; the firmware side writes the same form."""
    manifest = manifest_for(data, version, variant, revision, built, platform_code)
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        _write_manifest(z, manifest, sign)
        z.writestr("firmware.bin", data)
    return manifest


def make_without_codec(path, data, mask, codec, version, variant, revision, built, platform_code=6,
                       sign=None):
    """Write a format 2 package. `data` is the complete firmware as the radio
    receives it; its codec area is replaced with zeros in the file. `codec` has
    the CODEC_FIELDS. Used by the tests; the firmware side writes the same form."""
    manifest = manifest_for(data, version, variant, revision, built, platform_code)
    manifest.update(format=2, codec={k: codec[k] for k in CODEC_FIELDS})
    start, n = codec["offset"], codec["bytes"]
    stored = data[:start] + bytes(n) + data[start + n:]
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        _write_manifest(z, manifest, sign)
        z.writestr("firmware.bin", stored)
        z.writestr("codec-mask.bin", mask)
    return manifest


def _codec_ok(manifest, data, mask):
    c = manifest.get("codec")
    if not isinstance(c, dict) or any(not isinstance(c.get(k), int) or c[k] < 0 for k in ("offset", "bytes",
                                                                                         "donor_offset")):
        return False
    if not (isinstance(c.get("donor_sha256"), str) and len(c["donor_sha256"]) == 64):
        return False
    if mask is None or len(mask) != MASK or c["bytes"] == 0 or c["offset"] + c["bytes"] > len(data):
        return False
    return data[c["offset"]:c["offset"] + c["bytes"]].count(0) == c["bytes"]


MANIFEST_MAX = 64 * 1024
TYPES = {"format": int, "firmware": str, "version": str, "variant": str, "radio_type": str,
         "platform_code": int, "revision": (int, str), "built": str, "base": int, "bytes": int, "sha256": str}


def _member(z, name, most):
    """One member of the zip, read only if it is not larger than `most` bytes."""
    if z.getinfo(name).file_size > most:
        raise ValueError("too large")
    with z.open(name) as f:
        got = f.read(most + 1)
    if len(got) > most:
        raise ValueError("too large")
    return got


def _types_ok(manifest):
    for name, kind in TYPES.items():
        value = manifest[name]
        if isinstance(value, bool) or not isinstance(value, kind):
            return False
    sha = manifest["sha256"]
    return len(sha) == 64 and all(c in "0123456789abcdef" for c in sha)


def load(path):
    """Open a package and verify it. Raises PackageError with a plain reason."""
    path = Path(path)
    try:
        with zipfile.ZipFile(path) as z:
            text = _member(z, "manifest.json", MANIFEST_MAX)
            manifest = json.loads(text.decode("utf-8"))
            signed = _member(z, "manifest.sig", 64) if "manifest.sig" in z.namelist() else None
            data = _member(z, "firmware.bin", LIMIT)
            mask = _member(z, "codec-mask.bin", MASK) if "codec-mask.bin" in z.namelist() else None
    except (OSError, KeyError, ValueError, RuntimeError, NotImplementedError, zipfile.BadZipFile):
        raise PackageError("%s is not an update package." % path.name)
    if not isinstance(manifest, dict):
        raise PackageError("%s is not an update package." % path.name)
    missing = [k for k in FIELDS if k not in manifest]
    if missing:
        raise PackageError("%s is not a complete update package (%s is not in it)." % (path.name, ", ".join(missing)))
    if not _types_ok(manifest):
        raise PackageError("%s is not a complete update package (a value in it is not correct)." % path.name)
    if manifest["format"] not in FORMATS or manifest["firmware"] != FIRMWARE:
        raise PackageError("%s is not a Sentinel6 firmware update package." % path.name)
    if not signature.package_ok(text, signed):
        raise PackageError("%s is not signed by Sentinel6 Systems. The firmware is not used." % path.name)
    if manifest["variant"] not in VARIANTS \
            or manifest["radio_type"] != radio_types.TYPES[manifest["variant"]].radio_type:
        raise PackageError("%s is for a radio type that is not supported." % path.name)
    if manifest["base"] != BASE or not 0x1000 <= len(data) <= LIMIT:
        raise PackageError("The firmware in %s does not have a correct size or address." % path.name)
    without_codec = manifest["format"] == 2
    if without_codec and not _codec_ok(manifest, data, mask):
        raise PackageError("%s is not a complete update package (the data for the voice codec is not correct)."
                           % path.name)
    if len(data) != manifest["bytes"] or (not without_codec
                                          and hashlib.sha256(data).hexdigest() != manifest["sha256"]):
        raise PackageError("%s is damaged: the firmware does not match its checksum." % path.name)
    if not (isinstance(manifest["built"], str) and len(manifest["built"]) == 14 and manifest["built"].isdigit()):
        raise PackageError("%s does not give the date of its firmware." % path.name)
    return Package(path, manifest, data, mask, not without_codec)
