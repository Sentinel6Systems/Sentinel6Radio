# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Sentinel6 CPS (S6 CPS). Only `write --write`, `restore --write`, `update --write` and
`recover --write` change a radio. Restore and update take a backup first; write does not. All four verify the radio afterwards.

    python3 -m s6cps                  the window
    python3 -m s6cps probe            shows the radios on USB (sends nothing to a radio)
    python3 -m s6cps identify         shows the Device Information of the connected radio   [--json]
    python3 -m s6cps read             reads the codeplug of the radio and shows it (saves nothing)
    python3 -m s6cps backup           makes a backup: reads the radio 2 times, compares, saves
    python3 -m s6cps backup --full    makes a backup of all 16 MB of memory (one time for each radio)
                                      Skips 0x810000-0x81FFFF (Last Heard, not readable)
    python3 -m s6cps list [FOLDER]    shows the codeplug in a backup (the newest backup, if you give no folder)
    python3 -m s6cps backups          shows the backups
    python3 -m s6cps profiles         shows the Radio Profiles
    python3 -m s6cps profiles save 5w|10w [NAME]
                                         saves the Radio Profile of the connected radio
    python3 -m s6cps firmware         shows the firmware list
    python3 -m s6cps firmware check   looks for new firmware (uses the Internet)
    python3 -m s6cps firmware check --get
                                         gets the new firmware and puts it in the firmware list
    python3 -m s6cps firmware import FILE
                                         puts the firmware of an update package file in the firmware list
    python3 -m s6cps firmware remove VERSION 5w|10w [--remove]
                                         removes one added firmware from the firmware list
    python3 -m s6cps update PACKAGE   shows an update package and if it is for the connected radio
    python3 -m s6cps update PACKAGE --write
                                         updates the firmware of the connected radio (guided)
                                         if the firmware has no voice codec and the voice codec file is
                                         not on this computer: add --get-codec (uses the Internet) or
                                         --codec=FILE (a file on this computer). Also for recover.
    python3 -m s6cps recover PACKAGE NAME [--write]
                                         updates a radio that does not start in normal mode. The radio
                                         must be in Firmware Update mode. NAME is its Radio Profile.
    python3 -m s6cps template         shows the Template
    python3 -m s6cps template new [FOLDER] [--replace]
                                         makes the Template from a saved backup (the newest, or FOLDER)
    python3 -m s6cps write            shows the changes that a Write of the Template makes
    python3 -m s6cps write --write    writes the Template to the connected radio
    python3 -m s6cps write --write --change-radio-id
                                         also gives the radio its new Radio ID (asked first in the window)
    python3 -m s6cps restore FOLDER   shows the changes that a Restore of that backup makes
    python3 -m s6cps restore FOLDER --write
                                         restores the backup (only to the radio that it came from)
    write and restore set the radio's clock from this computer's clock, if Set Clock at Write
    is on in the window. For one command only: add --set-clock or --no-set-clock.

