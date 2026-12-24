# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Signs the update packages of the tests with a key that is made up for them. Importing
this module makes the CPS accept that key; RELEASE_KEY is the real public key."""

import hashlib

from s6cps.core import signature as sig

RELEASE_KEY = sig.PUBLIC_KEY
SEED = hashlib.sha256(b"a made-up key for the tests").digest()


def _bytes(point):
    z = pow(point[2], sig.P - 2, sig.P)
    x, y = point[0] * z % sig.P, point[1] * z % sig.P
    return (y | (x & 1) << 255).to_bytes(32, "little")


def _secret(seed):
    h = hashlib.sha512(seed).digest()
    return int.from_bytes(h[:32], "little") & (2 ** 254 - 8) | 2 ** 254, h[32:]


def public(seed):
    return _bytes(sig._times(_secret(seed)[0], sig.BASE))


def ed25519(seed, message):
    a, prefix = _secret(seed)
    r = int.from_bytes(hashlib.sha512(prefix + message).digest(), "little") % sig.L
    first = _bytes(sig._times(r, sig.BASE))
    k = int.from_bytes(hashlib.sha512(first + public(seed) + message).digest(), "little") % sig.L
    return first + ((r + k * a) % sig.L).to_bytes(32, "little")


def sign(manifest):
    """The signature of a package, for package.make(sign=...)."""
    return ed25519(SEED, sig.PURPOSE + manifest)


sig.PUBLIC_KEY = public(SEED).hex()
