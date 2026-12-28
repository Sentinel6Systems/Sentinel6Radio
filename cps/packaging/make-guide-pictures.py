# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Makes the pictures of the User Guide section "Radio Protocols": one call of FM, DMR, SPDR and SPDR+, in the day and
the night colors of the window (s6cps/ui/theme.py). Run it again after a change of the colors or of the start of a call.
It needs PySide6 with QtSvg and the font Noto Sans:

    QT_QPA_PLATFORM=offscreen ~/s6-build/tools/cps-python/bin/python packaging/make-guide-pictures.py"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
from s6cps.ui import theme
from PySide6 import QtGui, QtSvg

FOLDER = HERE / "s6cps" / "data" / "guide" / "pictures"
W, U, X0 = 768, 41.6, 4                                     # the width of a page of the guide, one block, the left edge
GAP = 9 + 3                                                 # the call is cut here: the voice can be long


def looks(c, night):
    return dict(Call=c["BLUE"], Key=c["AMBER"], Location=c["BRAND"] if night else "#19B5BE", Voice=c["GREEN"],
                End=c["MUTED"], Silent=c["GREY"], ToneTX=c["MUTED"],
                Repair=theme.mode_colour(c, "SPDR"), Tone=c["GREEN"], Off=c["GREY"])


def mix(a, b, t):
    a, b = ([int(x[i:i + 2], 16) for i in (1, 3, 5)] for x in (a, b))
    return "#%02x%02x%02x" % tuple(round(p * t + q * (1 - t)) for p, q in zip(a, b))


