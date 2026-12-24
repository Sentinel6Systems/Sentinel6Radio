# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""What the program can do with the connected radio, beyond saying what it is.
The command line and the window both call these. Changes to a radio go
through core.gate and nowhere else."""

import calendar
import itertools
import json
import shutil
import time
from datetime import datetime
from pathlib import Path
from types import SimpleNamespace

from . import MADE, detect
from .core import (backup, codec, firmware, fwlink, gate, keys, linux_setup, model, oem, oglink, package, paths,
                   radio_ids, radio_types, restore, roster, template, update, usbscan, windows_setup, wmm)
from .devices import cable_radio, tyt_og, tyt_og_codeplug, tyt_og_settings, tyt_og_template

pc_setup = windows_setup if windows_setup.applies() else linux_setup      # Set Up This Computer

class ActionError(Exception):
    report = None        # the gate's report so far, when a change was stopped part-way
    firmware_incomplete = False     # a firmware update stopped after the erase started


def _one_radio():
    """The one radio on our firmware that is connected, or an ActionError."""
    st = detect.describe(usbscan.scan(), identify=False)
    if not st.device or st.device.kind not in (model.OUR_FIRMWARE, model.CABLE):
        raise ActionError("%s. %s" % (st.headline.rstrip("."), st.advice))
    return st.device


def _layer(device):
    """The module for this radio: identify(), backup_parts() and gate_rules()."""
    return cable_radio if device.kind == model.CABLE else tyt_og


def _open(device):
    return cable_radio.CableMemory(device.port) if device.kind == model.CABLE else oglink.OgLink(device.port)


def _on_cable(scan=None):
    """True: the one connected radio is on a programming cable."""
    if not usbscan.CABLES:
        return False
    devices = (scan or usbscan.scan)().devices
    return len(devices) == 1 and devices[0].kind == model.CABLE


def identify_connected(link, layer=tyt_og):
    ident = layer.identify(link)
    radios, _ = detect.load_roster()
    if radios is not None:
        roster.check(ident, radios)
    return ident


def backup_connected(full=False, progress=None, root=None):
    """Back up the connected radio: read twice, compare, save.
    Returns (backup.Result, Listing)."""
    device = _one_radio()
    try:
        with detect.RADIO_LOCK, _open(device) as link:
            ident = identify_connected(link, _layer(device))
            result = backup.take(ident, _layer(device).backup_parts(link, full), root=root,
                                 kind="full-chip" if full else "first-1mb", progress=progress)
    except (oglink.LinkError, backup.BackupError) as e:
        raise ActionError(str(e))
    return result, listing_of(result)


def empty_codeplug(image):
    """The memory of a radio with no codeplug, as an empty codeplug: no data is kept
    (after a first install it is the data of the other firmware), except the
    calibration copy and the settings record that the firmware made at its first start,
    with the last-used channels in front of it (tyt_og_settings.RECORD_START)."""
    empty = bytearray(b"\xff" * len(image))
    for start, end, what in tyt_og.gate_rules().off_limits:
        if what == "Calibration":
            empty[start:end] = image[start:end]
    start, end = tyt_og_settings.RECORD_START, tyt_og_settings.RECORD_END
    empty[start:end] = image[start:end]
    return bytes(empty)


def read_connected(progress=None, now=None):
    """Read the codeplug of the connected radio one time, to display it.
    Nothing is written and the codeplug is not saved; the Radio Profile gets
    the Template that the radio has (note_read). Returns (what was read, Listing);
    the first has .manifest and .data as a backup has, and .folder None.
    A radio with no codeplug can be read too: .empty is
    then True, and the codeplug is empty (empty_codeplug)."""
    device = _one_radio()
    try:
        with detect.RADIO_LOCK, _open(device) as link:
            ident = identify_connected(link, _layer(device))
            data = backup.read_once(_layer(device).backup_parts(link), progress)
    except (oglink.LinkError, backup.BackupError) as e:
        raise ActionError(str(e))
    if ident.locked:
        data = {name: empty_codeplug(image) for name, image in data.items()}
    read = SimpleNamespace(
        folder=None, data=data, identity=ident, empty=bool(ident.locked),
        manifest={"taken": (now or datetime.now()).isoformat(timespec="seconds"),
                  "radio": {"radio_id": ident.radio_id, "unit": ident.unit, "label": ident.label}})
    try:
        if not read.empty:      # no codeplug: nothing to record in the Fleet
            note_read(read)
    except Exception:           # the Fleet record is a note: a Read does not fail for it
        pass
    return read, listing_of(read)


def template_of(lists):
    """(name, revision) of the saved Template revision that has these lists, or None.
    The open Template first, then the newest revision."""
    found = [(name, revision) for name, revision, saved in template.all_revisions()
             if tyt_og_template.same(lists, saved)]
    if not found:
        return None
    return max(found, key=lambda f: (f[0] == template.name(), f[1]))


def radio_record(read):
    """The radio's codeplug record of a Read, (name, revision, date YYYYMMDD or 0), or None."""
    image = next((read.data[n] for n in ("flash-first-1mb.bin", "flash-full.bin") if n in read.data), None)
    return None if image is None else tyt_og_codeplug.record_of(image[:tyt_og.FIRST_MB])


def note_read(read):
    """After a Read: record in the Radio Profile which Template the radio has."""
    image = next((read.data[n] for n in ("flash-first-1mb.bin", "flash-full.bin") if n in read.data), None)
    unit = read.manifest.get("radio", {}).get("unit")
    if image is None or not unit:
        return False
    # The radio's own record (1.3.46) is the truth; without one, the saved revision with these lists.
    found = tyt_og_codeplug.record_of(image[:tyt_og.FIRST_MB])
    found = found[:2] if found else template_of(tyt_og_template.from_image(image[:tyt_og.FIRST_MB]))
    if found is None:
        return roster.note_template(unit, roster.NOT_SAVED, written=False)
    return roster.note_template(unit, found[1], name=found[0], written=False)


def listing_of(result):
    """The listing of a backup (fresh or loaded from disk)."""
    for name in ("flash-first-1mb.bin", "flash-full.bin"):
        if name in result.data:
            return tyt_og_codeplug.listing(result.data[name])
    raise ActionError("This backup does not contain a codeplug.")


def backups_of(unit):
    """The saved backups of one radio, newest first, as (folder, its record)."""
    return backup.find(unit=unit) if unit else []


def change_connected(operation, write=False, progress=None, expect_unit=None, **gate_options):
    """Put one change through the write gate. Without write=True the gate
    takes its backup, works out what would change, and stops there."""
    radios = gate_options.pop("radios", None)
    if radios is None:
        radios, problem = detect.load_roster()
        if radios is None:
            raise ActionError(problem)
    rules = tyt_og.gate_rules()
    if _on_cable(gate_options.get("scan")):
        rules = cable_radio.gate_rules()
        gate_options.setdefault("open_link", cable_radio.CableMemory)
    try:
        return gate.run(operation, rules, radios, expect_unit=expect_unit, write=write,
                        progress=progress, lock=detect.RADIO_LOCK, **gate_options)
    except gate.GateError as e:
        error = ActionError(str(e))
        error.report = e.report
        raise error


def clock_now(now=time.time):
    """This computer's time for Set Clock at Write: seconds since 1970, UTC, so
    the time zone of the computer has no effect. None if the clock shows a date
    before this version of the program was made: that date is wrong."""
    seconds = int(now())
    return seconds if seconds >= calendar.timegm(MADE + (0, 0, 0)) else None


def clean_connected(write=False, progress=None, **gate_options):
    """Mark the leftover factory data in the connected radio as unused."""
    return change_connected(tyt_og_codeplug.without_leftovers, write, progress, **gate_options)


