# The build system for the Sentinel6 CPS AppImage: Ubuntu 22.04 (glibc 2.35).
# An AppImage that is built on an older system also runs on the newer ones, so
# one AppImage is sufficient. Used by packaging/linux/build-appimage-compat.sh.
FROM ubuntu:22.04
ENV DEBIAN_FRONTEND=noninteractive
# Python, the tools that PyInstaller and appimagetool use, and the libraries
# that go into the AppImage with Qt (the display libraries, the USB library).
RUN apt-get update && apt-get install -y --no-install-recommends \
        python3 python3-venv python3-pip libpython3.10 binutils file ca-certificates \
        libusb-1.0-0 libxcb-cursor0 libgl1 libegl1 libglib2.0-0 libdbus-1-3 libfontconfig1 \
        libxkbcommon0 libxkbcommon-x11-0 libx11-xcb1 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 \
        libxcb-randr0 libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libxcb-xfixes0 \
    && rm -rf /var/lib/apt/lists/*
RUN python3 -m venv /opt/venv \
    && /opt/venv/bin/pip install --no-cache-dir pyinstaller "PySide6-Essentials>=6.6" pyserial pyusb
