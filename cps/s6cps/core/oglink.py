# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Read-only serial link to a radio on our firmware (OpenGD77-family protocol).

Phase 1 on purpose: this class can only ask the radio to READ. It has no
write, erase, store-key or restart method, so nothing built on it can change
a radio. The writing link comes in Phase 3, behind the write gate.

Request:  'R' <area> <address, 4 bytes, big end first> <length, 2 bytes>
Reply:    'R' <length, 2 bytes> <data>      or a single '-' when refused
"""

import struct

AREA_FLASH = 1            # the external flash chip (codeplug, settings, keys)
AREA_RADIO_INFO = 9       # the firmware's description of itself
AREA_SECURITY = 10        # the flash chip's security registers (factory calibration)

CHUNK = 1024


class LinkError(Exception):
    pass


class OgLink:
    def __init__(self, port, timeout=1.5, connection=None):
        """`connection` stands in for the serial port in the offline tests."""
        self.port = port
        if connection is not None:
            self.s = connection
            return
        try:
            import serial
        except ImportError:
            raise LinkError("The serial library (pyserial) is not installed.")
        try:
            # write_timeout: never hang on a radio that has stopped answering
            self.s = serial.Serial(port, 115200, timeout=timeout, write_timeout=3)
        except Exception as e:
            raise LinkError("Unable to open %s: %s" % (port, e))
        self.port = port

    def close(self):
        try:
            self.s.close()
        except Exception:
            pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def _need(self, n, what):
        try:
            data = self.s.read(n)
        except Exception as e:      # unplugged in the middle of a read, for example
            raise LinkError("The connection to the radio stopped: %s" % e)
        if len(data) < n:
            raise LinkError("The radio does not answer (%s: %d of %d bytes)." % (what, len(data), n))
        return data

    def read_once(self, area, address, length):
        """One request. Returns the bytes the radio sent, which for some areas
        is not the length asked for (the radio decides)."""
        if not 0 < length <= CHUNK:
            raise ValueError("1 to %d bytes per request" % CHUNK)
        try:
            self.s.reset_input_buffer()
            self.s.write(b"R" + bytes([area]) + struct.pack(">LH", address, length))
            self.s.flush()
        except Exception as e:
            raise LinkError("Unable to send the request to the radio: %s" % e)
        head = self._need(1, "reply")
        if head == b"-":
            raise LinkError("The radio rejected the read request (area %d, address 0x%06x)." % (area, address))
        if head != b"R":
            raise LinkError("The radio sent an incorrect reply (%r) to a read request." % head)
        n = struct.unpack(">H", self._need(2, "reply length"))[0]
        return self._need(n, "data") if n else b""

    def read(self, area, address, length):
        """Exactly `length` bytes from `address`, in requests of at most 1 KB."""
        out = b""
        while len(out) < length:
            n = min(CHUNK, length - len(out))
            part = self.read_once(area, address + len(out), n)
            if len(part) != n:
                raise LinkError("Asked for %d bytes at 0x%06x, got %d."
                                % (n, address + len(out), len(part)))
            out += part
        return out
