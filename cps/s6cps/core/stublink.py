# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Read both memory chips of a DM32 through the start program of its processor (the boot ROM),
for the backup of a radio that still has the firmware of its maker (core.stockbackup).

How it goes. The radio is off, the cable is in. The operator turns the radio on. The processor's
start program greets one time and waits about 50 ms for the answer; then it takes a small helper
program into the radio's memory (RAM) and starts it. The helper reads the chips: each 4 KB sector
comes with a check value that the radio worked out, and at the end each sector is compared again
with the radio's own check values. The maker's firmware does not run, so nothing changes between
2 reads. NOTHING IS WRITTEN: this file has no request that writes or erases a chip, and the helper
refuses a write as long as no radio type is named to it, which this file never does.

The helper program is data/helper/hrc7000-helper.bin: RadioFoundry's "universal stub" for the
HR_C7000 (MIT, Copyright (c) 2026 The RadioFoundry Authors), unchanged
(STUB_UNIV in its tools, sha256 in HELPER_SHA256). The steps are those of that tool, written again
for this program: only the read of a radio at power-on, at 115200 baud.
"""

import hashlib
import sys
import time
import zlib
from pathlib import Path

from . import cablelink, oglink

HELPER = Path(__file__).resolve().parent.parent / "data" / "helper" / "hrc7000-helper.bin"
HELPER_SHA256 = "0dcc4615cccb3703891fa799cad053ab580bfebbecfe981b9458074d9e07a806"
LOAD_AT = 0x10000
RAM = (0x10000, 0x58000)
NO_PIN = 255                        # no pin of the radio is driven as a light: the radio type is not named
BLOCK, SECTOR, PACK, WINDOW = 256, 4096, 16, 16
GREETING, ANSWER = cablelink.GREETING, bytes.fromhex("02140003")
ROM_OK, ROM_NO = bytes.fromhex("02050003"), bytes.fromhex("020a0003")
OK, BAD_SUM = 0x05, 0x0A
TIMER = 0x14000018                  # a counter of the processor, to measure its clock
# chip: (the processor's unit for it, its select pin or None, size)
CHIPS = {"program": (0x04000000, None, 0x100000), "data": (0x140A0000, 18, 0x1000000)}
WAIT_SECONDS = 120
# How long another thread of this program can keep the processor while this one waits for the greeting. With the 5 ms
# of Python, a busy window made the answer 30 to 800 ms late (measured 2026-12-27); the radio takes it for 48 ms.
TURNS = 0.0001
TRIES = 6

# Shown texts.
NOT_STARTED = ("The radio did not start within %d seconds. Make sure that the radio is off and the programming "
               "cable is fully connected. Then start again." % WAIT_SECONDS)
NO_HELPER = "The radio did not accept the read program. Turn the radio off. Then start again."
NO_CHIP = "The memory of the radio does not answer."
READ_FAILED = "The data from the radio is not correct (address 0x%06X)."
CANCELED = "Canceled. No data was written to the radio."


class StubError(Exception):
    pass


def helper():
    """The helper program, checked, with no light pins set."""
    try:
        image = HELPER.read_bytes()
    except OSError as e:
        raise StubError("The read program is not in this installation: %s" % e)
    if hashlib.sha256(image).hexdigest() != HELPER_SHA256 or image[0x80:0x84] != b"UCFG":
        raise StubError("The read program in this installation is damaged.")
    run, end = (int.from_bytes(image[at:at + 4], "little") for at in (0xB8, 0xBC))
    if not (RAM[0] <= run and run + len(image) <= end <= RAM[1]) or (LOAD_AT < run + len(image) and run < LOAD_AT + len(image)):
        raise StubError("The read program in this installation is damaged.")
    image = bytearray(image)
    image[0xA8:0xB0] = NO_PIN.to_bytes(4, "little") * 2
    return bytes(image) + b"\xff" * (-len(image) % BLOCK)


def sum8(data):
    return sum(data) & 0xFF


def rom_request(op, payload):
    return bytes([0x02, op, sum8(payload), 0x03]) + payload


def gave_up(four):
    """The start program says that it stopped waiting: the address that it starts, in the program chip."""
    return len(four) == 4 and four[0] == 0 and four[3] == 0x03 and (four[1] or four[2]) != 0


def unpack_lz4(src, size):
    """One LZ4 block (the open block format) to exactly `size` bytes."""
    out, i = bytearray(), 0

    def more(n):
        nonlocal i
        while n >= 15:
            byte = src[i]
            i += 1
            n += byte
            if byte != 255:
                break
        return n

    while i < len(src):
        token = src[i]
        i += 1
        n = more(token >> 4) if token >> 4 == 15 else token >> 4
        out += src[i:i + n]
        i += n
        if i >= len(src):
            break
        back = src[i] | src[i + 1] << 8
        i += 2
        n = (more(15) if token & 15 == 15 else token & 15) + 4
        if back == 0 or back > len(out):
            raise ValueError("not correct")
        for _ in range(n):
            out.append(out[-back])
    if len(out) != size:
        raise ValueError("not correct")
    return bytes(out)


class StubLink:
    """`reader.read(chip, report)` for core.stockbackup. One power-on serves all reads."""

    def __init__(self, port, connection=None, clock=time.monotonic, pause=time.sleep, canceled=None, found=None,
                 wait=WAIT_SECONDS):
        """`connection` stands in for the serial port in the offline tests. `found()`: the start program
        took the answer, the operator has nothing more to do. `wait`: seconds, or None: until `canceled`."""
        try:
            self.s = cablelink.open_port(port) if connection is None else connection
        except Exception as e:
            raise StubError(str(e))
        self.clock, self.pause = clock, pause
        self.canceled = canceled or (lambda: False)
        self.found = found or (lambda: None)
        self.wait = wait
        self.running = False
        self.echo = False               # the cable sends our own bytes back to us (seen with some cables)

    def close(self):
        try:
            self.s.close()
        except Exception:
            pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    # -- bytes ---------------------------------------------------------------

    def _read(self, n, seconds):
        out, end = b"", self.clock() + seconds
        if self.s.timeout != 0.02:
            self.s.timeout = 0.02
        while len(out) < n:
            got = self.s.read(n - len(out))
            if got:
                out += got
            elif self.clock() >= end:
                break
        return out

    def _write(self, data):
        self.s.write(data)
        self.s.flush()

    def _quiet(self, seconds=0.4, most=8.0):
        """Read until the radio sends nothing more: the rest of a stream that stopped in the middle."""
        end = self.clock() + most
        while self.clock() < end and self._read(256, seconds):
            pass

    # -- the start program -----------------------------------------------------

    def _catch(self, end):
        """Wait for one greeting of the start program and answer it. The radio sends it one time at each
        power-on and takes the answer for 48 ms only. False: it came too late, and the radio starts its firmware."""
        last = b""
        self.s.timeout = 0.1
        while last != GREETING:             # bytes before it do not matter: false ones, or the end of a missed start
            if self.canceled():
                raise oglink.Canceled(CANCELED)
            if end is not None and self.clock() >= end:
                raise StubError(NOT_STARTED)
            last = (last + self.s.read(1))[-4:]
        self._write(ANSWER)
        self.pause(0.1)                     # the start program has no time limit after the answer
        late = self._read(256, 0.02)
        return not any(gave_up(late[i:i + 4]) for i in range(len(late) - 3))

    def start(self):
        """Wait for the radio to be turned on, answer its start program, load the helper and start it.
        After a missed start the wait goes on: the operator turns the radio off and on again."""
        image = helper()
        end = None if self.wait is None else self.clock() + self.wait
        turns = sys.getswitchinterval()
        sys.setswitchinterval(TURNS)
        try:
            while not self._catch(end):
                pass
        finally:
            sys.setswitchinterval(turns)
        self.found()
        for i in range(0, len(image), BLOCK):
            payload = (LOAD_AT + i).to_bytes(4, "big") + b"\x00\x00\x00\x40" + image[i:i + BLOCK]
            if not self._rom(rom_request(0x18, payload)):
                raise StubError(NO_HELPER)
        if not self._rom(rom_request(0x1B, LOAD_AT.to_bytes(4, "big")), tries=1):
            raise StubError(NO_HELPER)
        end = self.clock() + 3
        while True:
            try:
                self._hello()
                break
            except StubError:
                if self.clock() > end:
                    raise StubError(NO_HELPER)
                self.pause(0.05)
        self._name_no_radio()
        self.running = True

    def _rom(self, frame, tries=3):
        """One request to the start program. A cable that sends our own bytes back is allowed for."""
        for _ in range(tries):
            self.s.reset_input_buffer()
            self._write(frame)
            got, end = b"", self.clock() + 1.0
            while self.clock() < end:
                if got.startswith(frame):
                    got, self.echo = got[len(frame):], True
                if len(got) >= 4 and not frame.startswith(got[:4]):
                    break
                got += self._read(1, 0.05)
            if len(got) >= 4 and all(a & 0x7F == b for a, b in zip(got[-4:], ROM_OK)):
                return True
        return False

    # -- the helper program ----------------------------------------------------

    def _exchange(self, op, payload=b"", seconds=1.0):
        frame = bytes([0x02, op, len(payload) >> 8, len(payload) & 0xFF, sum8(payload), 0x03]) + payload
        self._send(frame)
        return self._frame(seconds)

    def _send(self, frame):
        """One request to the helper. The copy that an echoing cable sends back is read and dropped."""
        self.s.reset_input_buffer()
        self._write(frame)
        if self.echo and self._read(len(frame), 0.5) != frame:
            self._quiet(0.1, 1.0)

    def _frame(self, seconds):
        """(status, body) of one frame from the helper, or (None, None) if it is damaged or missing."""
        head = self._read(6, seconds)
        if len(head) != 6 or head[0] != 0x02 or head[5] != 0x03:
            return None, None
        n = head[2] << 8 | head[3]
        body = self._read(n, 0.5 + n * 0.0002)
        if len(body) != n or sum8(body) != head[4] or head[1] == BAD_SUM:
            return None, None
        return head[1], body

    def _request(self, op, payload=b"", seconds=1.0, tries=TRIES):
        for _ in range(tries):
            status, body = self._exchange(op, payload, seconds)
            if status == OK:
                return body
            if status is not None:
                raise StubError("The read program refused a request (%02X: %02X)." % (op, status))
            self.pause(0.02)
        raise StubError("The connection to the radio stopped.")

    def _hello(self):
        answer = self._request(0x01, tries=1)
        if answer[:6] != b"C7STUB" or len(answer) < 43 or answer[6] < 7:
            raise StubError(NO_HELPER)
        return answer[17], answer[18]           # radio type and flags that the helper holds

    def _peek(self, address, n):
        return self._request(0x02, address.to_bytes(4, "big") + n.to_bytes(2, "big"))

    def _name_no_radio(self):
        """The helper needs the processor's clock. No radio type is named: it stays 0, and so the
        helper refuses each write."""
        t0, v0 = self.clock(), int.from_bytes(self._peek(TIMER, 4), "little")
        self.pause(0.3)
        t1, v1 = self.clock(), int.from_bytes(self._peek(TIMER, 4), "little")
        hz = int(round(((v0 - v1) & 0xFFFFFFFF) / (t1 - t0) / 1e6) * 1e6)
        if not 1e6 <= hz < 4e8:
            raise StubError(NO_HELPER)
        self._request(0x0D, hz.to_bytes(4, "big") * 2 + bytes([NO_PIN, NO_PIN, NO_PIN, NO_PIN, 0, 0, 3, 0]))
        for _ in range(TRIES):
            try:
                if self._hello() == (0, 0):
                    return
            except StubError:
                continue
        raise StubError(NO_HELPER)

    def _target(self, chip):
        unit, pin, _ = CHIPS[chip]
        return unit.to_bytes(4, "big") + bytes([1 | (2 if pin is not None else 0), pin or 0])

    def _chip_answers(self, chip):
        """The chip gives its ID (request 9F). All 00 or all FF: no chip there."""
        got = self._request(0x05, self._target(chip) + (1).to_bytes(2, "big") + (3).to_bytes(2, "big") + b"\x9f")
        return len(got) == 3 and got not in (bytes(3), b"\xff" * 3)

    def _sectors(self, chip, address, count, packed):
        """`count` sectors from `address`, each checked with the radio's check value. Stops at the
        first that is not correct; returns the correct ones."""
        payload = self._target(chip) + address.to_bytes(4, "big") + bytes([count, 1 if packed else 0])
        self._send(bytes([0x02, 0x09, 0, len(payload), sum8(payload), 0x03]) + payload)
        out = []
        for i in range(count):
            status, body = self._frame(3.0 if i == 0 else 1.5)
            if status != OK or len(body) < 7 or len(body) != 7 + (body[5] << 8 | body[6]):
                break
            try:
                sector = (b"\xff" * SECTOR if body[4] == 2 else unpack_lz4(body[7:], SECTOR) if body[4] == 1
                          else body[7:])
            except (ValueError, IndexError):
                break
            if len(sector) != SECTOR or zlib.crc32(sector) != int.from_bytes(body[:4], "big"):
                break
            out.append(sector)
        return out

    def _sums(self, chip, address, count):
        got = self._request(0x07, self._target(chip) + address.to_bytes(4, "big") + count.to_bytes(2, "big"),
                            seconds=1.0 + count * 0.15)
        if len(got) != count * 5:
            raise StubError("The connection to the radio stopped.")
        return [int.from_bytes(got[i * 5:i * 5 + 4], "big") for i in range(count)]

    def read(self, chip, report=None):
        """All of one chip ("program" or "data"). Starts the helper first if it does not run yet.
        `report(n)`: n bytes are read. `report(size, n)`: all is read, n bytes are checked."""
        if not self.running:
            self.start()
        size = CHIPS[chip][2]
        if not self._chip_answers(chip):
            raise StubError(NO_CHIP)
        data, at, fails = bytearray(), 0, 0
        while at < size:
            if self.canceled():
                raise oglink.Canceled(CANCELED)
            got = self._sectors(chip, at, min(PACK, (size - at) // SECTOR), packed=fails < 2)
            for sector in got:
                data += sector
            at += len(got) * SECTOR
            if len(got) < min(PACK, (size - at + len(got) * SECTOR) // SECTOR):      # the stream stopped
                fails = 0 if got else fails + 1
                if fails > TRIES:
                    raise StubError(READ_FAILED % at)
                self._quiet()
            else:
                fails = 0
            if report:
                report(at)
        # A sector in the stream has no address. So all of it is compared with the radio's own check values.
        for attempt in range(TRIES + 1):
            wrong = []
            for start in range(0, size, WINDOW * SECTOR):
                if self.canceled():
                    raise oglink.Canceled(CANCELED)
                count = min(WINDOW, (size - start) // SECTOR)
                for i, value in enumerate(self._sums(chip, start, count)):
                    place = start + i * SECTOR
                    if zlib.crc32(data[place:place + SECTOR]) != value:
                        wrong.append(place)
                if report:
                    report(size, start + count * SECTOR)
            if not wrong:
                return bytes(data)
            if attempt == TRIES:
                raise StubError(READ_FAILED % wrong[0])
            for place in wrong:
                got = self._sectors(chip, place, 1, packed=False)
                if got:
                    data[place:place + SECTOR] = got[0]
                else:
                    self._quiet()
        raise StubError(READ_FAILED % 0)
