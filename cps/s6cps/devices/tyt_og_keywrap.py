# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The stored form of an Encryption Key in the radio, and back.

The firmware keeps each key in the key table of the radio in a stored form:
the 32 bytes in reverse order, each half encrypted (AES-256, one block) with
a fixed value. The two fixed values and the value of an unused entry are
those of the firmware (Phantom-OpenGD77 5f593b2, source/crypto/
dmr_aes_hook.c: s_stockKeyA, s_stockKeyB, s_stockBlankKey). They are the same in every radio.

AES is written out here (one block, encrypt and decrypt) so that the program
needs no extra library. tests/test_keys.py compares it with the example of
the AES standard (FIPS-197, C.3).
"""

_A = bytes.fromhex("0123456789abcdef23456789abcdef01456789abcdef01236789abcdef012345")
_B = bytes.fromhex("456789abcdef01236789abcdef01234515323a3c3f48606265667f060708090a")
BLANK = bytes.fromhex("0000000000000000000000000000000000000000000000000000000000000001")
KEY_BYTES = 32


def _xtime(a):
    return ((a << 1) ^ 0x1B) & 0xFF if a & 0x80 else a << 1


def _mul(a, b):
    out = 0
    while b:
        if b & 1:
            out ^= a
        a = _xtime(a)
        b >>= 1
    return out


def _make_sbox():
    box = [0] * 256
    p = q = 1
    while True:
        p = p ^ _xtime(p)                                   # p times 3
        q ^= q << 1                                         # q divided by 3
        q ^= q << 2
        q ^= q << 4
        q &= 0xFF
        if q & 0x80:
            q ^= 0x09
        x = q ^ ((q << 1 | q >> 7) & 0xFF) ^ ((q << 2 | q >> 6) & 0xFF) ^ ((q << 3 | q >> 5) & 0xFF) \
            ^ ((q << 4 | q >> 4) & 0xFF)
        box[p] = x ^ 0x63
        if p == 1:
            break
    box[0] = 0x63
    return box


_SBOX = _make_sbox()
_INV = [0] * 256
for _i, _v in enumerate(_SBOX):
    _INV[_v] = _i


def _round_keys(key):
    """The 15 round keys of AES-256, each 16 bytes."""
    words = [list(key[i:i + 4]) for i in range(0, 32, 4)]
    rcon = 1
    for i in range(8, 60):
        w = list(words[i - 1])
        if i % 8 == 0:
            w = [_SBOX[b] for b in w[1:] + w[:1]]
            w[0] ^= rcon
            rcon = _xtime(rcon)
        elif i % 8 == 4:
            w = [_SBOX[b] for b in w]
        words.append([a ^ b for a, b in zip(words[i - 8], w)])
    return [sum(words[r * 4:r * 4 + 4], []) for r in range(15)]


def _shift(s, inverse=False):
    out = [0] * 16
    for c in range(4):
        for r in range(4):
            out[((c - r) % 4 if not inverse else (c + r) % 4) * 4 + r] = s[c * 4 + r]
    return out


def _mix(s, m):
    out = []
    for c in range(0, 16, 4):
        col = s[c:c + 4]
        out += [_mul(col[r], m[0]) ^ _mul(col[(r + 1) % 4], m[1]) ^ _mul(col[(r + 2) % 4], m[2])
                ^ _mul(col[(r + 3) % 4], m[3]) for r in range(4)]
    return out


def encrypt_block(key, block):
    rk = _round_keys(key)
    s = [a ^ b for a, b in zip(block, rk[0])]
    for r in range(1, 15):
        s = _shift([_SBOX[b] for b in s])
        if r < 14:
            s = _mix(s, (2, 3, 1, 1))
        s = [a ^ b for a, b in zip(s, rk[r])]
    return bytes(s)


def decrypt_block(key, block):
    rk = _round_keys(key)
    s = [a ^ b for a, b in zip(block, rk[14])]
    for r in range(13, -1, -1):
        s = [_INV[b] for b in _shift(s, inverse=True)]
        s = [a ^ b for a, b in zip(s, rk[r])]
        if r > 0:
            s = _mix(s, (14, 11, 13, 9))
    return bytes(s)


def wrap(key):
    """The stored form of a 32-byte key."""
    turned = bytes(key)[::-1]
    return encrypt_block(_A, turned[:16]) + encrypt_block(_B, turned[16:])


def unwrap(stored):
    """The 32-byte key of a stored form."""
    stored = bytes(stored)
    return (decrypt_block(_A, stored[:16]) + decrypt_block(_B, stored[16:]))[::-1]


def present(key):
    """False for an entry that holds no key."""
    return key not in (bytes(KEY_BYTES), BLANK, b"\xff" * KEY_BYTES)
