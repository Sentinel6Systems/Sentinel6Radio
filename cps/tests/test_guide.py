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


class GuideTest(unittest.TestCase):
    def setUp(self):
        self.source = guide.text()

    def test_topics(self):
        titles = [title for title, _ in guide.topics()]
        for title in ("Introduction", "The Window", "Connecting a Radio", "Reading a Radio", "Writing a Radio",
                      "Taking a Backup", "Restoring From an S6 Backup", "Updating the Firmware", "Recovering a Radio",
                      "Encryption Keys", "Fleet", "Troubleshooting", "Menus and Keys"):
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
        self.assertNotIn("!", self.source)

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
            for word in re.findall(r"[A-Za-z]{4,}", body.replace("**", "")):
                self.assertIn(word.lower(), plain, "%s: %s" % (title, word))

    def test_help_menu(self):
        window = (Path(guide.__file__).parent.parent / "ui" / "app.py").read_text(encoding="utf-8")
        self.assertIn('self.command("User Guide"', window)


if __name__ == "__main__":
    unittest.main()
