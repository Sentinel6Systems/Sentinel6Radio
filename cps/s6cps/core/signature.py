# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The signature of an update package: Ed25519, as RFC 8032 (section 5.1.7) describes it.

Only the check is here. It uses the public key below and no secret, so it does not matter
how long it takes. The private key is never on a user's computer: Sentinel6 Systems signs
each package on its own computer.

What is signed: PURPOSE, then the bytes of manifest.json exactly as they are in the package.
The manifest has the SHA-256 of the complete firmware, and core/package.py compares the
firmware with it, so the signature covers the firmware too.

The program itself is signed in the same way, with its own purpose text (core/cps_update.py): the
signature of a firmware is never the signature of a program.
"""

import hashlib

PURPOSE = b"Sentinel6 update package\x00"
PROGRAM = b"Sentinel6 CPS program\x00"
PUBLIC_KEY = "0acff80013846ec8489d57502fc20542f20722fc4597dc6056fd7fa54bf0b44a"  # of Sentinel6 Systems

P = 2 ** 255 - 19
L = 2 ** 252 + 27742317777372353535851937790883648493       # the order of the base point
D = -121665 * pow(121666, P - 2, P) % P
ROOT = pow(2, (P - 1) // 4, P)                              # a square root of -1


def _point(raw):
    """The point of 32 bytes, as (X, Y, Z, T), or None if they are not the bytes of a point."""
    y = int.from_bytes(raw, "little")
    odd, y = y >> 255, y & (2 ** 255 - 1)
    if y >= P:
        return None
    u, v = (y * y - 1) % P, (D * y * y + 1) % P
    x = u * pow(v, 3, P) * pow(u * pow(v, 7, P), (P - 5) // 8, P) % P
    if v * x * x % P == -u % P:
        x = x * ROOT % P
    if v * x * x % P != u or (x == 0 and odd):
        return None
    if x & 1 != odd:
        x = P - x
    return x, y, 1, x * y % P


def _add(p, q):
    a, b = (p[1] - p[0]) * (q[1] - q[0]) % P, (p[1] + p[0]) * (q[1] + q[0]) % P
    c, d = 2 * p[3] * q[3] * D % P, 2 * p[2] * q[2] % P
    e, f, g, h = b - a, d - c, d + c, b + a
    return e * f % P, g * h % P, f * g % P, e * h % P


def _times(n, p):
    total = (0, 1, 1, 0)
    while n:
        if n & 1:
            total = _add(total, p)
        p, n = _add(p, p), n >> 1
    return total


BASE = _point((4 * pow(5, P - 2, P) % P).to_bytes(32, "little"))


def verify(public_key, message, signature):
    """True if `signature` (64 bytes) is the signature of `message` by the key `public_key` (32 bytes)."""
    if len(public_key) != 32 or len(signature) != 64:
        return False
    key, r = _point(public_key), _point(signature[:32])
    s = int.from_bytes(signature[32:], "little")
    if key is None or r is None or s >= L:
        return False
    k = int.from_bytes(hashlib.sha512(signature[:32] + public_key + message).digest(), "little") % L
    left, right = _times(s, BASE), _add(r, _times(k, key))
    return ((left[0] * right[2] - right[0] * left[2]) % P == 0
            and (left[1] * right[2] - right[1] * left[2]) % P == 0)


def package_ok(manifest, signature):
    """True if Sentinel6 Systems signed the package with this manifest.json (bytes)."""
    return bool(PUBLIC_KEY) and verify(bytes.fromhex(PUBLIC_KEY), PURPOSE + manifest, signature or b"")


def program_ok(statement, signature):
    """True if Sentinel6 Systems signed this statement (bytes) about a file of Sentinel6 CPS."""
    return bool(PUBLIC_KEY) and verify(bytes.fromhex(PUBLIC_KEY), PROGRAM + statement, signature or b"")
