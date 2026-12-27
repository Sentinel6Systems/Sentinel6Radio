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
WORD_SECONDS = 2.0          # the maker's firmware waits this long for the rest of a 7-letter word (fits the measurement)
STRAY = bytes.fromhex("90fe98fe")            # false bytes that came after its answer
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
        self.programming = self.written = self.loader_used = False
        self.pending = None                 # (block number, bytearray) between X 1 and X 3
        self.out = bytearray()
        self.word, self.word_at, self.lost = b"", 0.0, 0     # (maker's firmware) see maker_task()
        self.requests = []                  # all that was sent to the radio
        self.sent = 0                       # bytes that the radio sent
        self.timeout = 1.0
        self.pulled = self.closed = False
        self.restarts = 0
        self.does_restart = True
        self.fail_at = None                 # (request number, "pull" or "power")
        self.clock = 0
        self.store_seconds = 2.5            # the longest time to store a key
        self.refuse_keys = ()               # keys that the radio does not store: it answers 0
        self.says_empty = True              # it knows C C3; a function changes the answer (a damaged one)
        self.drop_piece = None              # an address: the radio loses the byte there one time
        self.takes_models = True            # False: a write of a magnetic model block is refused (early DM32 builds)
        # (DM32) a read that touches one of these is refused as a whole: the Wipe mark, Last Heard, the SPDR call counter
        self.no_read = ((0xF02000, 0xF03000), (0xF10000, 0xF20000), (0xF20000, 0xF22000)) if key == "dm32" else ()

    # -- the memory, with the addresses of the codeplug -----------------------

    def put(self, address, data):
        for i, byte in enumerate(data):
            at = address + self.type.offset + i
            self.memory.setdefault(at // BLOCK, bytearray(b"\xff" * BLOCK))[at % BLOCK] = byte

    def get(self, address, length, offset=None):
        base = address + (self.type.offset if offset is None else offset)
        first = base // BLOCK
        blocks = b"".join(self.memory.get(n, b"\xff" * BLOCK) for n in range(first, (base + length - 1) // BLOCK + 1))
        return bytes(blocks[base - first * BLOCK:][:length])

    def set_key(self, n, key):
        """Key n in the key table: (type, 32-byte value), or None."""
        raw = cable_keys.entry(*key) if key else b"\xff" * cable_keys.ENTRY
        self.put(self.type.keys + (n - 1) * cable_keys.ENTRY - self.type.offset, raw)

    # -- the serial port ------------------------------------------------------

    def reset_input_buffer(self):
        self.out.clear()

    @property
    def in_waiting(self):
        if self.pulled:
            raise OSError("device disconnected")
        return len(self.out)

    def flush(self):
        pass

    def close(self):
        self.closed = True

    def sleep(self, seconds):
        self.now += seconds
        if self.now - self.last > QUIET_SECONDS:
            self.pending = None             # a block that was loaded and not written is dropped; the session stays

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
            got = self.answer(data)
            self.sent += len(got)
            self.out += got
        return len(data)

    # -- the radio ------------------------------------------------------------

    def power_cycle(self):
        if self.written and self.mode == "locked":
            self.mode = "normal"            # it has a codeplug now
        self.pending, self.programming, self.written, self.loader_used = None, False, False, False
        self.restarts += 1
        self.up_at = self.now + START_SECONDS
        self.out += START_BYTES

    def maker_task(self, req):
        """It takes 7 bytes at a time. What is left of a longer request goes in front of the next one, until
        nothing came for WORD_SECONDS. So a word that comes too soon after our 8-byte question is lost."""
        if self.now - self.word_at > WORD_SECONDS:
            self.word = b""
        self.word_at, out = self.now, b""
        if self.lost:                       # the first request after the port opened: lost
            self.lost -= 1
            return b""
        self.word += req
        while len(self.word) >= 7:
            word, self.word = self.word[:7], self.word[7:]
            out += b"\x06DP570UV" + STRAY if word == b"PSEARCH" else b""
        return out

    def info(self):
        features = (0x20 if self.written else 0) | (0x10 if self.mode == "locked" else getattr(self, "gps_bits", 0))
        return struct.pack("<LL16s16sLHL16s", self.info_version, self.number, self.revision, self.built, 0x4018,
                           features, self.clock, self.hardware_id)

    def answer(self, req):
        if self.mode == "update":           # the maker's loader: 0x52 is its own first step
            used, self.loader_used = self.loader_used, self.loader_used or b"\x52" in req
            return b"\x06" if b"\x52" in req and not used else b""      # one time for each power-on
        if self.mode == "maker":            # the maker's firmware: only its own 7-letter words
            return self.maker_task(req)
        if self.mode == "other":            # a different device on the port
            return b"$GPRMC,120000,V*00\r\n"
        if req[:1] == b"R":
            area, address, length = struct.unpack(">BLH", req[1:8])
            if area == 9:
                data = self.info()
            elif area == 1:
                if length > 32768 or any(address < b and address + length > a for a, b in self.no_read):
                    return b"-"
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
        if req == b"C\xc3" and self.says_empty and self.programming:
            places = [a for s, e in ((0, 0x10000), (0x20000, 0x30000), (0x9B000, 0xAF000)) for a in range(s, e, BLOCK)]
            bits = sum(1 << n for n, a in enumerate(places) if self.get(a, BLOCK) == b"\xff" * BLOCK).to_bytes(7, "little")
            full = b"C\xc3\x01\x34" + bits + bytes(b ^ 0xFF for b in bits)
            return self.says_empty(full) if callable(self.says_empty) else full
        if req == b"C\x00":
            self.programming = True         # the session: the radio is out of service until C 05 or a restart
            return b"-"
        if req == b"C\x05":
            self.programming = False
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
            if self.pending or not (codeplug or (self.takes_models and number * BLOCK in self.type.models)):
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
            self.programming = True         # a block written with no C 00 before it opens the session too
            self.written = self.written or self.pending[0] * BLOCK not in self.type.models
            self.pending = None
        return req[:2]
