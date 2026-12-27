# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The AppImage uses the file picker of the desktop, and no page of the program turns that off."""
import no_radio        # noqa: F401  first: no test reaches a real radio
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


class FilePicker(unittest.TestCase):
    def test_the_appimage_asks_the_desktop(self):
        lines = (ROOT / "packaging" / "linux" / "AppRun").read_text().splitlines()
        self.assertIn("export QT_QPA_PLATFORMTHEME=xdgdesktopportal", lines)

    def test_no_page_turns_the_system_picker_off(self):
        for file in (ROOT / "s6cps").rglob("*.py"):
            self.assertNotIn("DontUseNativeDialog", file.read_text(encoding="utf-8"), file.name)


if __name__ == "__main__":
    unittest.main()
