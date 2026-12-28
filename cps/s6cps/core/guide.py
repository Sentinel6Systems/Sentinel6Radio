# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The User Guide: one Markdown file, data/guide/USER-GUIDE.md. The Help window
shows one topic at a time; a topic is a part that starts with a "## " heading."""

import html as _html
import re as _re
from pathlib import Path

PATH = Path(__file__).resolve().parent.parent / "data" / "guide" / "USER-GUIDE.md"
PICTURE = _re.compile(r"!\[([^\]]*)\]\(pictures/(\w+)-day\.png\)")          # a line with only a picture; its night one is beside it


def text(path=None):
    return Path(path or PATH).read_text(encoding="utf-8")


def pictures(markdown):
    """The names of the pictures in a topic."""
    return [m.group(2) for m in map(PICTURE.fullmatch, markdown.splitlines()) if m]


def picture_file(name, night):
    return PATH.parent / "pictures" / ("%s-%s.png" % (name, "night" if night else "day"))


def topics(source=None):
    """[(title, markdown)] in the order of the file. The markdown of a topic
    starts with its title as the top heading."""
    out, title, lines = [], None, []
    for line in (text() if source is None else source).splitlines():
        if line.startswith("## "):
            if title:
                out.append((title, "\n".join(lines)))
            title, lines = line[3:].strip(), ["# " + line[3:].strip()]
        elif title:
            lines.append(line[1:] if line.startswith("###") else line)      # one level up: ### becomes ##
    if title:
        out.append((title, "\n".join(lines)))
    return out


# -- a topic as a page in the look of the window ---------------------------------

NOTICES = {"WARNING:": "RED", "CAUTION:": "AMBER", "NOTE:": "BLUE"}


def _inline(text, c):
    """Bold, and the three notice labels in their colors."""
    out = _html.escape(text, quote=False)

    def bold(match):
        word = match.group(1)
        if word in NOTICES:
            return '<span style="color:%s; font-weight:600;">%s</span>' % (c[NOTICES[word]], word)
        return '<span style="color:%s; font-weight:600;">%s</span>' % (c["TEXT"], word)
    return _re.sub(r"\*\*(.+?)\*\*", bold, out)


def _table(rows, c):
    cells = [[cell.strip() for cell in row.strip().strip("|").split("|")] for row in rows]
    head, body = cells[0], cells[2:]
    out = ['<table cellspacing="0" cellpadding="7" width="100%" style="margin-top:6px; margin-bottom:14px;">', "<tr>"]
    for cell in head:
        out.append('<td bgcolor="%s" style="color:%s; font-size:8pt; font-weight:600;">%s</td>'
                   % (c["RAISED"], c["MUTED"], _html.escape(cell.upper(), quote=False)))
    out.append("</tr>")
    for n, row in enumerate(body):
        out.append('<tr bgcolor="%s">' % (c["ALT"] if n % 2 else c["CARD"]))
        for i, cell in enumerate(row):
            out.append('<td style="color:%s;">%s</td>' % (c["TEXT"] if i == 0 else c["DIM"], _inline(cell, c)))
        out.append("</tr>")
    out.append("</table>")
    return "".join(out)


def html(markdown, c):
    """One topic as HTML for a QTextBrowser. `c`: the colors of the window (ui/theme.py).
    Knows only what the guide uses: headings, paragraphs, bold, tables, lists with one inner level, and
    pictures: the window gives the picture for the name in `src`."""
    lines, out, i = markdown.splitlines(), [], 0
    para = 'style="margin-top:0; margin-bottom:9px; color:%s;"' % c["DIM"]
    item = 'style="margin-bottom:5px; color:%s;"' % c["DIM"]
    while i < len(lines):
        line = lines[i]
        if not line.strip():
            i += 1
        elif line.startswith("# "):
            out.append('<p style="font-size:17pt; font-weight:500; color:%s; margin-top:0; margin-bottom:14px;">%s</p>'
                       % (c["TEXT"], _html.escape(line[2:], quote=False)))
            i += 1
        elif line.startswith("## "):
            out.append('<p style="font-size:8pt; font-weight:600; color:%s; margin-top:18px; margin-bottom:8px;">%s</p>'
                       % (c["MUTED"], _html.escape(line[3:].upper(), quote=False)))
            i += 1
        elif PICTURE.fullmatch(line):
            alt, name = PICTURE.fullmatch(line).groups()
            out.append('<p style="margin-top:4px; margin-bottom:14px;"><img src="%s" alt="%s"></p>' % (name, alt))
            i += 1
        elif line.startswith("|"):
            rows = []
            while i < len(lines) and lines[i].startswith("|"):
                rows.append(lines[i])
                i += 1
            out.append(_table(rows, c))
        elif _re.match(r"(\d+\.|-) ", line):
            kind = "ul" if line.startswith("- ") else "ol"
            out.append('<%s style="margin-top:2px; margin-bottom:10px;">' % kind)
            while i < len(lines) and (_re.match(r"(\d+\.|-) ", lines[i]) or lines[i].startswith("   ")):
                text = _re.sub(r"^(\d+\.|-) ", "", lines[i])
                i += 1
                inner, notes = [], []
                while i < len(lines) and lines[i].startswith("   "):
                    sub = lines[i].strip()
                    if _re.match(r"\d+\. ", sub):
                        inner.append(_re.sub(r"^\d+\. ", "", sub))
                    else:
                        notes.append(sub)
                    i += 1
                extra = "".join('<br><span style="color:%s;">%s</span>' % (c["MUTED"], _inline(n, c)) for n in notes)
                if inner:
                    extra += '<ol type="a" style="margin-top:4px;">%s</ol>' % "".join(
                        "<li %s>%s</li>" % (item, _inline(t, c)) for t in inner)
                out.append("<li %s>%s%s</li>" % (item, _inline(text, c), extra))
            out.append("</%s>" % kind)
        else:
            part = []
            while i < len(lines) and lines[i].strip() and not _re.match(r"(#|\||\d+\. |- )", lines[i]):
                part.append(_inline(lines[i].strip(), c))
                i += 1
            out.append("<p %s>%s</p>" % (para, "<br>".join(part)))
    return "".join(out)
