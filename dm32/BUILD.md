# Building the firmware

You need Linux, `make`, Python 3, and GCC for C-SKY (`csky-elf-gcc`) with newlib for the
processor `ck803s`. The releases are built with GCC 14.2.0, binutils 2.43.1 and
newlib 4.5.0. RadioFoundry has a script that makes this compiler:
`tools/build-csky-toolchain.sh` in its repository.

In this folder:

    make -j4        # build/dm32/rfoundry_dm32.bin

The image has no voice codec for DMR. An image from this build is not an update
package, and Sentinel6 CPS cannot install it.

To get the same bytes as release 1.5.2, give the values of that release:

    make -j4 GITVERSION=3eb9d553 GITDIRTY= RFOUNDRY_GIT_TIME=1798643873 BUILD_SOURCE=unknown

The SHA-256 of that file is
`1bb6e67230e24ea3e5b83ee2b04225c466acacdeacd8ed0e5cf7ded5c69c88fd`.

Only the files that are in the DM32 firmware are here. The comments name some files
and documents that belong to RadioFoundry, such as `docs/spec/...`. You find those in
its repository.