def restore_connected(folder, write=False, progress=None, set_clock=False, **gate_options):
    """Put a saved backup back on the radio it was taken from. `set_clock`: Set
    Clock at Write; the caller gives the setting of the program."""
    if set_clock:
        gate_options.setdefault("clock", clock_now)
    try:
        saved = backup.load(folder)
    except backup.BackupError as e:
        raise ActionError(str(e))
    unit = saved.manifest.get("radio", {}).get("unit")
    if not unit:
        raise ActionError("This backup does not identify its radio. It cannot be restored.")
    image = next((saved.data[n] for n in ("flash-first-1mb.bin", "flash-full.bin") if n in saved.data), None)
    if image is None:
        raise ActionError("This backup does not contain a codeplug to restore.")
    image = image[:tyt_og.FIRST_MB]
    def record(report):
        if report is None:
            return
        if any(start <= at < end for at in report.written for start, end in tyt_og.KEY_AREAS):
            roster.forget_keys(unit)            # the keys are those of the backup now, not those on record
        if report.written:
            roster.note_template(unit, roster.NOT_SAVED)    # the lists are those of the backup now

    try:
        # A backup that was taken before the first Write has the "Settings Updated" bit: it is
        # not restored, or the radio shows the box at each start (review, 1.3.12).
        restored = tyt_og_settings.without_notice(image)
        report = change_connected(lambda before: restored, write, progress, expect_unit=unit, **gate_options)
    except ActionError as e:
        record(e.report)                        # stopped part-way: the radio has part of the backup
        raise
    record(report)
    if report.done:
        roster.set_first_install(unit, False)   # the radio has the codeplug of the backup now
    return report


# -- the Template and its Write ---------------------------------------------------

def template_load(path=None):
    """The current Template, or the one in `path`."""
    try:
        tpl = template.load(path)
    except template.TemplateError as e:
        raise ActionError(str(e))
    return tpl


def template_new(folder=None, replace=False):
    """Make the Template from a saved backup (the newest one if none is named).
    No radio is read."""
    if template.exists() and not replace:
        raise ActionError("A saved codeplug exists already. It was not changed.")
    try:
        if folder is None:
            found = backup.find()
            if not found:
                raise ActionError("There are no backups. Perform a Backup of a radio first.")
            folder = found[0][0]
        saved = backup.load(folder)
    except backup.BackupError as e:
        raise ActionError(str(e))
    image = next((saved.data[n] for n in ("flash-first-1mb.bin", "flash-full.bin") if n in saved.data), None)
    if image is None:
        raise ActionError("This backup does not contain a codeplug.")
    lists = tyt_og_template.from_image(image[:tyt_og.FIRST_MB])
    found = tyt_og_template.problems(lists)
    if found:
        raise ActionError("The codeplug of this backup cannot be saved. " + found[0])
    radio = saved.manifest.get("radio", {})
    source = {"radio_id": radio.get("radio_id"), "unit": radio.get("unit"), "backup": Path(folder).name}
    return template.save(template.new(lists, source))


def codeplug_new():
    """New Codeplug, and the codeplug at the start: the default codeplug
    (tyt_og_template.default_lists). No radio and no backup are necessary. Not saved yet."""
    return template.new(tyt_og_template.default_lists(), {"new": True})


# 99 revisions of one codeplug at most, then a new name.
REVISION_LIMIT = ("%s has revision %d, the last one. Use Save Codeplug As to save the codeplug "
                  "under a new name.")


def _revision_check(name, revision):
    """Refuse a save that would make a revision above 99 (core.template.REVISION_MAX)."""
    if revision > template.REVISION_MAX:
        raise ActionError(REVISION_LIMIT % (name, template.REVISION_MAX))


def template_save(tpl):
    """Save the codeplug of the window as the next revision of the Template.
    Lists with a problem are not saved. The Radio ID and the Radio Alias are
    the data of one radio: they are not saved in the Template."""
    found = tyt_og_template.problems(template.lists_of(tpl))
    if found:
        raise ActionError(found[0])
    on_file = template.revisions().get(template.name()) or 0
    _revision_check(template.name(), max(tpl.get("revision", 0), on_file) + 1)
    return template.save({key: value for key, value in tpl.items() if key != "radio"})


def template_open(path):
    """Open Template: the Template in this file becomes the current one. A file
    from another folder is copied into the folder of the Templates first."""
    try:
        path = template.bring_in(path)
    except (template.TemplateError, OSError) as e:
        raise ActionError(str(e))
    tpl = template_load(path)
    template.set_current(path)
    return tpl


def template_save_as(tpl, name):
    """Save Template As: the codeplug of the window as a new Template with this name, revision 1.
    It becomes the current Template."""
    wrong = template.name_problem(name)
    if wrong:
        raise ActionError(wrong)
    path = template.path_of(name)
    if path.exists() or name.lower() in (n.lower() for n in template.revisions()):
        raise ActionError("A saved codeplug with the name %s exists already. Enter a different name." % name)
    found = tyt_og_template.problems(template.lists_of(tpl))
    if found:
        raise ActionError(found[0])
    new = {key: value for key, value in tpl.items() if key != "radio"}
    new.update(revision=0, saved=None)
    saved = template.save(new, path)
    template.set_current(path)
    return saved


def saved_named(name):
    """The file of the saved codeplug with this name (case is not compared), or None."""
    return next((path for path in template.named_files() if template.name(path).lower() == name.lower()), None)


def template_copy_to(path):
    """Save Codeplug As in another folder: a copy of the open file goes there. The open file stays
    in the folder of the codeplugs, with its revisions (as Open Codeplug does it)."""
    try:
        shutil.copyfile(template.file(), path)
    except OSError as e:
        raise ActionError("Your codeplug is saved, but it couldn't be copied to %s (%s)."
                          % (Path(path).parent, e.strerror or e))


def template_replace(tpl, name):
    """Save Codeplug As with the name of a saved codeplug: the codeplug
    of the window becomes the next revision of that file, and it becomes the current one.
    The revision before it goes to template-history/, as with Save."""
    path = saved_named(name)
    if path is None:
        raise ActionError("There is no saved codeplug with the name %s." % name)
    found = tyt_og_template.problems(template.lists_of(tpl))
    if found:
        raise ActionError(found[0])
    _revision_check(template.name(path), (template.revisions().get(template.name(path)) or 0) + 1)
    new = {key: value for key, value in tpl.items() if key != "radio"}
    new["revision"] = 0                     # the next revision of that file, not of the one in the window
    saved = template.save(new, path)
    template.set_current(path)
    return saved


def codeplug_of(read):
    """The working codeplug of the window from what read_connected() gave:
    the four lists, the Radio ID and Radio Alias of that radio, and its settings."""
    image = next((read.data[n] for n in ("flash-first-1mb.bin", "flash-full.bin") if n in read.data), None)
    if image is None:
        raise ActionError("The data that was read does not contain a codeplug.")
    image = image[:tyt_og.FIRST_MB]
    radio = read.manifest.get("radio", {})
    codeplug = template.new(tyt_og_template.from_image(image),
                            {"radio_id": radio.get("radio_id"), "unit": radio.get("unit"), "read": read.manifest["taken"]})
    codeplug["radio"] = tyt_og_template.radio_of(image)
    settings = tyt_og_settings.settings_of(image)
    if settings is not None:                # None: a layout of the settings that is not known
        codeplug["settings"] = settings
    return codeplug


def model_block(link, ident, model=None):
    """The magnetic model for a Write (firmware 1.3.56 and later): (address, 4 KB, name), or None
    when the radio uses this model or a later one. The radio's two model sectors are read."""
    revision = ident.firmware_revision or ""
    radio = radio_types.TYPES.get(getattr(ident, "variant_firmware", None))
    cable = radio is not None and radio.link == radio_types.CABLE
    if not cable and (not revision.startswith("S6-") or firmware.number(revision[3:]) < wmm.FIRMWARE):
        return None
    try:
        model = model or wmm.current()
    except (ValueError, wmm.WmmError):
        return None                         # no model passes its checks: the Write goes on without one
    try:
        now = [link.read(oglink.AREA_FLASH, at, wmm.SECTOR) for at in wmm.ADDRESSES]
    except oglink.LinkError:
        if cable:                           # a firmware that has no place for a model yet
            return None
        raise
    found = wmm.plan(model, now)
    return None if found is None else (found[0], found[1], model.name)


# -- the World Magnetic Model (Help > Check for a Newer Magnetic Model) -----------------------
MODEL_NEWER = "%s was got from the Internet and checked. The next Write sends it to each radio."
MODEL_NONE = "There is no newer World Magnetic Model on the Internet. The radios keep %s."
MODEL_FILE = "%s was checked. The next Write sends it to each radio."
MODEL_FILE_OLDER = "%s was checked. The radios keep %s."
MODEL_EXPIRED = "%s is valid until %s. Get a newer World Magnetic Model from the Internet?"


