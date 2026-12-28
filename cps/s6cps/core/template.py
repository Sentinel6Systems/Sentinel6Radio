# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""A Template: the shared set of Channels, Zones, Contacts and RX Group Lists
that is written to every radio of one fleet. There can be many Templates,
one file each; the name of a Template is the name of its file.

Files: templates/<name>.s6template in the folder of this software. The
Template that was opened or saved last is the current one (its path is in
template-current.txt). The first Template that is saved has the name "Template".
Each save gives the Template the next revision number and keeps the revision
before it in template-history/ beside the file, so a wrong edit can be taken back. The Template holds the
four lists and the settings. It holds no
Radio ID, no Radio Alias and no key data: those stay in each radio (see devices/tyt_og_template.py).
Every Template is in templates/: Open Template copies a file from another folder into it (bring_in).
"""

import json
import os
import shutil
from datetime import datetime
from pathlib import Path

from . import paths

FORMAT = 1
KINDS = ("channels", "zones", "contacts", "rx_group_lists")


class TemplateError(Exception):
    pass


EXT = ".s6template"
FIRST_NAME = "Template"         # the name of the first Template, if no other name was given
NAME_MAX = 40


def folder():
    return paths.home() / "templates"


def _pointer():
    return paths.home() / "template-current.txt"


def named_files():
    """The files of the Templates that have a name, sorted."""
    return sorted(folder().glob("*" + EXT)) if folder().is_dir() else []


def current():
    """The file of the current Template: the one opened or saved last. If that file is not
    there: the Template with the name "Template", else the first one, else the file that the
    first save makes ("Template")."""
    try:
        named = Path(_pointer().read_text(encoding="utf-8").strip())
        if named.is_file():
            return named
    except OSError:
        pass
    files = named_files()
    return path_of(FIRST_NAME) if not files or path_of(FIRST_NAME) in files else files[0]


def _private(path):
    try:
        os.chmod(path, 0o600)
    except OSError:
        pass


def bring_in(path):
    """A Template file from another folder is copied into templates/, under its own name.
    Returns the file in templates/ (the file itself if it is there already)."""
    path = Path(path)
    if path.parent.resolve() == folder().resolve():
        return path
    load(path)                                   # a TemplateError if it is not a Template
    wrong = name_problem(path.stem)
    if wrong:
        raise TemplateError("The file name is not permitted as a Codeplug Name. " + wrong)
    target = path_of(path.stem)
    if target.exists() or path.stem.lower() in (n.lower() for n in revisions()):
        raise TemplateError("A saved codeplug with the name %s exists already on this computer. Give the file "
                            "a different name. Then open it again." % path.stem)
    paths.make_private_dir(folder())
    shutil.copyfile(path, target)
    _private(target)
    return target


def set_current(path):
    paths.make_private_dir(paths.home())
    _pointer().write_text(str(path) + "\n", encoding="utf-8")


def file(path=None):
    return Path(path) if path else current()


def name(path=None):
    """The name of a Template: the name of its file."""
    return file(path).stem


# Codeplug Display Name: the name the radio shows at power-on and in
# About, plain ASCII. Firmware 1.3.51 shows "<name>  R<revision>" on one 26-character line, so
# the name has 21 characters at most (21 + 2 spaces + "R99"). Empty: the Codeplug Name, cut to 21.
DISPLAY_MAX = 21
# The revisions of one codeplug file: 1 to 99. Then Save Codeplug As.
REVISION_MAX = 99


def display_name(template, name_):
    """The name that a Write puts in the radio's record for this codeplug."""
    own = (template or {}).get("display_name") or ""
    text = own or name_ or ""
    return "".join(c if " " <= c <= "~" else "?" for c in text)[:DISPLAY_MAX]


def path_of(name_):
    return folder() / (name_ + EXT)


def name_problem(name_):
    """Why a Template cannot have this name, or None."""
    if not isinstance(name_, str) or not 1 <= len(name_) <= NAME_MAX or name_ != name_.strip():
        return "The Codeplug Name must have 1 to %d characters, with no space at the start or end." % NAME_MAX
    # Plain ASCII only: the radio shows the name, and it has no other letters.
    if not all((c.isascii() and c.isalnum()) or c in " -_()&+," for c in name_):
        return "The Codeplug Name can have letters, digits, spaces and the signs - _ ( ) & + , only."
    return None


def revisions():
    """{name: revision} of the Templates on this computer."""
    out = {}
    for path in named_files():
        try:
            out[name(path)] = paths.read_json(path).get("revision")
        except (OSError, ValueError):
            continue
    return out


