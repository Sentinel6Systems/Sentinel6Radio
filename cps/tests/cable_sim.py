# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""A simulated DM32 or DB25 on a programming cable. It
stands in for the serial port: no port is opened. Its clock is its own, so no test waits."""

import struct

from s6cps.core import radio_types
from s6cps.devices import cable_keys

BLOCK = 4096
START_SECONDS = 3.0         # from the restart to the first answer
QUIET_SECONDS = 10.0        # a session ends after this time with no byte
START_BYTES = bytes.fromhex("02240003")     # what the chip can send at its start


class CableRadio:
    def __init__(self, key="dm32", hardware_id=bytes(range(16)), mode="normal", number=None, info_version=5,
                 revision=b"S6-1.3.70", built=b"20270110120000"):
        self.type = radio_types.TYPES[key]
        self.number = self.type.number if number is None else number
        self.hardware_id, self.mode, self.info_version = hardware_id, mode, info_version
        self.revision, self.built = revision, built
        self.memory = {}                    # block number: its 4 KB; a block that is not here is empty
        self.now, self.last, self.up_at = 0.0, 0.0, 0.0
        self.programming = self.written = False
        self.pending = None                 # (block number, bytearray) between X 1 and X 3
        self.out = bytearray()
        self.requests = []                  # all that was sent to the radio
        self.timeout = 1.0
        self.pulled = self.closed = False
        self.restarts = 0
        self.does_restart = True
        self.fail_at = None                 # (request number, "pull" or "power")
        self.clock = 0
        self.store_seconds = 2.5            # the longest time to store a key
        self.refuse_keys = ()               # keys that the radio does not store: it answers 0
        self.drop_piece = None              # an address: the radio loses the byte there one time

    # -- the memory, with the addresses of the codeplug -----------------------

    def put(self, address, data):
        for i, byte in enumerate(data):
            at = address + self.type.offset + i
            self.memory.setdefault(at // BLOCK, bytearray(b"\xff" * BLOCK))[at % BLOCK] = byte

    def get(self, address, length, offset=None):
        base = address + (self.type.offset if offset is None else offset)
        return bytes(self.memory.get((base + i) // BLOCK, b"\xff" * BLOCK)[(base + i) % BLOCK] for i in range(length))

    def set_key(self, n, key):
        """Key n in the key table: (type, 32-byte value), or None."""
        raw = cable_keys.entry(*key) if key else b"\xff" * cable_keys.ENTRY
        self.put(self.type.keys + (n - 1) * cable_keys.ENTRY - self.type.offset, raw)

    # -- the serial port ------------------------------------------------------

    def reset_input_buffer(self):
        self.out.clear()

    def flush(self):
        pass

    def close(self):
        self.closed = True

    def sleep(self, seconds):
        self.now += seconds
        if not self.pulled and self.now - self.last > QUIET_SECONDS:
            self.pending, self.programming = None, False

    def read(self, n):
        if self.pulled:
            raise OSError("device reports readiness to read but returned no data")
        if len(self.out) < n:
            self.sleep(self.timeout)
        got = bytes(self.out[:n])
        del self.out[:n]
        return got

    def write(self, data):
        if self.pulled:
            raise OSError("write failed: device disconnected")
        data = bytes(data)
        self.requests.append(data)
        self.sleep(0)
        self.last = self.now
        if self.fail_at and len(self.requests) == self.fail_at[0]:
            if self.fail_at[1] == "pull":
                self.pulled = True          # the request does not arrive
            else:
                self.power_cycle()
            return len(data)
        if self.now >= self.up_at and self.mode != "off":
            self.out += self.answer(data)
        return len(data)

    # -- the radio ------------------------------------------------------------

    def power_cycle(self):
        self.pending, self.programming, self.written = None, False, False
        self.restarts += 1
        self.up_at = self.now + START_SECONDS
        self.out += START_BYTES

    def info(self):
        features = (0x20 if self.written else 0) | (0x10 if self.mode == "locked" else 0)
        return struct.pack("<LL16s16sLHL16s", self.info_version, self.number, self.revision, self.built, 0x4018,
                           features, self.clock, self.hardware_id)

    def answer(self, req):
        if self.mode == "update":           # the maker's loader: 0x52 is its own first step
            return b"\x06" if req[:1] == b"\x52" else b""
        if self.mode == "other":            # a different device on the port
            return b"$GPRMC,120000,V*00\r\n"
        if req[:1] == b"R":
            area, address, length = struct.unpack(">BLH", req[1:8])
            if area == 9:
                data = self.info()
            elif area == 1:
                data = self.get(address, length, 0)
            else:
                return b"-"
            return b"R" + struct.pack(">H", len(data)) + data
        if req[:1] == b"X":
            return self.write_step(req)
        if req[:2] == b"C\x87":
            n, code, value = req[2], req[3], req[4:]
            stored = (1 <= n <= 12 and len(value) == 32 and n not in self.refuse_keys
                      and (code in cable_keys.TYPES or (code == cable_keys.REMOVE and not any(value))))
            if stored:
                self.set_key(n, None if code == cable_keys.REMOVE else (code, value))
            if self.timeout < self.store_seconds:
                return b""                  # the program did not wait for the answer
            return b"C\x87" + bytes([stored, n, code])
        if req == b"C\xc0" and self.type.battery and self.mode != "locked":
            return b"C\xc0" + struct.pack("<BHHHBBBBLH", 1, 672, 8080, 8100, 94, 5, 0, 0, 65000, 81)
        if req[:3] == b"C\x06\x07":
            self.clock = struct.unpack("<L", req[3:7])[0]
            return b"-"
        if req == b"C\x00":
            self.programming = True
            return b"-"
        if req == b"C\x06\x01":
            if self.programming and self.does_restart:
                self.power_cycle()
                self.out.clear()
                return b"-" + START_BYTES
            return b"-"
        return b"-"

    def write_step(self, req):
        if req[1] == 1:
            number = int.from_bytes(req[2:5], "big")
            place = number * BLOCK - self.type.offset
            codeplug = any(a <= place < b for a, b in ((0, 0x10000), (0x20000, 0x30000), (0x9B000, 0xAF000)))
            if self.pending or not (codeplug or number * BLOCK in self.type.models):
                self.pending = None
                return b"-"
            self.pending = (number, bytearray(self.memory.get(number, b"\xff" * BLOCK)))
        elif self.pending is None:
            return b"-"
        elif req[1] == 2:
            address, length = struct.unpack(">LH", req[2:8])
            if len(req) != 8 + length or len(req) > 2048:
                return b"-"
            for i, byte in enumerate(req[8:]):
                if address + i == self.drop_piece:
                    self.drop_piece = None
                elif (address + i) // BLOCK == self.pending[0]:
                    self.pending[1][(address + i) % BLOCK] = byte
        else:
            self.memory[self.pending[0]] = self.pending[1]
            self.written = self.written or self.pending[0] * BLOCK not in self.type.models
            self.pending = None
        return req[:2]
