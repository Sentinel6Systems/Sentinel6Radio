# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Set Up This Computer (Linux): give the user at the computer access to the
radio, in normal mode and in Firmware Update mode.

The access is one file of udev rules. `TAG+="uaccess"` gives the device to the
user who is signed in at the screen, on each distribution that uses systemd
(Ubuntu, Linux Mint, Debian, Fedora, openSUSE, Arch and those made from them).
No group is changed, so it is not necessary to sign out.

The file is written by a short script that `pkexec` runs as the administrator:
the desktop shows its own window for the password, and this software does not
get the password. This is the one place where another program is started, and
only when the operator clicks the command. Without pkexec, the operator gets
the commands to enter in a terminal.
"""

import os
import shutil
import subprocess
import sys
from pathlib import Path

RULE_FILE = Path("/etc/udev/rules.d/70-sentinel6.rules")

# The number 70 matters: TAG+="uaccess" has an effect only in a file that sorts
# before 73-seat-late.rules. The same text is in packaging/linux/70-sentinel6.rules.
RULES = '''# Sentinel6 CPS: gives the user at the computer access to a radio with
# Sentinel6 firmware. Written by Help > Set Up This Computer.
# Normal mode: the USB serial port of the radio (USB ID 1fc9:0094).
SUBSYSTEM=="tty", ATTRS{idVendor}=="1fc9", ATTRS{idProduct}=="0094", TAG+="uaccess", ENV{ID_MM_DEVICE_IGNORE}="1"
SUBSYSTEM=="usb", ATTR{idVendor}=="1fc9", ATTR{idProduct}=="0094", ENV{ID_MM_DEVICE_IGNORE}="1"
# Firmware Update mode (USB ID 0483:df11).
SUBSYSTEM=="usb", ATTR{idVendor}=="0483", ATTR{idProduct}=="df11", MODE="0660", TAG+="uaccess"
# A radio with a programming cable (DM32): the adapters that these cables have
# (FTDI, CH340, CP210x, PL2303).
SUBSYSTEM=="tty", ATTRS{idVendor}=="0403", ATTRS{idProduct}=="6001|6015", TAG+="uaccess", ENV{ID_MM_DEVICE_IGNORE}="1"
SUBSYSTEM=="tty", ATTRS{idVendor}=="1a86", ATTRS{idProduct}=="7523|5523", TAG+="uaccess", ENV{ID_MM_DEVICE_IGNORE}="1"
SUBSYSTEM=="tty", ATTRS{idVendor}=="10c4", ATTRS{idProduct}=="ea60", TAG+="uaccess", ENV{ID_MM_DEVICE_IGNORE}="1"
SUBSYSTEM=="tty", ATTRS{idVendor}=="067b", ATTRS{idProduct}=="2303|23a3", TAG+="uaccess", ENV{ID_MM_DEVICE_IGNORE}="1"
'''

CANCELED = "The setup was canceled. The computer was not changed."
DONE = ("The computer is set up for the radio. If a radio is connected, disconnect the programming cable "
        "and connect it again.")


class SetupError(Exception):
    pass


def applies():
    return sys.platform.startswith("linux")


def done(rule_file=RULE_FILE):
    """The access rules of this version are on the computer."""
    try:
        return Path(rule_file).read_text(encoding="utf-8") == RULES
    except (OSError, UnicodeDecodeError):
        return False


def needed(rule_file=RULE_FILE):
    return applies() and not done(rule_file)


def script(rule_file=RULE_FILE):
    """What the administrator runs: write the file, then make the rules active
    for the radios that connect later and for one that is connected now."""
    return ("set -e\n"
            "cat > '%s' <<'S6RULES'\n%sS6RULES\n"
            "chmod 644 '%s'\n"
            "udevadm control --reload\n"
            "udevadm trigger --subsystem-match=usb --subsystem-match=tty\n" % (rule_file, RULES, rule_file))


def commands():
    """The same, as text for a terminal: for a computer that has no pkexec."""
    return "sudo sh -c \"$(cat <<'S6SETUP'\n%sS6SETUP\n)\"" % script()


def _plain_environment():
    """The environment of the computer, without the library paths of a packaged build."""
    env = dict(os.environ)
    for name in ("LD_LIBRARY_PATH", "QT_PLUGIN_PATH", "QML2_IMPORT_PATH"):
        original = env.pop(name + "_ORIG", None)
        if original is not None:
            env[name] = original
        else:
            env.pop(name, None)
    return env


def run(runner=subprocess.run, which=shutil.which, rule_file=RULE_FILE):
    """Set up the computer. Returns DONE or CANCELED. Raises SetupError; its
    text says what to do."""
    if not applies():
        raise SetupError("This setup is for a Linux computer only.")
    tool = which("pkexec")
    if not tool:
        raise SetupError("This computer has no pkexec command, so the password window cannot be shown. "
                         "Enter the commands in a terminal.")
    try:
        result = runner([tool, "/bin/sh", "-c", script(rule_file)], capture_output=True, text=True,
                        timeout=600, env=_plain_environment())
    except (OSError, subprocess.SubprocessError) as e:
        raise SetupError("The setup did not start: %s. Enter the commands in a terminal." % e)
    if result.returncode == 126:                    # the operator closed the password window
        return CANCELED
    if result.returncode == 127:                    # no authorization: no password agent, or a wrong password
        raise SetupError("The computer did not give the authorization. Enter the commands in a terminal.")
    if result.returncode != 0:
        last = (result.stderr or "").strip().splitlines()[-1:] or ["no reason given"]
        raise SetupError("The setup stopped (%s). Enter the commands in a terminal." % last[0])
    if not done(rule_file):
        raise SetupError("The access rules were not written to %s. Enter the commands in a terminal." % rule_file)
    return DONE