def model_expired(today=None):
    """The question when the model in use has passed its last day (by this computer's date), or None."""
    try:
        now = wmm.current()
    except (ValueError, wmm.WmmError):
        return None
    if not now.expired(today):
        return None
    return MODEL_EXPIRED % (now.name, "%d December %d" % (now.valid_until.day, now.valid_until.year))


def model_check(get=codec.fetch):
    """Look on the Internet for a newer model; keep it if it passes. Returns the line to show."""
    try:
        now = wmm.current()
        found = wmm.newer(now, get)
        if found is None:
            return MODEL_NONE % now.name
        wmm.keep(found)
    except (ValueError, wmm.WmmError) as e:
        raise ActionError(str(e))
    return MODEL_NEWER % found.name


def model_file(path):
    """Select File: a model on this computer (NOAA's zip, or the .COF with its test values)."""
    try:
        now = wmm.current()
        found = wmm.from_file(path)
        if found.epoch <= now.epoch:
            return MODEL_FILE_OLDER % (found.name, now.name)
        wmm.keep(found)
    except (ValueError, wmm.WmmError) as e:
        raise ActionError(str(e))
    return MODEL_FILE % found.name


class _Stop(Exception):
    """A Write stopped by the Radio ID checks, before any data is written."""


def radio_id_change(tpl, ident, window=None):
    """The Radio ID change that a Write of `tpl` makes on the radio `ident`, or
    None. Raises ActionError if the Write must not go on. `window`: the codeplug
    of the window, for its contacts (`tpl` when omitted)."""
    radios, problem = detect.load_roster()
    if radios is None:
        raise ActionError(problem)
    try:
        return radio_ids.change_of(tpl, ident.unit, ident.radio_id, radios,
                                   radio_ids.known(window if window is not None else tpl))
    except radio_ids.RadioIdError as e:
        raise ActionError(str(e))




def write_option_problem(tpl, part):
    """Why the option for the "radio" (Radio ID and Radio Alias) or the "settings" cannot be on for a
    Write of `tpl`, or None."""
    data = tpl.get(part)
    if part == "settings":
        if data is None:
            return "This codeplug has no settings. Read a radio to get its settings."
        return next(iter(tyt_og_settings.problems(dict(data, write=True))), None)
    if not data or data.get("radio_id") in (None, ""):
        return "Enter a Radio ID in the Radio view first."
    return next(iter(tyt_og_template.radio_problems(dict(data, write=True))), None)


def missing_keys(lists, has):
    """[(channel number, Key), ...]: for each Key that a channel uses and the
    radio has no key for, the first channel that uses it."""
    found = {}
    for c in lists["channels"]:
        e = c.get("encryption") or ""
        if c.get("mode") in tyt_og_codeplug.DIGITAL and e.startswith("key ") and int(e[4:]) not in has:
            found.setdefault(int(e[4:]), c["number"])
    return [(number, key) for key, number in sorted(found.items())]


def write_connected(write=False, progress=None, tpl=None, radio_change=None, set_clock=False, stage=None,
                    record=None, **gate_options):
    """Write the Template to the connected radio, through the write gate. Only
    the four lists change; all other data of the radio is kept. No backup is
    taken: the radio is read one time and nothing is saved. Returns
    (report, template).

    `tpl`: the Template to write, as it is in the window, changes that are not
    saved included. A Write does not save the Template; Save does that.
    Without it, the saved Template is written.

    `radio_change`: the Radio ID change from radio_id_change() that the
    operator confirmed. A Write that would change the Radio ID without it
    stops, and so does one where the radio does not have the Radio ID of the
    question (another radio was connected).

    `set_clock`: Set Clock at Write; the caller gives the setting of the program.

    `record`: (Codeplug Name, revision, save time) for the codeplug record in the radio
    (block type 12, 1.3.46). The window saves the codeplug first and gives its record;
    a Write of the saved Template (no `tpl`) uses the record of that file.

    `stage(name)`: told when each step of the gate starts (gate.run), and
    "settings" before the second Write that sets the settings of a
    radio that was wiped.

    Every Write also sends the magnetic model to a radio whose model is different
    (model_block); it never stops a Write."""
    if stage is not None:
        gate_options["stage"] = stage
    if set_clock:
        gate_options.setdefault("clock", clock_now)
    gate_options.setdefault("extra", model_block)
    saved = None
    try:
        saved = template_load()
    except ActionError:
        if tpl is None:
            raise
    if tpl is None:
        tpl = saved
        if record is None:
            record = (template.display_name(saved, template.name()), saved.get("revision", 0), saved.get("saved"))
    lists = template.lists_of(tpl)
    radio = tpl.get("radio")                 # Radio ID and Radio Alias: written only if the option is on
    settings = tpl.get("settings")           # the radio settings: written only if the option is on
    found = (tyt_og_template.problems(lists) + tyt_og_template.radio_problems(radio)
             + tyt_og_settings.problems(settings))
    if found:
        raise ActionError("The codeplug cannot be written. " + found[0])
    gate_options.setdefault("keep_backup", False)
    if radio_change is not None:
        gate_options["expect_unit"] = radio_change.unit
    missing = []
    wiped = {}          # a wiped radio: its identity

    def check(ident):
        nonlocal settings
        settings = tyt_og_settings.for_radio(settings, ident.variant_firmware)      # only what this radio uses
        if ident.locked:
            # A wiped radio has no Radio ID: the Radio ID of the codeplug, or of the Radio Profile.
            wiped["ident"] = ident
            number = (radio_change.new if radio_change is not None else
                      radio["radio_id"] if radio and radio.get("write") else ident.radio_id)
            if not number:
                return "The codeplug cannot be written. Enter a Radio ID."
            wiped["radio"] = {"radio_id": number, "write": True,
                              "alias": radio.get("alias", "") if radio and radio.get("write") else ""}
    gate_options.setdefault("check", check)

    def operation(before):
        has = tyt_og.keys_in(before)
        missing[:] = missing_keys(lists, has)
        if wiped:
            # The radio reads as empty. The channels, the lists and the Radio ID go in now. The radio
            # makes its own settings when it starts; a second Write then sets them.
            if wiped["ident"].fresh:
                # After a first install the radio holds the data of the other firmware. None of it
                # is kept: each block that is not as the codeplug wants it is sent. What stays: see
                # empty_codeplug.
                before = empty_codeplug(before)
            return tyt_og_settings.without_notice(tyt_og_template.apply_record(
                record, tyt_og_template.apply_radio(wiped["radio"], tyt_og_template.apply(lists, before))))
        present = tyt_og_template.radio_of(before)["radio_id"]
        wanted = radio
        if radio_change is not None:
            if present != radio_change.old:
                raise _Stop(radio_ids.OTHER_RADIO)
            if not radio_change.alias:              # the new Radio ID only; the radio keeps its Radio Alias
                wanted = dict(tyt_og_template.radio_of(before), radio_id=radio_change.new, write=True)
            elif not radio or radio.get("radio_id") != radio_change.new:
                raise _Stop(radio_ids.OTHER_RADIO)
        elif radio and radio.get("write") and radio.get("radio_id") != present:
            raise _Stop(radio_ids.NOT_CHANGED)     # a change of the Radio ID that was not confirmed
        return tyt_og_settings.without_notice(tyt_og_settings.apply_settings(
            settings, tyt_og_template.apply_record(
                record, tyt_og_template.apply_radio(wanted, tyt_og_template.apply(lists, before)))))

    def settings_only(before):
        try:
            return tyt_og_settings.without_notice(tyt_og_settings.apply_settings(settings, before))
        except ValueError as e:
            raise _Stop(str(e))

    try:
        report = change_connected(operation, write, progress, **gate_options)
        was_wiped = dict(wiped)
        # The radio has the codeplug: it was written, or the radio had all of it already (B,
        # Writes that stopped at the last check had sent the data; the next Write
        # found nothing to send, and the radio stayed "no codeplug yet").
        landed = report.done or bool(write and not report.to_write)
        if was_wiped and landed:                        # before a second Write: the radio has a codeplug now
            roster.set_first_install(report.identity.unit, False)
            listed = gate_options.get("radios") or {}
            if report.identity.unit in listed:
                listed[report.identity.unit].pop("first_install", None)
        if was_wiped and landed and settings and settings.get("write"):
            wiped.clear()                               # the radio is a normal radio now
            first = report
            if stage is not None:
                stage("settings")
            report = change_connected(settings_only, write, progress, **gate_options)
            report.written = first.written + [at for at in report.written if at not in first.written]
            report.done = first.done or report.done
    except _Stop as e:
        raise ActionError(str(e))
    report.warnings = list(missing)
    if was_wiped and landed:
        roster.forget_keys(report.identity.unit)        # the radio has no keys now
        roster.note_radio_id(report.identity.unit, was_wiped["radio"]["radio_id"])
    if report.done or not report.to_write:          # the radio has these lists now
        found = record[:2] if record else template_of(lists)    # the radio's own record first
        name, revision = found if found else (None, roster.NOT_SAVED)
        # The date of the last Write changes only if data was written.
        roster.note_template(report.identity.unit, revision, name=name, written=bool(report.done))
        if radio_change is not None and report.done:
            roster.note_radio_id(report.identity.unit, radio_change.new)
        elif radio and radio.get("write"):
            roster.note_radio_id(report.identity.unit, radio["radio_id"])
    return report, tpl


