# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Importing this module keeps the tests away from the radios of this computer: a search finds
nothing, and a serial port or a USB device cannot be opened. Each test file imports it first.
It also gives the tests a data folder of their own: no test writes in the Sentinel6CPS folder of the user."""

import atexit
import os
import shutil
import tempfile

if "S6CPS_HOME" not in os.environ:
    os.environ["S6CPS_HOME"] = tempfile.mkdtemp(prefix="s6cps-test-")
    atexit.register(shutil.rmtree, os.environ["S6CPS_HOME"], ignore_errors=True)


def _refused(*args, **kwargs):
    raise AssertionError("A test tried to open a real radio.")


try:
    import serial
    from serial.tools import list_ports
    serial.Serial.open = _refused
    list_ports.comports = lambda *args, **kwargs: []
except ImportError:
    pass
try:
    import usb.core
    usb.core.find = lambda *args, **kwargs: iter(()) if kwargs.get("find_all") else None
except ImportError:
    pass
