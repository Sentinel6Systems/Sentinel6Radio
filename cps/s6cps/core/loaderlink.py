# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Send firmware to a DM32 that is in Firmware Update mode: the update loader of its maker, on
the programming cable. Used by core.update and nowhere else.

What is sent, in order:

    1  52                          answer 06
    2  4D 00 00 00 01              answer 4D 01 09
    3  06                          answer: the loader's name, BFUV32-V2 for a DM32
    4  45 00 00 00 00              answer 06
    5  31                          answer 43
    6  01                          answer 43
    7  00 FF, a 128-byte block (file name, size), its check value
                                   answer 06 43. The loader erases ALL of the firmware space first
    8  for each 1024 bytes: 02, answer 43; then block number, its complement, the data, the
       check value; answer 06 (15 = send it again)
    9  04                          the radio starts the new firmware by itself

The loader answers steps 1 to 3 one time for each power-on. So nothing may ask a radio in this mode
what it is and then start again: this file begins with step 1 and keeps the connection to the end.
Before step 7 nothing in the radio is changed. The loader itself is below the firmware space and is
never written, so a stopped update can be done again.

The steps are those of RadioFoundry's tools/serial_loader.py (MIT, Copyright (c) 2026 The RadioFoundry
Authors), written again for this program.
"""

import struct
import time

from . import cablelink
from .fwlink import COMPLETE, ERASING, NOT_STARTED, WRITING, UpdateLinkError

PIECE = 1024
NAME_BLOCK = 128
ACK, NAK, READY, START, DATA, END = 0x06, 0x15, 0x43, 0x01, 0x02, 0x04
STEP_SECONDS = 2.0
ERASE_SECONDS = 30.0                # the erase takes about 13 s
TRIES = 3                           # step 1: the radio is possibly not in the mode yet
STRAY_MOST = 8                      # false bytes on the line that are read past at step 1
RESENDS = 4                         # of one block that the radio refuses

NOT_IN_MODE = "The radio is not in Firmware Update mode."     # the window adds how to start the mode
START_AGAIN = "Turn the radio off. Then start Firmware Update mode again."


class NotInMode(UpdateLinkError):
    """The loader did not start: nothing was changed, and Firmware Update mode can be started again."""


def check_value(data):
    """CRC-16 as XMODEM has it: polynomial 0x1021, start 0."""
    crc = 0
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021 if crc & 0x8000 else crc << 1) & 0xFFFF
    return crc


def name_block(size):
    """Step 7. The loader uses neither the name nor the size."""
    body = b"firmware.bin\0" + str(size).encode("ascii")
    block = body + bytes(NAME_BLOCK - len(body))
    return b"\x00\xff" + block + struct.pack(">H", check_value(block))


def data_block(number, piece):
    piece = piece + bytes(PIECE - len(piece))
    return bytes([number & 0xFF, 0xFF - (number & 0xFF)]) + piece + struct.pack(">H", check_value(piece))


class LoaderLink:
    def __init__(self, port, connection=None, clock=time.monotonic, pause=time.sleep):
        """`connection` stands in for the serial port in the offline tests."""
        try:
            self.s = cablelink.open_port(port) if connection is None else connection
        except Exception as e:
            raise UpdateLinkError(str(e))
        self.clock, self.pause = clock, pause

    def close(self):
        try:
            self.s.close()
        except Exception:
            pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def write(self, data, stage):
        try:
            self.s.write(data)
            self.s.flush()
        except Exception as e:
            raise UpdateLinkError("The connection to the radio stopped: %s" % e, stage)

    def read(self, n, seconds, stage):
        """Up to n bytes: what came in before the time ended."""
        out, end = b"", self.clock() + seconds
        try:
            self.s.timeout = min(seconds, 0.25)
            while len(out) < n:
                got = self.s.read(n - len(out))
                if got:
                    out += got
                elif self.clock() >= end:
                    break
        except Exception as e:
            raise UpdateLinkError("The connection to the radio stopped: %s" % e, stage)
        return out

    def empty(self):
        try:
            self.s.reset_input_buffer()
        except Exception:
            pass

    def step(self, number, send, want, stage=NOT_STARTED, seconds=STEP_SECONDS):
        self.write(send, stage)
        got = self.read(len(want), seconds, stage)
        if got != want:
            text = "The radio did not give the correct answer (step %d: %s)." % (number, got.hex() or "no answer")
            if stage == NOT_STARTED:        # the loader does not answer step 1 a second time
                raise NotInMode("%s %s" % (text, START_AGAIN))
            raise UpdateLinkError(text, stage)


def start(link, loader):
    """Steps 1 to 6. `loader`: the name that the radio must give (radio_types: RadioType.loader).
    After this the radio waits for the firmware; it is not changed yet."""
    link.empty()
    got = b""
    for _ in range(TRIES):
        link.write(b"\x52", NOT_STARTED)
        got = link.read(1, STEP_SECONDS, NOT_STARTED)
        strays = 0
        while got and got[0] != ACK and strays < STRAY_MOST:
            strays += 1
            got = link.read(1, 0.3, NOT_STARTED)
        if got and got[0] == ACK:
            break
    else:
        raise NotInMode(NOT_IN_MODE)
    link.pause(0.2)                     # a late answer to a second 52 must not be read as the answer of step 2
    link.empty()
    link.step(2, b"\x4d\x00\x00\x00\x01", b"\x4d\x01\x09")
    link.write(bytes([ACK]), NOT_STARTED)
    name = link.read(len(loader), STEP_SECONDS, NOT_STARTED)
    if name != loader:
        raise UpdateLinkError("The radio in Firmware Update mode is not a radio of this type (it answers %s)."
                              % (name.decode("ascii", "replace") or "nothing"))
    link.step(4, b"\x45\x00\x00\x00\x00", bytes([ACK]))
    link.step(5, b"\x31", bytes([READY]))
    link.step(6, bytes([START]), bytes([READY]))


def send(link, data, loader, limit, progress=None, log=None):
    """All steps. `data`: the complete firmware as the radio receives it. `limit`: the size of the
    firmware space. Raises UpdateLinkError; its `stage` says if the radio still has its old firmware."""
    if not 0x1000 <= len(data) <= limit or data[:16] in (bytes(16), b"\xff" * 16):
        raise ValueError("the firmware does not fit")
    say = log or (lambda text: None)
    try:
        start(link, loader)
    except UpdateLinkError as e:
        if not isinstance(e, NotInMode):    # a different radio
            raise UpdateLinkError("%s %s" % (e, START_AGAIN))
        raise
    say("The radio is in Firmware Update mode. Erasing.")
    link.step(7, name_block(len(data)), bytes([ACK, READY]), ERASING, ERASE_SECONDS)
    total = (len(data) + PIECE - 1) // PIECE
    for i in range(total):
        block = data_block(i + 1, data[i * PIECE:(i + 1) * PIECE])
        for attempt in range(1 + RESENDS):
            link.write(bytes([DATA]), WRITING)
            if link.read(1, STEP_SECONDS, WRITING) == bytes([READY]):
                link.write(block, WRITING)
                if link.read(1, STEP_SECONDS, WRITING) == bytes([ACK]):
                    break
            link.empty()
        else:
            raise UpdateLinkError("The radio did not accept the data (piece %d of %d)." % (i + 1, total), WRITING)
        if progress:
            progress(i + 1, total, "Writing firmware")
    link.write(bytes([END]), WRITING)
    link.read(1, 0.5, COMPLETE)             # the radio can answer before it starts; not needed
    say("The firmware was sent. The radio starts.")
    return COMPLETE
