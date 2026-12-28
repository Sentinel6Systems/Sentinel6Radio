# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The User Guide (Help > User Guide) follows the wording rules and names the commands as the window does."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import re
import unittest
from pathlib import Path

from s6cps.core import guide

BANNED = ("roster", "mismatch", "fingerprint", "leftover", "put back", "download", "upload", "restart", "reboot",
          "colour", "recognised", "don't", "can't", "won't", "please", "could not", "usb cable", "check again",
          "saved as", "timeslot", "repeater slot", "receive group", "transmit key", "will be", "has been", "twice",
          "should", "need to", "ensure", " plug in", "unplug", " tap ", "power up", "tpl", "dpl", "privacy", "key id")


def sentences(source):
    """The sentences of the running text: no tables, no headings."""
    out = []
    for line in source.splitlines():
        line = line.strip()
        if not line or line.startswith(("#", "|")):
            continue
        line = re.sub(r"^(\d+\.|-)\s+", "", line).replace("**", "")
        line = re.sub(r"\b(\d+)\.(\d)", r"\1,\2", line)                  # 88.5 is not the end of a sentence
        out.extend(s.strip() for s in re.split(r"(?<=[.?:])\s+", line) if s.strip())
    return out


SCREENS = ["home", "vfo", "callposition", "location1", "location2"]


class GuideTest(unittest.TestCase):
    def setUp(self):
        self.source = guide.text()

    def test_topics(self):
        titles = [title for title, _ in guide.topics()]
        for title in ("Introduction", "The Window", "Connecting a Radio", "Reading a Radio", "Writing a Radio",
                      "Taking a Backup", "Restoring From an S6 Backup", "Updating the Firmware", "Recovering a Radio",
                      "Encryption Keys", "Radio Protocols", "Fleet", "Troubleshooting", "Menus and Keys"):
            self.assertIn(title, titles)
        self.assertEqual(len(titles), len(set(titles)))
        for title, body in guide.topics():
            self.assertTrue(body.startswith("# " + title))

    def test_wording(self):
        # "Privacy" only in the name of an Encryption Type.
        # The Encryption Types table also names the makers' features.
        low = self.source.lower().replace("vertex enhanced privacy", "")
        low = low.replace("with basic privacy", "").replace("with enhanced privacy", "")
        self.assertEqual([w for w in BANNED if w in low], [])
        self.assertIsNone(re.search(r"\b(the|this) program\b", low))
        self.assertNotIn("!", self.source.replace("![", "["))                 # "![" starts a picture

    def test_sentences_are_short(self):
        long = [s for s in sentences(self.source) if len(s.split()) > 25]
        self.assertEqual(long, [])

    def test_commands_are_named_as_in_the_window(self):
        window = (Path(guide.__file__).parent.parent / "ui" / "app.py").read_text(encoding="utf-8")
        for name in re.findall(r'self\.command\("([^"%]+)"', window):
            self.assertIn("**%s**" % name, self.source, name)
        from s6cps.ui import words
        for column in words.FLEET_COLUMNS:
            self.assertIn("**%s**" % column, self.source, column)

    def test_pages(self):
        """Each topic becomes a page: all its words are there, and no Markdown sign is left."""
        from s6cps.ui import theme
        for title, body in guide.topics():
            page = guide.html(body, theme.DAY)
            self.assertNotIn("**", page, title)
            self.assertNotIn("|---", page, title)
            self.assertEqual(page.count("<table"), page.count("</table>"), title)
            self.assertEqual(page.count("<ol"), page.count("</ol>"), title)
            plain = re.sub(r"\s+", " ", re.sub(r"<[^>]+>", " ", page)).lower()
            words = "\n".join(line for line in body.splitlines() if not guide.PICTURE.fullmatch(line))
            for word in re.findall(r"[A-Za-z]{4,}", words.replace("**", "")):
                self.assertIn(word.lower(), plain, "%s: %s" % (title, word))

    def test_pictures(self):
        """The four calls, each for the day and the night colors. A link to a part of the guide has its target."""
        from s6cps.ui import theme
        body = dict(guide.topics())["Radio Protocols"]
        self.assertEqual(guide.pictures(body), ["fm", "dmr", "spdr", "spdrplus"])
        self.assertEqual(guide.pictures(dict(guide.topics())["The Screens of the Radio"]), SCREENS)
        self.assertEqual(self.source.count("!["), 9)
        self.assertNotIn("![", guide.html(body, theme.DAY))
        for name in guide.pictures(body):
            for night in (False, True):
                data = guide.picture_file(name, night).read_bytes()
                self.assertEqual(data[:8], b"\x89PNG\r\n\x1a\n")
                self.assertEqual(int.from_bytes(data[16:20], "big"), 1536)
        for name in SCREENS:
            for night in (False, True):
                self.assertEqual(guide.picture_file(name, night).read_bytes()[:8], b"\x89PNG\r\n\x1a\n")
        for gone in ("SPDR Channels", "Your Position and Encryption", '"SPDR Rate" below'):
            self.assertNotIn(gone, self.source)

    def test_pictures_in_the_window(self):
        """Each picture is on the page, in the colors of the window, and never wider than the page."""
        import os
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        from s6cps.ui import guide_window, theme
        from s6cps.ui.qt import QtCore, QtGui, QtWidgets
        app = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        window = guide_window.GuideWindow(None, "Sentinel6 CPS", theme.DAY)
        window.show()
        titles = [title for title, _ in window.topics]
        for look, title, names in ((look, title, names) for look in (theme.DAY, theme.NIGHT) for title, names in (
                ("Radio Protocols", ["fm", "dmr", "spdr", "spdrplus"]), ("The Screens of the Radio", SCREENS))):
            window.set_colours(look)
            window.tree.setCurrentItem(window.tree.topLevelItem(titles.index(title)))
            for size in ((1040, 700), (700, 500), (1500, 900)):
                window.resize(*size)
                app.processEvents()
                for name in names:
                    image = QtGui.QImage(window.page.document().resource(
                        QtGui.QTextDocument.ResourceType.ImageResource.value, QtCore.QUrl(name)))
                    self.assertFalse(image.isNull(), name)
                    self.assertEqual(QtGui.QColor(image.pixel(1, 1)).name(), look["BG"].lower())
                    full = QtGui.QImage(str(guide.picture_file(name, look is theme.NIGHT))).width() // 2
                    self.assertEqual(image.deviceIndependentSize().width(), min(full, window.picture_width()))
                self.assertEqual(window.page.horizontalScrollBar().maximum(), 0, size)
        window.close()

    def test_help_menu(self):
        window = (Path(guide.__file__).parent.parent / "ui" / "app.py").read_text(encoding="utf-8")
        self.assertIn('self.command("User Guide"', window)


if __name__ == "__main__":
    unittest.main()
