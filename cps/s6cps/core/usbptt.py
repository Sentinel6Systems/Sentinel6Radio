# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The USB PTT setting and the battery report of firmware 1.3.43.

  'C' 0xC0         battery report, read only. Reply 19 bytes (layout version 1; later versions
                   only add bytes at the end).
  'C' 0xC2 <v>     the USB PTT setting: v = 1 allow, 0 refuse (saved at once), 0xFF read only.
                   Reply ['C', 0xC2, state, saved].
  A radio locked after Wipe Radio answers '-' to both.

'C' 0xC1 (hold PTT) is not here on purpose: the CPS turns the setting on and off, and never
makes the radio transmit.
"""

import struct
from dataclasses import dataclass

from .oglink import LinkError

BATTERY, SETTING = 0xC0, 0xC2
READ, ON, OFF = 0xFF, 1, 0
BATTERY_SIZE = 19
SETTING_SIZE = 4
CALIBRATION_NONE = 5            # each step from it is 0.1 V
LOW_LEVELS = {0: "None", 1: "10 %", 2: "2 %", 3: "0 %"}     # from firmware 1.3.60


class Refused(Exception):
    """The radio did not take the command: '-' from a locked radio."""


class NeedsNewFirmware(Exception):
    """The radio does not know the command: firmware before 1.3.43."""


@dataclass
class Battery:
    version: int
    raw: int                    # the ADC reading, 12 bits
    now_mv: int                 # the voltage now
    average_mv: int             # the averaged voltage the percent uses
    percent: int
    calibration: int            # 0-15, 5 = none
    transmitting: bool
    usb_ptt_allowed: bool
    usb_ptt_held: bool
    low: int                    # 0 none, 1 (10 %), 2 (2 %), 3 (0 %)
    uptime_ms: int
    tenths: int                 # the whole 0.1 V number of the warnings (82 = 8.2 V)


def parse_battery(reply):
    if len(reply) < BATTERY_SIZE or reply[:2] != bytes([ord("C"), BATTERY]):
        raise NeedsNewFirmware()
    version, raw, now, average, percent, calibration, flags, low, uptime, tenths = struct.unpack_from(
        "<BHHHBBBBLH", reply, 2)
    return Battery(version, raw, now, average, percent, calibration, bool(flags & 1), bool(flags & 2),
                   bool(flags & 4), low, uptime, tenths)


def parse_setting(reply):
    """(state, saved) as True/False."""
    if len(reply) < SETTING_SIZE or reply[:2] != bytes([ord("C"), SETTING]):
        raise NeedsNewFirmware()
    return bool(reply[2]), bool(reply[3])


def _ask(link, request, size, what):
    """Send `request` and give back the whole reply of `size` bytes. `link` is a gate._WriteLink."""
    link._send(request, what)
    head = link._need(1, what)
    if head == b"-":
        raise Refused()
    if head != b"C":
        raise NeedsNewFirmware()
    try:
        rest = link._need(size - 1, what)
    except LinkError:
        raise NeedsNewFirmware()            # a short answer: an older firmware's one-byte reply
    return head + rest


def battery(link):
    return parse_battery(_ask(link, bytes([ord("C"), BATTERY]), BATTERY_SIZE, "battery report"))


def setting(link, value=READ):
    """Read (READ) or set (ON, OFF) the USB PTT setting. Returns (state, saved)."""
    if value not in (READ, ON, OFF):
        raise ValueError("READ, ON or OFF")
    return parse_setting(_ask(link, bytes([ord("C"), SETTING, value]), SETTING_SIZE, "USB PTT setting"))
