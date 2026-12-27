# Third-party software

The Sentinel6 firmware is made from these projects. Each part keeps its own licence.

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

The full licence texts are in the folder `licenses`. Small parts are
from the comments of the source: the arc drawing by Jnmattern, the distance
and course calculation by Maarten Lamers, and the date calculation from tzcode (Arthur David
Olson), musl and Howard Hinnant.

## The licence of the firmware

The OpenGD77 licence is the BSD 3-clause licence with a fourth clause: use of
the source code or of binary releases for commercial purposes is forbidden.
The Sentinel6 firmware is a derived work of the OpenGD77 family and has the
same licence, with that clause.
