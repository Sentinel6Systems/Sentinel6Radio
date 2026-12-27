# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The roster: which radio is which, as the operator confirmed it.

A radio is known by its unit fingerprint (a checksum of its factory data),
not by its radio ID, which can be changed. The roster records for each unit
whether it is a 5 W or a 10 W radio. That record is the dependable check
against the wrong firmware image: the radios carry no hardware mark that
tells the two apart.

File: roster.json in the program's folder. Plain text, no key material.
"""

import functools
import json
import os
import threading
from datetime import date
from pathlib import Path

from . import paths, radio_types
from .model import RADIO_TYPE as WORDS     # "UV390 5W"

VARIANTS = radio_types.OFFERED
TYPE_NOTE = "The radio type is from the firmware"


_LOCK = threading.RLock()           # the window and its workers both change the file


def _one_at_a_time(change):
    """Load, change and save as one step: 2 threads do not lose each other's change."""
    @functools.wraps(change)
    def locked(*args, **kwargs):
        with _LOCK:
            return change(*args, **kwargs)
    return locked


def load(path=None):
    """{unit: entry}. An absent file is an empty roster."""
    path = Path(path) if path else paths.roster_file()
    if not path.exists():
        return {}
    try:
        radios = paths.read_json(path).get("radios", {})
    except ValueError:
        radios = None
    if not isinstance(radios, dict):
        raise ValueError("Unable to read the Radio Profile file. " + paths.DAMAGED)
    return radios


def save(radios, path=None):
    path = Path(path) if path else paths.roster_file()
    paths.make_private_dir(path.parent)
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps({"format": 1, "radios": radios}, indent=2, sort_keys=True) + "\n",
                   encoding="utf-8")
    os.replace(tmp, path)


@_one_at_a_time
def add(ident, variant, label=None, path=None, today=None):
    """Record the connected radio's type as the operator states it."""
    if variant not in VARIANTS:
        raise ValueError("The radio type must be 5w or 10w.")
    if not ident.unit:
        raise ValueError("Unable to read the factory data of this radio. A Radio Profile cannot be saved for it.")
    radios = load(path)
    radios[ident.unit] = {
        "variant": variant,
        "radio_type": radio_types.TYPES[variant].radio_type,
        "label": label or None,
        "radio_id": ident.radio_id,
        "confirmed": (today or date.today()).isoformat(),
    }
    save(radios, path)
    return radios[ident.unit]


@_one_at_a_time
def set_label(unit, label, path=None):
    """Edit Radio Profile: the name only."""
    radios = load(path)
    if unit not in radios:
        raise ValueError("There is no Radio Profile for this radio.")
    radios[unit]["label"] = label or None
    save(radios, path)


@_one_at_a_time
def remove(unit, path=None):
    """Delete a Radio Profile. The backups, codeplugs and keys are in other files: they stay."""
    radios = load(path)
    if radios.pop(unit, None) is not None:
        save(radios, path)


NOT_SAVED = "not saved"     # in place of a revision: the radio has a Template that was written but not saved


@_one_at_a_time
def note_template(unit, revision, path=None, today=None, name=None, written=True):
    """Record in the Radio Profile which revision of which Template the radio
    has (or NOT_SAVED). `written` False: the radio was read, not written; the
    date of the last Write stays, and nothing is saved if nothing is new."""
    radios = load(path)
    if unit not in radios:
        return False
    entry = radios[unit]
    if not written and entry.get("template_revision") == revision and (
            revision == NOT_SAVED or entry.get("template_name", "Template") == (name or "Template")):
        return False
    entry["template_revision"] = revision
    if name:
        entry["template_name"] = name
    if written:
        entry["template_written"] = (today or date.today()).isoformat()
    save(radios, path)
    return True


@_one_at_a_time
def note_keys(unit, keys, path=None, today=None):
    """Write Keys is completed for this radio. `keys`: {Key: Check Value}; no key values."""
    radios = load(path)
    if unit not in radios:
        return False
    radios[unit]["keys"] = {str(n): c for n, c in keys.items()}
    radios[unit]["keys_written"] = (today or date.today()).isoformat()
    save(radios, path)
    return True


@_one_at_a_time
def forget_keys(unit, path=None):
    """The keys of this radio changed without a Write Keys (a Restore): the record is removed."""
    radios = load(path)
    if unit not in radios or "keys" not in radios[unit]:
        return False
    for name in ("keys", "keys_written"):
        radios[unit].pop(name, None)
    save(radios, path)
    return True


@_one_at_a_time
def note_firmware(unit, version, path=None, today=None):
    """The radio was connected and said which firmware it has: keep the
    version and the date in the Radio Profile. `version` None: a firmware
    that is not a known release. Returns True if the record changed."""
    radios = load(path)
    if unit not in radios:
        return False
    now = {"firmware_version": version, "firmware_read": (today or date.today()).isoformat()}
    if all(radios[unit].get(k) == v for k, v in now.items()):
        return False
    radios[unit].update(now)
    save(radios, path)
    return True


@_one_at_a_time
def set_first_install(unit, on, path=None):
    """The mark of a radio that got the Sentinel6 firmware and has no codeplug yet.
    A Write or a Restore that is done removes it."""
    radios = load(path)
    if unit not in radios or bool(radios[unit].get("first_install")) == bool(on):
        return False
    if on:
        radios[unit]["first_install"] = True
        radios[unit]["radio_id"] = None
    else:
        radios[unit].pop("first_install", None)
    save(radios, path)
    return True


