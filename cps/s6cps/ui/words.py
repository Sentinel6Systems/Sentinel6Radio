# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""What the window says about a Restore. Plain text in, plain text out; no Qt
in here, so the wording can be tested without a screen."""

import re
from datetime import datetime

RESTORE = "restore"
WRITE = "write"

# Before a Restore, which takes a backup first.
CARE = ("A backup of the radio is taken before the write.\n\n"
        "CAUTION: Do not disconnect the programming cable. Do not turn off the radio. "
        "The radio resets when the write is completed.")


def when(manifest):
    """'12 December 2026, 09:25:06' from the record of a backup."""
    try:
        t = datetime.fromisoformat(manifest.get("taken", ""))
    except (TypeError, ValueError):
        return "an unknown date"
    return "%d %s, %s" % (t.day, t.strftime("%B %Y"), t.strftime("%H:%M:%S"))


def firmware_date(built):
    """'11 December 2026, 21:40:13' from the date in the firmware (20261211214013)."""
    try:
        t = datetime.strptime(built or "", "%Y%m%d%H%M%S")
    except ValueError:
        return built or "-"
    return "%d %s, %s" % (t.day, t.strftime("%B %Y"), t.strftime("%H:%M:%S"))


def radio(ident):
    """'radio 1102 (A)'"""
    number = ident.radio_id if ident.radio_id is not None else "with no Radio ID"
    return "radio %s%s" % (number, " (%s)" % ident.label if ident.label else "")


def sentence(text):
    """The text with a capital first letter (the other letters stay as they are)."""
    return text[:1].upper() + text[1:]


def parts(n):
    return "%d part%s" % (n, "" if n == 1 else "s")


# The buttons that remove data: they are shown in the color of a stop.
DESTRUCTIVE = ("Delete", "Discard Changes", "Replace", "Exit", "Recover")


def status_line(st, colour):
    """The status bar: the radio, its Radio Profile and its mode. Rich text;
    the dot has the color of the status, and the words say the same."""
    import html
    parts = []
    i = st.identity
    if i:
        parts.append("Radio ID %s" % (i.radio_id if i.radio_id is not None else "not programmed"))
        if i.in_roster:
            parts.append("Radio Profile: %s%s" % ((i.label + ", ") if i.label else "",
                                                 RADIO_TYPE.get(i.roster_variant, "?")))
        else:
            parts.append("No Radio Profile")
    unknown = st.device and st.device.kind == model.CABLE and not i       # the cable is there; the radio is what counts
    parts.append(st.device.text if st.device and not unknown else st.headline)
    return '<span style="color:%s">&#9679;</span>&nbsp; %s' % (
        colour, " &nbsp;|&nbsp; ".join(html.escape(p) for p in parts))


def cable_badge(st):
    """The badge of the Radio page for a radio on a cable, as for a UV390."""
    if st.identity:
        return "NORMAL MODE"
    if st.maker_firmware:
        return "%s FIRMWARE" % radio_types.TYPES[st.maker_firmware].maker[0].upper()
    return "FIRMWARE UPDATE MODE" if st.headline == cablelink.UPDATE_MODE[0] else "NOT RECOGNIZED"


def paragraphs(text):
    """The paragraphs of a text, for the Confirm step of a step window."""
    return [p.strip() for p in (text or "").split("\n\n") if p.strip()]


def sentences(text):
    """The sentences of a text, one for each line of a question box."""
    return [s.strip() for s in re.split(r"(?<=[.?!])\s+|\n+", text or "") if s.strip()]


def read_headline(manifest):
    """'Codeplug read from radio 1102 (A), 12 December 2026, 14:05:00'."""
    r = manifest["radio"]
    return "Codeplug read from %s, %s" % (profile_name(r.get("radio_id"), r.get("label")), when(manifest))


def nothing_to_do(kind, report=None):
    if kind == WRITE:
        text = "The radio and the codeplug are identical. No data was written to the radio."
    else:
        text = "The radio and the backup are identical. No data was written to the radio."
    return _with(text, report)


def question(kind, report, taken=None):
    """(headline, explanation, text of the button that goes on) for the
    question before a Restore, from the look-only report of the gate. `taken`:
    when the backup was taken. A Write asks in the Confirm step of its window
    (write_question)."""
    return ("Restore %s from the backup of %s?" % (radio(report.identity), taken),
            "The Restore writes %s of the memory of the radio. The radio then has the same data "
            "as the backup. Changes that were made after the backup are removed.\n\n%s"
            % (parts(len(report.to_write)), CARE),
            "Restore")


SET_CLOCK = "Set Clock at Write"
SET_CLOCK_TIP = "Sets the radio's clock from this computer's clock each time you write to the radio."
CLOCK_LINES = {
    "set": "The radio's clock was set to this computer's time.",
    "sent": "This computer's time was sent to the radio.",
    "different": "The radio's clock was not set. The radio shows a different time.",
    "no answer": "The radio's clock was not set. The radio did not answer.",
    "computer": "The radio's clock was not set. This computer's clock shows a wrong date.",
}


def clock_line(report):
    """What became of Set Clock at Write, or None if the clock was not part of the change."""
    return CLOCK_LINES.get(getattr(report, "clock", None))


def after_lines(report):
    """The lines after the result of a Write or a Restore: a Key that a
    channel uses and the radio does not have, and the clock."""
    lines = ["Channel %d uses Key %d. The radio has no Key %d." % (number, key, key)
             for number, key in getattr(report, "warnings", None) or []]
    if getattr(report, "out_of_service", False):
        lines.append(OUT_OF_SERVICE)
    return lines + ([clock_line(report)] if clock_line(report) else [])


def _with(text, report):
    return " ".join([text] + after_lines(report))


def outcome(kind, taken=None, name=None, report=None):
    if kind == WRITE:
        if not taken:
            text = "Write successful and verified. The codeplug is not saved."
        else:
            text = "Write successful and verified. The radio has %s." % template_title(name, taken)
    else:
        text = "Restore successful and verified. The radio has the same data as the backup of %s." % taken
    return _with(text, report)


def keys_outcome(result):
    """The line after a Write Keys."""
    after = " " + OUT_OF_SERVICE if getattr(result, "out_of_service", False) else ""
    if not result.written and not result.removed:
        return "The radio and the list are identical. No keys were written to the radio." + after
    parts = ["Key %s %s" % (", ".join(map(str, which)), what)
             for which, what in ((result.written, "written"), (result.removed, "removed")) if which]
    return "Write Keys successful and verified. %s." % ". ".join(parts) + after


# Write Keys makes the radio's keys those of the list.
KEY_DELETE_LINE = "The next Write Keys removes it from the radio."


def keys_read(table, identity):
    """The line after a Read Keys."""
    n = len(table["keys"])
    number = identity.radio_id if identity.radio_id is not None else identity.label or "with no Radio ID"
    return "Keys read from radio %s: %d key%s." % (number, n, "" if n == 1 else "s")


DISPLAY_NAME = "Codeplug Display Name"
DISPLAY_NAME_HINT = "The name the radio shows at power-on and in About. 21 characters at most."

# Save Codeplug As with a name that is saved already.
REPLACE_QUESTION = "Replace the saved codeplug %s?"
REPLACE_LINE = "The displayed codeplug becomes revision %d of %s. The earlier revisions are kept."


def read_record_line(record):
    """After a Read:
    'The radio has Fleet, revision 13, saved 20 December 2026.' Without a save date the
    line ends after the revision. No record: no line."""
    if not record or not record[1]:         # revision 0: not a saved revision
        return ""
    name, revision, date = record
    text = "The radio has %s, revision %d" % (name or "No codeplug name", revision)
    try:
        day = datetime(date // 10000, date // 100 % 100, date % 100)
    except (TypeError, ValueError):
        return text + "."
    return text + ", saved %d %s." % (day.day, day.strftime("%B %Y"))


def template_title(name, revision):
    """'Template revision 3' for the Template with no name of its own, else 'Fire Department, revision 3'."""
    if not name or name == "Template":
        return "revision %s" % revision
    return "%s, revision %s" % (name, revision)


def not_written(number):
    """A new Radio ID in a Radio Profile that a Write has not put in the radio yet."""
    return "Radio ID %s (not written)" % number


def fleet_radio_id(entry):
    """The Radio ID column of the Fleet list."""
    present = entry.get("radio_id") if entry.get("radio_id") is not None else "-"
    new = entry.get("new_radio_id")
    return "%s, %s (not written)" % (present, new) if isinstance(new, int) and new != entry.get("radio_id") else present


def fleet_rows(radios, key_table=None):
    """Rows for FLEET_COLUMNS from the Radio Profiles. The Codeplug column: the name and
    the revision of the saved codeplug of the last Write. `key_table`: the Encryption Keys (core.keys), or None."""
    from ..core import keys
    rows = []
    for unit, entry in sorted(radios.items(), key=lambda item: (item[1].get("label") or "", item[0])):
        has, name = entry.get("template_revision"), entry.get("template_name")
        if has is None:
            state = "Not written"
        elif has == "not saved":
            state = "Not a saved revision"
        else:
            state = "%s %s" % (name, has) if name else str(has)
        rows.append((entry.get("label") or "-", RADIO_TYPE.get(entry.get("variant"), "?"),
                     fleet_radio_id(entry), unit, state,
                     entry.get("template_written") or "-",
                     keys.state(entry, key_table),
                     (entry.get("firmware_version") or "Not known") if "firmware_read" in entry else "Not read",
                     entry.get("firmware_read") or "-"))
    return rows


FLEET_COLUMNS = ["Name", "Radio Type", "Radio ID", "Hardware ID", "Codeplug", "Last Write", "Keys",
                 "Firmware Version", "Firmware Read"]


# The message: the data is not corrupted, and how the program knows.
VERIFIED = "Backup verified. The codeplug was read 2 times, and the copies are identical."

# -- firmware update ---------------------------------------------------------

UPDATE_MODE = ("Put the radio in Firmware Update mode:",
               ["Turn off the radio.",
                "Press and hold the PTT button and the top side button.",
                "Turn on the radio. The LED blinks green and red.",
                "Release the buttons."])
# A radio on a programming cable (DM32).
# The program cannot see this mode: the operator clicks Continue.
CABLE_UPDATE_MODE = ("Put the radio in Firmware Update mode:",
                     ["Turn off the radio.",
                      "Press and hold the PTT button and the top side button.",
                      "Turn on the radio.",
                      "Release the buttons.",
                      "Click Continue."])
CABLE_CONTINUE = "Continue"
CABLE_STARTS = ("The firmware was written to the radio. The radio starts by itself.\n\n"
                "The verification starts when the radio answers.")
CABLE_WAITING = "Waiting for the radio..."
UPDATE_CAUTION = ("CAUTION: Do not disconnect the programming cable. Do not turn off the radio. "
                  "If the update fails, run the update again with the same update package.")
NORMAL_MODE = ("Start the radio in normal mode:",
               ["Turn off the radio.",
                "Turn on the radio."])


UPDATE_TITLE = "Update Firmware"
# Zone scan (firmware 1.3.18).
SCAN_HINTS = {
    "p1": "The priority channel of this zone. During scan the radio checks it between the other channels. "
          "Selected Channel: the channel that is selected when scan starts.",
    "sample": "How often the radio checks P1 while scan stays on a call on another channel. A shorter time "
              "finds a priority call sooner, but makes more gaps in the call that you hear.",
}

# Before the start of an install or a restore: the operator's own words.
CABLE_PROMPTED = "During this procedure you will be prompted to turn the radio on and off."
INSTALL_TITLE = "Install Sentinel6 Firmware"
INSTALL_COMMAND = "Install Sentinel6 Firmware…"
INSTALL_TIP = "Makes a backup of the radio, then writes the Sentinel6 firmware to it."
INSTALL_STEPS = ("Pre-S6 Backup", "Firmware Update mode", "Update", "Normal mode", "Radio Profile", "Radio ID")
# The install gives the radio a Radio ID: the entry, or 1234.
INSTALL_RADIO_ID = "Radio ID (leave empty for %d):"
INSTALL_RADIO_ID_LINE = "The radio gets Radio ID %d. You can change it later with a Write."
INSTALL_CODEPLUG = "The radio gets an empty codeplug with its Radio ID.\n\nDo not disconnect the programming cable."
READ_EMPTY = ("The radio has no codeplug yet. An empty codeplug is displayed. "
              "To give the radio a codeplug, open one and click Write.")
INSTALL_STEP_OF = {"backup": 0, "mode": 1, "send": 2, "normal": 3, "again": 3, "verify": 4, "codeplug": 5}
# Step 4 of an install: the first start after an install from TYT
# firmware can end in Firmware Update mode. The CPS says so before, and when it sees it.
INSTALL_FIRST_START = "After an install, the radio can start in Firmware Update mode the first time. " \
                      "Then turn it off and on again."
INSTALL_AGAIN = "The radio is in Firmware Update mode. Turn off the radio, then turn it on again."
INSTALL_FINISH_QUESTION = ("Complete the install of radio %s?", "Complete")
INSTALL_FINISH_LINES = ["The Sentinel6 firmware was written to this radio, but the install did not complete.",
                        "The firmware is not sent again.",
                        "The radio is verified, and its factory data goes into its Pre-S6 Backup."]
# The transfer to a radio on a programming cable stopped.
INSTALL_AGAIN_LINES = ["The transfer of the Sentinel6 firmware to this radio stopped before the end.",
                       "The firmware is sent again. The backup of this radio is already on this computer.",
                       CABLE_PROMPTED,
                       "Do not disconnect the programming cable."]
INSTALL_QUESTION = ("Install Sentinel6 firmware on this radio?", "Install")      # headline, button


def install_lines(folder, radio_id=None):
    """The lines under the install question: what is replaced, the Pre-S6 Backup, how to undo
    the install, and the Radio ID that the radio gets."""
    return ["The TYT firmware and the TYT codeplug are replaced.",
            "First, a Pre-S6 Backup of the radio is made and verified. It is kept in:",
            str(folder),
            "To undo the install, select %s in the Radio menu." % RESTORE_TYT_COMMAND,
            "It returns the radio to the TYT firmware and the codeplug that it has now.",
            ] + ([INSTALL_RADIO_ID_LINE % radio_id] if radio_id else []) + [
            "The install takes about 5 minutes. Do not disconnect the programming cable."]
# An install for a radio on a programming cable (DM32).
CABLE_TURN_ON = "Turn off the radio. Then turn it on again."
INSTALL_CABLE_TURN_ON = CABLE_TURN_ON + "\n\nThe backup starts when the radio turns on."
RESTORE_CABLE_TURN_ON = CABLE_TURN_ON + "\n\nThe restore continues when the radio turns on."
INSTALL_CABLE_BACKUP = ("The backup is in progress. This takes about 10 minutes.\n\nDo not turn off the radio. "
                        "Do not disconnect the programming cable.")
CABLE_CARE = "Do not turn off the radio. Do not disconnect the programming cable."
CABLE_BACKUP = "The backup is in progress.\n\n" + CABLE_CARE
CABLE_SEND = "The firmware is being sent to the radio.\n\n" + CABLE_CARE
CABLE_VERIFY = "The verification is in progress.\n\n" + CABLE_CARE
CABLE_NOT_IN_MODE = "The radio is not in Firmware Update mode."
CABLE_TURN_ON_SECONDS = 120         # then this text; the wait goes on behind it
CABLE_NOT_TURNED_ON = "The radio was not found.\n\n" + CABLE_TURN_ON
CABLE_TRY_AGAIN = "Try Again"


def install_lines_cable(maker, folder, radio_id=None):
    """As install_lines(), for a radio with the firmware of this maker on a programming cable.
    The operator turns the radio on in the backup step."""
    return ["The %s firmware and the %s codeplug are replaced." % (maker, maker),
            "First, a Pre-S6 Backup of the radio is made and verified. It is kept in:",
            str(folder),
            "To undo the install, select %s in the Radio menu." % RESTORE_TYT_COMMAND,
            "It returns the radio to the %s firmware and the codeplug that it has now." % maker,
            ] + ([INSTALL_RADIO_ID_LINE % radio_id] if radio_id else []) + [
            "The install takes about 15 minutes. Do not disconnect the programming cable.",
            CABLE_PROMPTED]


INSTALL_NAME = "Radio Name (for example the name of the user):"
INSTALL_TYPE = ("Select the Radio Type. The Radio Type is on the label below the battery and on the box. "
                "The wrong Radio Type gives the wrong transmit power. Do not guess.")
INSTALL_BACKUP = "Pre-S6 Backup successful and verified. It is in %s."
UPDATE_STEPS = ("Backup", "Firmware Update mode", "Update", "Verification")
UPDATE_STEP_OF = {"backup": 0, "mode": 1, "send": 2, "normal": 3, "verify": 3}

# Step 1 of each step window: the question that was a box before. The window adds it in front of the steps above.
CONFIRM_STEP = "Confirm"

# The Write window. Write asks first, as Update Firmware does.
WRITE_TITLE = "Write"
WRITE_STEPS = ("Check", "Read", "Compare", "Write", "Reset", "Verification", "Set Clock")
WRITE_STEP_OF = {"check": 0, "read": 1, "compare": 2, "write": 3, "reset": 4, "verify": 5, "clock": 6,
                 "settings": 0}
# The two options of a Write: "Also", because a Write never needs them.
WRITE_RADIO = "Also change the Radio ID and Alias"
WRITE_SETTINGS = "Also change the radio's settings"
WRITE_SETTINGS_LINE = "Display, sound, buttons and other settings."
SETTING_KEPT = "From Radio"      # a setting that the codeplug does not have: a Write keeps the radio's
SETTINGS_NONE = "This codeplug has no settings. Read a radio to get its settings."


def write_radio_line(radio):
    """Under the option in the Write window, on or off: 'Radio ID 1002, Radio Alias B'"""
    return "Radio ID %s, %s" % (radio["radio_id"], "Radio Alias %s" % radio["alias"] if radio["alias"] else "no Radio Alias")


WRITE_CARE = "Do not disconnect the programming cable. Do not turn off the radio."


# Save before Write.
SAVE_FIRST = "The changes are saved first, as revision %d of %s."


def write_question(ident, save, set_clock, change=None):
    """(headline, lines, button) for the Confirm step of a Write. `save`: None, or
    (revision, Codeplug Name) when the Write saves the codeplug first.
    `change`: a Radio ID change (core.radio_ids.Change): its question and its lines
    come first."""
    if change is not None:
        headline, lines = change.question(), list(change.lines)
    else:
        headline = "Write the codeplug to %s?" % (radio(ident) if ident is not None else "the radio")
        lines = []
    if save:
        lines.append(SAVE_FIRST % save)
    lines.append("Only the parts that are different are written. Then the radio resets, and the "
                 "codeplug is verified.")
    if set_clock:
        lines.append("The radio's clock is set from this computer's clock.")
    lines.append(WRITE_CARE)
    return headline, lines, "Write"


def write_stage_text(stage):
    """What the Write window shows while a step is in progress."""
    return {
        "check": "The radio, its Radio Type and its firmware are checked.",
        "read": "The radio is read.\n\n" + WRITE_CARE,
        "compare": "The codeplug is compared with the radio. The parts that are different are read again.",
        "write": "The parts that are different are written to the radio and read back.\n\n" + WRITE_CARE,
        "reset": "The radio resets.\n\n" + WRITE_CARE,
        "verify": "The radio is read again and compared with the codeplug.\n\n" + WRITE_CARE,
        "clock": "This computer's time is sent to the radio.",
        "settings": "The radio has its first codeplug now. A second Write sets the settings.\n\n"
                    + WRITE_CARE,
    }[stage]


RADIO_CHANGED_WRITE = "The connected radio changed. Click Write again."


def codeplug_line(name, revision):
    """The line under the title of the Write window: 'Codeplug: Fire Department, revision 3'."""
    if revision:
        return "Codeplug: %s" % template_title(name, revision)
    if name:
        return "Codeplug: %s, with changes that are not saved" % name
    return "Codeplug: not saved"


# The magnetic model (firmware 1.3.56).
MODEL_COMMAND = "Check for a Newer Magnetic Model"
MODEL_GET = "Get Model"
MODEL_NOT_NOW = "Not Now"
MODEL_LOOKING = "Looking for a newer World Magnetic Model..."
MODEL_TIP = "Looks on the Internet for a newer World Magnetic Model for the Magnetic bearing."

# Help > Update Sentinel6 CPS; more texts are in core/cps_update.py.
CPS_COMMAND = "Update Sentinel6 CPS"
CPS_TIP = "Looks on the Internet for a newer version of Sentinel6 CPS."
CPS_LOOKING = "Looking for a newer version of Sentinel6 CPS..."
CPS_NEWEST = "You have the newest version: Sentinel6 CPS %s."
CPS_FOUND = ("Sentinel6 CPS %s is available. You have %s.\n\nWhen you click Update, Sentinel6 CPS installs the new "
             "version and starts again. Your codeplugs, backups and settings do not change.")
CPS_GO = "Update"
CPS_GETTING = "Getting Sentinel6 CPS %s... %d of %d MB"
CPS_STARTING = "Starting Sentinel6 CPS %s. This can take a minute..."
CPS_EXAMINING = "Examining the file..."
CPS_CANCELED = "The update was canceled. Sentinel6 CPS was not changed."

MODEL_WRITTEN = "The magnetic model %s was written to the radio."
MODEL_REFUSED = "The radio did not take the magnetic model %s."


def write_outcome(report, name, taken):
    """The lines at the end of the Write window."""
    extra = getattr(report, "extra", None)
    if not report.to_write and not extra:
        return [nothing_to_do(WRITE, report)]
    lines = [outcome(WRITE, taken, name, report)]
    if extra and report.extra_written is not None:
        lines.append((MODEL_WRITTEN if report.extra_written else MODEL_REFUSED) % extra[2])
    return lines


def procedure(text):
    """A heading and numbered steps, as one text."""
    return "%s\n\n%s" % (text[0], "\n".join("%d.  %s" % (n, line) for n, line in enumerate(text[1], 1)))


def cable_mode_text(again):
    """`again`: Continue was clicked, and the radio was not in the mode."""
    return (CABLE_NOT_IN_MODE + "\n\n" if again else "") + procedure(CABLE_UPDATE_MODE)


def update_stage_text(stage, recover=False, backup_folder=None, install=False, cable=False, again=False):
    """What the Update Firmware dialog shows while a stage is in progress.
    `backup_folder`: a first install, after its backup: where the backup is.
    `install`: a first install (the texts of step 4).
    `cable`: the radio is on a programming cable; `again`: see cable_mode_text()."""
    if cable and install and stage in ("turn_on", "backup"):
        return INSTALL_CABLE_TURN_ON if stage == "turn_on" else INSTALL_CABLE_BACKUP
    if cable and stage == "mode":
        return cable_mode_text(again)
    if cable and stage in ("backup", "send", "verify"):
        return {"backup": CABLE_BACKUP, "send": CABLE_SEND, "verify": CABLE_VERIFY}[stage]
    if cable and stage == "normal":
        return CABLE_STARTS
    if install and stage == "backup":
        return "A backup of the radio is taken before the install.\n\nDo not disconnect the programming cable."
    if install and stage in ("normal", "again"):
        first = INSTALL_AGAIN if stage == "again" else ("The firmware was written to the radio.\n\n"
                                                         + procedure(NORMAL_MODE) + "\n\n" + INSTALL_FIRST_START)
        return first + "\n\nThe verification starts when the radio is in normal mode."
    if stage == "codeplug":
        return INSTALL_CODEPLUG
    if recover and stage == "verify":
        return "The radio is verified.\n\nDo not disconnect the programming cable."
    if backup_folder and stage == "mode":
        return (INSTALL_BACKUP % backup_folder + "\n\n" + procedure(UPDATE_MODE)
                + "\n\nThe update starts when the radio is in Firmware Update mode.")
    return {
        "backup": "A backup of the radio is taken before the update.\n\n"
                  "Do not disconnect the programming cable.",
        "mode": procedure(UPDATE_MODE) + "\n\nThe update starts when the radio is in Firmware Update mode.",
        "send": UPDATE_CAUTION,
        "normal": "The firmware was written to the radio.\n\n" + procedure(NORMAL_MODE)
                  + "\n\nThe verification starts when the radio is in normal mode.",
        "verify": "The radio and the codeplug are verified.\n\nDo not disconnect the programming cable.",
    }[stage]


RADIO_CHANGED = "The connected radio changed. Click Update Firmware again."


def firmware_for(ident):
    """The line at the top of the firmware list: 'Firmware for radio 1102 (A), UV390 5W'"""
    kind = RADIO_TYPE.get(ident.roster_variant) if ident.in_roster else None
    return "Firmware for %s%s" % (radio(ident), ", %s" % kind if kind else "")


def update_question(ident, pkg):
    """(headline, explanation, button) for the yes before a firmware update."""
    return ("Update %s with %s?" % (radio(ident), pkg.text),
            (FIRMWARE_TEST + "\n\n" if pkg.manifest.get("test_only") is True else "") +
            "The firmware on the radio is currently %s. The update is %s.\n\n"
            "A backup is taken automatically before the update. The update process takes "
            "%s minutes. Follow the on-screen prompts."
            % (version_text(ident.firmware_version, ident.variant_firmware, ident.firmware_built),
               version_text(pkg.version, pkg.variant, pkg.manifest["built"]),
               "about 5" if on_cable(pkg.variant) else "approximately 2"),
            "Update")


def version_text(version, variant, built):
    """'version 1.0.0, UV390 5W (11 December 2026, 21:40:13)'"""
    parts = ["version %s" % version]
    if variant in TYPE_WORDS:
        parts.append(TYPE_WORDS[variant])
    return "%s (%s)" % (", ".join(parts), firmware_date(built))


from ..core.model import RADIO_TYPE     # noqa: E402  the Radio Type of a Radio Profile: model and power
from ..core import cablelink, model, radio_types     # noqa: E402  each type, also one that is not offered
TYPE_WORDS = RADIO_TYPE                 # the type of a firmware: the same words, "UV390 5W"

# -- Radio Profile ------------------

PROFILE_TITLE = "Save Radio Profile"
PROFILE_NAME = "Profile Name (optional):"
PROFILE_NEEDED = "Write, Restore and Update Firmware need a Radio Profile."
PROFILE_LABEL = "Examine the label on the radio, then select its Radio Type."
PROFILE_EDIT_TITLE = "Edit Radio Profile"
PROFILE_EDIT_NOTE = "To change the Radio Type, delete the Radio Profile, then connect the radio and save it again."
PROFILE_DELETE_TEXT = ("The backups, codeplugs and keys stay on this computer. "
                       "Write, Restore and Update Firmware need a new Radio Profile for this radio.")


def profile_missing(radio_id):
    return "%s has no Radio Profile on this computer." % ("This radio" if radio_id is None else "Radio %s" % radio_id)


def profile_firmware(variant):
    """The sentence about the type the firmware reports; empty when it reports none."""
    return "The firmware is for a %s." % RADIO_TYPE[variant] if variant in RADIO_TYPE else ""


def profile_name(radio_id, name):
    if radio_id is None:                    # a radio with no Radio ID: its name only
        return "radio %s" % (name or "with no Radio ID")
    return "radio %s (%s)" % (radio_id, name) if name else "radio %s" % radio_id


def profile_delete(radio_id, name):
    return "Delete the Radio Profile of %s?" % profile_name(radio_id, name)


def profile_busy(radio_id):
    return ("The Radio Profile of radio %s cannot be deleted now. "
            "The firmware change of this radio is not complete." % radio_id)


# Why a command is off: the hover text of a dimmed command.
OFF_NO_RADIO = "Connect a radio in normal mode."
OFF_BUSY = "Wait until the radio command ends."
OFF_HAS_PROFILE = "This radio has a Radio Profile."
OFF_RECOVER = "Recover needs one radio in Firmware Update mode."
OFF_INSTALL = "Install needs one radio with the firmware of its manufacturer."
OFF_RESTORE_CABLE = "This command is not for a %s."
OFF_RESTORE_TYT = "Connect a Sentinel6 radio in normal mode, or one radio with %s firmware."
OFF_NO_CHANGES = "There are no changes."
OFF_NO_CODEPLUG = "Read a radio or open a saved codeplug first."
OFF_NO_LIST = "Select Channels, Zones, Contacts, RX Group Lists, Encryption Keys or Fleet."
OFF_EMPTY = "The list is empty."
OFF_DUPLICATE = "Select one or more channels in the Channels view."
OFF_NO_FLEET_ROW = "Select a radio in the list."


def package_text(pkg):
    """'Sentinel6 firmware 1.0.0, UV390 5W (11 December 2026, 21:40:13)'"""
    return "%s (%s)" % (pkg.text, firmware_date(pkg.manifest["built"]))


# -- the voice codec file ----------------------------------------------------------------

CODEC_TITLE = "Voice Codec File"
CODEC_GET = "Get from the Internet"
CODEC_SELECT = "Select File…"
CODEC_NONE = "The firmware has no voice codec. No data was written to the radio."
CODEC_READY = "The voice codec file is correct. A copy is kept on this computer."


def codec_question(sources):
    """What the operator reads before a file is got from the Internet.
    `sources`: where the file can be got (data/codec_sources.json), in order."""
    text = ("The Sentinel6 firmware has no voice codec of its own. The voice codec comes from a firmware "
            "file of the radio manufacturer")
    if not sources:
        return text + ". The file is not on this computer. Select the file on this computer."
    first = sources[0]
    size = " (%d MB)" % round(first["bytes"] / 1e6) if first.get("bytes") else ""
    text += ": %s. The file is not on this computer. Get the file from %s%s?" % (first["name"], first["site"], size)
    if len(sources) > 1:
        text += " If this site does not give the file, the next source is %s." % ", then ".join(
            s["site"] for s in sources[1:])
    return text


def codec_commands(sources):
    """The same for the command line, where the answer is an option of the command."""
    lines = [codec_question(sources).replace(" Get the file from", "\nThe file comes from").replace("?", ".")]
    if sources:
        lines.append("To get the file from the Internet, add --get-codec.")
    lines.append("To use a file on this computer, add --codec=FILE.")
    return lines


# -- About: the projects that the software and the firmware are built with --------------

# (group, note or None, [(name, what it is used for, address or None)]).
# The licences are in THIRD-PARTY-NOTICES.md. The firmware list is from the licence files
# and file headers of the firmware source; an address is given only where it was confirmed.
BUILT_WITH = (
    ("Sentinel6 CPS", "Built with these open source projects.", (
        ("Python", "the language of the software", "https://www.python.org"),
        ("Qt and Qt for Python (PySide6)", "the window", "https://www.qt.io/qt-for-python"),
        ("pyserial", "the serial link to the radio", "https://github.com/pyserial/pyserial"),
        ("pyusb and libusb", "the USB link in Firmware Update mode", "https://github.com/pyusb/pyusb"),
        ("PyInstaller", "the packaged build", "https://pyinstaller.org"),
        ("AppImage", "the one file for Linux", "https://appimage.org"),
        ("Terminus Font, Copyright (C) 2020 Dimitar Toshkov Zhekov",
         "the letters of the Radio Screen Preview: Sentinel6 Mono is made from it (SIL Open Font License 1.1)", None),
        ("RadioFoundry, by the RadioFoundry Authors",
         "the read program for the backup of a DM32, and the steps of its firmware update and its restore (MIT licence)", None),
        ("Noto Sans, by the Noto Project Authors",
         "the letters of the Sentinel6 Systems logo (SIL Open Font License 1.1)", None),
    )),
    ("Sentinel6 firmware for the UV390", "The OpenGD77 family has the OpenGD77 licence: BSD 3-clause with a clause that "
                           "forbids commercial use.", (
        ("Phantom-OpenGD77, by x3n01d and checkra1n", "the source that the Sentinel6 firmware is made from",
         "https://github.com/x3n01d/Phantom-OpenGD77"),
        ("TA2TWC", "the home screen and the transmit screen", None),
        ("OpenGD77-AES256, by dondch", "AES-256 voice encryption for OpenGD77", None),
        ("OpenGD77, by Roger Clark VK3KYY, Kai Ludwig DG4KLU, Daniel Caujolle-Bert F1RMB, Alex DL4LEX, "
         "Colin Durbridge G4EML and the OpenGD77 firmware developers", "the firmware that all of these come from", None),
        # In the 1.3.65 image (its link map).
        ("Codec 2, by David Rowe", "the voice codec of SPDR (LGPL 2.1)", "https://github.com/drowe67/codec2"),
        ("RadioFoundry, by the RadioFoundry Authors", "the error protection of SPDR (MIT licence)", None),
        ("FreeRTOS", "the real-time operating system", "https://www.freertos.org"),
        ("STM32F4 HAL and USB Device Library, by STMicroelectronics", "the processor, its devices and USB",
         "https://github.com/STMicroelectronics/stm32f4xx_hal_driver"),
        ("CMSIS and CMSIS-DSP, by Arm", "the definitions of the processor core, and signal processing for SPDR",
         "https://github.com/ARM-software/CMSIS_5"),
        ("tiny-AES-c, by kokke", "the AES-256 core of Encryption", "https://github.com/kokke/tiny-AES-c"),
        ("Terminus Font, Copyright (C) 2020 Dimitar Toshkov Zhekov",
         "the letters of the screen: Sentinel6 Mono is made from it (SIL Open Font License 1.1)", None),
        ("newlib", "the C library", None),
        ("DSD-FME Basic Privacy table, Copyright (C) 2010 DSD Author",
         "a table for two older encryption types. The firmware does not use it now (ISC licence)", None),
    )),
    ("Sentinel6 firmware for the DM32", "The parts of Sentinel6 Systems have the licence GPL-3.0-or-later.", (
        ("RadioFoundry, by the RadioFoundry Authors", "the source that this firmware is made from (MIT licence)",
         "https://radiofoundry.org"),
        ("Codec 2, by David Rowe", "the voice codec of SPDR (LGPL 2.1)", "https://github.com/drowe67/codec2"),
        ("Terminus Font, Copyright (C) 2020 Dimitar Toshkov Zhekov",
         "the letters of the screen: Sentinel6 Mono is made from it (SIL Open Font License 1.1)", None),
    )),
    ("Data", None, (
        ("World Magnetic Model, by NOAA NCEI and the British Geological Survey",
         "the magnetic model for the Magnetic bearing (public domain)",
         "https://www.ncei.noaa.gov/products/world-magnetic-model"),
    )),
    ("Named in the firmware source as references", None, (
        ("DSD-FME", "the key stream and the frames of encrypted voice", None),
    )),
)


def built_with_html(link_colour):
    """The list for the About box, as rich text with links."""
    parts = []
    for group, note, entries in BUILT_WITH:
        lines = ["<b>%s</b>" % group] + (["<i>%s</i>" % note] if note else [])
        for name, what, url in entries:
            shown = '<a href="%s" style="color:%s">%s</a>' % (url, link_colour, name) if url else name
            lines.append("%s: %s" % (shown, what))
        parts.append("<p>%s</p>" % "<br>".join(lines))
    return "".join(parts)


# -- Set Up This Computer -------------------------------------------------------

SETUP_TITLE = "Set Up This Computer"
SETUP_NEEDED = ("This computer is not set up for firmware updates for the radio. "
                "Without the setup, firmware updates might fail.")
SETUP_QUESTION = ("Set up this computer for the radio?",
                  "The setup gives your user account access to the radio, in normal mode and in Firmware "
                  "Update mode. It writes one file of access rules:\n\n%s\n\n"
                  "The computer asks for your password. Perform the setup one time on each computer.",
                  "Set Up")
SETUP_QUESTION_WINDOWS = ("Set up this computer for the radio?",
                          "The setup is for Firmware Update mode only. Windows uses the WinUSB driver for the radio. "
                          "After the setup, the OEM TYT firmware software might not work and might require its "
                          "own driver to be installed again.\n\n"
                          "Windows asks for your permission.",
                          "Set Up")
SETUP_HINT = {True: "Gives your user account access to the radio. The computer asks for your password.",
              False: "Loads the Windows driver to connect to the radio in Firmware Update mode."}
SETUP_BY_HAND = "Open a terminal and enter these commands. Then disconnect the radio and connect it again."


# -- the firmware list (Update Firmware and Recover) ----------------------------------

FIRMWARE_COLUMNS = ["Firmware Version", "Radio Type", "Date", "Source"]
FIRMWARE_CHECK = "Check for New Firmware"
FIRMWARE_IMPORT = "Import Firmware…"
FIRMWARE_LIST_TITLE = "Firmware List"               # the title of the question of the trash can
FIRMWARE_REMOVE_TIP = "Remove from the list"        # the trash can: its hint and its name for a screen reader
FIRMWARE_REMOVE_GO = "Remove from List"
FIRMWARE_REMOVE_KEEPS = "This does not change the radio or the file you imported."
FIRMWARE_REMOVE_HOW = "To remove it from the list, add --remove."      # the command line
FIRMWARE_INCLUDED_STAYS = "Firmware that comes with Sentinel6 CPS stays in the list."
FIRMWARE_TEST = "This is a test firmware."


def firmware_remove_question(item):
    """'Remove 1.3.4 (UV390 5W) from the firmware list?'"""
    return "Remove %s (%s) from the firmware list?" % (item.package.version, RADIO_TYPE[item.package.variant])


def firmware_removed(item):
    return "%s was removed from the firmware list." % item.package.version


def firmware_rows(items, ident=None):
    """The rows for FIRMWARE_COLUMNS. `ident`: the connected radio; its firmware is marked."""
    rows = []
    for item in items:
        m = item.package.manifest
        on_radio = (ident is not None and ident.firmware_version == m["version"]
                    and ident.firmware_built == m["built"])
        rows.append((m["version"] + ("  (test)" if m.get("test_only") is True else "")
                     + ("  (on the radio)" if on_radio else ""), RADIO_TYPE[m["variant"]],
                     firmware_date(m["built"]), "Included" if item.included else "Added"))
    return rows


def firmware_note(variant, count):
    """The line above the firmware list."""
    if not count:
        return ("There is no firmware in the list%s. Click %s, or click %s to use an update package "
                "from a file." % (" for a %s radio" % RADIO_TYPE[variant] if variant else "",
                                  FIRMWARE_CHECK, FIRMWARE_IMPORT.rstrip("…")))
    if variant:
        return "Only the firmware for a %s radio is in the list. The newest firmware is first." % RADIO_TYPE[variant]
    return "Select the firmware for the Radio Type of the connected radio. The newest firmware is first."


def firmware_found(entries):
    """(headline, explanation, button) after Check for New Firmware found firmware."""
    lines = ["%s, %s" % (e["version"], RADIO_TYPE[e["variant"]]) for e in entries]
    return ("Get the new firmware?",
            "New firmware from Sentinel6 Systems is available:\n\n%s\n\n"
            "The firmware goes into the list. No data is written to a radio." % "\n".join(lines),
            "Get Firmware")


FIRMWARE_NONE_NEW = "There is no new firmware. The list has all the firmware that is available."
FIRMWARE_LOOKING = "Looking for new firmware..."


RECOVER_TITLE = "Recover"
RECOVER_STEPS = ("Update", "Verification")
RECOVER_STEP_OF = {"send": 0, "normal": 1, "verify": 1}
# A radio on a programming cable starts Firmware Update mode during the Recover.
RECOVER_CABLE_STEPS = ("Firmware Update mode",) + RECOVER_STEPS
RECOVER_CABLE_STEP_OF = {"mode": 0, "send": 1, "normal": 2, "verify": 2}


def profile_text(unit, entry):
    """'A, UV390 5W, Radio ID 1102' for one Radio Profile in a list."""
    parts = [entry.get("label") or "Hardware ID %s" % unit, RADIO_TYPE.get(entry.get("variant"), "?")]
    if entry.get("radio_id") is not None:
        parts.append("Radio ID %s" % entry["radio_id"])
    return ", ".join(parts)


def profile_radio(unit, entry):
    """'radio 1102 (A)' from a Radio Profile."""
    return "radio %s%s" % (entry.get("radio_id") if entry.get("radio_id") is not None else unit,
                           " (%s)" % entry["label"] if entry.get("label") else "")


def recover_question(unit, entry, pkg):
    """(headline, explanation, button) for the yes before a Recover."""
    name = profile_radio(unit, entry)
    return ("Recover %s with %s?" % (name, pkg.text),
            "WARNING: A radio in Firmware Update mode cannot be identified. Make sure that the connected "
            "radio is %s, a %s radio. Do not write %s firmware to a radio of a different type.\n\n"
            "A backup cannot be taken in Firmware Update mode. The codeplug is not changed. "
            "The update process takes %s. Follow the on-screen prompts."
            % (name, TYPE_WORDS[pkg.variant], TYPE_WORDS[pkg.variant],
               "about 5 minutes" if on_cable(pkg.variant) else "approximately 1 minute"),
            "Recover")


def update_outcome(ticket, outcome):
    """The lines that give the result of a firmware update or a Recover."""
    return _update_outcome(ticket, outcome) + ([OUT_OF_SERVICE] if getattr(outcome, "out_of_service", False) else [])


def _update_outcome(ticket, outcome):
    if getattr(outcome, "installed", False):
        i = outcome.identity
        first = ("Installation successful and verified. %s has Sentinel6 firmware %s."
                 % (i.label or sentence(radio(i)), i.firmware_version or ticket.package.manifest.get("version", "")))
        if ticket.port and ticket.backup_folder:        # not shown during the steps
            first += "\n\n" + INSTALL_BACKUP % ticket.backup_folder
        if getattr(outcome, "radio_id", None):
            return [first, "The radio has Radio ID %d and an empty codeplug. To give the radio channels, "
                           "open a codeplug and click Write." % outcome.radio_id]
        return [first,
                "The radio has no codeplug yet. Open a codeplug and click Write. Then click Write Keys. "
                "Do not transmit before the Write."]
    if not outcome.compared:
        return ["Recover successful and verified. %s has %s." % (sentence(radio(outcome.identity)),
                                                                 ticket.package.text),
                "The codeplug was not verified, because a backup cannot be taken before a Recover."]
    lines = ["Update successful and verified. %s has %s." % (sentence(radio(outcome.identity)),
                                                            ticket.package.text)]
    if outcome.changed:
        n = len(outcome.changed)
        lines.append("NOTE: %s of the codeplug %s not identical to the backup from before the update. "
                     "To get the codeplug from before the update, restore that backup."
                     % (parts(n), "is" if n == 1 else "are"))
    else:
        lines.append("The codeplug and the backup from before the update are identical.")
    return lines


CANCELED = "Canceled. No data was written to the radio."
NOT_WRITTEN = "No data was written to the radio."


# -- Restore to OEM Firmware ------------------------

RESTORE_TYT_TITLE = "Restore to OEM Firmware"
RESTORE_TYT_COMMAND = "Restore to OEM Firmware…"
FRESH_CHOICE = "Factory Defaults"           # the name of the no-backup way: only here
RESTORE_TYT_TIP = "Puts the OEM firmware back on a Sentinel6 radio, from its Pre-S6 Backup or with %s." % FRESH_CHOICE
# A radio on a programming cable (DM32): Sentinel6 never changes the maker's codeplug in it, so there is no
# empty memory. The second way needs only the maker's firmware file.
FILE_CHOICE = "%s Firmware File"
FILE_LINE = ("The radio gets the %s firmware from a file. The Sentinel6 codeplug and all encryption keys are erased. "
             "The %s codeplug from before the install is still in the radio.")
RESTORE_CABLE_TIP = "Puts the OEM firmware back on a Sentinel6 radio, from its Pre-S6 Backup or from a firmware file."
RESTORE_TYT_STEPS = ("Backup", "Check", "Firmware Update mode", "Send TYT Firmware", "Normal mode",
                     "Write Pre-S6 Backup", "Verify")
RESTORE_TYT_STEP_OF = {"backup": 0, "check": 1, "mode": 2, "send": 3, "normal": 4, "write": 5, "verify": 6}
FRESH_STEPS = ("Backup", "Check", "Firmware Update mode", "Send TYT Firmware", "Normal mode",
               "Erase Memory", "Verify")


def maker_of(variant):
    """'TYT' or 'Baofeng': who made the OEM firmware of a radio of this Radio Type."""
    maker = radio_types.TYPES[variant].maker if variant in radio_types.TYPES else None
    return maker[0] if maker else "TYT"


def on_cable(variant):
    return variant in radio_types.TYPES and radio_types.TYPES[variant].link == radio_types.CABLE


def restore_steps(variant, fresh=False):
    """The step names of Restore to OEM Firmware for a radio of this Radio Type."""
    steps = [name.replace("TYT", maker_of(variant)) for name in (FRESH_STEPS if fresh else RESTORE_TYT_STEPS)]
    if fresh and on_cable(variant):
        steps[RESTORE_TYT_STEP_OF["write"]] = "Erase Sentinel6 Data"
    return tuple(steps)


# The first page.
RESTORE_HOW = "How do you want to restore the radio?"
PRE_S6_CHOICE = "Pre-S6 Backup"
FRESH_LINE = "The radio gets the TYT firmware and an empty memory. All codeplug data and all encryption keys are erased."


def pre_s6_line(taken):
    return ("Restores the radio as it was on %s, before Sentinel6 was installed: its own channels, contacts, keys "
            "and settings." % long_date(taken))
TYT_FILE_TITLE = "%s Firmware File"
NO_PRE_S6_BACKUP = "There is no Pre-S6 Backup of this radio."
DO_NOT_DISCONNECT = "Do not disconnect the programming cable. Do not turn off the radio."


def tyt_file_text(variant):
    maker = maker_of(variant)
    return ("Sentinel6 CPS does not include %s firmware. Select the %s firmware file for the %s. "
            "The file is checked before it is used." % (maker, maker, RADIO_TYPE[variant]))


def long_date(taken):
    """'11 December 2026' from an ISO date and time."""
    from datetime import datetime
    try:
        when = datetime.fromisoformat(taken)
    except (TypeError, ValueError):
        return "an unknown date"
    return "%d %s" % (when.day, when.strftime("%B %Y"))


def restore_tyt_name(ident):
    """'radio B': the name of the radio, as the restore texts give it."""
    return "radio %s" % (ident.label or ident.radio_id or ident.unit)


def firmware_name(tyt):
    """'TYT firmware S219.043', or 'the Baofeng firmware' when the version is not known."""
    maker = maker_of(tyt.variant)
    return "%s firmware %s" % (maker, tyt.version) if tyt.version else "the %s firmware" % maker


def restore_file_question(ident, tyt):
    """(headline, explanation, button) before the restore of a radio on a programming cable from a firmware file."""
    maker = maker_of(tyt.variant)
    return ("Put the %s firmware back on %s?" % (maker, restore_tyt_name(ident)),
            ("The radio gets %s.\n\n"
            "The Sentinel6 firmware, the Sentinel6 codeplug and all Sentinel6 encryption keys are erased from "
            "the radio. The radio cannot give them back.\n\n"
            "The %s codeplug from before the install is still in the radio.\n\n"
            "A backup of the radio is taken before anything changes.\n\n" + CABLE_PROMPTED + "\n\n"
            "Do not turn off the radio or disconnect the cable until you are told to.")
            % (firmware_name(tyt), maker),
            "Erase and Restore")


def restore_cable_resume_question(ident, variant, sent, fresh):
    """The same when a restore of a radio on a programming cable stopped."""
    maker, name = maker_of(variant), restore_tyt_name(ident)
    if not sent:
        return ("Send the %s firmware to %s again?" % (maker, name),
                "The transfer of the %s firmware to this radio stopped before the end.\n\n"
                "WARNING: A radio in Firmware Update mode cannot be identified. Make sure that the connected "
                "radio is %s.\n\n%s" % (maker, name, CABLE_PROMPTED),
                "Send")
    if fresh:
        return ("Erase the Sentinel6 data of %s?" % name,
                "%s has the %s firmware, but its Sentinel6 data was not erased completely. Before the erase, the "
                "connected radio is checked: it must be %s.\n\n%s" % (sentence(name), maker, name, CABLE_PROMPTED),
                "Erase")
    headline, text, go = restore_tyt_resume_question(ident)
    return headline, text.replace("TYT", maker) + "\n\n" + CABLE_PROMPTED, go


def restore_tyt_question(ident, tyt, about):
    """(headline, explanation, button) for the yes before Restore to OEM Firmware."""
    maker = maker_of(tyt.variant)
    return ("Put the %s firmware back on %s?" % (maker, restore_tyt_name(ident)),
            ("The radio gets %s and its Pre-S6 Backup from %s: its own channels, contacts, keys and "
            "settings from that day.\n\n"
            "The Sentinel6 firmware, the Sentinel6 codeplug and all Sentinel6 encryption keys are erased from "
            "the radio.\n\n"
            "A backup of the radio is taken before anything changes.\n\n"
            + (CABLE_PROMPTED + "\n\n" if on_cable(tyt.variant) else "") +
            "Do not turn off the radio or disconnect the cable until you are told to.")
            % (firmware_name(tyt), long_date(about.get("taken"))),
            "Restore")


def restore_fresh_question(ident, tyt):
    """(headline, explanation, button) for the yes before Factory Defaults."""
    return ("Erase %s and put the TYT firmware on it?" % restore_tyt_name(ident),
            "The radio gets TYT firmware %s and an empty memory.\n\n"
            "The Sentinel6 firmware, the codeplug, the settings and all encryption keys are erased from the "
            "radio. The radio cannot give them back.\n\n"
            "A backup of the radio is taken before anything changes.\n\n"
            "After this, program the radio with TYT's own CPS. Sentinel6 CPS cannot write a TYT codeplug.\n\n"
            "Do not turn off the radio or disconnect the cable until you are told to." % tyt.version,
            "Erase and Restore")


def restore_fresh_resume_question(ident):
    return ("Erase the memory of %s?" % restore_tyt_name(ident),
            "%s has the TYT firmware, but its memory was not erased completely. Before the erase, the "
            "connected radio is checked: it must be %s."
            % (sentence(restore_tyt_name(ident)), restore_tyt_name(ident)),
            "Erase")


def restore_tyt_resume_question(ident):
    return ("Write the Pre-S6 Backup to %s?" % restore_tyt_name(ident),
            "%s has the TYT firmware, but its Pre-S6 Backup was not written completely. Before the write, the "
            "connected radio is checked: it must be %s."
            % (sentence(restore_tyt_name(ident)), restore_tyt_name(ident)),
            "Write")


def restore_cable_stage_text(stage, maker, fresh=False, again=False):
    """The same for a radio on a programming cable."""
    if stage == "check":
        return ("Checking the %s firmware file" % maker if fresh else "Checking the Pre-S6 Backup") + "\n\n" + DO_NOT_DISCONNECT
    if stage == "mode":
        return cable_mode_text(again)
    if stage == "backup":
        return CABLE_BACKUP
    if stage == "write" and fresh:
        return "Erasing the Sentinel6 data\n\n" + DO_NOT_DISCONNECT
    if stage == "send":
        return "Sending the %s firmware\n\n" % maker + DO_NOT_DISCONNECT
    if stage == "normal":
        return ("The %s firmware was written to the radio. The radio starts by itself.\n\n"
                "The next step starts when the radio answers." % maker)
    if stage == "turn_on":
        return RESTORE_CABLE_TURN_ON
    return restore_tyt_stage_text(stage)


def restore_tyt_stage_text(stage, fresh=False):
    """What the Restore to OEM Firmware window shows while a stage is in progress."""
    if fresh and stage in ("check", "send", "normal", "write"):
        return {
            "check": "Checking the TYT firmware file\n\n" + DO_NOT_DISCONNECT,
            "send": "Sending the TYT firmware and the TYT fonts\n\n" + DO_NOT_DISCONNECT,
            "normal": "Turn off the radio. Then turn it on normally.",
            "write": "Erasing the memory\n\n" + DO_NOT_DISCONNECT,
        }[stage]
    return {
        "backup": "A backup of the radio is taken before anything changes.\n\n" + DO_NOT_DISCONNECT,
        "check": "Checking the Pre-S6 Backup\n\n" + DO_NOT_DISCONNECT,
        "mode": procedure(UPDATE_MODE) + "\n\nThe TYT firmware is sent when the radio is in Firmware Update mode.",
        "send": "Sending the TYT firmware\n\n" + DO_NOT_DISCONNECT,
        "normal": "Turn off the radio. Then turn it on normally. The screen can show black blocks until the "
                  "Pre-S6 Backup is written. This is normal.",
        "write": "Writing the Pre-S6 Backup\n\n" + DO_NOT_DISCONNECT,
        "verify": "Verifying\n\n" + DO_NOT_DISCONNECT,
    }[stage]


def restore_tyt_outcome(ticket, outcome):
    """The done line of Restore to OEM Firmware."""
    if on_cable(ticket.tyt.variant):
        maker = maker_of(ticket.tyt.variant)
        more = ("" if ticket.folder is None else
                " and its Pre-S6 Backup from %s" % long_date(ticket.about.get("taken")))
        return ["Done. %s has %s%s. The Sentinel6 codeplug and all Sentinel6 encryption keys are erased."
                % (sentence(restore_tyt_name(ticket.identity)), firmware_name(ticket.tyt), more),
                CABLE_TURN_ON + " Program the radio with %s's own CPS from now on." % maker]
    if ticket.folder is None:               # Factory Defaults
        return ["Done. %s has TYT firmware %s and an empty memory. Program it with TYT's own CPS before you "
                "use it." % (sentence(restore_tyt_name(ticket.identity)), ticket.tyt.version or "")]
    return ["Done. %s has TYT firmware %s and its Pre-S6 Backup from %s. The data on the radio is identical to "
            "the backup." % (sentence(restore_tyt_name(ticket.identity)), ticket.tyt.version or "",
                             long_date(ticket.about.get("taken")))]


# A radio whose session could not be ended (the cable was pulled): it receives nothing and its keys
# do nothing until it is turned off and on.
from ..core.oglink import OUT_OF_SERVICE     # noqa: E402


def canceled(report):
    """The line after Cancel at the question of a Restore: the radio was read before the question."""
    return CANCELED + (" " + OUT_OF_SERVICE if getattr(report, "out_of_service", False) else "")


def stopped(message, report, kind=RESTORE):
    """Why a Write or a Restore did not finish, and the condition of the radio."""
    name = "Write" if kind == WRITE else "Restore"
    unable = "Unable to write to the radio. " if kind == WRITE else "Unable to restore the radio. "
    if report is not None and report.writing_started:
        text = "%s failed. The radio has only a part of the data. %s" % (name, message)
        if getattr(report, "out_of_service", False):
            text += " " + OUT_OF_SERVICE
        if kind == WRITE:
            text += " Perform the Write again."
        if report.backup_folder and str(report.backup_folder) not in message:
            text += " The backup from before the write is in %s." % report.backup_folder
        return text
    after = " " + OUT_OF_SERVICE if getattr(report, "out_of_service", False) else ""
    if NOT_WRITTEN in message:
        return unable + message + after
    return "%s%s %s" % (unable, message, NOT_WRITTEN) + after


# A plain description under the title of a screen, for a person who does not know the radio
# words. Key: the screen ("channels", "zones", "contacts", "rx_group_lists", "keys",
# or a group of settings). A new line here is all that a screen needs.
SCREEN_DESCRIPTIONS = {
    "fleet": "The Fleet is the list of your radios. A radio is added when you save its Radio Profile, or when "
             "you install Sentinel6 on it. Each row shows the radio's name, Radio Type, Radio ID, codeplug, keys, "
             "firmware and last Write.",
    "zones": "A zone is a set of channels. The radio uses one zone at a time, and the channel knob moves "
             "between the channels of that zone.",
    "contacts": "Contacts are the groups and/or the radios that your radio can call. A Group Call contact is a "
                "talkgroup that many radios share. A Private Call contact is one radio: its Call ID is the Radio "
                "ID of that radio. An All Call contact calls all radios on the channel. To call a contact when "
                "you press the PTT button, select it as the Contact of a digital channel.",
    "rx_group_lists": "Each digital channel has a Contact: the talkgroup or person you call when you press PTT. "
                      "An RX Group List adds more talkgroups for the channel to hear. The radio plays only calls "
                      "to the Contact and to the talkgroups in the list. All Calls and private calls to this radio "
                      "always play. With no RX Group List (None), the channel hears only its Contact.",
}


# -- Radio > Debug: USB PTT and Battery (firmware 1.3.43) ----
DEBUG_MENU = "Debug"
DEBUG_COMMAND = "USB PTT and Battery…"
DEBUG_TITLE = "USB PTT and Battery"
DEBUG_TIP = "Shows the USB PTT setting of the radio and its battery report."
USB_PTT_HEADING, BATTERY_HEADING = "USB PTT", "Battery"
USB_PTT_HINT = ("When USB PTT is on, a program on the computer can make the radio transmit through the "
                "programming cable. The radio shows an amber U while it is on. It stays on after the radio is turned off, "
                "until you turn it off.")
TURN_ON, TURN_OFF, READ_BATTERY = "Turn On", "Turn Off", "Read Battery"
USB_PTT_QUESTION = "Turn on USB PTT? A program on the computer can then make the radio transmit."
# The same window for a radio on a programming cable. It has no USB PTT.
BATTERY_COMMAND, BATTERY_TITLE = "Battery…", "Battery"
BATTERY_TIP = "Shows the battery report of the radio."
BATTERY_LINES = ("Voltage", "Battery", "Low Battery", "Transmitting", "Calibration", "Time Since Power-Up")


def usb_ptt_line(state):
    return "USB PTT: %s" % ("On" if state else "Off")


def identity_line(i):
    """The radio in the Debug window, as in the status bar: Radio ID and Radio Profile."""
    parts = ["Radio ID %s" % (i.radio_id if i.radio_id is not None else "not programmed")]
    if i.in_roster:
        parts.append("Radio Profile: %s%s" % ((i.label + ", ") if i.label else "", RADIO_TYPE.get(i.roster_variant, "?")))
    else:
        parts.append("No Radio Profile")
    return "  |  ".join(parts)


def battery_values(b):
    """The six lines of the battery report (BATTERY_LINES), and the hover text with the raw values."""
    from ..core import usbptt
    seconds = b.uptime_ms // 1000
    calibration = b.calibration - usbptt.CALIBRATION_NONE
    values = ("%.2f V" % (b.average_mv / 1000), "%d %%" % b.percent, usbptt.LOW_LEVELS.get(b.low, str(b.low)),
              "Yes" if b.transmitting else "No",
              "None" if calibration == 0 else "%+.1f V" % (calibration / 10),
              "%d:%02d:%02d" % (seconds // 3600, seconds // 60 % 60, seconds % 60))
    hover = "Raw ADC reading: %d. Voltage now: %.2f V." % (b.raw, b.now_mv / 1000)
    return values, hover


# -- Radio > Select Programming Cable (DM32, DB25) ---------------------
CABLE_COMMAND = "Select Programming Cable…"
CABLE_TITLE = "Select Programming Cable"
CABLE_TIP = "Selects the programming cable of the DM32."


def cable_row(device):
    """'COM5: USB-SERIAL CH340' for one line of the list; a UV390 has its own USB port."""
    name = "UV390" if device.kind != "cable" else device.product or "USB"
    return "%s: %s" % (device.where, name)


# -- File > Import TYT Codeplug (devices/tyt_cps_file.py) ---------------
TYT_IMPORT = "Import TYT Codeplug…"
TYT_IMPORT_TITLE = "Import TYT Codeplug"
TYT_IMPORT_TIP = ("Makes a new codeplug from a file of the TYT CPS (.rdt) for the UV390. "
                  "Encryption keys are not imported.")
TYT_IMPORT_DONE = "Your TYT codeplug is imported."
TYT_IMPORT_FILES = "TYT codeplug (*.rdt);;All files (*)"
TYT_NOT_IMPORTED = ("Not imported: encryption keys, scan lists, text messages, squelch levels, VOX, DTMF, "
                    "emergency and quick-dial settings.")
TYT_NEXT = "Check the codeplug before you write it to a radio."
_TYT_KINDS = (("channels", "channel"), ("zones", "zone"), ("contacts", "contact"), ("rx_group_lists", "RX group list"))
_NAMES_SHOWN = 12


def _names(names):
    more = len(names) - _NAMES_SHOWN
    return ", ".join(names[:_NAMES_SHOWN]) + (" and %d more" % more if more > 0 else "")


def tyt_import_lines(result):
    """What was imported and what was left out, one line each."""
    count = lambda n, word: "%d %s%s" % (n, word, "" if n == 1 else "s")
    lines = [", ".join(count(len(result.lists[kind]), word) for kind, word in _TYT_KINDS) + "."]
    if result.encrypted:
        lines.append("Encryption is now off on these channels. To encrypt them again, select a key for each one: %s."
                     % _names(result.encrypted))
    if result.no_tune:
        lines.append("Left out, because the radio cannot tune them: %s." % _names(result.no_tune))
    for kind, word in _TYT_KINDS:
        if result.no_room.get(kind):
            lines.append("Left out, because there is no room for more %ss: %s." % (word, _names(result.no_room[kind])))
    if result.renamed:
        lines.append("%s changed to fit the radio." % ("1 name was" if result.renamed == 1 else
                                                       "%d names were" % result.renamed))
    return lines + [TYT_NOT_IMPORTED, TYT_NEXT]
