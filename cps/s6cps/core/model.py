# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Plain data passed between the device layer and the window."""

from dataclasses import dataclass, field, asdict

from . import radio_types

# The radio's own answer about its GPS receiver: bits 6 and 7 of the features in its information record
# (UV390 1.5.2). It comes from detection, never from the setting GPS.
GPS_ANSWER = {0x40: True, 0x80: False}


def gps_of(features):
    """True: the radio has a GPS receiver. False: it has none. None: not known, also with older firmware."""
    return GPS_ANSWER.get(features & 0xC0)


# What a USB device turned out to be (Detected.kind)
OUR_FIRMWARE = "our-firmware"          # OpenGD77-family firmware, normal mode, serial port
TYT_DOWNLOAD = "tyt-download-mode"     # TYT bootloader: PTT + upper side key at switch-on
TYT_OEM = "tyt-oem-firmware"           # TYT's own firmware, normal mode
TYT_UNKNOWN = "tyt-unrecognised"       # 0483:df11 whose descriptor text is not one we know
CABLE = "cable"                        # a serial programming cable: which radio is on it is not known yet
UNREADABLE = "unreadable"              # seen on USB, but its descriptors could not be read

KIND_TEXT = {
    OUR_FIRMWARE: "Normal mode",
    TYT_DOWNLOAD: "Firmware Update mode",
    TYT_OEM: "TYT firmware",
    TYT_UNKNOWN: "TYT device, not recognized",
    CABLE: "Programming cable",
    UNREADABLE: "Connected, but access is denied",
}

# The Radio Types that the program offers (core/radio_types.py), for the texts.
RADIO_TYPE = radio_types.NAMES                          # "5w": "UV390 5W"
TYPE_TEXT = {radio_types.TYPES[k].radio_type: name for k, name in RADIO_TYPE.items()}


@dataclass
class Detected:
    kind: str
    where: str                 # serial port name, or "bus 3 port 2.1"
    vid: int
    pid: int
    port: str = None           # serial port to open (our firmware only)
    manufacturer: str = None
    product: str = None
    detail: str = None         # descriptor text or the reason it is unreadable
    serial: str = None         # the serial number of a cable's adapter, if it has one
    usb_port: str = None       # the physical USB socket, "1-2.3" (bus-port path); None if not known

    @property
    def text(self):
        return KIND_TEXT.get(self.kind, self.kind)


@dataclass
class ScanResult:
    devices: list = field(default_factory=list)
    problems: list = field(default_factory=list)    # plain sentences
    others: list = field(default_factory=list)      # connected too, and not the one that the operator selected

    def signature(self):
        """Changes when something is plugged in, removed, or changes mode."""
        return tuple(sorted((d.kind, d.where) for d in self.devices))


# A wiped radio: nothing can be read from it, and a Write or a Restore gives it a codeplug again.
NO_CODEPLUG = "The radio has no codeplug. Perform a Write or a Restore first."
NOT_ACCEPTED = "The radio did not accept the codeplug."


NOT_SENTINEL6 = "Radio not recognized. This radio does not have Sentinel6 firmware."

# The settings, or the zone scan data, have a mark of a layout that this program does not know
DIFFERENT_LAYOUT = ("The firmware on this radio needs a newer version of Sentinel6 CPS. Update Sentinel6 CPS. "
                    "No data was written to the radio.")
# The same, found out after the first codeplug was written: before that, nothing in the radio has the mark.
DIFFERENT_LAYOUT_WRITTEN = ("The firmware on this radio needs a newer version of Sentinel6 CPS. Update Sentinel6 CPS. "
                            "Then write the codeplug again.")
BACKUP_LAYOUT = ("This backup needs a newer version of Sentinel6 CPS. Update Sentinel6 CPS. "
                 "No data was written to the radio.")


def is_sentinel6(revision):
    """The revision text of Sentinel6 firmware from 1.1.0: "S6-1.5.2", "S6-1.5.2-TEST9"."""
    return revision.startswith("S6-") and revision[3:4].isdigit()


@dataclass
class Identity:
    """What a radio said about itself in normal mode. Every field that is not
    read from the radio says so in `notes`."""
    radio_type: str = None          # key of TYPE_TEXT, or None when it cannot be settled
    variant_firmware: str = None    # "5w" / "10w": what the firmware image was built for
    variant_hardware: str = None    # "5w" / "10w": what the radio's own marker says
    variants_agree: bool = None     # None = one side unknown
    radio_id: int = None
    new_radio_id: int = None        # from the Radio Profile: a new Radio ID that is not written yet
    radio_name: str = None
    firmware_version: str = None    # our release number
    no_radio_id: str = None             # a cable radio with a codeplug but no Radio ID: its line in `problems`
    firmware_revision: str = None   # revision text the firmware reports
    firmware_built: str = None      # build date and time the firmware reports
    platform_code: int = None       # the firmware's own radio type number
    settings_layout: str = None     # magic number of the saved settings
    unit: str = None                # short fingerprint of the factory calibration data
    looks_like: str = None          # "5w" / "10w": a weak clue in the factory data, set only when it
                                    # disagrees with the firmware; shown only until a profile is saved
    in_roster: bool = None          # None = the roster was not consulted
    roster_variant: str = None      # "5w" / "10w" as the operator confirmed it for this unit
    label: str = None               # the operator's name for this radio, from the roster
    locked: bool = False            # the radio has no codeplug: it was wiped, or the firmware is new on it
    gps: bool = None                # the radio's GPS receiver: see gps_of()
    fresh: bool = False             # the Sentinel6 firmware was installed and no codeplug was written yet:
                                    # the memory still holds the data of the manufacturer's firmware
    notes: list = field(default_factory=list)
    problems: list = field(default_factory=list)

    @property
    def type_text(self):
        return TYPE_TEXT.get(self.radio_type, "Radio type not known")

    def to_dict(self):
        return asdict(self)
