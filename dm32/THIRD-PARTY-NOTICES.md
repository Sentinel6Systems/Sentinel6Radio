# Third-party software

The Sentinel6 firmware for the DM32 is made from these projects. Each part keeps its
own licence.

| Project | Use | Licence | Text in `LICENSES` |
|---|---|---|---|
| RadioFoundry (the RadioFoundry Authors: see `AUTHORS` and `CONTRIBUTORS`) | The source that the firmware is made from | MIT | `MIT.txt` |
| Codec 2 1.2.0 (David Rowe and others) | The voice codec of SPDR. `core/spdr/spdr_c2fix.c`, its header and its tables are derived from it | LGPL-2.1 | `LGPL-2.1-only.txt` |
| FreeRTOS Kernel (Amazon.com, Inc. or its affiliates) | The real-time operating system | MIT | `MIT.txt`, and the first lines of each file |
| DSD-FME Basic Privacy table (Copyright (C) 2010 DSD Author) | A table for an older encryption type; not used by Sentinel6 | ISC | `ISC.txt` |
| Sentinel6 Mono, made from Terminus Font (Dimitar Toshkov Zhekov) | The letters on the screen | OFL-1.1 | `OFL-1.1-Sentinel6-Mono.txt` |
| Noto Sans CJK SC (Adobe) | Letters for one language of RadioFoundry; not in the release | OFL-1.1 | `OFL-1.1.txt` |
| Spleen 2.1.0 (Frederic Cambus) | Small letters on the screen | BSD-2-Clause | `BSD-2-Clause.txt` |
| newlib, with the math library | The C library | BSD-style licences of its authors | `newlib.txt` |
| libgcc (GCC) | Support routines of the compiler | GPL-3.0 with the GCC Runtime Library Exception | `GPL-3.0-or-later.txt`, `GCC-exception-3.1.txt` |

## The licence of the firmware

RadioFoundry's files have the MIT licence (`LICENSE`). The files that Sentinel6 Systems
wrote have the licence GPL-3.0-or-later, and so have the changes in RadioFoundry's files.
The firmware as a whole can be used under GPL-3.0-or-later.
