# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The one table of Radio Types: what is different from radio to radio.

The key of a row ("5w", "10w", "dm32", "db25") is what the Radio Profiles, the update
packages and the firmware file names hold. It does not change.

A row that is not `offered` is not finished: the program does not show it, does not save a
Radio Profile for it and does not take a package for it.
"""

from dataclasses import dataclass

USB, CABLE = "usb", "cable"         # the radio's own USB port, or a serial programming cable

# (name, watts, the byte that the CPS writes in a channel). Each radio has its own watts for the
# same name; None: not measured,
# only the name is shown.
_UV390 = (("V-LO", "50 mW", 1), ("LO", "500 mW", 3), ("MED", "2 W", 6), ("HI", "5 W", 8))
_DM32 = (("V-LO", "500 mW", 1), ("LO", "1 W", 3), ("MED", "2.5 W", 6), ("HI", "5 W", 8),
         ("V-HI", "8 W UHF / 9 W VHF", 9))
_DB25 = (("V-LO", None, 1), ("LO", None, 3), ("MED", "5 W", 6), ("HI", None, 8), ("V-HI", "20 W", 9))


@dataclass(frozen=True)
class RadioType:
    key: str
    name: str                       # the Radio Type as it is shown: model and power
    radio_type: str                 # the name in a Radio Profile and in an update package
    number: int                     # the type number that the firmware reports
    link: str                       # USB or CABLE
    offset: int                     # a codeplug address + this = the address in the radio
    power: tuple                    # the power levels, lowest first
    piece: int = 32                 # bytes of data in one write request
    keys: int = 0                   # a cable radio: where its key table is, key 1 first
    models: tuple = ()              # a cable radio: its 2 sectors for the magnetic model
    battery: bool = True            # the radio gives a battery report ('C' 0xC0)
    base: int = 0x0800C000          # where the firmware starts in the radio's processor
    limit: int = 0x08100000 - 0x0800C000    # the largest firmware that fits, with the voice codec
    loader: bytes = None            # a cable radio: the name that its maker's update loader gives
    maker: tuple = None             # a cable radio: (the firmware's maker, question, answer) for the maker's firmware
    program: tuple = None           # a cable radio: (size of its program chip, where the firmware starts in it)
    offered: bool = True


TYPES = {t.key: t for t in (
    RadioType("5w", "UV390 5W", "tyt-mduv390-5w", 6, USB, 0, _UV390),
    RadioType("10w", "UV390 10W", "tyt-mduv390-10w", 6, USB, 0, _UV390 + (("V-HI", "10 W", 9),)),
    RadioType("dm32", "DM32 8W", "baofeng-dm32uv", 0x5332, CABLE, 0x700000, _DM32, piece=1024,
              keys=0xF00000, models=(0xF03000, 0xF04000),
              base=0x0300C000, limit=999424,
              loader=b"BFUV32-V2", maker=("Baofeng", b"PSEARCH", b"\x06DP570UV"), program=(0x100000, 0xC000)),
    RadioType("db25", "DB25 20W", "radioddity-db25d", 0x5325, CABLE, 0, _DB25, piece=1024,
              keys=0x1123000, models=(0x1121000, 0x1122000), battery=False,
              base=0x0300C000, limit=999424, offered=False),
)}

OFFERED = tuple(k for k, t in TYPES.items() if t.offered)
NAMES = {k: TYPES[k].name for k in OFFERED}
CABLE_OFFERED = any(TYPES[k].link == CABLE for k in OFFERED)
USB_OFFERED = tuple(k for k in OFFERED if TYPES[k].link == USB)


def power_level(byte, key):
    """The level that a radio of this type uses for the power byte of a channel: a byte that is
    not one of its levels is its top level."""
    levels = TYPES[key].power
    return next((level for level in levels if level[2] == byte), levels[-1])


def level_text(level):
    """'LO (500 mW)', or 'LO' where the watts are not known."""
    name, watts = level[:2]
    return "%s (%s)" % (name, watts) if watts else name