def picture(kind, c, night):
    """The SVG of one call and its height. The times are those of the radio: one block is 60 ms."""
    plus = kind == "spdrplus"
    col, out = looks(c, night), []
    font = 'font-family="Noto Sans"'

    def x(u):
        return X0 + u * U + (14 if u > GAP + .001 else 0)

    def block(u0, u1, y, kind, label, h=40, after=False):
        a = x(u0) + (14 if after and u0 == GAP else 0) + 1.5
        b = x(u1) - 1.5
        base = col[kind]
        out.append('<rect x="%.1f" y="%d" width="%.1f" height="%d" rx="4" fill="%s" stroke="%s"/>'
                   % (a, y, b - a, h, mix(base, c["BG"], .34 if not night else .30), base))
        out.append('<text x="%.1f" y="%.1f" %s font-size="%d" fill="%s" text-anchor="middle">%s</text>'
                   % ((a + b) / 2, y + h / 2 + 4.5, font, 11 if label == "Repair" and b - a < 50 else 12, c["TEXT"], label))

    def words(xx, y, s, colour="DIM", size=12, anchor="start"):
        out.append('<text x="%.1f" y="%.1f" %s font-size="%d" fill="%s" text-anchor="%s">%s</text>'
                   % (xx, y, font, size, c[colour], anchor, s))

    def run(y, items):
        u = 0
        for n, kind in items:
            block(u, u + n, y, kind, kind)
            u += n

    y = 16
    end = GAP + 1

    def other(y1):
        words(X0, y1 + 58, "The other time slot"); y2 = y1 + 66
        out.append('<rect x="%.1f" y="%d" width="%.1f" height="26" rx="4" fill="none" stroke="%s" stroke-dasharray="4 4"/>'
                   % (X0 + 1.5, y2, x(end + 4) - X0 - 3, c["GREY"]))
        words((X0 + x(end + 4)) / 2, y2 + 17, "Not used. A repeater can carry a second call here.", "MUTED", 12, "middle")
        return y2 + 26

    def nothing(u0, yy, h=40):                              # after the last block of the call
        a = x(u0) + (14 if u0 == GAP else 0) + 1.5
        b = x(end + 4) - 1.5
        out.append('<rect x="%.1f" y="%d" width="%.1f" height="%d" rx="4" fill="none" stroke="%s" stroke-dasharray="4 4"/>'
                   % (a, yy, b - a, h, c["GREY"]))
        words((a + b) / 2, yy + h / 2 + 4.5, "No signal", "MUTED", 12, "middle")

    if kind == "fm":
        words(X0, y - 2, "The frequency of the channel"); y1 = y + 6
        block(0, 10, y1, "Silent", "Signal"); block(10, GAP, y1, "Voice", "Voice"); nothing(GAP, y1)
        words(X0, y1 + 58, "At the same time, below the voice"); y2 = y1 + 66
        block(0, GAP, y2, "ToneTX", "TX Tone", 26); nothing(GAP, y2, 26)
        rows, bottom = (y1, y2 - 7), y2 + 26
    elif kind == "dmr":
        words(X0, y - 2, "The time slot of the channel"); y1 = y + 6
        run(y1, [(1, "Call")] * 3 + [(1, "Key")])
        block(4, 10, y1, "Silent", "Silent voice"); block(10, GAP, y1, "Voice", "Voice")
        block(GAP, end, y1, "Silent", "Silent", after=True); block(end, end + 1, y1, "End", "End"); nothing(end + 1, y1)
        rows, bottom = (y1,), other(y1)
    elif plus:
        words(X0, y - 2, "Time Slot 1"); y1 = y + 6
        run(y1, [(1, "Call"), (1, "Key"), (3, "Location"), (1, "Key"), (1, "Call"), (1, "Key"), (1, "Call")])
        words(X0, y1 + 58, "Time Slot 2"); y2 = y1 + 66
        run(y2, [(1, "Call")] * 4 + [(1, "Key"), (1, "Call"), (1, "Key"), (1, "Call"), (1, "Key")])
        for yy, kind in ((y1, "Repair"), (y2, "Voice")):
            block(9, GAP, yy, kind, kind); block(GAP, end, yy, kind, kind, after=True)
        block(end, end + 1, y1, "End", "End"); block(end + 1, end + 4, y1, "Location", "Location")
        for k in range(4):
            block(end + k, end + k + 1, y2, "End", "End")
        rows, bottom = (y1, y2), y2 + 40
    else:
        words(X0, y - 2, "The time slot of the channel"); y1 = y + 6
        run(y1, [(1, "Call")] * 2 + [(3, "Location"), (1, "Call"), (1, "Key"), (1, "Call"), (1, "Key")])
        block(9, GAP, y1, "Voice", "Voice"); block(GAP, end, y1, "Voice", "Voice", after=True)
        block(end, end + 1, y1, "End", "End"); block(end + 1, end + 4, y1, "Location", "Location")
        rows, bottom = (y1,), other(y1)
    # the cut
    for yy in rows:
        words(x(GAP) + 7, yy + 25, "…", "DIM", 14, "middle")
    # what the user hears and does
    y = bottom + 24
    words(X0, y - 4, "Your radio")
    y += 4
    block(.394 / .06, 9, y, "Tone", "Talk permit tone", 26)
    y += 32
    block(0, 10, y, "Off", "Microphone off", 26)
    block(10, GAP, y, "Voice", "Mic. on", 26)
    block(GAP, end + 4, y, "Off", "Microphone off", 26, after=True)
    # time
    y += 42
    out.append('<line x1="%.1f" y1="%d" x2="%.1f" y2="%d" stroke="%s"/>' % (X0, y, x(GAP), y, c["MUTED"]))
    for k in range(GAP + 1):
        if k in (0, 5, 10):
            out.append('<line x1="%.1f" y1="%d" x2="%.1f" y2="%d" stroke="%s"/>' % (x(k), y - 5, x(k), y + 5, c["DIM"]))
            words(x(k), y + 20, ("0 s", "0.3 s", "0.6 s")[k // 5], "DIM", 12, "start" if k == 0 else "middle")
        else:
            out.append('<line x1="%.1f" y1="%d" x2="%.1f" y2="%d" stroke="%s"/>' % (x(k), y - 3, x(k), y + 3, c["MUTED"]))
    words(x(end + 1.7), y + 6, "After you release the PTT button", "DIM", 12, "middle")
    h = y + 28
    return ('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d">' % (W, h, W, h)
            + "".join(out) + "</svg>"), h


def main():
    app = QtGui.QGuiApplication([])                             # the fonts need it
    FOLDER.mkdir(exist_ok=True)
    for look, c in (("day", theme.DAY), ("night", theme.NIGHT)):
        for kind in ("fm", "dmr", "spdr", "spdrplus"):
            svg, h = picture(kind, c, c is theme.NIGHT)
            image = QtGui.QImage(W * 2, h * 2, QtGui.QImage.Format.Format_RGB32)
            image.fill(QtGui.QColor(c["BG"]))
            painter = QtGui.QPainter(image)
            QtSvg.QSvgRenderer(svg.encode()).render(painter)
            painter.end()
            if not image.save(str(FOLDER / ("%s-%s.png" % (kind, look)))):
                sys.exit("The picture was not saved.")
    del app


if __name__ == "__main__":
    main()
