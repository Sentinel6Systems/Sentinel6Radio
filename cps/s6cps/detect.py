# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""One call for the command line and the window: what is connected, and what is it?"""

import os
import threading
from dataclasses import dataclass, field

from .core import cablelink, linux_setup, model, oglink, roster, usbscan
from .devices import cable_radio, tyt_og

NONE, OK, ATTENTION, PROBLEM = "none", "ok", "attention", "problem"

# The programming cables
CABLES_HEADLINE = "More than one cable is connected."
CABLES_ADVICE = "Unplug the other cable, or select the cable that is connected to the radio."

# One conversation with the radio at a time: identify and backup both take it.
RADIO_LOCK = threading.Lock()


@dataclass
class Status:
    state: str = NONE
    headline: str = "Not Connected"
    advice: str = "Connect one radio with the programming cable. Turn on the radio."
    device: model.Detected = None
    identity: model.Identity = None
    scan: model.ScanResult = field(default_factory=model.ScanResult)
    choices: list = field(default_factory=list)     # more than one is connected: the operator selects one of these
    command: str = None             # the command that the advice names (a key of Window.commands): it gets a button
    maker_firmware: str = None      # "dm32": a radio of this Radio Type with the firmware of its maker


def describe(scan, identify=True, open_link=oglink.OgLink, radios=None, open_cable=cable_radio.CableMemory,
             canceled=None):
    """Build the status for a scan. Opens the radio only when exactly one radio
    on our firmware is connected, and only to read. `radios` is the roster
    ({unit: entry}); None means the roster is not consulted. `canceled`: for a cable with no answer, which
    takes some seconds."""
    st = Status(scan=scan)
    devices = scan.devices
    if not devices:
        if scan.problems:
            st.state, st.headline, st.advice = PROBLEM, "Unable to search USB", scan.problems[0]
        return st
    if len(devices) > 1 and any(d.kind == model.CABLE for d in devices):
        st.state, st.headline, st.advice = ATTENTION, CABLES_HEADLINE, CABLES_ADVICE
        st.choices, st.command = list(devices), "cable"
        return st
    if len(devices) > 1:
        st.state = PROBLEM
        st.headline = "%d radios connected" % len(devices)
        st.advice = "Connect one radio only. The radios were not read."
        return st

    dev = st.device = devices[0]
    if dev.kind == model.TYT_DOWNLOAD:
        st.state, st.headline, st.command = ATTENTION, "Radio in Firmware Update mode", "recover"
        st.advice = ("In this mode, the radio cannot be identified. "
                     "To identify the radio, turn it off and then turn it on in normal mode. "
                     "If the radio does not start in normal mode, click Recover...")
    elif dev.kind == model.TYT_OEM:
        st.state, st.headline, st.command = ATTENTION, "Radio with TYT firmware", "install"
        st.advice = ("This radio has TYT firmware. To use it with Sentinel6 CPS, install the Sentinel6 firmware: "
                     "click Install Sentinel6 Firmware. To keep the TYT firmware, use the TYT software to "
                     "program this radio.")
    elif dev.kind == model.TYT_UNKNOWN:
        st.state, st.headline = PROBLEM, "TYT device not recognized"
        st.advice = "The USB description is not recognized: %s" % (dev.detail or "none")
    elif dev.kind == model.UNREADABLE:
        st.state, st.headline, st.command = PROBLEM, "Unable to read the radio", "setup"
        st.advice = ("The computer denied access (%s). %s" % (
            dev.detail or "no reason given",
            "Select Help > Set Up This Computer."))
    elif dev.kind in (model.OUR_FIRMWARE, model.CABLE):
        st.headline, st.advice = "Connected", ""
        st.state = OK
        if identify:
            try:
                if dev.kind == model.CABLE:
                    with RADIO_LOCK, open_cable(dev.port) as link:
                        link.canceled = canceled or link.canceled
                        st.identity = cable_radio.identify(link)
                else:
                    with RADIO_LOCK, open_link(dev.port) as link:
                        st.identity = tyt_og.identify(link)
            except cablelink.NoAnswer:
                st.state, st.headline, st.advice = PROBLEM, *cablelink.NO_ANSWER
                return st
            except cablelink.NotRecognized:
                st.state, st.headline, st.advice = PROBLEM, *cablelink.NOT_RECOGNIZED
                return st
            except cablelink.MakerFirmware as e:
                st.state, st.headline, st.advice = ATTENTION, e.headline, e.advice
                st.maker_firmware, st.command = e.radio.key, "install"
                return st
            except cablelink.UpdateMode:
                st.state, st.headline, st.advice = ATTENTION, *cablelink.UPDATE_MODE
                return st
            except oglink.LinkError as e:
                if dev.kind == model.CABLE and no_access(dev.port):
                    st.state, st.headline, st.command = PROBLEM, "Unable to read the radio", "setup"
                    st.advice = "The computer denied access. Select Help > Set Up This Computer."
                    return st
                st.state, st.headline, st.advice = PROBLEM, "The radio does not answer", str(e)
                return st
            ident = st.identity
            if radios is not None:
                roster.check(ident, radios)
            st.headline = ident.type_text
            if ident.in_roster and ident.variants_agree is False:
                st.headline = "Wrong firmware on this radio"
            if ident.problems:
                st.state, st.advice = PROBLEM, ident.problems[0]
                st.command = "update" if st.advice.startswith("Wrong firmware.") else None
    return st


