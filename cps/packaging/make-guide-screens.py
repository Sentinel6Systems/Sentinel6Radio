# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Makes the pictures of the User Guide section "The Screens of the Radio": each screen of the UV390 and the DM32
side by side, for the day and the night colors of the window. It needs PySide6 and the font Noto Sans:

    QT_QPA_PLATFORM=offscreen ~/s6-build/tools/cps-python/bin/python packaging/make-guide-screens.py FOLDER

FOLDER holds the screens as the radios draw them, one pixel for each dot: uv390-home.png, uv390-home-night.png,
dm32-home.png ... The two radios are in scale to each other: a pixel of the UV390 is 1.7 times as large as one of the
DM32. A screen gets larger by a whole number first and is then made smaller with an average, so the letters stay clean. A screen that is not there becomes an
empty box, and its name goes in pictures/PLACEHOLDERS: a program for a release is not built while that file is there."""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
from s6cps.ui import theme
from PySide6 import QtCore, QtGui

PICTURES = HERE / "s6cps" / "data" / "guide" / "pictures"
SCREENS = {"home": "home", "vfo": "vfo", "callposition": "call-location", "location1": "location-1",
           "location2": "location-2"}                       # the name in the guide: the name of the file
RADIOS = (("uv390", "UV390", (160, 128), 1.7), ("dm32", "DM32", (220, 310), 1))       # screen size, how much larger
# 1.7: the screens are 34.6 x 27.8 mm (UV390) and 28.7 x 38.9 mm (DM32)
ENLARGE = 20                                                # first by this, then an average
SHARP = 2                                                   # the picture has 2 pixels for each pixel of a page
GAP, EDGE, NAME = 32, 1, 26                                 # between the radios, around a screen, for the name


def screen(folder, radio, name, night):
    """The screen, or None. With no picture for the night, the one for the day."""
    for end in (("-night", "") if night else ("",)):
        path = folder / ("%s-%s%s.png" % (radio, name, end))
        if path.is_file():
            image = QtGui.QImage(str(path))
            if image.isNull():
                sys.exit("%s is not a picture." % path)
            return image.convertToFormat(QtGui.QImage.Format.Format_RGB32)
    return None


def sized(image, w, h):
    if w % image.width() or h % image.height():
        image = image.scaled(image.width() * ENLARGE, image.height() * ENLARGE)
        return image.scaled(w, h, QtCore.Qt.AspectRatioMode.IgnoreAspectRatio, QtCore.Qt.TransformationMode.SmoothTransformation)
    return image.scaled(w, h)                               # a whole number: each dot stays a sharp square


def picture(folder, name, c, night, missing):
    parts = []
    for radio, title, size, times in RADIOS:
        image = screen(folder, radio, name, night)
        if image is None:
            missing.add("%s-%s" % (radio, name))
        w, h = (image.width(), image.height()) if image else size
        parts.append((image, title, round(w * times), round(h * times)))
    high = max(h for _, _, _, h in parts)
    width = sum(w for _, _, w, _ in parts) + GAP * (len(parts) - 1) + 2 * EDGE * len(parts)
    out = QtGui.QImage(width * SHARP, (high + 2 * EDGE + NAME) * SHARP, QtGui.QImage.Format.Format_RGB32)
    out.fill(QtGui.QColor(c["BG"]))
    painter = QtGui.QPainter(out)
    painter.scale(SHARP, SHARP)
    x = 0
    for image, title, w, h in parts:
        y = high - h                                        # the lower edges are on one line
        painter.fillRect(x, y, w + 2 * EDGE, h + 2 * EDGE, QtGui.QColor(c["GREY"]))
        inside = QtCore.QRect(x + EDGE, y + EDGE, w, h)
        if image:
            painter.drawImage(inside, sized(image, w * SHARP, h * SHARP))
        else:
            painter.fillRect(inside, QtGui.QColor(c["CARD"]))
        for text, colour, place in ((title, c["TEXT"], QtCore.QRect(x, high + 2 * EDGE, w + 2 * EDGE, NAME)),
                                    ("" if image else "The picture follows", c["MUTED"], inside)):
            font = QtGui.QFont("Noto Sans")
            font.setPixelSize(12)
            painter.setFont(font)
            painter.setPen(QtGui.QColor(colour))
            painter.drawText(place, QtCore.Qt.AlignmentFlag.AlignCenter, text)
        x += w + 2 * EDGE + GAP
    painter.end()
    return out


def main(folder):
    app = QtGui.QGuiApplication([])                         # the fonts need it
    missing = set()
    for look, c in (("day", theme.DAY), ("night", theme.NIGHT)):
        for name, file in SCREENS.items():
            if not picture(Path(folder), file, c, look == "night", missing).save(str(PICTURES / ("%s-%s.png" % (name, look)))):
                sys.exit("The picture was not saved.")
    note = PICTURES / "PLACEHOLDERS"
    note.unlink(missing_ok=True)
    if missing:
        note.write_text("\n".join(sorted(missing)) + "\n", encoding="utf-8")
        print("Not there yet: %s" % ", ".join(sorted(missing)))
    del app


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
