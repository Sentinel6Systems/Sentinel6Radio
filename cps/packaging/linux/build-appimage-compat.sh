#!/bin/sh
# Builds the AppImage inside an Ubuntu 22.04 container, so that the one AppImage
# runs on Ubuntu 22.04, Linux Mint 21, Debian 12 and all newer systems.
# Needs docker, and appimagetool in $S6_BUILD (see packaging/README.md).
# The first run gets the Ubuntu image and the packages from the Internet (about 1 GB).
set -eu

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
BUILD="${S6_BUILD:-$HOME/build-s6cps}"
IMAGE="s6cps-build:ubuntu22.04"
command -v docker >/dev/null || { echo "docker is not installed."; exit 1; }
[ -f "$BUILD/appimagetool-x86_64.AppImage" ] || { echo "No appimagetool in $BUILD. See packaging/README.md."; exit 1; }

echo "The build system ($IMAGE)"
docker build -t "$IMAGE" -f "$HERE/Dockerfile" "$HERE"

# The source is read only; all results go to $BUILD, as the files of this user.
docker run --rm --user "$(id -u):$(id -g)" \
    ${S6_RELEASE:+-v "$S6_RELEASE:/release:ro" -e S6_RELEASE=/release} \
    -v "$ROOT:/src:ro" -v "$BUILD:/build" \
    -e S6_BUILD=/build -e S6_PYTHON=/opt/venv/bin/python -e HOME=/tmp -e PYTHONDONTWRITEBYTECODE=1 \
    "$IMAGE" sh /src/packaging/linux/build-appimage.sh
