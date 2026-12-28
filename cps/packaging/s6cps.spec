# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
# PyInstaller: the program with Python, Qt (PySide6), pyserial and pyusb.
# Linux (packaging/linux/build-appimage.sh): one folder, which goes in the AppImage.
# Windows (packaging/windows/build-exe.bat): one file, Sentinel6-CPS-<version>.exe.
import os
import sys

ROOT = os.path.abspath(os.path.join(SPECPATH, ".."))
binaries = []
if sys.platform.startswith("linux"):                     # the USB library, for Firmware Update mode
    for place in ("/usr/lib/x86_64-linux-gnu/libusb-1.0.so.0", "/usr/lib64/libusb-1.0.so.0"):
        if os.path.exists(place):
            binaries.append((place, "."))
            break
WINDOWS = sys.platform == "win32"
if WINDOWS:                                              # libusb-1.0.dll from the package libusb-package
    import libusb_package
    binaries.append((str(libusb_package.get_library_path()), "."))
sys.path[:0] = [ROOT, SPECPATH]
from s6cps import __version__
import release_firmware
if os.environ.get("S6_RELEASE") and os.path.exists(os.path.join(ROOT, "s6cps", "data", "guide", "pictures", "PLACEHOLDERS")):
    sys.exit("The build stops. Pictures of the User Guide are missing (packaging/make-guide-screens.py).")
release_firmware.check(os.environ.get("S6_RELEASE"))       # one signed package for each Radio Type, or no build

a = Analysis(
    [os.path.join(SPECPATH, "s6cps_entry.py")],
    pathex=[ROOT],
    binaries=binaries,
    datas=[(os.path.join(ROOT, "s6cps", "data"), os.path.join("s6cps", "data")),
           (os.path.join(ROOT, "LICENSE"), "."),                     # the licences go with each build
           (os.path.join(ROOT, "THIRD-PARTY-NOTICES.md"), "."),
           (os.path.join(ROOT, "licenses"), "licenses")],
    hiddenimports=["serial", "serial.tools.list_ports", "usb", "usb.core", "usb.util", "usb.backend.libusb1"],
    excludes=["PyQt6", "PyQt5", "tkinter", "unittest", "pydoc"],
    noarchive=False,
)
pyz = PYZ(a.pure)
if WINDOWS:             # the icon is made from the PNG; that needs the package pillow
    exe = EXE(pyz, a.scripts, a.binaries, a.datas, [], name="Sentinel6-CPS-%s" % __version__, console=False,
              icon=os.path.join(ROOT, "s6cps", "data", "brand", "s6-app-icon.png"))
else:
    exe = EXE(pyz, a.scripts, [], exclude_binaries=True, name="s6cps", console=False)
    coll = COLLECT(exe, a.binaries, a.datas, name="s6cps")
