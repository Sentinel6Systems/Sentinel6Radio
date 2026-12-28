# Building the firmware

You need Linux, `make`, Python 3, and GCC for C-SKY (`csky-elf-gcc`) with newlib for the
processor `ck803s`. The releases are built with GCC 14.2.0, binutils 2.43.1 and
newlib 4.5.0. RadioFoundry has a script that makes this compiler:
`tools/build-csky-toolchain.sh` in its repository.

In this folder:

    make -j4        # build/dm32/rfoundry_dm32.bin

The image has no voice codec for DMR. An image from this build is not an update
package, and Sentinel6 CPS cannot install it.

To get the same bytes as release 1.5.1, give the values of that release:

    make -j4 GITVERSION=73101334 GITDIRTY= RFOUNDRY_GIT_TIME=1798428241 BUILD_SOURCE=unknown

The SHA-256 of that file is
`722723f47d3c2c21339466ec321356ce75be0e6d2f622f66e4e3443458da5c52`.

Only the files that are in the DM32 firmware are here. The comments name some files
and documents that belong to RadioFoundry, such as `docs/spec/...`. You find those in
its repository.
