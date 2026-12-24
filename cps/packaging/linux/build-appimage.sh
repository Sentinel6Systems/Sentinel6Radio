#!/bin/sh
# Builds Sentinel6-CPS-<version>-x86_64.AppImage.
# All work is done in $S6_BUILD (default ~/build-s6cps), not in the project folder: that folder is synced.
# Needs, in $S6_BUILD: venv/ (PyInstaller, PySide6, pyserial, pyusb) and appimagetool-x86_64.AppImage.
# See packaging/README.md. This script installs nothing. appimagetool gets the start part of the AppImage from
# the Internet, unless S6_RUNTIME names a copy of it.
set -eu

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
BUILD="${S6_BUILD:-$HOME/build-s6cps}"
PY="${S6_PYTHON:-$BUILD/venv/bin/python}"      # build-appimage-compat.sh names the one of its container
TOOL="$BUILD/appimagetool-x86_64.AppImage"
[ -x "$PY" ] || { echo "No Python environment at $BUILD/venv. See packaging/README.md."; exit 1; }
[ -f "$TOOL" ] || { echo "No appimagetool at $TOOL. See packaging/README.md."; exit 1; }

VERSION="$(cd "$ROOT" && "$PY" -c 'import s6cps; print(s6cps.__version__)')"
echo "Sentinel6 CPS $VERSION"

echo "1 of 3: the program folder (PyInstaller)"
"$PY" -m PyInstaller --noconfirm --clean --distpath "$BUILD/dist" --workpath "$BUILD/work" "$ROOT/packaging/s6cps.spec"

echo "2 of 3: the AppDir"
APPDIR="$BUILD/Sentinel6-CPS.AppDir"
rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/lib" "$APPDIR/usr/share/applications" "$APPDIR/usr/share/icons/hicolor/256x256/apps"
cp -a "$BUILD/dist/s6cps" "$APPDIR/usr/lib/s6cps"
cp "$HERE/AppRun" "$APPDIR/AppRun"
chmod +x "$APPDIR/AppRun"
cp "$HERE/s6cps.desktop" "$APPDIR/s6cps.desktop"
cp "$HERE/s6cps.desktop" "$APPDIR/usr/share/applications/s6cps.desktop"
"$PY" - "$ROOT/s6cps/data/brand/s6-app-icon.png" "$APPDIR/s6cps.png" <<'PYEOF'
import sys
from PySide6.QtCore import Qt
from PySide6.QtGui import QImage
image = QImage(sys.argv[1]).scaled(256, 256, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation)
sys.exit(0 if image.save(sys.argv[2]) else 1)
PYEOF
cp "$APPDIR/s6cps.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/s6cps.png"
ln -sf s6cps.png "$APPDIR/.DirIcon"

# The licence texts of the system libraries that PyInstaller put in the program (Ubuntu and Debian: dpkg knows them).
if command -v dpkg-query >/dev/null; then
    DOCS="$APPDIR/usr/share/doc"
    mkdir -p "$DOCS"
    find "$APPDIR/usr/lib/s6cps/_internal" -maxdepth 1 -name '*.so*' -printf '%f\n' | while read -r lib; do
        for pkg in $(dpkg-query -S "*/$lib" 2>/dev/null | cut -d: -f1 | sort -u); do
            [ -f "/usr/share/doc/$pkg/copyright" ] && cp -L "/usr/share/doc/$pkg/copyright" "$DOCS/$pkg.txt"
        done
    done
    echo "Licence texts of system packages: $(ls "$DOCS" | wc -l)"
fi

echo "3 of 3: the AppImage"
OUT="$BUILD/Sentinel6-CPS-$VERSION-x86_64.AppImage"
chmod +x "$TOOL"
ARCH=x86_64 "$TOOL" --appimage-extract-and-run --no-appstream ${S6_RUNTIME:+--runtime-file "$S6_RUNTIME"} "$APPDIR" "$OUT"
echo "Made: $OUT"
sha256sum "$OUT"
# The newest glibc that a file in the AppImage asks for: the oldest system that the AppImage runs on.
if command -v objdump >/dev/null; then
    NEEDS="$(find "$APPDIR" -type f \( -name '*.so*' -o -name s6cps \) -exec objdump -T {} + 2>/dev/null \
             | grep -o 'GLIBC_2\.[0-9]*' | sort -t. -k2 -n -u | tail -1 || true)"
    echo "Runs on systems with glibc ${NEEDS#GLIBC_} or newer."
fi
