# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The channel screen of each radio, for the Radio Screen Preview (ui/radio_screen.py).

LAYOUT_VALUES is a copy of the layout-values block of the UV390 firmware's layout note, also for the colours, which are
the same on every radio. SCREENS has the places of the parts on each radio. The CPS does not read the firmware tree.
Tests compare both with the firmware.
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


L = LAYOUT

# The places in pixels, from the top left. u: pixels for each unit (the icons). fonts: the size of each role.
# Text at y is the top of its cell. name_room, name_y: the room of the name and the top of a name in the big size.
SCREENS = {
    "uv390": dict(
        size=L["DISPLAY"], u=1, rows=(0,),
        fonts=dict(small="6x8-regular", bold="6x8-bold", medium="8x16-bold", reduced="12x24-bold", big="16x32-bold"),
        card=(L["CARD_X"], L["CARD_Y"], L["CARD_W"], L["CARD_H"]), radius=L["CARD_R"], edge=L["ACCENT_W"],
        left=L["LEFT_X"], name_room=L["LEFT_ROOM"], name_y=L["NAME_Y"], line_ys=(L["NAME_LINE1_Y"], L["NAME_LINE2_Y"]),
        freq_y=L["FREQ_Y"], column=(L["COLUMN_X"], 23, 79), column_room=(128, 27), power_y=70, skip_y=56,
        zone_y=94, place_y=99, signal=L["SIG"]),
    "dm32": dict(
        size=(220, 310), u=2, rows=(0, 28),
        fonts=dict(small="8x16-bold", bold="8x16-bold", medium="12x24-bold", reduced="16x32-bold", big="26x52-bold"),
        card=(4, 54, 212, 158), radius=7, edge=6,
        left=18, name_room=156, name_y=88, line_ys=(94, 122),
        freq_y=164, column=(178, 96, 206), column_room=(179, 37), power_y=188, skip_y=164,
        zone_y=230, place_y=237, signal=(4, 272, 212, 18)),
}
