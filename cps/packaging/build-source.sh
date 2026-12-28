#!/bin/sh
# Makes the source folder for a build: $S6_BUILD/source, from the last commit of this folder, and the firmware packages
# of the release folder in it. For a release, run it in the folder that is published.
#
#     sh packaging/build-source.sh RELEASE_FOLDER
#
# It stops if the folder is there already: another build uses it, or the last one did not complete.
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
RELEASE="$(cd "${1:?Give the release folder}" && pwd)"
SOURCE="${S6_BUILD:-$HOME/s6-build/cps}/source"
[ ! -e "$SOURCE" ] || { echo "$SOURCE is there already. Delete it if no build uses it."; exit 1; }
mkdir -p "$SOURCE"
(cd "$ROOT" && git archive HEAD .) | tar x -C "$SOURCE"
mkdir -p "$SOURCE/s6cps/data/firmware"
cp -p "$RELEASE"/*.s6fw "$SOURCE/s6cps/data/firmware/"
echo "Made: $SOURCE"