Backups and Radio Profiles are in the folder Sentinel6CPS in your home folder, or in
the folder the environment variable S6CPS_HOME names.
"""

import json
import sys

from . import APP_NAME, __version__, detect


def _print_scan(scan):
    if not scan.devices:
        print("No radio is connected.")
    for d in scan.devices:
        print("%-28s %s  (%04x:%04x)" % (d.text, d.where, d.vid, d.pid))
        if d.detail:
            print("%-28s %s" % ("", d.detail))
    for p in scan.problems:
        print("NOTE: " + p)


def _print_identity(i):
    from .core.model import RADIO_TYPE
    row = lambda k, v: print("%-18s %s" % (k, v if v not in (None, "") else "-"))
    row("Radio Type", i.type_text)
    row("Radio ID", i.radio_id)
    row("Radio Alias", i.radio_name)
    row("Firmware Version", i.firmware_version)
    row("Firmware Type", RADIO_TYPE.get(i.variant_firmware))
    row("Factory Marking", RADIO_TYPE.get(i.variant_hardware, "None"))
    row("Firmware Revision", i.firmware_revision)
    row("Firmware Date", i.firmware_built)
    row("Type Number", i.platform_code)
    row("Settings Layout", i.settings_layout)
    row("Hardware ID", i.unit)
    if i.in_roster is not None:
        row("Radio Profile", "%s%s" % (RADIO_TYPE.get(i.roster_variant, "?"),
                                       ", named %s" % i.label if i.label else "") if i.in_roster else "not saved")
    for n in i.notes:
        print("NOTE: " + n)
    for p in i.problems:
        print("PROBLEM: " + p)


def _factory_data(out):
    """Save the radio's factory data (the flash chip's three security registers,
    768 bytes: calibration) to a new file. Reads only. The file is private."""
    import hashlib
    import os
    from .core import model, oglink
    from .devices import tyt_og
    link = None
    if not out or os.path.exists(out):
        print("factory-data OUT   (OUT must not exist yet)")
        return 2
    st = detect.detect(identify=False)
    if not st.device or st.device.kind != model.OUR_FIRMWARE:
        print(st.headline + ". " + st.advice)
        return 1
    try:
        with oglink.OgLink(st.device.port) as link:
            ident = tyt_og.identify(link)
            link.start_session()
            data = tyt_og.read_security_registers(link)
            again = tyt_og.read_security_registers(link)
    except oglink.LinkError as e:
        print("Read failed. %s" % oglink.stopped(e, link))
        return 1
    if link.session:
        print(oglink.OUT_OF_SERVICE)
    if data is None or data != again:
        print("Verification failed. The 2 copies of the factory data are not identical. No file was saved.")
        return 1
    fd = os.open(out, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(data)
    print("Radio ID %s, Hardware ID %s: %d bytes saved to %s (verified: 2 identical copies)"
          % (ident.radio_id, ident.unit, len(data), out))
    print("sha256 %s" % hashlib.sha256(data).hexdigest())
    for n in range(3):
        reg = data[n * 256:(n + 1) * 256]
        print("register %d: %d of 256 bytes are not FF" % (n + 1, 256 - reg.count(0xFF)))
    return 0


def _print_backup(result):
    m = result.manifest
    r = m["radio"]
    print("Backup of Radio ID %s, Hardware ID %s, %s" % (r.get("radio_id"), r.get("unit"), m["taken"]))
    print("Folder: %s" % result.folder)
    for f in m["files"]:
        print("  %-22s %9d bytes  sha256 %s...  %s" % (f["name"], f["bytes"], f["sha256"][:16], f["what"]))


def _backup(full):
    import time
    from . import actions
    from .devices import tyt_og_codeplug
    started = time.time()
    shown = [0]

    def progress(done, total, text):
        if time.time() - shown[0] > 0.5 or done == total:
            shown[0] = time.time()
            print("\r%3d%%  %-44s" % (done * 100 // total, text), end="", flush=True)

    try:
        result, lst = actions.backup_connected(full, progress)
    except actions.ActionError as e:
        print("\nBackup failed. %s" % e)
        return 1
    print("\rBackup successful and verified (%d s). The radio was read 2 times, and the copies are identical." % (time.time() - started))
    if result.out_of_service:
        print(oglink.OUT_OF_SERVICE)
    _print_backup(result)
    print()
    print("\n".join(tyt_og_codeplug.lines(lst)))
    return 0


def _read():
    """Read the codeplug of the connected radio and show it. Nothing is saved."""
    import time
    from . import actions
    from .devices import tyt_og_codeplug
    shown = [0]

    def progress(done, total, text):
        if time.time() - shown[0] > 0.5 or done == total:
            shown[0] = time.time()
            print("\r%3d%%  %-44s" % (done * 100 // total, text), end="", flush=True)

    try:
        read, lst = actions.read_connected(progress)
    except actions.ActionError as e:
        print("\nRead failed. %s" % e)
        return 1
    radio = read.manifest["radio"]
    if read.empty:
        print("\rThe radio has no codeplug yet. To give the radio a codeplug, write one to it.")
        return 0
    from .ui import words
    print("\rCodeplug read from %s. The codeplug was not saved."
          % words.profile_name(radio["radio_id"], radio["label"]))
    print()
    print("\n".join(tyt_og_codeplug.lines(lst)))
    return 0


def _list(folder):
    from . import actions
    from .core import backup
    from .devices import tyt_og_codeplug
    try:
        if folder is None:
            found = backup.find()
            if not found:
                print("There are no backups in %s." % backup.paths.backups())
                return 1
            folder = found[0][0]
        result = backup.load(folder)
        lst = actions.listing_of(result)
    except (backup.BackupError, actions.ActionError) as e:
        print(e)
        return 1
    _print_backup(result)
    print("The files in the backup match their checksums.")
    print()
    print("\n".join(tyt_og_codeplug.lines(lst)))
    return 0


def _backups():
    from .core import backup
    found = backup.find()
    if not found:
        print("There are no backups in %s." % backup.paths.backups())
    for folder, m in found:
        r = m.get("radio", {})
        print("%s  Radio ID %-9s Hardware ID %s  %-10s %s" % (m.get("taken"), r.get("radio_id"), r.get("unit"),
                                                       m.get("kind"), folder))
    return 0


def _change(what, write, run):
    """Shared by `clean` and `restore`: run a change through the gate and say what happened."""
    import time
    from . import actions
    from .core import oglink
    shown = [0]

    def progress(done, total, text):
        if time.time() - shown[0] > 0.5 or done == total:
            shown[0] = time.time()
            print("\r%3d%%  %-44s" % (done * 100 // max(total, 1), text), end="", flush=True)

    try:
        report = run(write, progress)
    except actions.ActionError as e:
        print("\n%s failed. %s" % (what, e))
        if e.report and e.report.backup_folder:
            print("Backup from before: %s" % e.report.backup_folder)
        if e.report and e.report.out_of_service:
            print(oglink.OUT_OF_SERVICE)
        return 1
    i = report.identity
    print("\rRadio ID %s%s.%s" % (
        i.radio_id, " (%s)" % i.label if i.label else "",
        " Backup: %s" % report.backup_folder if report.backup_folder else ""))
    for at, why in report.left_alone:
        print("Not written: 0x%06x, %s" % (at, why))
    places = ", ".join("0x%06x" % at for at in report.to_write)
    if not report.to_write:
        print("The radio and the %s are identical. No data was written to the radio."
              % {"Write": "codeplug", "Restore": "backup"}.get(what, "new data"))
    elif not report.done:
        print("%s changes %d part%s of the memory: %s" % (what, len(report.to_write),
                                                 "" if len(report.to_write) == 1 else "s", places))
        print("No data was written to the radio. To write, add --write.")
    else:
        print("%s successful and verified. %d part%s written. The radio was verified after the reset: %s"
              % (what, len(report.written), "" if len(report.written) == 1 else "s", places))
    for n in report.notes:
        print("NOTE: " + n)
    from .ui import words
    for line in words.after_lines(report):
        print(line)
    return 0


def _set_clock(argv):
    """Set Clock at Write for this command: the setting of the window, or the flag."""
    from .core import settings
    if "--no-set-clock" in argv:
        return False
    return "--set-clock" in argv or settings.get(settings.SET_CLOCK)


def _codec(pkg, options):
    """The update package with its voice codec, or None after the reason is
    printed. The Internet is used only with --get-codec."""
    from . import actions
    from .ui import words
    ready = actions.codec_kept(pkg)
    if ready is not None:
        return ready
    files = [o[len("--codec="):] for o in options if o.startswith("--codec=")]
    if files:
        ready = actions.codec_file(pkg, files[0])
    elif "--get-codec" in options:
        print("Getting the voice codec file...")
        ready = actions.codec_get(pkg, lambda site, why: print("  %s: %s" % (site, why)))
    else:
        for line in words.codec_commands(actions.codec_sources(pkg)):
            print(line)
        print(words.CODEC_NONE)
        return None
    print(words.CODEC_READY)
    return ready


def _update(path, write, options=()):
    """The guided firmware update on the command line."""
    import time
    from . import actions
    from .ui import words
    shown = [0]

    def progress(done, total, text):
        if time.time() - shown[0] > 0.5 or done == total:
            shown[0] = time.time()
            print("\r%3d%%  %-44s" % (done * 100 // max(total, 1), text), end="", flush=True)

    def steps(text):
        print("\n" + text[0])
        for n, line in enumerate(text[1], 1):
            print("  %d. %s" % (n, line))

    def stage(name, ticket):
        if name == "mode":
            print("\r%s. %s" % (words.sentence(words.radio(ticket.identity)), words.VERIFIED))
            if ticket.backup_folder:
                print("Backup: %s" % ticket.backup_folder)
            if ticket.port:                 # on a programming cable: the program cannot see the mode
                steps(words.CABLE_UPDATE_MODE[:1] + (words.CABLE_UPDATE_MODE[1][:-1],))
                input("Press Enter when the radio is in Firmware Update mode. Press Ctrl+C to cancel. ")
                return
            steps(words.UPDATE_MODE)
            print("Waiting for the radio in Firmware Update mode... Press Ctrl+C to cancel.")
        elif name == "send":
            print(words.UPDATE_CAUTION)
        elif name == "normal":
            print("\rFirmware written.%s" % (" " * 40))
            steps(words.NORMAL_MODE)
            print("Waiting for the radio in normal mode... Press Ctrl+C to cancel.")

    try:
        pkg = actions.load_package(path)
        print("Update package: %s, %d bytes" % (words.package_text(pkg), len(pkg.data)))
        if not write:
            ident = actions.update_check(pkg)
            print("This update package is for %s." % words.radio(ident))
            print("No data was written to the radio. To update, add --write.")
            return 0
        pkg = _codec(pkg, options)
        if pkg is None:
            return 1
        ticket, outcome = actions.update_run(pkg, stage, progress)
        print("\r" + " " * 60, end="\r")
        for line in words.update_outcome(ticket, outcome):
            print(line)
        return 0
    except actions.ActionError as e:
        print("\n%s" % e)
        return 1


def _recover(path, name, write, options=()):
    """Recover on the command line: a radio in Firmware Update mode that does not start."""
    import time
    from . import actions
    from .ui import words
    shown = [0]

    def progress(done, total, text):
        if time.time() - shown[0] > 0.5 or done == total:
            shown[0] = time.time()
            print("\r%3d%%  %-44s" % (done * 100 // max(total, 1), text), end="", flush=True)

    def stage(stage_name, ticket):
        if stage_name == "mode":            # on a programming cable: the program cannot see the mode
            print("\n" + words.procedure((words.CABLE_UPDATE_MODE[0], words.CABLE_UPDATE_MODE[1][:-1])))
            input("Press Enter when the radio is in Firmware Update mode. Press Ctrl+C to cancel. ")
        elif stage_name == "send":
            print(words.UPDATE_CAUTION)
        elif stage_name == "normal":
            print("\rFirmware written.%s" % (" " * 40))
            print("\n" + words.NORMAL_MODE[0])
            for n, line in enumerate(words.NORMAL_MODE[1], 1):
                print("  %d. %s" % (n, line))
            print("Waiting for the radio in normal mode... Press Ctrl+C to cancel.")

    try:
        pkg = actions.load_package(path)
        print("Update package: %s, %d bytes" % (words.package_text(pkg), len(pkg.data)))
        profiles = actions.profiles_for(pkg)
        match = [(unit, entry) for unit, entry in profiles if (entry.get("label") or "").lower() == name.lower()]
        if len(match) != 1:
            print("There is no %s Radio Profile with the name %s. Radio Profiles for this update package: %s."
                  % (words.TYPE_WORDS[pkg.variant], name,
                     ", ".join(words.profile_text(u, e) for u, e in profiles) or "none"))
            return 1
        unit, entry = match[0]
        headline, explanation, _ = words.recover_question(unit, entry, pkg)
        print(headline[:-1] + ".\n" + explanation)
        if not write:
            print("\nNo data was written to the radio. To recover, add --write.")
            return 0
        pkg = _codec(pkg, options)
        if pkg is None:
            return 1
        ticket, outcome = actions.recover_run(pkg, unit, stage, progress)
        print("\r" + " " * 60, end="\r")
        for line in words.update_outcome(ticket, outcome):
            print(line)
        return 0
    except actions.ActionError as e:
        print("\n%s" % e)
        return 1


def _firmware(args, get, remove=False):
    """The firmware list: show it, look for new firmware, import a file. PACKAGE for
    `update` and `recover` is the path that this list gives."""
    from . import actions
    from .ui import words

    def show(items):
        for item, row in zip(items, words.firmware_rows(items)):
            print("  %-8s %-10s %-28s %-9s %s" % (row + (item.package.path,)))

    try:
        if args[:1] == ["check"]:
            found = actions.firmware_check()
            if not found:
                print(words.FIRMWARE_NONE_NEW)
                return 0
            print("New firmware from Sentinel6 Systems:")
            for e in found:
                print("  %-8s %s" % (e["version"], words.RADIO_TYPE[e["variant"]]))
            if not get:
                print("To get the firmware, add --get.")
                return 0
            show(actions.firmware_get(found))
            return 0
        if args[:1] == ["import"]:
            if len(args) < 2:
                print("firmware import FILE   (an update package, a file that ends in .s6fw)")
                return 2
            show([actions.firmware_import(args[1])])
            return 0
        if args[:1] == ["remove"]:
            if len(args) < 3 or args[2] not in words.RADIO_TYPE:
                print("firmware remove VERSION 5w|10w   (the version as the firmware list shows it)")
                return 2
            found = [i for i in actions.firmware_list(args[2]) if i.package.version == args[1]]
            if not found:
                print("Firmware %s for a %s radio is not in the list." % (args[1], words.RADIO_TYPE[args[2]]))
                return 1
            item = found[0]
            if item.included:
                print(words.FIRMWARE_INCLUDED_STAYS)
                return 1
            if not remove:
                print(words.firmware_remove_question(item))
                print(words.FIRMWARE_REMOVE_KEEPS)
                print(words.FIRMWARE_REMOVE_HOW)
                return 0
            actions.firmware_remove(item)
            print(words.firmware_removed(item))
            return 0
        items = actions.firmware_list()
        if not items:
            print("There is no firmware in the list.")
        show(items)
        return 0
    except actions.ActionError as e:
        print(e)
        return 1


def _template(words, replace):
    from . import actions
    from .core import template
    from .devices import tyt_og_codeplug as cp
    try:
        if words[:1] == ["new"]:
            tpl = actions.template_new(words[1] if len(words) > 1 else None, replace)
            print("Codeplug saved: %s" % template.file())
        elif words:
            print("template   or   template new [FOLDER] [--replace]")
            return 2
        else:
            tpl = actions.template_load()
    except actions.ActionError as e:
        print(e)
        return 1
    source = template.source_of(tpl)
    print("Codeplug revision %s, saved %s" % (tpl["revision"], tpl["saved"]))
    if source.get("backup"):
        print("Made from the backup %s of radio %s" % (source["backup"], source.get("radio_id")))
    print("%s, %s, %s, %s" % (cp.count(len(tpl["channels"]), "channel"), cp.count(len(tpl["zones"]), "zone"),
                              cp.count(len(tpl["contacts"]), "contact"),
                              cp.count(len(tpl["rx_group_lists"]), "RX Group List")))
    for c in tpl["channels"]:
        print("  Channel %4d  %-16s  %s  RX %.5f  TX %.5f" % (
            c["number"], c["name"], cp.CHANNEL_TYPE[c["mode"]], c["rx_mhz"], c["tx_mhz"]))
    for z in tpl["zones"]:
        print("  Zone %4d  %-16s  channels %s" % (z["number"], z["name"], ", ".join(map(str, z["channels"]))))
    for c in tpl["contacts"]:
        print("  Contact %4d  %-16s  %s %s" % (c["number"], c["name"], cp.CALL_TYPE[c["call_type"]], c["call_id"]))
    for g in tpl["rx_group_lists"]:
        print("  RX Group List %2d  %-16s  contacts %s" % (g["number"], g["name"],
                                                           ", ".join(map(str, g["contacts"]))))
    return 0


def _template_check(folder):
    """Bench only: take the four lists out of a saved backup, put them back,
    and compare. Reads files only; no radio."""
    from .core import backup
    from .devices import tyt_og, tyt_og_codeplug as cp, tyt_og_template as tp
    try:
        if folder is None:
            found = backup.find()
            if not found:
                print("There are no backups in %s." % backup.paths.backups())
                return 1
            folder = found[0][0]
        result = backup.load(folder)
    except backup.BackupError as e:
        print(e)
        return 1
    image = result.data[result.manifest["files"][0]["name"]][:tyt_og.FIRST_MB]
    lists = tp.from_image(image)
    print("Backup: %s" % folder)
    print("Taken: %s" % ", ".join("%d %s" % (len(lists[kind]), kind.replace("_", " ")) for kind in tp.KINDS))
    found = tp.problems(lists)
    for line in found:
        print("  " + line)
    if found:
        return 1
    again = tp.apply(lists, image)
    for name, other in (("the backup", image), ("the backup with unused factory data cleared", cp.without_leftovers(image))):
        blocks = sorted({at // 4096 * 4096 for at in range(len(image)) if again[at] != other[at]})
        print("Compared with %s: %s" % (name, "identical" if not blocks else "%d blocks are different: %s"
                                        % (len(blocks), " ".join("0x%06x" % b for b in blocks[:12]))))
    return 0


def _roster(words):
    from . import actions
    from .core import roster
    if words[:1] == ["save"]:
        if len(words) < 2 or words[1] not in roster.VARIANTS:
            print("profiles save 5w|10w [NAME]   (the radio type on the label of the connected radio)")
            return 2
        try:
            ident = actions.add_to_roster(words[1], " ".join(words[2:]) or None)
        except actions.ActionError as e:
            print(e)
            return 1
        print("Radio Profile saved. Radio ID %s (Hardware ID %s) is a %s radio%s."
              % (ident.radio_id, ident.unit, roster.WORDS[words[1]],
                 ", named %s" % ident.label if ident.label else ""))
        for p in ident.problems:
            print("PROBLEM: " + p)
        return 1 if ident.problems else 0
    try:
        radios = roster.load()
    except ValueError as e:
        print(e)
        return 1
    except OSError as e:
        print("Unable to read the Radio Profile file: %s" % e)
        return 1
    if not radios:
        print("There are no Radio Profiles (%s)." % roster.paths.roster_file())
    for unit, e in sorted(radios.items(), key=lambda kv: str(kv[1].get("radio_id"))):
        print("%-12s  %-7s  Radio ID %-9s  %-12s saved %s"
              % (unit, roster.WORDS.get(e.get("variant"), "?"), e.get("radio_id"),
                 e.get("label") or "-", e.get("confirmed")))
    return 0


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    as_json = "--json" in argv
    words = [a for a in argv if not a.startswith("--")]
    cmd = words[0] if words else "gui"

    if cmd in ("-h", "help") or "--help" in argv:
        print(__doc__)
        return 0
    if cmd == "version" or "--version" in argv:
        print("%s %s" % (APP_NAME, __version__))
        return 0
    if cmd == "windows-driver-setup":           # internal: Set Up This Computer, as the administrator
        from .core import windows_setup
        code = windows_setup.install() if windows_setup.applies() else 1
        return code - (1 << 32) if code >> 31 else code
    if cmd == "gui":
        from .ui.app import run
        return run()
    if cmd == "factory-data":
        return _factory_data(words[1] if len(words) > 1 else None)
    if cmd == "read":
        return _read()
    if cmd == "backup":
        return _backup("--full" in argv)
    if cmd == "list":
        return _list(words[1] if len(words) > 1 else None)
    if cmd == "backups":
        return _backups()
    if cmd == "profiles":
        return _roster(words[1:])
    if cmd == "clean":
        from . import actions
        return _change("Clear", "--write" in argv, actions.clean_connected)   # bench only
    if cmd == "template":
        return _template(words[1:], "--replace" in argv)
    if cmd == "firmware":
        return _firmware(words[1:], "--get" in argv, "--remove" in argv)
    if cmd == "write":
        from . import actions
        revision = []
        change = None
        st = detect.detect(identify=True)
        if st.identity is not None:
            try:
                saved = actions.template_load()
                change = actions.radio_id_change(saved, st.identity)
            except actions.ActionError as e:
                print("Write failed. %s" % e)
                return 1
        if change is not None:
            print(change.question())
            for line in change.lines:
                print(line)
            if "--change-radio-id" not in argv:
                from .core import radio_ids
                print(radio_ids.NOT_CHANGED + " To change it, add --change-radio-id.")
                return 1

        def run(write, progress):
            report, tpl = actions.write_connected(write, progress, radio_change=change,
                                                  set_clock=_set_clock(argv))
            revision.append(tpl["revision"])
            return report
        code = _change("Write", "--write" in argv, run)
        if revision:
            print("Codeplug revision %s." % revision[0])
        return code
    if cmd == "template-check":
        return _template_check(words[1] if len(words) > 1 else None)    # bench only
    if cmd == "update":
        if len(words) < 2:
            print("update PACKAGE [--write]   (an update package, a file that ends in .s6fw)")
            return 2
        return _update(words[1], "--write" in argv, argv)
    if cmd == "recover":
        if len(words) < 3:
            print("recover PACKAGE NAME [--write]   (an update package, and the name of the Radio Profile)")
            return 2
        return _recover(words[1], words[2], "--write" in argv, argv)
    if cmd == "restore":
        from . import actions
        if len(words) < 2:
            print("restore FOLDER [--write]   (a backup folder from the `backups` command)")
            return 2
        return _change("Restore", "--write" in argv,
                       lambda write, progress: actions.restore_connected(words[1], write, progress,
                                                                         set_clock=_set_clock(argv)))
    if cmd not in ("probe", "identify"):
        print("Unknown command %r. Commands: probe, identify, read, backup, list, backups, profiles, template, write, restore, firmware, update, recover, gui." % cmd)
        return 2

    st = detect.detect(identify=(cmd == "identify"))
    if as_json:
        print(json.dumps({
            "state": st.state, "headline": st.headline, "advice": st.advice,
            "devices": [vars(d) for d in st.scan.devices], "problems": st.scan.problems,
            "identity": st.identity.to_dict() if st.identity else None}, indent=2))
    else:
        _print_scan(st.scan)
        if cmd == "identify":
            print()
            print(st.headline)
            if st.advice:
                print(st.advice)
            if st.identity:
                print()
                _print_identity(st.identity)
    return 0 if st.state in (detect.OK, detect.ATTENTION) else 1


if __name__ == "__main__":
    sys.exit(main())