# -- Encryption Keys -----------------------------------------------------------------

def keys_export(table, path, passphrase):
    try:
        return keys.export_file(table, path, passphrase)
    except keys.KeysError as e:
        raise ActionError(str(e))


def keys_import(path, passphrase):
    try:
        return keys.import_file(path, passphrase)
    except keys.KeysError as e:
        raise ActionError(str(e))


def _connected(scan, open_link):
    """(the module of the connected radio, its device, how its link is opened)."""
    found = scan()
    cable = len(found.devices) == 1 and found.devices[0].kind == model.CABLE
    device = gate._one_radio(found, model.CABLE if cable else model.OUR_FIRMWARE)
    return _layer(device), device, open_link or (cable_radio.CableMemory if cable else gate._open)


USB_PTT_LOCKED = "The radio does not take this command now. Wipe Radio has locked it."
USB_PTT_OLD = "This command needs firmware 1.3.43 or later."
REJECTED = "The radio rejected the command (%s)."


def debug_connected(command, radios=None, scan=usbscan.scan, open_link=None):
    """The Debug window: `command` is "read" (the USB PTT setting),
    "on", "off" or "battery". Only a radio in normal mode; no backup read first, because this
    is one saved setting and not a codeplug Write. Returns (identity, result): (state, saved)
    for the setting, a usbptt.Battery for "battery". A radio on a cable has no USB PTT: "battery" only."""
    from .core import usbptt
    if radios is None:
        radios, _ = detect.load_roster()
    with detect.RADIO_LOCK:
        try:
            layer, device, open_link = _connected(scan, open_link)
            if device.kind == model.CABLE and command != "battery":
                raise ActionError(REJECTED % "USB PTT setting")
            link = open_link(device.port)
            try:
                ident = roster.check(layer.identify(link), radios or {})
                if ident.problems:
                    raise ActionError(ident.problems[0])
                if ident.locked:
                    raise ActionError(USB_PTT_LOCKED)
                if command == "battery":
                    result = usbptt.battery(link)
                else:
                    result = usbptt.setting(link, {"read": usbptt.READ, "on": usbptt.ON, "off": usbptt.OFF}[command])
            finally:
                link.close()
        except (usbptt.Refused, usbptt.NeedsNewFirmware):     # not locked (checked above): an older firmware
            raise ActionError(REJECTED % "battery report" if device.kind == model.CABLE else USB_PTT_OLD)
        except (gate.GateError, oglink.LinkError) as e:
            raise ActionError(str(e))
    return ident, result


def read_keys_connected(known=None, radios=None, scan=usbscan.scan, open_link=None, **_unused):
    """Read Keys: the Encryption Keys of the connected radio,
    as a table for the Encryption Keys list. Nothing is saved and nothing is
    written. Returns (table, identity). `known`: the table in the window,
    for the Key Aliases."""
    if radios is None:
        radios, _ = detect.load_roster()
    with detect.RADIO_LOCK:
        try:
            layer, device, open_link = _connected(scan, open_link)
            link = open_link(device.port)
            try:
                ident = roster.check(layer.identify(link), radios or {})
                if ident.problems:
                    raise ActionError(ident.problems[0])
                if ident.locked:
                    raise ActionError(model.NO_CODEPLUG)
                found = layer.all_keys(link)
            finally:
                link.close()
        except (gate.GateError, oglink.LinkError) as e:
            raise ActionError(str(e))
    return keys.from_radio(found, known), ident


def write_keys_connected(table, progress=None, radios=None, scan=usbscan.scan, open_link=None,
                         wait_for_restart=gate._wait_for_restart, pause=time.sleep, **_unused):
    """Write Keys: send the Encryption Keys to the connected
    radio, after the same identity check as a Write. A key that the radio has
    already is not sent again. Each key that is sent is read from the radio
    and compared. The radio then has the keys of the table and no others: a key that is
    not in the table is removed. Returns a result with .identity, .written, .identical, .removed (Keys)
    and .done. The keys are not saved on this computer."""
    found = keys.problems(table)
    if found:
        raise ActionError("The keys cannot be written. " + found[0])
    if not table["keys"]:
        raise ActionError("There are no Encryption Keys. Add a key first.")
    if radios is None:
        radios, problem = detect.load_roster()
        if radios is None:
            raise ActionError(problem)
    result = SimpleNamespace(identity=None, written=[], identical=[], removed=[], done=False)
    wanted = {k["key_id"]: (keys.AES, k["value"]) for k in table["keys"]}
    started = False

    def say(done, total, text):
        if progress:
            progress(done, total, text)

    def stop(text):
        error = ActionError(text + (" Write the keys again." if started else " No keys were written to the radio."))
        error.report = result
        return error

    with detect.RADIO_LOCK:
        held, usbscan.CHOICE.held = usbscan.CHOICE.held, True   # the selected radio can go away for its restart
        try:
            layer, device, open_link = _connected(scan, open_link)
            cable = device.kind == model.CABLE
            link = open_link(device.port)
            busy = False
            try:
                ident = result.identity = roster.check(layer.identify(link), radios)
                gate.check_identity(ident, None)
                if ident.locked:            # the keys go to the radio after its codeplug
                    raise stop(model.NO_CODEPLUG)
                link.show_busy_screen()
                busy = True
                total = len(wanted) + 1
                extra = [n for n in layer.all_keys(link) if n not in wanted]
                started = bool(extra)
                layer.remove_keys(link, extra)
                result.removed = extra
                for n, (key_id, want) in enumerate(wanted.items()):
                    say(n, total, "Writing keys")
                    if layer.key_of(link, key_id) == want:
                        result.identical.append(key_id)
                        continue
                    started = True
                    layer.store_key(link, key_id, *want)
                    if layer.key_of(link, key_id) != want:
                        raise stop("Write failed. The key in the radio for Key %d is not the key that "
                                   "was sent." % key_id)
                    result.written.append(key_id)
                say(total, total, "Resetting radio")
                link.restart()
                busy = False
                if cable:                   # its port stays: the radio is asked, on the same link
                    link.wait_after_restart(pause)
                    correct = layer.all_keys(link) == wanted
            finally:
                if busy:                    # stopped part-way: the radio leaves its programming screen
                    try:
                        link.restart()
                    except oglink.LinkError:
                        pass
                link.close()
            if not cable:
                device = wait_for_restart(device.port)
                link = open_link(device.port)
                try:
                    if layer.identify(link).unit != ident.unit:
                        raise stop("After the reset, a different radio answered. "
                                   "Make sure that the correct radio is connected.")
                    correct = layer.all_keys(link) == wanted
                finally:
                    link.close()
            if not correct:
                raise stop("After the reset, the keys in the radio are not the keys that were written.")
        except gate.GateError as e:
            raise stop(str(e).replace(" No data was written to the radio.", ""))
        except oglink.LinkError as e:
            raise stop(str(e))
        finally:
            usbscan.CHOICE.held = held
    result.done = True
    roster.note_keys(ident.unit, keys.shown(table))
    keys.note(ident.unit, ident.label, ident.radio_id, table, "written" if result.written or result.removed else "identical")
    return result


# -- firmware update (core.update): four steps, in this order ------------------

def _update_error(e):
    error = ActionError(str(e))
    error.firmware_incomplete = getattr(e, "firmware_incomplete", False)
    return error


