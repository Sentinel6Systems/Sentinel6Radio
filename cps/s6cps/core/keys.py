# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The Encryption Keys, and the record of which radio has which.

The keys are a list in the window. They are not kept on this computer
between sessions: Export Keys saves the list in a file that the operator
names, encrypted with a passphrase, and Import Keys opens such a file. A
key value is displayed only in the Encryption Keys list while "Show Key
Values" is on; it is never put in the Template, a backup
record, the ledger or a Radio Profile: those get the Check Value.

Every key is AES-256: 64 hexadecimal characters (from firmware 1.3.65).
A key of an older type, in a radio or in a file, is not a key.

The file (.s6keys) is text (JSON). The list is encrypted with AES-256 in
counter mode and protected against changes with HMAC-SHA256; the 2 keys for
that come from the passphrase through PBKDF2-HMAC-SHA256 with a random
salt. Only the Python standard library and the AES of
devices/tyt_og_keywrap.py are used.

The firmware keeps the keys in a table that this program can read (Read
Keys) and compare (Write Keys); see devices/tyt_og_keywrap.py.

Ledger: key-ledger.tsv, one line for each Write Keys.
"""

import hashlib
import hmac
import json
import os
import secrets
from datetime import datetime
from pathlib import Path

from . import paths

FORMAT = 1
KEY_ID_MAX = 12                 # the radio has Key 1 to Key 12
KEY_BYTES = 32                  # AES-256
AES = "AES-256"                 # the type of every key, as a radio and a file name it
NOTE = ("The key value has 64 hexadecimal characters (AES-256). Radios that must communicate must have "
        "the same key value for the same key number.")
HIDDEN = "\u2022" * 8           # a Key Value cell while Show Key Values is off
# What a Key Value field accepts while it is typed.
TYPING = (r"[0-9A-Fa-f]{0,64}", 64)
ALIAS_SIZE = 16
LEDGER_COLUMNS = ("date", "hardware_id", "radio_id", "name", "keys", "result")


class KeysError(Exception):
    pass


def ledger_file(path=None):
    return Path(path) if path else paths.home() / "key-ledger.tsv"


def check_value(value):
    """12 characters that identify a key."""
    return hashlib.sha256(bytes.fromhex(value)).hexdigest()[:12].upper()


def generate():
    """A new random key value."""
    while True:
        value = secrets.token_hex(KEY_BYTES).upper()
        if len(set(value)) > 1:
            return value


def clean_value(text):
    """A typed key value without spaces, or a KeysError that does not repeat it."""
    value = "".join(str(text).split()).upper()
    if len(value) != KEY_BYTES * 2 or any(c not in "0123456789ABCDEF" for c in value):
        raise KeysError("The key value must have %d hexadecimal characters (0 to 9 and A to F). "
                        "It has %d characters." % (KEY_BYTES * 2, len(value)))
    if len(set(bytes.fromhex(value))) == 1:
        raise KeysError("The key value must not be the same character %d times." % (KEY_BYTES * 2))
    return value


def empty():
    return {"format": FORMAT, "keys": []}


def problems(table):
    out = []
    seen = set()
    for key in table["keys"]:
        n = key.get("key_id")
        if not isinstance(n, int) or not 1 <= n <= KEY_ID_MAX:
            out.append("Key %r: The key number must be from 1 to %d." % (n, KEY_ID_MAX))
            continue
        if n in seen:
            out.append("Key %d is in the list 2 times." % n)
        seen.add(n)
        alias = key.get("alias") or ""
        if len(alias) > ALIAS_SIZE or alias != alias.strip():
            out.append("Key %d: The Key Alias must have a maximum of %d characters, with no space "
                       "at the start or end." % (n, ALIAS_SIZE))
        try:
            clean_value(key.get("value", ""))
        except KeysError as e:
            out.append("Key %d: %s" % (n, e))
    return out


# -- the keys file: Export Keys and Import Keys -----------------------------------------

FILE_KIND = "Sentinel6 CPS Encryption Keys"
FILE_TYPE = ".s6keys"
ITERATIONS = 600000
ITERATIONS_RANGE = (1000, 10000000)       # a file with a count outside this range is not used
PASSPHRASE_MIN = 10


def passphrase_problem(passphrase):
    if len(passphrase) < PASSPHRASE_MIN:
        return "The passphrase must have a minimum of %d characters." % PASSPHRASE_MIN
    return None


def _derive(passphrase, salt, iterations):
    """(the key that encrypts, the key that protects against changes)."""
    both = hashlib.pbkdf2_hmac("sha256", passphrase.encode("utf-8"), salt, iterations, dklen=64)
    return both[:32], both[32:]


def _stream(key, nonce, data):
    """AES-256 in counter mode: the same call encrypts and decrypts."""
    from ..devices.tyt_og_keywrap import encrypt_block
    out = bytearray()
    for n in range(0, len(data), 16):
        pad = encrypt_block(key, nonce + (n // 16).to_bytes(8, "big"))
        out += bytes(a ^ b for a, b in zip(data[n:n + 16], pad))
    return bytes(out)


def _mac(key, record):
    text = "|".join(str(record[name]) for name in ("kind", "version", "kdf", "iterations", "salt", "nonce", "data"))
    return hmac.new(key, text.encode("utf-8"), hashlib.sha256).hexdigest()


def export_file(table, path, passphrase, iterations=ITERATIONS):
    """Export Keys: the list, encrypted with the passphrase, in the file `path`."""
    found = problems(table) or [passphrase_problem(passphrase)]
    if found[0]:
        raise KeysError(found[0])
    path = Path(path)
    plain = json.dumps({"keys": [{"key_id": k["key_id"], "alias": k.get("alias") or "", "type": AES,
                                  "value": k["value"]}
                                 for k in sorted(table["keys"], key=lambda k: k["key_id"])]}).encode("utf-8")
    salt, nonce = secrets.token_bytes(16), secrets.token_bytes(8)
    encrypt_key, mac_key = _derive(passphrase, salt, iterations)
    record = {"kind": FILE_KIND, "version": FORMAT, "kdf": "pbkdf2-hmac-sha256", "iterations": iterations,
              "salt": salt.hex(), "nonce": nonce.hex(), "data": _stream(encrypt_key, nonce, plain).hex()}
    record["mac"] = _mac(mac_key, record)
    tmp = path.with_name(path.name + ".tmp")
    try:
        fd = os.open(str(tmp), os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            f.write(json.dumps(record, indent=1) + "\n")
        os.replace(tmp, path)
    except OSError as e:
        raise KeysError("Unable to write %s: %s" % (path, e))
    return path


def import_file(path, passphrase):
    """Import Keys: the list in the file `path`. A key of an older type is left out."""
    path = Path(path)
    try:
        record = paths.read_json(path)
    except ValueError as e:
        raise KeysError(str(e))
    except OSError as e:
        raise KeysError("Unable to read %s: %s" % (path, e))
    try:
        if record["kind"] != FILE_KIND or record["version"] != FORMAT or record["kdf"] != "pbkdf2-hmac-sha256":
            raise KeyError
        salt, nonce, data = (bytes.fromhex(record[name]) for name in ("salt", "nonce", "data"))
        iterations, mac = int(record["iterations"]), record["mac"]
        if not ITERATIONS_RANGE[0] <= iterations <= ITERATIONS_RANGE[1]:
            raise ValueError(iterations)
    except (KeyError, TypeError, ValueError):
        raise KeysError("%s is not a Sentinel6 CPS file of Encryption Keys." % path)
    encrypt_key, mac_key = _derive(passphrase, salt, iterations)
    if not hmac.compare_digest(_mac(mac_key, record), str(mac)):
        raise KeysError("The passphrase is not correct, or the file is damaged.")
    try:
        inner = json.loads(_stream(encrypt_key, nonce, data).decode("utf-8"))
        table = {"format": FORMAT,
                 "keys": [{"key_id": k["key_id"], "alias": k.get("alias") or "", "value": k["value"]}
                          for k in inner["keys"] if (k.get("type") or AES) == AES]}
    except (KeyError, TypeError, ValueError):
        raise KeysError("%s is not a Sentinel6 CPS file of Encryption Keys." % path)
    found = problems(table)
    if found:
        raise KeysError("The keys in %s cannot be used. %s" % (path, found[0]))
    return table


def put(table, key_id, alias, value=None, was=None):
    """Add a key, or change the key that had Key `was`. `value` None keeps
    the value of the key that is changed."""
    old = next((k for k in table["keys"] if k["key_id"] == was), None) if was is not None else None
    if value is None:
        if old is None:
            raise KeysError("Type the key value, or click Generate.")
        value = old["value"]
    else:
        value = clean_value(value)
    if any(k["key_id"] == key_id for k in table["keys"] if k is not old):
        raise KeysError("Key %d is in the list already." % key_id)
    entry = {"key_id": key_id, "alias": (alias or "").strip(), "value": value}
    table["keys"] = sorted([k for k in table["keys"] if k is not old] + [entry], key=lambda k: k["key_id"])
    return entry


def remove(table, key_id):
    table["keys"] = [k for k in table["keys"] if k["key_id"] != key_id]


def same(a, b):
    """True if 2 tables have the same keys and Key Aliases."""
    def plain(t):
        return sorted((k["key_id"], k.get("alias") or "", k["value"]) for k in t["keys"])
    return plain(a) == plain(b)


def from_radio(found, known=None):
    """The table of what a radio has. `found`: {Key: (Encryption Type, key value)}. A key that
    is in `known` with the same value gets its Key Alias from there."""
    table = empty()
    for key_id, (_, value) in sorted(found.items()):
        alias = next((k.get("alias") or "" for k in (known or empty())["keys"]
                      if k["value"] == value), "")
        table["keys"].append({"key_id": key_id, "alias": alias, "value": value})
    return table


def shown(table):
    """What may be recorded: {Key: Check Value}. No key values."""
    return {k["key_id"]: check_value(k["value"]) for k in table["keys"]}


def rows(table, values=False):
    """Rows for COLUMNS. The Key Value only with `values` (Show Key Values on)."""
    return [(k["key_id"], k["value"] if values else HIDDEN, check_value(k["value"]),
             k.get("alias") or "-") for k in table["keys"]]


COLUMNS = ["Key", "Key Value", "Check Value", "Key Alias"]   # like TYT


def state(entry, table):
    """What the Fleet list says about the keys of one Radio Profile."""
    has = entry.get("keys")
    if has is None:
        return "Not written"
    if not table or not table["keys"]:      # no list to compare with
        return ("Written %s" % entry.get("keys_written", "")).strip()
    want = {str(n): c for n, c in shown(table).items()}
    if has == want:
        return "Current"
    return "Not current"


def note(unit, name, radio_id, table, result, path=None, now=None):
    """One line in the ledger. Check Values only."""
    path = ledger_file(path)
    paths.make_private_dir(path.parent)
    new = not path.exists()
    listed = " ".join("%d:%s" % item for item in sorted(shown(table).items())) or "-"
    line = [(now or datetime.now()).strftime("%Y-%m-%d %H:%M:%S"), unit or "-", str(radio_id), name or "-",
            listed, result]
    with open(path, "a", encoding="utf-8") as f:
        if new:
            f.write("\t".join(LEDGER_COLUMNS) + "\n")
        f.write("\t".join(line) + "\n")
    try:
        os.chmod(path, 0o600)
    except OSError:
        pass
