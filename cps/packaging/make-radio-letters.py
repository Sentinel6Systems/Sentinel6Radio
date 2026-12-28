#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Makes the letters and the icons of the Radio Screen Preview from the drawings that all Sentinel6 radios use:

    python3 packaging/make-radio-letters.py FOLDER

FOLDER has fonts/sentinel6-mono/source/*.txt (Sentinel6 Mono) and spec/icons/pixels/size-*.txt. It writes
s6cps/devices/radio_fonts.py and s6cps/devices/radio_icons.py. Nothing is drawn, enlarged or made smaller here: the
pixels are the ones of the radio. Change a letter or an icon only in FOLDER.
"""

import re
import sys
from pathlib import Path

DEVICES = Path(__file__).resolve().parent.parent / "s6cps" / "devices"
SIZES = ("6x8-regular", "6x8-bold", "8x16-bold", "12x24-bold", "16x32-bold", "26x52-bold")
FIRST, LAST = 33, 126
ICONS = ("antenna", "direct", "duplex", "gps", "battery")        # what the card at rest can show
LEVELS = ".-+#"                     # background, one third, two thirds, full (only 26x52 has the two between)

FONT_HEAD = '''# SPDX-License-Identifier: OFL-1.1
# Copyright (C) 2026 Sentinel6 Systems
# Copyright (C) 2020 Dimitar Toshkov Zhekov, with Reserved Font Name "Terminus Font"
"""Sentinel6 Mono, the letters of every Sentinel6 radio, for the Radio Screen Preview (ui/radio_screen.py): the
characters "!" to "~" of each size. Made by packaging/make-radio-letters.py: do not edit.

The font has the SIL Open Font License 1.1, not the licence of Sentinel6 CPS. The full text is in
licenses/firmware/Sentinel6-Mono-OFL.txt.

Each letter is height rows of width pixels, from the top left, with BITS bits for one pixel and the first pixel in the
high bits. 26x52 has 2 bits (0 background, 1 one third, 2 two thirds, 3 full), the other sizes have 1.
"""

FIRST, LAST = %d, %d

# name: (width, height, bits, the letters FIRST..LAST, one after the other)
FONTS = {
'''
ICON_HEAD = '''# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The icons of the Sentinel6 radios that the Radio Screen Preview (ui/radio_screen.py) shows, by their size: 1 for
the UV390, 2 for the DM32 (pixels for each unit). Made by packaging/make-radio-letters.py: do not edit."""

ICONS = {
'''


def letters(path):
    """(width, height, {code: [row, ...]}) of one drawing file."""
    lines = path.read_text(encoding="utf-8").split("\n")
    width, height = map(int, next(line for line in lines if line.startswith("size ")).split()[1:3])
    found = {int(line[2:6], 16): lines[i + 1:i + 1 + height] for i, line in enumerate(lines) if line.startswith("U+")}
    return width, height, found


def packed(rows, bits):
    number = 0
    for row in rows:
        for c in row:
            level = LEVELS.index(c)
            number = number << bits | (level if bits == 2 else level // 3)
    size = len(rows) * len(rows[0]) * bits
    return (number << -size % 8).to_bytes((size + 7) // 8, "big")


def fonts(folder):
    out = [FONT_HEAD % (FIRST, LAST)]
    for name in SIZES:
        width, height, found = letters(folder / "fonts" / "sentinel6-mono" / "source" / (name + ".txt"))
        chosen = [found[code] for code in range(FIRST, LAST + 1)]
        bits = 2 if any(set("".join(rows)) & set("-+") for rows in chosen) else 1
        text = b"".join(packed(rows, bits) for rows in chosen).hex()
        out.append('    "%s": (%d, %d, %d, bytes.fromhex(\n' % (name, width, height, bits))
        out += ['        "%s"\n' % text[i:i + 100] for i in range(0, len(text), 100)]
        out[-1] = out[-1].rstrip("\n") + ")),\n"
    return "".join(out) + "}\n"


def icons(folder):
    out = [ICON_HEAD]
    for size in (1, 2):
        text = (folder / "spec" / "icons" / "pixels" / ("size-%d.txt" % size)).read_text(encoding="utf-8")
        out.append("    %d: {\n" % size)
        for name in ICONS:
            rows = re.search(r"^%s \d+ x \d+\n((?:[.#]+\n)+)" % name, text, re.M).group(1).split()
            out.append('        "%s": (\n' % name + "".join('            "%s",\n' % row for row in rows) + "        ),\n")
        out.append("    },\n")
    return "".join(out) + "}\n"


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    where = Path(sys.argv[1])
    (DEVICES / "radio_fonts.py").write_text(fonts(where), encoding="utf-8")
    (DEVICES / "radio_icons.py").write_text(icons(where), encoding="utf-8")