def _radios():
    radios, problem = detect.load_roster()
    if radios is None:
        raise ActionError(problem)
    return radios


def load_package(path):
    try:
        return package.load(path)
    except package.PackageError as e:
        raise ActionError(str(e))


# -- Set Up This Computer --------------------------------------------------------

def setup_needed():
    """Linux: the access rules are not on the computer. Windows: a radio in Firmware Update mode
    is connected and does not have the driver."""
    return pc_setup.needed()


def setup_computer():
    """The computer asks for the password or the permission. Returns the result as text."""
    try:
        return pc_setup.run()
    except pc_setup.SetupError as e:
        raise ActionError(str(e))


# -- the firmware list ------------------------------------------------------------------

def firmware_list(variant=None):
    """The firmware that can be used (core.firmware.Item), newest first."""
    return firmware.items(variant)


def firmware_import(path):
    """Import Firmware: an update package from a file goes into the list."""
    try:
        return firmware.import_file(path)
    except firmware.FirmwareError as e:
        raise ActionError(str(e))


def firmware_remove(item):
    """Remove Firmware: one added firmware goes out of the list."""
    try:
        firmware.remove(item)
    except firmware.FirmwareError as e:
        raise ActionError(str(e))


def firmware_check():
    """Check for New Firmware: the update packages on GitHub that are not in the list."""
    try:
        return firmware.available()
    except firmware.FirmwareError as e:
        raise ActionError(str(e))


def firmware_get(entries):
    """Get the update packages that firmware_check() gave. Returns the Items."""
    try:
        return [firmware.get(entry) for entry in entries]
    except firmware.FirmwareError as e:
        raise ActionError(str(e))


# -- the voice codec file ----------------------------------------------------------------

def _with_codec(pkg, data):
    try:
        return pkg.with_codec(data)
    except package.PackageError as e:
        raise ActionError(str(e))


def codec_kept(pkg):
    """This update package with its voice codec, if the package is complete or
    the voice codec file is on this computer. Else None. No Internet."""
    if pkg.complete:
        return pkg
    data = codec.kept(pkg.codec["donor_sha256"])
    return _with_codec(pkg, data) if data is not None else None


def codec_sources(pkg):
    """Where the voice codec file of this package can be got on the Internet, in order."""
    return [] if pkg.complete else codec.sources(pkg.codec["donor_sha256"])


def codec_get(pkg, report=None):
    """Get from the Internet: try each source, keep the file, add the codec."""
    try:
        return _with_codec(pkg, codec.from_internet(pkg.codec["donor_sha256"], report=report))
    except codec.CodecError as e:
        raise ActionError(str(e))


def codec_file(pkg, path):
    """Select File: the voice codec file (or a zip that holds it) on this computer."""
    try:
        return _with_codec(pkg, codec.from_file(path, pkg.codec["donor_sha256"]))
    except codec.CodecError as e:
        raise ActionError(str(e))


def same_radio(before, now):
    """Is the radio that is connected now the radio of `before`? Both are
    identities; a radio that is not identified is never the same radio."""
    return bool(before and now and before.unit and now.unit == before.unit)


def update_allowed(ident, pkg):
    """Is this package for the radio with this identity? No radio is read."""
    try:
        update.check_package(ident, pkg)
    except update.UpdateError as e:
        raise _update_error(e)


UPDATE_CANCELED = "Update canceled. No data was written to the radio."
STAGES = ("backup", "mode", "send", "normal", "verify")


def _seconds(limit):
    """The seconds of a wait for the radio. No limit (None): the
    window waits until the radio is ready or Cancel is clicked. Entering Firmware Update
    mode needs hands on the radio, and the identity check refuses another radio, so a
    long wait sends nothing by surprise. A number is for tests."""
    return itertools.count() if limit is None else range(limit)


def update_run(pkg, stage=None, progress=None, canceled=None, wait_seconds=None, pause=None, scan=None,
               prepare=None, send=None, confirm=None, identify=None):
    """The whole guided update: the four steps and the two waits for the
    operator. `stage(name, ticket)` is called when each of STAGES starts;
    `canceled()` is asked during the waits only. The command line and the
    window both use this. Returns (ticket, outcome).

    While it waits for Firmware Update mode, a radio that is in normal mode
    again after it was turned off is identified (`identify(device)` gives its
    Hardware ID). If it is another radio, the update stops: nothing is written.
    A radio in Firmware Update mode cannot be identified, so this makes a swap
    of radios less likely to go unseen; it cannot make it impossible. The scan
    is once a second: a swap where one radio goes and the next is in normal
    mode between two scans is not seen. A radio takes longer than that to
    start, so this is unlikely, but it is possible."""
    import time
    pause = pause or time.sleep
    scan = scan or usbscan.scan
    canceled = canceled or (lambda: False)
    tell = stage or (lambda name, ticket: None)

    def wait(found, when_canceled):
        for _ in _seconds(wait_seconds):
            if canceled():
                raise ActionError(when_canceled)
            got = found()
            if got:
                return got
            pause(1)
        return None

    tell("backup", None)
    ticket = update_prepare(pkg, progress, **(prepare or {}))
    tell("mode", ticket)
    identify = identify or (lambda device: update.unit_of(device, tyt_og.gate_rules(), lock=detect.RADIO_LOCK))
    off = [False]                           # the radio left normal mode since the wait started

    def mode_or_another():
        now = scan()
        normal = [d for d in now.devices if d.kind == model.OUR_FIRMWARE]
        if not normal:
            off[0] = True
        elif off[0]:
            off[0] = False
            try:
                unit = identify(normal[0])
            except update.UpdateError as e:
                raise _update_error(e)
            if unit != ticket.identity.unit:
                raise ActionError(update.ANOTHER_RADIO)
        return update_find(ticket, now)

    if not wait(mode_or_another, UPDATE_CANCELED):
        raise ActionError("The radio is not in Firmware Update mode. No data was written to the radio.")
    tell("send", ticket)
    update_send(ticket, progress, **(send or {}))
    tell("normal", ticket)
    _wait_normal(wait, scan)
    pause(3)                                # the radio completes its start
    tell("verify", ticket)
    return ticket, update_confirm(ticket, progress, **(confirm or {}))


def _wait_normal(wait, scan):
    if not wait(lambda: [d for d in scan().devices if d.kind == model.OUR_FIRMWARE],
                "Verification canceled. The firmware was written to the radio. The update was not verified."):
        raise ActionError("Verification failed. The radio is not in normal mode. "
                          "If the radio does not start, update it again.")


def profiles_for(pkg):
    """The Radio Profiles that an update package can be used for:
    [(Hardware ID, entry)], sorted by name."""
    found = [(unit, entry) for unit, entry in _radios().items() if entry.get("variant") == pkg.variant]
    return sorted(found, key=lambda item: (item[1].get("label") or "", item[0]))


RECOVER_STAGES = ("send", "normal", "verify")
INSTALL_CANCELED = "Canceled. The firmware in the radio was not changed."
INSTALL_TO_COMPLETE = "To complete the install, select Install Sentinel6 Firmware… again."
INSTALL_NOT_NORMAL = ("The radio is not in normal mode. The firmware was written to the radio. "
                      "Turn the radio off and on. " + INSTALL_TO_COMPLETE)
INSTALL_NORMAL_CANCELED = "Canceled. The firmware was written to the radio. " + INSTALL_TO_COMPLETE
TYT_KINDS = (model.TYT_DOWNLOAD, model.TYT_OEM, model.TYT_UNKNOWN)
radio_name_problem = oem.name_problem


# -- an install that stopped after the firmware was sent ---------------------------
# The first start after an install from TYT firmware can end in Firmware Update mode
# and needs a second start. The install keeps a note of what it sent until the radio is
# verified, so that steps 4 and 5 can be done later without sending the firmware again. The note holds no key material.

def _pending_install_file():
    return paths.home() / "install-pending.json"


_pending_seen = [None, None]            # (the file as it was read: time and size), the note


def install_pending():
    """The install that stopped after its firmware was sent, as a dict, or None.
    The file is read again only when it changed: the window asks at each status."""
    path = _pending_install_file()
    try:
        info = path.stat()
    except OSError:
        _pending_seen[:] = [None, None]
        return None
    stamp = (info.st_mtime_ns, info.st_size)
    if _pending_seen[0] != stamp:
        try:
            entry = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            entry = None
        wanted = ("package", "backup_folder", "variant", "name")
        _pending_seen[:] = [stamp, entry if isinstance(entry, dict) and all(k in entry for k in wanted) else None]
    return _pending_seen[1]


