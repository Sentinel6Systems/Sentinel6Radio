# Third-party software

Sentinel6 CPS has the BSD 3-clause licence with a fourth clause that forbids
commercial use (see `LICENSE`), the same licence as the Sentinel6 firmware for the UV390.
The source needs the packages below. The packaged
builds (the Linux AppImage and the Windows .exe) contain copies of them. Each
package keeps its own licence.

| Package | Use | Licence | Source |
|---|---|---|---|
| Python | The language runtime | PSF License Agreement | https://www.python.org |
| PySide6 (Qt for Python) and Qt 6 | The window | LGPL-3.0-only | https://code.qt.io/cgit/pyside/pyside-setup.git and https://code.qt.io |
| pyserial | The serial link to the radio | BSD-3-Clause | https://github.com/pyserial/pyserial |
| pyusb | The USB link in Firmware Update mode | BSD-3-Clause | https://github.com/pyusb/pyusb |
| libusb | The USB library that pyusb uses | LGPL-2.1-or-later | https://github.com/libusb/libusb |
| PyInstaller bootloader | Starts the packaged build | GPL-2.0-or-later with the bootloader exception | https://github.com/pyinstaller/pyinstaller |
| AppImage type 2 runtime (AppImage only) | Starts the AppImage | MIT | https://github.com/AppImage/type2-runtime |
| RadioFoundry universal stub for the HR_C7000 (the RadioFoundry Authors), in `s6cps/data/helper`, not changed | The read program that the DM32 runs for the backup before an install | MIT, text in `licenses/program/RadioFoundry-MIT.txt` | - |
| RadioFoundry `serial_loader.py` (the RadioFoundry Authors) | `s6cps/core/loaderlink.py` is written after it: the steps that send firmware to a DM32 | MIT, the same text | - |

Qt and PySide6 are used as separate libraries and are not changed. The LGPL
permits you to replace them: the source runs with the Qt for Python of your
computer, and `packaging/` has the scripts that make the packaged builds, so you
can build the program again with your own copy of these libraries.

The source also runs with PyQt6 (s6cps/ui/qt.py uses it when PySide6 is not
installed). PyQt6 is not part of Sentinel6 CPS and is not in the packaged
builds: if you install it, it is your own separate library, under its own
licence.

The folder `licenses` has the full texts of the LGPL and the GPL, and
`licenses/program` has the texts of Python, pyserial, pyusb, libusb and
PyInstaller. The other texts are in the sources at the addresses in the table.

The AppImage also contains system libraries of Ubuntu 22.04, for example the
display libraries (X11, xcb, xkbcommon), GLib, fontconfig, FreeType and OpenSSL.
They are not changed. Their licence texts are in the AppImage, in the folder
`usr/share/doc`. To see them, start the AppImage with `--appimage-extract`.

## The letters of the radio

The Radio Screen Preview draws with Sentinel6 Mono, the letters of the radio
(s6cps/devices/radio_fonts.py), Copyright (C) 2026 Sentinel6 Systems. It is made
from Terminus Font 4.49.1, Copyright (C) 2020 Dimitar Toshkov Zhekov, with
Reserved Font Name "Terminus Font". The font has the SIL Open Font License 1.1.
The full text is in `licenses/firmware/Sentinel6-Mono-OFL.txt`.

## The World Magnetic Model

The magnetic model for the radio's Magnetic bearing (s6cps/data/wmm/) is the
World Magnetic Model WMM2025 of NOAA's National Centers for Environmental
Information and the British Geological Survey: the coefficient file WMM.COF and
its test values, unchanged, from https://www.ncei.noaa.gov/products/world-magnetic-model.
It is a work of the United States Government and is in the public domain.

## The logo

The letters of the Sentinel6 Systems logo (s6cps/data/brand/) are outlines of
Noto Sans, Copyright The Noto Project Authors, under the SIL Open Font
License 1.1, which permits their use in a logo. No font file is included.

## The Sentinel6 firmware for the DM32

This firmware is a separate work. It is made from RadioFoundry (the RadioFoundry
Authors), which has the MIT licence. The parts that Sentinel6 Systems wrote or
changed have the licence GPL-3.0-or-later. Its source, the list of its parts and
their licence texts are in the folder `dm32` of the repository.

## The Sentinel6 firmware for the UV390

The Sentinel6 firmware for the UV390 is a separate work. It is not under the licence of
Sentinel6 CPS. It is made from these projects (Help > About gives the same
list):

| Project | Use | Licence |
|---|---|---|
| Phantom-OpenGD77 (x3n01d and checkra1n), with the screens by TA2TWC | The source that the firmware is made from | OpenGD77 licence |
| OpenGD77-AES256 (dondch) | AES-256 voice encryption | OpenGD77 licence |
| OpenGD77 (Roger Clark VK3KYY, Kai Ludwig DG4KLU, Daniel Caujolle-Bert F1RMB, Alex DL4LEX, Colin Durbridge G4EML and the OpenGD77 firmware developers) | The firmware that these come from | OpenGD77 licence |
| Codec 2 1.2.0 (David Rowe and others; its FFT is kiss_fft by Mark Borgerding) | The voice codec of SPDR | LGPL-2.1 |
| RadioFoundry ambeFec (the RadioFoundry Authors) | The error protection of SPDR | MIT |
| FreeRTOS Kernel | The real-time operating system | MIT |
| STM32F4xx HAL Driver (STMicroelectronics) | The processor and its devices | BSD-3-Clause |
| STM32 USB Device Library (STMicroelectronics) | The USB connection | ST SLA0044: only for use on processors made by or for STMicroelectronics |
| CMSIS and CMSIS-DSP 1.18.0 (Arm) | The definitions of the processor core, and signal processing for SPDR | Apache-2.0 |
| tiny-AES-c (kokke) | The AES-256 core | The Unlicense (public domain) |
| DSD-FME Basic Privacy table (Copyright (C) 2010 DSD Author) | A table for two older encryption types; in the firmware, not used now | ISC |
| Tables and steps for encrypted DMR voice, after DSD-FME (Copyright (C) 2010 DSD Author) | Error correction and frames of encrypted voice | ISC |
| Terminus Font 4.49.1 (Copyright (C) 2020 Dimitar Toshkov Zhekov) | The letters of the screen: Sentinel6 Mono is made from it | SIL OFL 1.1 |
| newlib, with the math library | The C library | BSD-style licences of its authors |
| libgcc (GCC) | Support routines of the compiler | GPL-3.0 with the GCC Runtime Library Exception |

The full licence texts are in the folder `licenses/firmware`. Small parts are
from the comments of the source: the arc drawing by Jnmattern, the distance
and course calculation by Maarten Lamers, and the date calculation from tzcode (Arthur David
Olson), musl and Howard Hinnant.

The firmware package (.s6fw) has no voice codec for DMR: it comes from a file of
the radio manufacturer when the firmware is written to a radio.

The OpenGD77 licence is the BSD 3-clause licence with a fourth clause: use of
the source code or of binary releases for commercial purposes is forbidden.
The Sentinel6 firmware for the UV390 is a derived work of the OpenGD77 family and has the
same licence, with that clause.
