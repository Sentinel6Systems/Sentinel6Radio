# Packaging Sentinel6 CPS

The result is one file that runs with no installation of Python or Qt:

- Linux: `Sentinel6-CPS-<version>-x86_64.AppImage`
- Windows: `Sentinel6-CPS-<version>.exe` (it must be built on Windows; 1.5.0 was built and started on Windows 10 (Tiny10 23H2))

The folders of the work are deleted when a build is good. After a fault they stay, so that you can look at them.

## The firmware in the program

A program for a release holds one signed update package for each Radio Type: the same files as on the Releases page.
Copy them to `s6cps/data/firmware` and give the folder with the files for the Releases page in `S6_RELEASE`.
`packaging/build-source.sh` makes such a source folder: `~/s6-build/cps/source`. Delete it after the build.
`release_firmware.py` compares them, and the build stops if one is missing, is there two times, or is a different file.
A build with no update packages needs no `S6_RELEASE`: that program has no firmware in its list.

## Linux AppImage

All work is done in `~/s6-build/cps`, not in the project folder (the project folder is synced). The tools are in
`~/s6-build/tools`. `S6_BUILD` and `S6_TOOLS` name other folders.
The build script installs nothing. The start part of the AppImage is the file `runtime-x86_64`
(from github.com/AppImage/type2-runtime) in the tools folder. If it is not there, appimagetool gets it from the
Internet at each build. Do the 4 preparations one time.

1. The system packages for a Python environment, and the display library that Qt 6.5 and newer
   needs (needs sudo). The build puts the library in the AppImage; without it on the build machine
   the AppImage does not start ("Could not load the Qt platform plugin xcb"):
   `sudo apt install python3-venv python3-pip libxcb-cursor0`
2. The Python environment:
   `python3 -m venv ~/s6-build/tools/cps-python`
3. The packages in it (from PyPI):
   `~/s6-build/tools/cps-python/bin/pip install pyinstaller "PySide6-Essentials>=6.6" pyserial pyusb`
4. appimagetool (from the AppImage project on GitHub), saved as
   `~/s6-build/tools/appimagetool-x86_64.AppImage`:
   https://github.com/AppImage/appimagetool/releases

Then, for each build:

    sh packaging/linux/build-appimage.sh

The last line of the build gives the oldest glibc that the AppImage runs on. A build on this
machine needs the glibc of this machine (2.39: Ubuntu 24.04, Linux Mint 22 and newer).

### The AppImage for a release: built on an older system

An AppImage that is built on an older system also runs on all newer ones. So the AppImage for a
release is built inside an Ubuntu 22.04 container (glibc 2.35), and that one file runs on
Ubuntu 22.04, Linux Mint 21, Debian 12, Fedora 36 and all newer systems:

    sh packaging/linux/build-appimage-compat.sh

It needs docker and the appimagetool of preparation 4; it does not use the Python environment of
preparations 1 to 3. The first run makes the build system: it gets the Ubuntu image and the packages from the Internet
(`packaging/linux/Dockerfile`). The next builds need no Internet.
The result has the same name and replaces a build of this machine.

### The file picker

`packaging/linux/AppRun` sets `QT_QPA_PLATFORMTHEME=xdgdesktopportal`: the desktop shows its own file
picker (package xdg-desktop-portal, standard on Linux Mint and Ubuntu). With no portal, Qt shows its
own picker. From the source, Qt uses its GTK plugin; Linux Mint and Ubuntu have it in the package
`qt6-gtk-platformtheme`.

### On the computer that runs the AppImage

- Make the file executable: `chmod +x Sentinel6-CPS-*.AppImage`
- The user must have access to the radio's serial port (USB ID 1fc9:0094) and to the radio in
  Firmware Update mode (USB ID 0483:df11). Help > Set Up This Computer writes the udev rules for both.

The file `packaging/linux/70-sentinel6.rules` is that rule. The User Guide has the commands
(topic "Setting Up a Linux Computer").

## Windows .exe

All work is done in `%USERPROFILE%\s6-build\cps`. Do the 3 preparations one time,
on the Windows computer.

1. Python 3.12 (64-bit) from python.org.
2. The Python environment:
   `py -m venv %USERPROFILE%\s6-build\tools\cps-python`
3. The packages in it (from PyPI). `libusb-package` contains libusb-1.0.dll; `pillow` makes the
   icon of the .exe from the PNG:
   `%USERPROFILE%\s6-build\tools\cps-python\Scripts\pip install pyinstaller "PySide6-Essentials>=6.6" pyserial pyusb libusb-package pillow`

Then, for each build, in the folder `s6cps` of the project:

    packaging\windows\build-exe.bat

For a Windows virtual machine, `packaging/windows/make-disk.sh` makes a disk with the source and `BUILD.bat`, and an
empty disk for the finished program. It makes both again for each build, and deletes them after it (`--get`).

### On the computer that runs the .exe

- Normal mode: the radio is a COM port. Windows 10 and 11 have the driver.
- Firmware Update mode (USB ID 0483:df11): Windows gives the radio no driver that libusb can use.
  Help > Set Up This Computer gives it the WinUSB driver of Windows (core/windows_setup.py). Tested on Windows 10 and 11:
  a UV390 5W was updated on Windows 11 with 1.3.74, with the setup from the update window.
- The .exe has no signature: Windows SmartScreen shows a warning at the first start.

## Update Sentinel6 CPS

A program from this folder can replace itself with a newer one (Help > Update Sentinel6 CPS, `s6cps/core/cps_update.py`).
It needs the signature file of the newer program beside it on the Releases page: `<name of the program>.sig`.

## Licenses of what is in the package

| Part | License |
|---|---|
| Python | PSF License |
| Qt, PySide6 | LGPL v3 |
| pyserial | BSD 3-Clause |
| pyusb | BSD 3-Clause |
| libusb | LGPL v2.1 |
| PyInstaller start code | GPL with an exception that permits any program |
| Sentinel6 Mono, made from Terminus Font (radio_fonts.py) | SIL Open Font License 1.1 |