def install_pending_for(ident, device=None):
    """The note of the stopped install, if the connected radio can be the radio of the
    note; else None. A radio that is set up already (its Radio Profile has the name of
    the note and no mark "no codeplug yet") makes the note old: the note is removed.
    A radio with no Radio Profile must be on the USB port of the install."""
    note = install_pending()
    if note is None or ident is None:
        return None
    if getattr(ident, "in_roster", False):
        if ident.label != note["name"]:
            return None
        if not getattr(ident, "fresh", False):
            _install_done()                 # the install of this radio was completed in another way
            return None
        return note
    port = getattr(device, "usb_port", None)
    if note.get("usb_port") and port and port != note["usb_port"]:
        return None
    return note


def install_radio_id_problem(text):
    """Why the entry for the Radio ID of an install cannot be used, or None. An empty
    entry is good: the radio gets radio_ids.DEFAULT. All Call and the system addresses
    are refused (tyt_og_template.RADIO_ID_MAX)."""
    text = (text or "").strip()
    if not text:
        return None
    number = int(text) if text.isascii() and text.isdigit() else text       # not a number: the text, refused
    found = tyt_og_template.radio_problems({"write": True, "radio_id": number, "alias": ""})
    return found[0] if found else None


def install_radio_id(text):
    """The Radio ID of an install from the entry of the operator."""
    text = (text or "").strip()
    return int(text) if text else radio_ids.DEFAULT


INSTALL_NO_CODEPLUG = ("The Sentinel6 firmware is installed and verified, but the radio did not get its "
                       "Radio ID. Open a codeplug and click Write. ")


def _install_codeplug(ticket, outcome, number, progress, **gate_options):
    """The last step of an install: the radio gets an empty
    codeplug with its Radio ID, through the same Write as each codeplug. The data of the
    TYT firmware goes, and the radio is not a radio with no codeplug from then on."""
    tpl = template.new({}, "install")
    tpl["radio"] = {"write": True, "radio_id": number, "alias": ""}
    report, _ = write_connected(True, progress, tpl=tpl, expect_unit=outcome.identity.unit, **gate_options)
    return report


def _give_radio_id(ticket, outcome, number, tell, progress, pause, codeplug):
    number = number or radio_ids.DEFAULT
    tell("codeplug", ticket)
    pause(3)                                # the link of the verification is closed
    try:
        (codeplug or _install_codeplug)(ticket, outcome, number, progress)
    except ActionError as e:
        raise ActionError(INSTALL_NO_CODEPLUG + str(e))
    outcome.radio_id = number


def _note_install(ticket):
    entry = {"package": str(ticket.package.path), "backup_folder": str(ticket.backup_folder),
             "variant": ticket.install["variant"], "name": ticket.install["name"], "usb_port": ticket.usb_port,
             "radio_id": ticket.install.get("radio_id"),
             "sent": datetime.now().strftime("%Y-%m-%d %H:%M:%S")}
    path = _pending_install_file()
    paths.make_private_dir(path.parent)
    path.unlink(missing_ok=True)
    paths.write_private(path, (json.dumps(entry, indent=1) + "\n").encode("utf-8"))


def _install_done():
    _pending_install_file().unlink(missing_ok=True)
    _pending_seen[:] = [None, None]


def _wait_normal_install(ticket, scan, pause, canceled, tell, wait_seconds):
    """Step 4 of an install: wait for the radio in normal mode. A radio that
    starts in Firmware Update mode again gets the hint (stage "again"), and
    the waiting time starts again at each start of the radio."""
    left, gone = wait_seconds, False
    while left is None or left > 0:
        if canceled():
            raise ActionError(INSTALL_NORMAL_CANCELED)
        devices = scan().devices
        ours = [d for d in devices if d.kind == model.OUR_FIRMWARE]
        if ours:
            return ours[0]
        if not devices:
            gone = True
        elif gone and any(d.kind in TYT_KINDS for d in devices):
            gone = False
            tell("again", ticket)
            left = wait_seconds
        pause(1)
        if left is not None:
            left -= 1
    raise ActionError(INSTALL_NOT_NORMAL)


def install_finish(stage=None, progress=None, canceled=None, wait_seconds=None, pause=None, scan=None,
                   confirm=None, codeplug=None):
    """Steps 4 and 5 of an install that stopped after its firmware was sent:
    the radio in normal mode, then the verification and the Radio Profile.
    The firmware is not sent again. Returns (ticket, outcome)."""
    pause = pause or time.sleep
    scan = scan or usbscan.scan
    canceled = canceled or (lambda: False)
    tell = stage or (lambda name, ticket: None)
    entry = install_pending()
    if entry is None:
        raise ActionError("There is no install to complete.")
    try:
        pkg = package.load(entry["package"])
        ticket = update.install_ticket(pkg, entry["variant"], entry["name"], Path(entry["backup_folder"]),
                                       entry.get("usb_port"))
        ticket.install["radio_id"] = entry.get("radio_id")
    except (package.PackageError, update.UpdateError) as e:
        raise ActionError(str(e))
    tell("normal", ticket)
    device = _wait_normal_install(ticket, scan, pause, canceled, tell, wait_seconds)
    try:
        unit = (confirm or {}).get("unit_of", update.unit_of)(device, tyt_og.gate_rules(), lock=detect.RADIO_LOCK)
    except update.UpdateError as e:
        raise _update_error(e)
    profile = ((confirm or {}).get("radios") or _radios()).get(unit)
    other = ActionError("This radio is not radio %s. Connect radio %s. No data was written to the radio."
                        % (entry["name"], entry["name"]))
    if profile and profile.get("label") != entry["name"]:            # a note that belongs to another radio
        raise other
    if profile and not profile.get("first_install"):
        # This radio is set up already: the note is old. Nothing is changed (review, 1.3.12:
        # the mark "no codeplug yet" came back, and the next Write emptied the radio).
        _install_done()
        raise ActionError("There is no install to complete.")
    port = getattr(device, "usb_port", None)
    if not profile and entry.get("usb_port") and port and port != entry["usb_port"]:
        raise other                         # no Radio Profile: only the radio on the USB port of the install
    tell("verify", ticket)
    outcome = update_confirm(ticket, progress, **{k: v for k, v in (confirm or {}).items() if k != "unit_of"})
    _install_done()
    _give_radio_id(ticket, outcome, entry.get("radio_id"), tell, progress, pause, codeplug)
    return ticket, outcome


def install_run(pkg, variant, name, stage=None, progress=None, canceled=None, wait_seconds=None, pause=None,
                scan=None, take=None, send=None, confirm=None, radio_id=None, codeplug=None):
    """A first install: a radio that has the firmware of its manufacturer gets
    the Sentinel6 firmware. A backup of its whole memory chip is made first,
    read 2 times and compared. Then the same steps as an update. At the first
    start the radio gets its Radio Profile, and its factory data goes into the
    backup. `variant`: "5w" or "10w", as the operator selected; `name`: the
    name of the radio. Returns (ticket, outcome)."""
    import time
    pause = pause or time.sleep
    scan = scan or usbscan.scan
    canceled = canceled or (lambda: False)
    tell = stage or (lambda name, ticket: None)

    def wait(found, when_canceled):
        for _ in _seconds(wait_seconds):
            if canceled():
                raise ActionError(when_canceled)
            got = found()
            if got:
                return got
            pause(1)
        return None

    if variant != pkg.variant:
        raise ActionError("Wrong firmware. This update package is for %s radios. You selected a %s radio. "
                          "No data was written to the radio." % (package.WORDS[pkg.variant], package.WORDS.get(variant, "?")))
    if not pkg.complete:
        raise ActionError("The firmware has no voice codec. No data was written to the radio.")
    devices = scan().devices
    if len(devices) != 1 or devices[0].kind != model.TYT_OEM:
        raise ActionError("Connect one radio with TYT firmware only, in normal mode. Connected now: %s. "
                          "No data was written to the radio." % (", ".join(d.text for d in devices) or "none"))
    usb_port = devices[0].usb_port
    tell("backup", None)
    detect.RADIO_LOCK.acquire()
    try:
        folder = oem.take(name, usb_port, progress=progress, **(take or {}))
    except oem.OemError as e:
        raise ActionError(str(e))
    finally:
        detect.RADIO_LOCK.release()
    try:
        ticket = update.install_ticket(pkg, variant, name, folder, usb_port)
    except update.UpdateError as e:
        raise _update_error(e)
    ticket.install["radio_id"] = radio_id or radio_ids.DEFAULT
    tell("mode", ticket)
    if not wait(lambda: update_find(ticket, scan()), INSTALL_CANCELED):
        raise ActionError("The radio is not in Firmware Update mode. The firmware in the radio was not changed.")
    tell("send", ticket)
    update_send(ticket, progress, **(send or {}))
    _note_install(ticket)                   # until the radio is verified: steps 4 and 5 can be done later
    tell("normal", ticket)
    _wait_normal_install(ticket, scan, pause, canceled, tell, wait_seconds)
    pause(3)                                # the radio completes its start
    tell("verify", ticket)
    outcome = update_confirm(ticket, progress, **(confirm or {}))
    _install_done()
    _give_radio_id(ticket, outcome, ticket.install["radio_id"], tell, progress, pause, codeplug)
    return ticket, outcome


