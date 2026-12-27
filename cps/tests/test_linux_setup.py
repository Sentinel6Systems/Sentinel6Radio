# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for Set Up This Computer (Linux). Nothing is run as the administrator:
the command that would run is given to a stand-in."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from s6cps.core import linux_setup as setup, usbscan                       # noqa: E402

ROOT = Path(__file__).resolve().parent.parent


@unittest.skipUnless(setup.applies(), "Linux only")
class SetUpThisComputer(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.rules = Path(self.tmp.name) / "70-sentinel6.rules"
        self.calls = []

    def runner(self, code, write=True, stderr=""):
        def run(command, **options):
            self.calls.append((command, options))
            if write and code == 0:
                self.rules.write_text(setup.RULES)      # what the script does
            return SimpleNamespace(returncode=code, stderr=stderr, stdout="")
        return run

    def test_the_rules(self):
        self.assertEqual(setup.RULE_FILE.name, "70-sentinel6.rules")       # before 73-seat-late.rules
        self.assertEqual((ROOT / "packaging" / "linux" / "70-sentinel6.rules").read_text(), setup.RULES)
        for vid, pid in (usbscan.OUR_FIRMWARE_ID, usbscan.TYT_ID):          # both modes of the radio
            self.assertIn('"%04x"' % vid, setup.RULES)
            self.assertIn('"%04x"' % pid, setup.RULES)
        lines = [l for l in setup.RULES.splitlines() if l and not l.startswith("#")]
        self.assertEqual(len([l for l in lines if 'TAG+="uaccess"' in l]), 6)     # 2 for USB, 4 for programming cables
        self.assertNotIn("GROUP", setup.RULES)                              # no group that some distributions do not have

    def test_needed_until_the_rules_are_there(self):
        self.assertTrue(setup.needed(self.rules))
        self.rules.write_text("# the rules of an older version\n")
        self.assertTrue(setup.needed(self.rules))
        self.rules.write_text(setup.RULES)
        self.assertFalse(setup.needed(self.rules))

    def test_setup(self):
        which = lambda name: "/usr/bin/" + name
        self.assertEqual(setup.run(self.runner(0), which, self.rules), setup.DONE)
        command, options = self.calls[0]
        self.assertEqual(command[:3], ["/usr/bin/pkexec", "/bin/sh", "-c"])
        script = command[3]
        self.assertIn(setup.RULES, script)
        self.assertIn("cat > '%s'" % self.rules, script)
        self.assertIn("udevadm control --reload", script)
        self.assertNotIn("usermod", script)                                 # the user account is not changed
        self.assertNotIn("LD_LIBRARY_PATH_ORIG", options["env"])

    def test_setup_that_does_not_complete(self):
        which = lambda name: "/usr/bin/" + name
        self.assertEqual(setup.run(self.runner(126), which, self.rules), setup.CANCELED)
        for run, text in ((self.runner(127), "did not give the authorization"),
                          (self.runner(1, stderr="x\nudevadm: not found"), "The setup stopped (udevadm: not found)"),
                          (self.runner(0, write=False), "were not written")):
            with self.assertRaises(setup.SetupError) as e:
                setup.run(run, which, self.rules)
            self.assertIn(text, str(e.exception))
            self.assertIn("Enter the commands in a terminal.", str(e.exception))
        with self.assertRaises(setup.SetupError) as e:
            setup.run(self.runner(0), lambda name: None, self.rules)
        self.assertIn("no pkexec command", str(e.exception))
        self.assertEqual(len(self.calls), 4)                                # without pkexec, no command is started
        self.assertTrue(setup.commands().startswith("sudo sh -c"))
        self.assertIn(setup.RULES, setup.commands())


if __name__ == "__main__":
    unittest.main()
