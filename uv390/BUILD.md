# Building the firmware

You need Linux, `make`, Python 3 and the Arm compiler (Ubuntu package
`gcc-arm-none-eabi`; the releases are built with 13.2.rel1).

In the folder `MDUV380_firmware`:

    make -f Makefile     -j4 all       # 5 W:  build/phantom-uv380-5w.bin
    make -f Makefile     clean
    make -f Makefile.10w -j4 all       # 10 W: build/phantom-uv390-10w.bin

Name `all` each time: without it, make builds the 5 W firmware.

The image has no voice codec for DMR: that area is filled with FF. An image
from this build is not an update package, and Sentinel6 CPS cannot install it.

To get the same bytes as a release, set `SOURCE_DATE_EPOCH` and `GITVERSION` to
the values of that release.