def no_access(port):
    """True: this Linux user cannot open the port of the programming cable."""
    return linux_setup.applies() and os.path.exists(port) and not os.access(port, os.R_OK | os.W_OK)


def can_change(st):
    """True: a radio on a cable. It can go or come back with no change on USB."""
    return (st.device is not None and st.device.kind == model.CABLE
            and (st.identity is not None or only_listen(st)
                 or st.headline in (cablelink.NO_ANSWER[0], cablelink.NOT_RECOGNIZED[0])))


TURNED_ON, UPDATE = "turned on", "update mode"         # has_changed(): what happened, if it is known


def in_update_mode(st):
    """The status after has_changed() gave UPDATE. The radio answers there one time for each power-on, so it is
    not asked again."""
    return Status(ATTENTION, *cablelink.UPDATE_MODE, device=st.device, scan=st.scan)


def only_listen(st):
    """True: a radio with its maker's firmware, or in the update mode. It gets no question again: the first would
    show its PC screen each time, and the second answers one time only. The chip itself tells when it is turned on."""
    return st.maker_firmware is not None or st.headline == cablelink.UPDATE_MODE[0]


def has_changed(st, open_cable=cable_radio.CableMemory, canceled=None):
    """Ask the radio on the cable of `st` what it is. True: it is not the radio of `st` now, so describe() is
    necessary. TURNED_ON: the same, but the radio starts now, so describe() waits cablelink.RESTART_SECONDS.
    UPDATE: in_update_mode(). False also if a command or a different program uses the cable.

    With no answer, and only if there was no radio before, the search word of the maker's firmware follows: a
    radio with that firmware can be turned on after the cable was connected. A radio with Sentinel6 firmware
    answers the question, so it does not get the word; and it drops it."""
    if not RADIO_LOCK.acquire(blocking=False):
        return False
    try:
        link = cablelink.held(st.device.port, open_cable)
        link.canceled = canceled or link.canceled
        if link.was_turned_on():
            return TURNED_ON
        if only_listen(st):
            return False
        for _ in range(2 if st.identity else 1):            # one lost answer is not a radio that went away
            try:
                info = link.ask()
            except cablelink.NoAnswer:
                if st.identity is None and (st.headline == cablelink.NOT_RECOGNIZED[0] or link.maker_answers()):
                    return True
                continue
            except cablelink.NotRecognized:
                link.wait_quiet()
                continue
            i = st.identity
            return i is None or (i.unit, i.locked, i.firmware_revision, i.firmware_built) != (
                info.unit, info.locked, tyt_og.text_field(info.revision), tyt_og.text_field(info.built))
        return st.identity is not None
    except cablelink.UpdateMode:
        return UPDATE
    except oglink.LinkError:
        cablelink.let_go()
        return False
    finally:
        RADIO_LOCK.release()


def let_go():
    """Close the cable that has_changed() keeps open. A command that runs closes it itself."""
    if RADIO_LOCK.acquire(blocking=False):
        try:
            cablelink.let_go()
        finally:
            RADIO_LOCK.release()


def load_roster():
    """The roster, or None with a reason when its file cannot be read."""
    try:
        return roster.load(), None
    except ValueError as e:
        return None, str(e)
    except OSError as e:
        return None, "Unable to read the Radio Profile file: %s" % e


def detect(identify=True):
    radios, problem = load_roster()
    st = describe(usbscan.scan(), identify, radios=radios)
    if problem:
        st.scan.problems.append(problem)
    return st
