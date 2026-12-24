# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The stored form of an Encryption Key in a DM32 or a DB25, and back: AES-256,
CBC, with a value made from a public text. It only keeps a key from being
read by eye: anyone with the radio and a cable can turn it back."""

import hashlib

from .tyt_og_keywrap import decrypt_block, encrypt_block

ENTRY = 100
KEYS = 12
TYPES = (0x04, 0x10, 0x11, 0x12)    # AES-256, MOTOTRBO Basic, Vertex Enhanced Privacy, TYT Basic
REMOVE = 0xFF                       # as a type in the store command: this key is removed
_VALUE = hashlib.sha256(b"Sentinel6 key table 1").digest()


def _xor(a, b):
    return bytes(x ^ y for x, y in zip(a, b))


def wrap(value):
    first = encrypt_block(_VALUE, value[:16])
    return first + encrypt_block(_VALUE, _xor(value[16:], first))


def unwrap(stored):
    return decrypt_block(_VALUE, stored[:16]) + _xor(decrypt_block(_VALUE, stored[16:]), stored[:16])


def entry(code, value):
    return bytes([code]) + bytes(35) + wrap(value) + bytes(32)


def open_entry(raw):
    """(type, the 32-byte value), or None: no key."""
    return (raw[0], unwrap(raw[36:68])) if raw[0] in TYPES else None