@_one_at_a_time
def set_restoring(unit, folder_name, version=None, path=None, fresh=None, sent=None):
    """Restore to OEM Firmware has started for this radio (`folder_name`: its
    Pre-S6 Backup; `version`: the TYT firmware; `fresh`: for Factory Defaults,
    the fingerprint of the radio's unit block; `sent`: for a radio on a
    programming cable, True when its firmware is complete) or, with None, the mark is
    removed. While the mark is there, a radio with TYT firmware can get the
    rest of the restore."""
    radios = load(path)
    if unit not in radios:
        return False
    if fresh:
        radios[unit]["restoring"] = {"backup": None, "tyt": version, "fresh": fresh}
    elif folder_name:
        radios[unit]["restoring"] = {"backup": folder_name, "tyt": version}
    else:
        radios[unit].pop("restoring", None)
    if sent is not None and radios[unit].get("restoring"):
        radios[unit]["restoring"]["sent"] = bool(sent)
    save(radios, path)
    return True


@_one_at_a_time
def note_restored(unit, version, path=None, today=None, maker="TYT"):
    """Restore to OEM Firmware is done: the radio has the firmware `version` of its maker and
    the keys of its Pre-S6 Backup, or no keys (Factory Defaults). The record of
    Sentinel6 keys is removed."""
    radios = load(path)
    if unit not in radios:
        return False
    entry = radios[unit]
    for name in ("restoring", "first_install", "keys", "keys_written", "new_radio_id"):
        entry.pop(name, None)
    entry["firmware_version"] = ("%s %s" % (maker, version)).strip()
    entry["firmware_read"] = (today or date.today()).isoformat()
    entry["template_revision"] = NOT_SAVED          # the codeplug of the Pre-S6 Backup: not a saved revision
    entry.pop("template_name", None)
    entry["template_written"] = entry["firmware_read"]
    save(radios, path)
    return True


def restoring(radios):
    """[(Hardware ID, entry)] of the radios with a restore that is not done."""
    return [(unit, entry) for unit, entry in sorted(radios.items()) if entry.get("restoring")]


@_one_at_a_time
def note_radio_id(unit, radio_id, path=None):
    """A Write changed the Radio ID of this radio: keep the Radio Profile in step."""
    radios = load(path)
    if unit not in radios:
        return False
    radios[unit]["radio_id"] = radio_id
    radios[unit].pop("new_radio_id", None)      # written: the new Radio ID is the present one
    save(radios, path)
    return True


@_one_at_a_time
def set_new_radio_id(unit, choose, path=None):
    """Give this Radio Profile a new Radio ID that is not written yet.
    `choose(radios)` returns the number, inside the same lock, so two radios
    saved one after the other cannot get the same one."""
    radios = load(path)
    if unit not in radios:
        return None
    number = choose(radios)
    radios[unit]["new_radio_id"] = number
    save(radios, path)
    return number


def check(ident, radios):
    """Compare an identity with the roster and write the result into it."""
    entry = radios.get(ident.unit) if ident.unit else None
    if entry is None:
        ident.in_roster = False
        if ident.unit:
            ident.notes = [n for n in ident.notes if not n.startswith(TYPE_NOTE)]
            ident.notes.append("This radio has no Radio Profile. Click Save Radio Profile..."
                               + (" and select UV390 5W or UV390 10W."
                                  if ident.variant_firmware in (None,) + radio_types.USB_OFFERED else ""))
        return ident
    ident.in_roster = True
    # The profile now settles the type: the weak "looks like" clue is dropped.
    ident.notes = [n for n in ident.notes if not n.startswith("This radio looks like")]
    ident.looks_like = None
    ident.label = entry.get("label")
    ident.roster_variant = entry.get("variant")
    if entry.get("first_install"):
        # The firmware is new on this radio. What the radio holds is the data of the firmware of
        # its manufacturer, not a codeplug: nothing of it is used, and the first Write sends all.
        ident.locked = ident.fresh = True
        ident.radio_id = ident.radio_name = None
        ident.problems = [p for p in ident.problems if not p.startswith("The radio has no Radio ID")]
    if getattr(ident, "locked", False) and ident.radio_id is None and isinstance(entry.get("radio_id"), int):
        ident.radio_id = entry["radio_id"]      # a wiped radio cannot say its Radio ID: the profile has it
    new = entry.get("new_radio_id")
    ident.new_radio_id = new if isinstance(new, int) and new != ident.radio_id else None
    fw = ident.variant_firmware
    if fw and fw != ident.roster_variant:
        ident.radio_type = None
        ident.variants_agree = False
        ident.problems.insert(0, "Wrong firmware. This radio is a %s radio. It has the %s "
                                 "firmware. Do not transmit. Update the radio with the %s firmware."
                              % (WORDS.get(ident.roster_variant, "?"), WORDS[fw],
                                 WORDS.get(ident.roster_variant, "right")))
    elif fw:
        ident.variants_agree = True
        ident.notes = [n for n in ident.notes if not n.startswith(TYPE_NOTE)]
    return ident
