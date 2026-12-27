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

Format 3 is a package for a radio whose voice codec comes from the radio itself (DM32): from the
backup of its program chip, taken before the install, or from the firmware file of its maker.
firmware.bin has zeros where the codec bytes go, and the manifest has:

    "codec": {"pieces": [[offset, source, bytes], ...]}
                                    `bytes` bytes at `offset` in firmware.bin are the bytes at
                                    `source` in the maker's firmware; both count from the start
                                    of the firmware space

There is no mask and no name of a file: the result is right if it has the "sha256" of the manifest.
maker_firmware() gives the maker's firmware from a backup of the program chip or from the maker's file.

Format 1 is a package that is complete as it is. It holds the manufacturer's
codec in enciphered form, so it is private, like a backup.
"""

import hashlib
import json
import zipfile
import zlib
from dataclasses import dataclass
from pathlib import Path

from . import radio_types, signature
from .model import RADIO_TYPE as WORDS     # "UV390 5W"

EXT = ".s6fw"
FORMAT = 2                         # what make() writes for a package with no codec
FORMATS = (1, 2, 3)
MAKER_HEADER = 0x100               # the firmware file of a maker: the loader's name, then the firmware here
MASK = 1024
CODEC_FIELDS = ("offset", "bytes", "donor_sha256", "donor_offset")
FIRMWARE = "Sentinel6 firmware"
LIMIT = max(t.limit for t in radio_types.TYPES.values())   # the largest firmware of any Radio Type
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
        if self.manifest["format"] == 3:
            data = bytearray(self.data)
            for offset, source, n in c["pieces"]:
                if source + n > len(donor):
                    raise PackageError("The voice codec is not in this file. The firmware is not used.")
                data[offset:offset + n] = donor[source:source + n]
            if hashlib.sha256(data).hexdigest() != self.manifest["sha256"]:
                raise PackageError("The firmware in %s with the voice codec does not match its checksum. "
                                   "The firmware is not used." % self.path.name)
            if not _release(data):
                raise PackageError(NOT_RELEASE % self.path.name)
            return Package(self.path, self.manifest, bytes(data), None, True)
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


def manifest_for(data, version, variant, revision, built, platform_code=None):
    if variant not in VARIANTS:
        raise PackageError("The Firmware Type must be %s." % " or ".join(VARIANTS))
    if platform_code is None:
        platform_code = radio_types.TYPES[variant].number
    return {"format": 1, "firmware": FIRMWARE, "version": version, "variant": variant,
            "radio_type": radio_types.TYPES[variant].radio_type, "platform_code": platform_code,
            "revision": revision, "built": built, "base": radio_types.TYPES[variant].base, "bytes": len(data),
            "sha256": hashlib.sha256(data).hexdigest()}


def _write_manifest(z, manifest, sign):
    """manifest.json and, with `sign` (bytes -> signature), manifest.sig."""
    text = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8")
    z.writestr("manifest.json", text)
    if sign is not None:
        z.writestr("manifest.sig", sign(text))


def make(path, data, version, variant, revision, built, platform_code=None, sign=None):
    """Write a package. Used by the tests; the firmware side writes the same form."""
    manifest = manifest_for(data, version, variant, revision, built, platform_code)
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        _write_manifest(z, manifest, sign)
        z.writestr("firmware.bin", data)
    return manifest


def make_without_codec(path, data, mask, codec, version, variant, revision, built, platform_code=None,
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


def maker_firmware(data, variant):
    """The firmware of the maker, from the start of the firmware space: `data` is a backup of the
    program chip of a radio of this Radio Type, or the firmware file of its maker. None: neither."""
    radio = radio_types.TYPES[variant]
    if radio.loader and data.startswith(radio.loader) and len(data) > MAKER_HEADER:
        return data[MAKER_HEADER:]
    if radio.program and len(data) == radio.program[0]:
        return data[radio.program[1]:]
    return None


def _pieces_ok(manifest, data):
    c = manifest.get("codec")
    pieces = c.get("pieces") if isinstance(c, dict) else None
    if not isinstance(pieces, list) or not pieces or len(pieces) > 16:
        return False
    end = 0
    for piece in pieces:
        if not (isinstance(piece, list) and len(piece) == 3
                and all(isinstance(v, int) and not isinstance(v, bool) and v >= 0 for v in piece)):
            return False
        offset, _, n = piece
        if n == 0 or offset < end or offset + n > len(data) or data[offset:offset + n].count(0) != n:
            return False
        end = offset + n
    return True


def make_with_pieces(path, data, pieces, version, variant, revision, built, sign=None):
    """Write a format 3 package. `data` is the complete firmware; the `pieces` ([offset, source,
    bytes]) are replaced with zeros in the file. Used by the tests; the firmware side writes the same form."""
    manifest = manifest_for(data, version, variant, revision, built)
    manifest.update(format=3, codec={"pieces": [list(piece) for piece in pieces]})
    stored = bytearray(data)
    for offset, _, n in pieces:
        stored[offset:offset + n] = bytes(n)
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        _write_manifest(z, manifest, sign)
        z.writestr("firmware.bin", bytes(stored))
    return manifest


def _codec_ok(manifest, data, mask):
    if manifest["format"] == 3:
        return _pieces_ok(manifest, data)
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


# A DM32 firmware says what it was built for, one time: "S6-PROFILE=RELEASE;" or "S6-PROFILE=BENCH;" (a
# build for the workbench, with the debug link). Only a release build is installed, and the manifest of
# its package must not say BENCH. There is no way around this in the program.
RELEASE = "RELEASE"
PROFILE_MARK = b"S6-PROFILE="
NOT_RELEASE = "%s is not a Sentinel6 firmware update package."


def _release(data):
    at = data.find(PROFILE_MARK)
    return at >= 0 and data.count(PROFILE_MARK) == 1 and data[at:at + 19] == PROFILE_MARK + b"RELEASE;"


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
    except (OSError, KeyError, ValueError, RuntimeError, NotImplementedError, zipfile.BadZipFile, zlib.error):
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
    radio = radio_types.TYPES[manifest["variant"]]
    if manifest["base"] != radio.base or not 0x1000 <= len(data) <= radio.limit:
        raise PackageError("The firmware in %s does not have a correct size or address." % path.name)
    without_codec = manifest["format"] in (2, 3)
    if manifest["format"] == (2 if radio.program else 3):      # each Radio Type has one way to get its codec
        raise PackageError("%s is not a complete update package (the data for the voice codec is not correct)."
                           % path.name)
    if without_codec and not _codec_ok(manifest, data, mask):
        raise PackageError("%s is not a complete update package (the data for the voice codec is not correct)."
                           % path.name)
    if len(data) != manifest["bytes"] or (not without_codec
                                          and hashlib.sha256(data).hexdigest() != manifest["sha256"]):
        raise PackageError("%s is damaged: the firmware does not match its checksum." % path.name)
    if not (isinstance(manifest["built"], str) and len(manifest["built"]) == 14 and manifest["built"].isdigit()):
        raise PackageError("%s does not give the date of its firmware." % path.name)
    if radio.program and (manifest.get("profile", RELEASE) != RELEASE or not _release(data)):
        raise PackageError(NOT_RELEASE % path.name)
    return Package(path, manifest, data, mask, not without_codec)
