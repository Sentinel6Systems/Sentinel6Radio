#!/bin/sh
# Makes the 2 disks for a build on a Windows virtual machine, from $S6_BUILD/source (packaging/build-source.sh):
#   windows-in.iso   the source, the release folder and BUILD.bat. BUILD.bat builds the program and starts it.
#   windows-out.img  an empty USB disk (S6CPS.TAG). BUILD.bat copies the program to it.
#
#     sh packaging/windows/make-disk.sh RELEASE_FOLDER      makes both disks
#     sh packaging/windows/make-disk.sh --get FOLDER        copies the program from the disk to FOLDER, then deletes both
#
# Needs genisoimage, mtools and mkfs.vfat. It does not touch the virtual machine: connect and remove the disks there.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
BUILD="${S6_BUILD:-$HOME/s6-build/cps}"
IN="$BUILD/windows-in.iso"
OUT="$BUILD/windows-out.img"
if [ "${1:-}" = "--get" ]; then
    [ -d "${2:?Give the folder for the program}" ] || { echo "No folder $2"; exit 1; }
    MTOOLS_SKIP_CHECK=1 mcopy -n -i "$OUT@@1M" "::Sentinel6-CPS-*.exe" "$2/"
    rm -f "$IN" "$OUT"
    ls -l "$2"/Sentinel6-CPS-*.exe
    exit 0
fi
RELEASE="$(cd "${1:?Give the release folder}" && pwd)"
[ -d "$BUILD/source" ] || { echo "No $BUILD/source. Run packaging/build-source.sh first."; exit 1; }
WORK="$(mktemp -d "$BUILD/windows-in.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
cp -r "$BUILD/source" "$WORK/src"
mkdir "$WORK/release"
cp -p "$RELEASE"/*.s6fw "$WORK/release/"
cp "$HERE/BUILD.bat" "$WORK/"
genisoimage -quiet -R -J -V S6CPS -o "$IN" "$WORK"
rm -f "$OUT"
truncate -s 256M "$OUT"
printf 'label: dos\nstart=2048, type=c\n' | sfdisk -q "$OUT"
mkfs.vfat -F 32 -n S6CPS --offset 2048 "$OUT" $(( (268435456 - 1048576) / 1024 )) >/dev/null
echo "The place for the program" > "$WORK/S6CPS.TAG"
mcopy -i "$OUT@@1M" "$WORK/S6CPS.TAG" ::
echo "Made: $IN and $OUT"
