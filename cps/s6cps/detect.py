# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""One call for the command line and the window: what is connected, and what is it?"""

import threading
from dataclasses import dataclass, field

from .core import cablelink, model, oglink, roster, usbscan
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


def describe(scan, identify=True, open_link=oglink.OgLink, radios=None, open_cable=cable_radio.CableMemory):
    """Build the status for a scan. Opens the radio only when exactly one radio
    on our firmware is connected, and only to read. `radios` is the roster
    ({unit: entry}); None means the roster is not consulted."""
    st = Status(scan=scan)
    devices = scan.devices
    if not devices:
        if scan.problems:
            st.state, st.headline, st.advice = PROBLEM, "Unable to search USB", scan.problems[0]
        return st
    if len(devices) > 1 and any(d.kind == model.CABLE for d in devices):
        st.state, st.headline, st.advice = ATTENTION, CABLES_HEADLINE, CABLES_ADVICE
        st.choices = list(devices)
        return st
    if len(devices) > 1:
        st.state = PROBLEM
        st.headline = "%d radios connected" % len(devices)
        st.advice = "Connect one radio only. The radios were not read."
        return st

    dev = st.device = devices[0]
    if dev.kind == model.TYT_DOWNLOAD:
        st.state, st.headline = ATTENTION, "Radio in Firmware Update mode"
        st.advice = ("In this mode, the radio cannot be identified. "
                     "To identify the radio, turn it off and then turn it on in normal mode. "
                     "If the radio does not start in normal mode, click Recover...")
    elif dev.kind == model.TYT_OEM:
        st.state, st.headline = ATTENTION, "Radio with TYT firmware"
        st.advice = ("This radio has TYT firmware. To use it with Sentinel6 CPS, install the Sentinel6 firmware: "
                     "click Install Sentinel6 Firmware. To keep the TYT firmware, use the TYT software to "
                     "program this radio.")
    elif dev.kind == model.TYT_UNKNOWN:
        st.state, st.headline = PROBLEM, "TYT device not recognized"
        st.advice = "The USB description is not recognized: %s" % (dev.detail or "none")
    elif dev.kind == model.UNREADABLE:
        st.state, st.headline = PROBLEM, "Unable to read the radio"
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
            except cablelink.UpdateMode:
                st.state, st.headline, st.advice = ATTENTION, *cablelink.UPDATE_MODE
                return st
            except oglink.LinkError as e:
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
            elif not ident.firmware_confirmed:
                st.state = ATTENTION
    return st


def load_roster():
    """The roster, or None with a reason when its file cannot be read."""
    try:
        return roster.load(), None
    except (OSError, ValueError) as e:
        return None, "Unable to read the Radio Profile file: %s" % e


def detect(identify=True):
    radios, problem = load_roster()
    st = describe(usbscan.scan(), identify, radios=radios)
    if problem:
        st.scan.problems.append(problem)
    return st
