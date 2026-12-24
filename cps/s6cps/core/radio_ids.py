# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Radio IDs: each radio of the Fleet has a different one.

How it works:
- A radio saved to the Fleet with no Radio ID, or with the Radio ID of
  another Radio Profile, gets a random Radio ID from 8000000 to 8999999.
  The first digit of a RadioID.net amateur ID is a country code, and no
  country code starts with 8; P25 radios use 1 to 9999999.
- The random pick avoids every Radio ID of the Fleet, and every contact
  number in the codeplug of the window, the Templates and the backups.
- A Radio ID that another Radio Profile has is refused on Write. A change
  of the Radio ID is asked first (Yes/No), with the operator's lines for a
  contact of the same number and for more than 7 digits.

Sentinel6 CPS only knows the lists on this computer.
"""

import json
import secrets
from dataclasses import dataclass, field
from pathlib import Path

from . import backup, template
from ..devices import tyt_og_codeplug as cp

PICK_FIRST = 8000000
PICK_LAST = 8999999
P25_MAX = 9999999
CONTACT_LINES = 5          # contact lines in the question; then one line for the rest

NO_FACTORY = ("This radio's factory data can't be read, so its Radio ID can't be changed. "
              "No data was written to the radio.")
NOT_CHANGED = "The Radio ID was not changed. No data was written to the radio."
OTHER_RADIO = "A different radio is connected now. Click Write again. No data was written to the radio."
CONTACT = "Radio ID %s is also the number of contact %s. Confirm the duplication."
MORE_CONTACTS = "Radio ID %s is also the number of %d more contacts."
LONG = "Radio ID %s has more than 7 digits. May fail on P25."


class RadioIdError(Exception):
    pass


# The Radio ID that an install gives a radio if the operator enters none.
DEFAULT = 1234
# More than one radio can have the same Radio ID: a Radio ID of another Radio Profile is not
# refused, and the Fleet gives no notice of it. `owner` is for a random pick only.


def ids_of(entry):
    """The Radio IDs a Radio Profile holds: the present one and a new one not written yet."""
    return [n for n in (entry.get("radio_id"), entry.get("new_radio_id")) if isinstance(n, int)]


def owner(number, radios, unit=None):
    """(unit, entry) of another Radio Profile that has `number`, or None."""
    for other, entry in sorted((radios or {}).items()):
        if other != unit and number in ids_of(entry):
            return other, entry
    return None


# -- contacts on this computer --------------------------------------------------------

@dataclass
class Known:
    """Contact numbers (and their names) and Radio IDs found on this computer."""
    contacts: dict = field(default_factory=dict)    # number -> [names, in the order found]
    radio_ids: set = field(default_factory=set)

    def add_contact(self, number, name):
        if not isinstance(number, int) or isinstance(number, bool):
            return
        names = self.contacts.setdefault(number, [])
        if name not in names:
            names.append(name)

    def numbers(self):
        return set(self.contacts) | self.radio_ids


def _template_contacts(known, data):
    for c in data.get("contacts") or []:
        if isinstance(c, dict):
            known.add_contact(c.get("call_id"), c.get("name") or "")


def _image_of(folder, manifest):
    for f in manifest.get("files", []):
        if f.get("name") in ("flash-first-1mb.bin", "flash-full.bin"):
            with open(Path(folder) / f["name"], "rb") as fh:
                return fh.read(1024 * 1024)
    return None


def known(window=None, templates=True, backups=True, backups_root=None):
    """What the CPS can check: the contacts of the codeplug in the window
    (`window`, a Template dict), of each saved Template, and of each backup,
    with the Radio ID in each backup. A file that cannot be read is skipped."""
    out = Known()
    if window:
        _template_contacts(out, window)
    if templates:
        files = list(template.named_files())
        for path in files:
            try:
                _template_contacts(out, json.loads(Path(path).read_text(encoding="utf-8")))
            except (OSError, ValueError, AttributeError):
                continue
    if backups:
        for folder, manifest in backup.find(backups_root):
            try:
                image = _image_of(folder, manifest)
            except OSError:
                continue
            if not image or len(image) < cp.ADDR_CONTACTS + cp.CONTACTS_MAX * cp.CONTACT_SIZE:
                continue
            number = cp.digits_be(image[cp.ADDR_RADIO_ID:cp.ADDR_RADIO_ID + 4])
            if number:
                out.radio_ids.add(number)
            try:
                for c in cp.contacts(image):
                    out.add_contact(c.call_id, c.name)
            except Exception:           # a damaged image: skipped, not a stop
                continue
    return out


# -- the random pick ------------------------------------------------------------------

def pick(radios, found, below=secrets.randbelow):
    """A random Radio ID from PICK_FIRST to PICK_LAST that no Radio Profile and
    no contact or backup on this computer has. `below(n)`: a random int in
    0..n-1 (a fixed source in the tests)."""
    taken = set(found.numbers())
    for entry in (radios or {}).values():
        taken.update(ids_of(entry))
    size = PICK_LAST - PICK_FIRST + 1
    for _ in range(1000):
        number = PICK_FIRST + below(size)
        if number not in taken:
            return number
    for number in range(PICK_FIRST, PICK_LAST + 1):     # nearly full: take the first free one
        if number not in taken:
            return number
    raise RadioIdError("All Radio IDs from %d to %d are in use." % (PICK_FIRST, PICK_LAST))


def needs_new(radio_id, radios, unit):
    """True if a radio saved to the Fleet needs a new Radio ID: it has none.
    The Radio ID of another Radio Profile is permitted."""
    return not isinstance(radio_id, int) or not radio_id


# -- the change of a Write ------------------------------------------------------------

@dataclass
class Change:
    """A Write that changes the Radio ID of the connected radio."""
    unit: str
    old: object                 # the present Radio ID, or None
    new: int
    name: str                   # how the question names the radio
    alias: bool                 # True: the Radio Alias of the codeplug is written too
    lines: list = field(default_factory=list)

    def question(self):
        if self.old is None:
            return "Give radio %s the Radio ID %s?" % (self.name, self.new)
        return "Change the Radio ID of radio %s from %s to %s?" % (self.name, self.old, self.new)


def change_of(tpl, unit, present, radios, found):
    """The Radio ID change that a Write of `tpl` makes on the radio `unit`
    (present Radio ID `present`), or None. Raises RadioIdError if the Write
    must not go on."""
    radio = (tpl or {}).get("radio") or {}
    entry = (radios or {}).get(unit) or {}
    if radio.get("write"):
        new, alias = radio.get("radio_id"), True
    elif isinstance(entry.get("new_radio_id"), int):
        new, alias = entry["new_radio_id"], False
    else:
        return None
    if not isinstance(new, int) or new == present:
        return None
    if not unit:
        raise RadioIdError(NO_FACTORY)
    name = entry.get("label") or (str(present) if present is not None else unit)
    change = Change(unit, present, new, name, alias)
    names = found.contacts.get(new, [])
    for contact in names[:CONTACT_LINES]:
        change.lines.append(CONTACT % (new, contact))
    if len(names) > CONTACT_LINES:
        change.lines.append(MORE_CONTACTS % (new, len(names) - CONTACT_LINES))
    if new > P25_MAX:
        change.lines.append(LONG % new)
    return change
