# Sentinel6 CPS

Sentinel6 CPS (short form: S6 CPS) is codeplug programming software for radios
that run the Sentinel6 firmware. It reads and writes the codeplug, keeps
saved codeplugs for a fleet of radios, manages the encryption keys, and updates the
firmware.

Supported radios: TYT MD-UV390 Plus (5 W and 10 W) and Baofeng DM-32UV, with
Sentinel6 firmware.

The Sentinel6 firmware is a separate work with its own licence. Its source is in
the folders `uv390` and `dm32` of this repository.

## What it does

- **Read and Write** the codeplug: Channels (with SPDR channels), Zones,
  Contacts, RX Group Lists, and the settings.
- **Saved codeplugs**: one for each fleet, with revisions. The Fleet view
  shows which saved codeplug and which firmware each radio has.
- **Backup** and **Restore From S6 Backup** of one radio.
- **Install Sentinel6 Firmware** on a radio with the firmware of its
  manufacturer, and **Restore to OEM Firmware**.
- **Radio Screen Preview**: the selected channel as the radio shows it.
- **Encryption Keys**: Read Keys, Write Keys, and a file of keys that is
  encrypted with a passphrase.
- **Import Channels** from a RepeaterBook or CHIRP CSV file.
- **Import TYT Codeplug** from a file of the TYT CPS (`.rdt`), without its
  encryption keys.
- **Update Firmware** from an update package (`.s6fw`), with a guided
  procedure, and **Recover** for a radio that does not start.

Every change to a radio goes through one write gate: one radio, the
identity and the Radio Type checked, only the blocks that differ written, each
block read back, and the radio examined again afterwards. The calibration data
of the radio is never written.

## Pictures

The data in these pictures is an example.

**The channel list**, with a preview of the radio's screen:

![The channel list](pictures/channels.png)

**Updating the firmware.** The firmware comes with Sentinel6 CPS. Select it in the list:

![The firmware list](pictures/update-1-firmware.png)

Sentinel6 CPS takes a backup, then tells you what to do on the radio:

![The step that puts the radio in Firmware Update mode](pictures/update-2-mode.png)

At the end, the radio and the codeplug are verified:

![The update is successful and verified](pictures/update-3-done.png)

## Install (Linux)

1. Get `Sentinel6-CPS-<version>-x86_64.AppImage` from the Releases page.
2. Permit the file to run: in the file manager, Properties > Permissions,
   or `chmod +x Sentinel6-CPS-*.AppImage`
3. Start the file.
4. Select Help > Set Up This Computer. It gives your user account access to
   the radio; the computer asks for your password. Perform the setup one time on
   each computer.

## Compatible operating systems

Sentinel6 CPS is one AppImage for 64-bit (x86_64) Linux. It needs glibc 2.35
or newer and a desktop.

**Tested.** The AppImage was started on these systems:

| Operating system | Desktop | Version | What was done |
|---|---|---|---|
| Linux Mint 22.3 | Cinnamon | 1.3.65 (the AppImage, on a new installation) | Started, set up with Set Up This Computer, and a UV390 5W was read. |
| Linux Mint 22.3 | Cinnamon | 1.3.76 | Started, and a UV390 5W was updated. |
| Linux Mint 22.3 | Cinnamon | 1.5.0 | Started, and a UV390 10W was updated. |

**Expected to run, not tested yet.** These systems have glibc 2.35 or newer:

| Operating system | Versions |
|---|---|
| Ubuntu and its flavors | 22.04 and newer |
| Linux Mint | 21 and newer |
| Debian | 12 and newer |
| Fedora | 36 and newer |
| openSUSE | Tumbleweed, Leap 15.6 and newer |
| Arch Linux, Manjaro, EndeavourOS | current |

**Does not run:** systems with a glibc older than 2.35, for example
Ubuntu 20.04, Debian 11, and RHEL 9 and the systems made from it.

**Windows:** Sentinel6 CPS is one .exe for 64-bit Windows. It was tested on
these systems:

| System | Version | Result |
| --- | --- | --- |
| Windows 10 | 1.5.0 | Started. A UV390 5W was read with version 1.3.65. |
| Windows 11 | 1.3.74 | Started, set up with Set Up This Computer, and a UV390 5W was read, written and updated. |

A system moves to the tested list when the AppImage was started on it.
Reports are welcome.

## Run from the source

Python 3.10 or newer, with `pyserial` and `pyusb`. The window also needs
PySide6 or PyQt6.

    python3 -m s6cps              open the window
    python3 -m s6cps help         the commands of the command line
    python3 -m unittest discover -s tests     offline tests, no radio

The data (backups, Radio Profiles, saved codeplugs) is kept in `~/Sentinel6CPS`, or
in the folder that `S6CPS_HOME` names. A backup holds the keys of the radio:
keep backups private.

## Layout

    s6cps/core/      USB scan, the serial link, backups, the write gate,
                     update packages and the firmware update
    s6cps/devices/   one module for each radio family
    s6cps/data/      the known firmware builds, the User Guide, the pictures
    s6cps/ui/        the window; no radio logic in here
    tests/           offline tests against recorded replies
    packaging/       the AppImage and Windows builds

The code is Python, with one small helper program for the DM32 by RadioFoundry. USB goes only through pyserial and pyusb, files go
through `pathlib`, and the window imports Qt only through `s6cps/ui/qt.py`.

## Caution

This software writes to the memory of a radio and can load firmware. Use it at
your own risk. Obey the radio regulations and the encryption rules of your
country and of your licence.

Sentinel6 CPS is not a product of TYT or of any radio manufacturer, and it is
not approved by them. The names of products are the trademarks of their
owners.

## License

Copyright (C) 2026 Sentinel6 Systems

Sentinel6 CPS has the same licence as the Sentinel6 firmware for the UV390: the BSD
3-clause licence with a fourth clause that forbids commercial use. You can use,
copy and change the software, and give it to others, if you keep the copyright
notice and the licence, and do not use it for commercial purposes. The full
text is in `LICENSE`.

The software is given "as is", with no warranty.

The packages that the software uses, and their licences, are in
`THIRD-PARTY-NOTICES.md`.
