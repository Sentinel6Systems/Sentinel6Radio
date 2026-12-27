# Building the firmware

You need Linux, `make`, Python 3, and GCC for C-SKY (`csky-elf-gcc`) with newlib for the
processor `ck803s`. The releases are built with GCC 14.2.0, binutils 2.43.1 and
newlib 4.5.0. RadioFoundry has a script that makes this compiler:
`tools/build-csky-toolchain.sh` in its repository.

In this folder:

    make -j4        # build/dm32/rfoundry_dm32.bin

The image has no voice codec for DMR. An image from this build is not an update
package, and Sentinel6 CPS cannot install it.

To get the same bytes as release 1.5.0, give the values of that release:

    make -j4 GITVERSION=03b69ae6 GITDIRTY= RFOUNDRY_GIT_TIME=1798360029 BUILD_SOURCE=unknown

The SHA-256 of that file is
`043095fc5e04892d3ec7dc6a9e65bb8acd1449ae99f6d7ffc6e0db7ecc3b7c03`.

Only the files that are in the DM32 firmware are here. The comments name some files
and documents that belong to RadioFoundry, such as `docs/spec/...`. You find those in
its repository.
