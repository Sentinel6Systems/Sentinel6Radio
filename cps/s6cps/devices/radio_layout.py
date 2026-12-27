# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The UV390 home screen layout, for the Radio Screen (ui/radio_screen.py). A copy of
the layout-values block of the firmware's layout note (firmware 1.3.67): the
CPS does not read the firmware tree. A test compares this copy with the note when the
firmware tree is beside the CPS, and skips otherwise.
"""

LAYOUT_VALUES = """\
DISPLAY 160x128
CARD_X 3
CARD_Y 17
CARD_W 154
CARD_H 68
CARD_R 5
CARD_KEY_X 139
CARD_KEY_Y 21
CARD_KEY_W 12
CARD_KEY_H 10
VFO_KEY_Y 37
ACCENT_W 4
NAME_Y 24
FREQ_Y 63
STRIP_Y 92
CALL_NAME_Y 33
CALL_NAME_H 16
CALL_ID_Y 57
CALL_LINE1_Y 66
CALL_LINE2_Y 75
CALL_LINE_H 8
SIG 4,113,152,8
SIG_DBM -139,-55
SIG_NOISE_MARGIN 6
COOLDOWN_H 2
COLUMN_X 127
COLUMN_W 30
LEFT_X 13
LEFT_ROOM 110
COLUMN_STEP 14
NAME_LINE1_Y 25
NAME_LINE2_Y 42
STATUS_BAR_H 14
TYT_BG 0A0E13,000000
TYT_CARD 161D27,160000
TYT_TEXT F2F5F8,E00000
TYT_DIM 8492A3,780000
TYT_GREEN 35D07F,C00000
TYT_BLUE 3BA7FF,903000
TYT_AMBER FFB020,D00000
TYT_RED FF4D4D,FF5000
TYT_VIOLET C040FF,B00040
TYT_GREY 3A4656,400000
TYT_TRACK 232D3A,240000
TYT_NOISE 55657A,580000
TYT_MAGENTA F25CD9,E0187E
BADGES FM,DMR,SPDR,SPDR+
POWER_5W V-LO,LO,MED,HI
POWER_10W V-LO,LO,MED,HI,V-HI
"""


def parse(block):
    """{name: value}: numbers as int, "a,b" pairs as tuples, colours as (day, night) 24-bit ints,
    lists of names as tuples of text."""
    values = {}
    for line in block.splitlines():
        if not line.strip():
            continue
        name, value = line.split(None, 1)
        parts = value.split(",")
        if name.startswith("TYT_"):
            values[name] = tuple(int(p, 16) for p in parts)
        elif name == "DISPLAY":
            values[name] = tuple(int(p) for p in value.split("x"))
        elif all(p.lstrip("-").isdigit() for p in parts):
            values[name] = int(parts[0]) if len(parts) == 1 else tuple(int(p) for p in parts)
        else:
            values[name] = tuple(parts)
    return values


LAYOUT = parse(LAYOUT_VALUES)