def all_revisions():
    """(name, revision, lists) of every revision of every Template on this computer:
    the saved ones and those kept in template-history/."""
    import re
    from ..devices import tyt_og_template
    files = []
    for path in named_files():
        files.append((name(path), path))
    history = folder() / "template-history"
    if history.is_dir():
        for path in sorted(history.glob("*-r[0-9][0-9][0-9][0-9].json")):
            files.append((re.sub(r"-r\d{4}$", "", path.stem), path))
    out, seen = [], set()
    for name_, path in files:
        try:
            tpl = json.loads(path.read_text(encoding="utf-8"))
            key = (name_, tpl["revision"])
            if key not in seen:
                seen.add(key)
                tyt_og_template.mark_damaged(tpl["channels"])       # as load() does
                out.append((name_, tpl["revision"], lists_of(tpl)))
        except (OSError, ValueError, KeyError, TypeError, AttributeError):
            continue
    return out


def exists(path=None):
    return file(path).exists()


def new(lists, source):
    """A Template that is not saved yet. `source` says where the lists came from."""
    template = {"format": FORMAT, "revision": 0, "saved": None, "source": source}
    for kind in KINDS:
        template[kind] = lists.get(kind, [])
    return template


def source_of(template):
    """The radio or the backup that the lists came from, as a dict. Empty for a codeplug that came from
    neither: its "source" is a text ("install"), or it has none."""
    source = (template or {}).get("source")
    return source if isinstance(source, dict) else {}


def lists_of(template):
    return {kind: template[kind] for kind in KINDS}


def load(path=None):
    from ..devices import tyt_og_codeplug as cp, tyt_og_template
    path = file(path)
    if not path.exists():
        raise TemplateError("There is no saved codeplug. Read a radio. Then click Save Codeplug.")
    try:
        template = paths.read_json(path)
    except ValueError as e:
        raise TemplateError("Unable to read the saved codeplug (%s). %s" % (path, e))
    except OSError as e:
        raise TemplateError("Unable to read the saved codeplug (%s): %s" % (path, e))
    if template.get("format") != FORMAT or any(not isinstance(template.get(kind), list) for kind in KINDS):
        raise TemplateError("%s is not a Sentinel6 CPS codeplug file." % path)
    settings = template.get("settings")
    if isinstance(settings, dict):              # a file of CPS 1.5.0: Auto Night and "Automatic" are gone
        settings.pop("auto_night", None)
        for gone in ("classic_screen", "header_time", "time_zone", "local_time"):   # Main Screen, and the clock
            settings.pop(gone, None)
        if settings.get("backlight_mode") in (1, 2):
            settings["backlight_mode"] = 0      # Squelch and Manual are gone: Auto
        if settings.get("eco_level") in (2, 3, 4, 5):
            settings["eco_level"] = 1           # Batt Saver: Med and High are gone, they are On
        if settings.get("scan_step") in (1, 16, 17, 18, 19):
            settings["scan_step"] = 0           # 60, 20, 15, 10 and 6 ms are gone: Standard
        if settings.get("display_mode") == 0:
            settings["display_mode"] = 1        # Day, as the radio shows it
        for knob in ("sb1_knob", "sb2_knob"):
            if settings.get(knob) == 3:         # Talkgroup is gone: Unassigned
                settings[knob] = 0
        settings.pop("star_long", None)         # the * key is always Keypad Lock, and no other press is
        for press in ("sb1_short", "sb1_long", "sb2_short", "sb2_long", "hash_long"):
            if settings.get(press) == 4:
                settings[press] = 0
        if settings.get("updown_short") == 2:   # Talkgroup / Squelch is gone: the standard, Zone Up/Down
            settings["updown_short"] = 1
    tyt_og_template.mark_damaged(template["channels"])
    tyt_og_template.keep_p1_in_zone(template["zones"])
    for c in template["channels"]:              # a file of CPS 1.5.0 has no SPDR Rate: 1600
        c.setdefault("spdr_rate", cp.SPDR_RATE_NEW if c.get("mode") == "SPDR" else None)
    return template


def save(template, path=None, now=None):
    """Save as the next revision. The revision before it goes to template-history/."""
    from ..devices import tyt_og_template
    tyt_og_template.settle_damaged(template["channels"])
    path = file(path)
    inside = paths.home().resolve() in path.resolve().parents       # only our own folders are made private
    if inside:
        paths.make_private_dir(path.parent)
    else:
        path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists():
        try:
            before = json.loads(path.read_text(encoding="utf-8"))
            history = paths.make_private_dir((path.parent if inside else folder()) / "template-history")
            kept = history / ("%s-r%04d.json" % (path.stem, before.get("revision", 0)))
            if not kept.exists():
                kept.write_bytes(path.read_bytes())
            template["revision"] = max(template.get("revision", 0), before.get("revision", 0))
        except (OSError, ValueError):
            pass
    template["revision"] = template.get("revision", 0) + 1
    template["saved"] = (now or datetime.now()).strftime("%Y-%m-%d %H:%M:%S")
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(template, indent=1) + "\n", encoding="utf-8")
    try:
        os.chmod(tmp, 0o600)
    except OSError:
        pass
    os.replace(tmp, path)
    return template