# -- Restore to OEM Firmware ------------------------------------------------------------

RESTORE_STAGES = ("backup", "check", "mode", "send", "normal", "write", "verify")
RESTORE_CANCELED = "Canceled. The firmware in the radio was not changed."
RESTORE_INCOMPLETE = ("The transfer stopped (%s). The radio has no complete firmware and does not start in normal "
                      "mode. Put the radio in Firmware Update mode and click Recover to put the Sentinel6 firmware "
                      "back on the radio.")
RESTORE_NOT_WRITTEN = ("The TYT firmware was written to the radio. The Pre-S6 Backup was not written. "
                       "Turn on the radio in normal mode and click Restore to OEM Firmware again.")


def restore_backups(unit):
    """The Pre-S6 Backups of the radio with this Hardware ID, newest first: [(folder, description)]."""
    return restore.backups_for(unit)


def restore_tyt_file(path, variant):
    """The TYT firmware file that the user selected, checked against the known files."""
    try:
        data = Path(path).read_bytes()
    except OSError as e:
        raise ActionError("Unable to read the file: %s" % e)
    try:
        return restore.tyt_file(data, variant)
    except restore.RestoreError as e:
        raise ActionError(str(e))


def _write_pre_s6(usb_port, chip, about, progress, verifying, unit_unknown_ok, open_oem):
    open_oem = open_oem or oem.OemLink
    detect.RADIO_LOCK.acquire()
    try:
        link = open_oem(usb_port)
        try:
            return restore.write_back(link, chip, about, progress, verifying, unit_unknown_ok)
        finally:
            link.close()
    except (restore.RestoreError, oem.OemError) as e:
        raise ActionError(str(e))
    finally:
        detect.RADIO_LOCK.release()


def restore_tyt_run(folder, tyt, stage=None, progress=None, canceled=None, wait_seconds=None, pause=None, scan=None,
                    radios=None, rules=None, open_link=None, open_update_link=None, open_oem=None, backups_root=None):
    """Restore to OEM Firmware: the connected radio with the Sentinel6 firmware gets
    the TYT firmware `tyt` (a restore.TytFile) and then its Pre-S6 Backup in
    `folder`. With `folder` None: Factory Defaults, the TYT firmware, the TYT
    fonts and an erased memory. Every check is done before anything is sent.
    Returns (ticket, outcome)."""
    import time
    pause = pause or time.sleep
    scan = scan or usbscan.scan
    canceled = canceled or (lambda: False)
    tell = stage or (lambda name, ticket: None)
    rules = rules or tyt_og.gate_rules()
    radios = radios if radios is not None else _radios()
    open_link = open_link or oglink.OgLink

    def wait(found, when_canceled):
        for _ in _seconds(wait_seconds):
            if canceled():
                raise ActionError(when_canceled)
            got = found()
            if got:
                return got
            pause(1)
        return None

    tell("backup", None)
    try:
        device = gate._one_radio(scan())
    except gate.GateError as e:
        raise ActionError(str(e))
    detect.RADIO_LOCK.acquire()
    try:
        with open_link(device.port) as link:
            ident = roster.check(rules.identify(link), radios)
            if not ident.unit or not ident.in_roster:
                raise ActionError("This radio has no Radio Profile. Save the Radio Profile first. "
                                  "No data was written to the radio.")
            registers = rules.factory_data(link) if rules.factory_data else None
            backup_folder = None
            if not getattr(ident, "locked", False):         # a wiped radio has nothing to back up
                backup_folder = backup.take(ident, rules.parts(link), root=backups_root, progress=progress).folder
            tell("check", None)
            if folder is None:
                about, chip = {}, None
                if tyt.variant != ident.roster_variant:
                    raise restore.RestoreError(restore.wrong_file(tyt.variant, ident.label or ident.unit,
                                                                  ident.roster_variant))
            else:
                about, chip = restore.check_backup(folder, registers, ident.roster_variant, tyt,
                                                   ident.label or ident.unit)
    except (oglink.LinkError, backup.BackupError) as e:
        raise ActionError("%s No data was written to the radio." % e)
    except restore.RestoreError as e:
        raise ActionError(str(e))
    finally:
        detect.RADIO_LOCK.release()
    fresh = folder is None
    ticket = restore.Ticket(ident, device.usb_port, None if fresh else Path(folder), about, tyt, backup_folder)
    if not fresh:
        roster.set_restoring(ident.unit, Path(folder).name, tyt.version)
    tell("mode", ticket)
    try:
        if not wait(lambda: update_find(ticket, scan()), RESTORE_CANCELED):
            raise ActionError("The radio is not in Firmware Update mode. The firmware in the radio was not changed.")
    except ActionError:
        roster.set_restoring(ident.unit, None)
        raise
    tell("send", ticket)
    open_update_link = open_update_link or fwlink.UpdateLink
    unit = None
    try:
        with open_update_link(ticket.usb_port) as link:
            block = fwlink.identify(link)           # before anything is erased
            if fresh:
                unit = restore.fingerprint(block)
                if not unit:
                    raise restore.RestoreError(restore.NO_UNIT_BLOCK)
                roster.set_restoring(ident.unit, None, tyt.version, fresh=unit)
            else:
                restore.check_loader_unit(block, about)
            fwlink.send(link, tyt.application, progress, fonts=tyt.fonts if fresh else None, started=True)
    except restore.RestoreError as e:
        roster.set_restoring(ident.unit, None)
        raise ActionError(str(e))
    except fwlink.UpdateLinkError as e:
        if e.firmware_incomplete:
            error = ActionError(RESTORE_INCOMPLETE % e)
            error.firmware_incomplete = True
            raise error
        roster.set_restoring(ident.unit, None)
        raise ActionError("%s The firmware in the radio was not changed." % e)
    tell("normal", ticket)
    if not wait(lambda: [d for d in scan().devices if d.kind == model.TYT_OEM], RESTORE_NOT_WRITTEN):
        raise ActionError("The radio is not in normal mode. " + RESTORE_NOT_WRITTEN)
    pause(3)                                # the radio completes its start
    tell("write", ticket)
    if fresh:
        outcome = _erase_fresh(ticket.usb_port, unit, progress, lambda: tell("verify", ticket), open_oem)
    else:
        outcome = _write_pre_s6(ticket.usb_port, chip, about, progress, lambda: tell("verify", ticket), True,
                                open_oem)
    roster.note_restored(ident.unit, tyt.version)
    return ticket, outcome


def _erase_fresh(usb_port, unit, progress, verifying, open_oem):
    open_oem = open_oem or oem.OemLink
    detect.RADIO_LOCK.acquire()
    try:
        link = open_oem(usb_port)
        try:
            return restore.erase_fresh(link, unit, progress, verifying)
        finally:
            link.close()
    except (restore.RestoreError, oem.OemError) as e:
        raise ActionError(str(e))
    finally:
        detect.RADIO_LOCK.release()


def restore_tyt_pending(radios=None):
    """[(Hardware ID, entry)]: the radios with a Restore to OEM Firmware that is not done."""
    return roster.restoring(radios if radios is not None else _radios())


def restore_tyt_resume(unit, stage=None, progress=None, scan=None, radios=None, open_oem=None, root=None):
    """The rest of a Restore to OEM Firmware that stopped after the TYT firmware
    was written: the connected radio with TYT firmware gets its Pre-S6 Backup.
    Only if its a2 07 block is the block in the backup. Returns (ticket, outcome)."""
    scan = scan or usbscan.scan
    tell = stage or (lambda name, ticket: None)
    radios = radios if radios is not None else _radios()
    entry = radios.get(unit) or {}
    mark = entry.get("restoring") or {}
    if mark.get("fresh"):
        return _resume_fresh(unit, entry, mark, tell, progress, scan, open_oem)
    folder = Path(root or oem.folder()) / (mark.get("backup") or "-")
    try:
        about = oem.load(folder)
    except oem.OemError:
        raise ActionError(restore.DAMAGED if folder.exists() else restore.NO_BACKUP)
    if oem.CHIP_FILE not in [f["name"] for f in about.get("files", [])]:
        raise ActionError(restore.DAMAGED)
    chip = (folder / oem.CHIP_FILE).read_bytes()             # its checksum was checked by oem.load
    devices = scan().devices
    if len(devices) != 1 or devices[0].kind != model.TYT_OEM:
        raise ActionError("Connect one radio with TYT firmware only, in normal mode. Connected now: %s. "
                          "No data was written to the radio." % (", ".join(d.text for d in devices) or "none"))
    ident = model.Identity()
    ident.unit, ident.label, ident.radio_id = unit, entry.get("label"), entry.get("radio_id")
    ident.in_roster, ident.roster_variant = True, entry.get("variant")
    tyt = restore.TytFile(mark.get("tyt") or "", entry.get("variant"), "", b"")
    ticket = restore.Ticket(ident, devices[0].usb_port, folder, about, tyt)
    tell("write", ticket)
    outcome = _write_pre_s6(ticket.usb_port, chip, about, progress, lambda: tell("verify", ticket), False, open_oem)
    roster.note_restored(unit, tyt.version or "firmware")
    return ticket, outcome


def _connected_tyt_radio(scan):
    devices = scan().devices
    if len(devices) != 1 or devices[0].kind != model.TYT_OEM:
        raise ActionError("Connect one radio with TYT firmware only, in normal mode. Connected now: %s. "
                          "No data was written to the radio." % (", ".join(d.text for d in devices) or "none"))
    return devices[0]


def _resume_fresh(unit, entry, mark, tell, progress, scan, open_oem):
    """The rest of a Factory Defaults: erase and verify. The radio must give the
    unit block that its loader gave."""
    device = _connected_tyt_radio(scan)
    ident = model.Identity()
    ident.unit, ident.label, ident.radio_id = unit, entry.get("label"), entry.get("radio_id")
    ident.in_roster, ident.roster_variant = True, entry.get("variant")
    tyt = restore.TytFile(mark.get("tyt") or "", entry.get("variant"), "", b"")
    ticket = restore.Ticket(ident, device.usb_port, None, {}, tyt)
    tell("write", ticket)
    outcome = _erase_fresh(ticket.usb_port, mark.get("fresh"), progress, lambda: tell("verify", ticket), open_oem)
    roster.note_restored(unit, tyt.version or "firmware")
    return ticket, outcome


def recover_run(pkg, unit, stage=None, progress=None, canceled=None, wait_seconds=None, pause=None, scan=None,
                radios=None, send=None, confirm=None):
    """Update a radio that is in Firmware Update mode and does not start in
    normal mode. `unit` is the Hardware ID of the Radio Profile that the
    operator selected for it. No backup is possible. Returns (ticket, outcome)."""
    import time
    pause = pause or time.sleep
    scan = scan or usbscan.scan
    canceled = canceled or (lambda: False)
    tell = stage or (lambda name, ticket: None)

    def wait(found, when_canceled):
        for _ in _seconds(wait_seconds):
            if canceled():
                raise ActionError(when_canceled)
            got = found()
            if got:
                return got
            pause(1)
        return None

    try:
        ticket = update.recover_ticket(pkg, unit, radios if radios is not None else _radios(), scan())
    except update.UpdateError as e:
        raise _update_error(e)
    tell("send", ticket)
    options = dict(send or {})
    options.setdefault("unit_block", _known_unit_block(unit))
    update_send(ticket, progress, **options)
    tell("normal", ticket)
    _wait_normal(wait, scan)
    pause(3)                                # the radio completes its start
    tell("verify", ticket)
    options = dict(confirm or {})
    options.setdefault("radios", radios)
    return ticket, update_confirm(ticket, progress, **options)


def _known_unit_block(unit):
    """The a2 07 block of this radio from its newest Pre-S6 Backup that has one, or None."""
    for _, about in restore.backups_for(unit):
        block = oem.unit_block(about)
        if block:
            return block
    return None


def update_check(pkg):
    """Is this package for the connected radio? Reads the identity only."""
    try:
        ident = roster.check(identify_connected_radio(), _radios())
        update.check_package(ident, pkg)
    except update.UpdateError as e:
        raise _update_error(e)
    return ident


def identify_connected_radio():
    device = _one_radio()
    try:
        with detect.RADIO_LOCK, oglink.OgLink(device.port) as link:
            return tyt_og.identify(link)
    except oglink.LinkError as e:
        raise ActionError(str(e))


def update_prepare(pkg, progress=None, **options):
    """Step 1: identify, check the package, make a backup."""
    try:
        return update.prepare(pkg, options.pop("radios", None) or _radios(), tyt_og.gate_rules(),
                              progress=progress, lock=detect.RADIO_LOCK, **options)
    except update.UpdateError as e:
        raise _update_error(e)


def update_find(ticket, scan=None):
    """Step 2: the radio in Firmware Update mode, or None while it is not there."""
    try:
        return update.find(ticket, scan or usbscan.scan())
    except update.UpdateError as e:
        raise _update_error(e)


def update_send(ticket, progress=None, **options):
    """Step 3: erase and write. A log of the transfer is kept with the backup."""
    import time
    lines, started = [], time.time()
    try:
        return update.send(ticket, progress, lambda text: lines.append("%8.2f  %s" % (time.time() - started, text)),
                           **options)
    except update.UpdateError as e:
        raise _update_error(e)
    finally:
        try:
            folder = ticket.backup_folder
            if folder is None:              # a Recover has no backup folder
                folder = paths.make_private_dir(paths.home() / "logs")
                name = "recover-%s-%s.log" % (ticket.identity.unit, time.strftime("%Y-%m-%d-%H%M%S"))
            else:
                name = "firmware-update.log"
            log = folder / name
            log.unlink(missing_ok=True)
            paths.write_private(log, ("%s\n%s\n" % (ticket.package.text, "\n".join(lines))).encode("utf-8"))
        except OSError:
            pass


def update_confirm(ticket, progress=None, **options):
    """Step 4: the radio is on again in normal mode. Verify the update."""
    try:
        return update.confirm(ticket, options.pop("radios", None) or _radios(),
                              tyt_og.gate_rules(ticket.package.build_entry()),
                              progress=progress, lock=detect.RADIO_LOCK,
                              learn=options.pop("learn", tyt_og.learn_build), **options)
    except update.UpdateError as e:
        raise _update_error(e)


def add_to_roster(variant, label=None, window=None):
    """Record the connected radio as a 5 W or a 10 W radio. Returns its identity.
    A radio with no Radio ID, or with the Radio ID of another Radio Profile,
    gets a random new Radio ID in its profile; the next Write asks, then writes
    it. `window`: the codeplug of the window, whose contacts the pick avoids."""
    device = _one_radio()
    try:
        with detect.RADIO_LOCK, _open(device) as link:
            ident = _layer(device).identify(link)
    except oglink.LinkError as e:
        raise ActionError(str(e))
    try:
        roster.add(ident, variant, label)
        radios = roster.load()
        if radio_ids.needs_new(ident.radio_id, radios, ident.unit):
            found = radio_ids.known(window)         # outside the lock: it reads the files
            roster.set_new_radio_id(ident.unit, lambda now: radio_ids.pick(now, found))
    except (ValueError, OSError, radio_ids.RadioIdError) as e:
        raise ActionError(str(e))
    radios, _ = detect.load_roster()
    return roster.check(ident, radios or {})
