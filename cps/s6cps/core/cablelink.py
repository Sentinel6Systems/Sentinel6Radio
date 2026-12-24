# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The link to a radio on a serial programming cable: DM32 and DB25.

A cable shows only itself on USB. Which radio is on it, and if there is one, is known only
from the answer to one question, ask(). The question is sent one time and never in a loop: the
cable's data line is also the PTT line of these radios.

The commands are those of the UV390 (gate._WriteLink). Different here: the port is opened with
DTR and RTS off, an address of the codeplug gets the offset of the Radio Type, a block goes in
large pieces, and a restart cannot be seen on USB.
"""

import hashlib
import struct
import time
from dataclasses import dataclass

from . import gate, oglink, radio_types

QUESTION = b"R" + bytes([oglink.AREA_RADIO_INFO]) + struct.pack(">LH", 0, 64)
LOADER_ANSWER = 0x06                # the DM32's update mode takes the first byte as its own start signal
INFO = "<LL16s16sLHL16s"            # version, type, revision, build time, flash id, features, clock, Hardware ID
INFO_SIZE = struct.calcsize(INFO)
INFO_VERSION = 5
INFO_MOST = 256                     # a later version can be longer; more than this is not our answer
FEATURE_LOCKED = 0x10               # wiped: the radio has no codeplug
FEATURE_WRITTEN = 0x20              # a codeplug block was written since the radio started

ANSWER_SECONDS = 1.0
STORE_SECONDS = 5.0                 # the longest wait for "erase and write the block", and for a key
RESTART_SECONDS = 4.0               # nothing is sent while the radio starts
RESTART_TRIES = 10
RESTART_PAUSE = 2.0


# Shown texts: a headline and what to do
NO_ANSWER = ("The radio does not answer", "Turn on the radio. Make sure that the programming cable is fully connected.")
NOT_RECOGNIZED = ("Radio not recognized", "This radio does not have Sentinel6 firmware, or the cable is connected to a "
                                          "different device.")
UPDATE_MODE = ("Radio in Firmware Update mode", "Turn the radio off, then turn it on.")


class NoAnswer(oglink.LinkError):
    """Nothing came back: no radio on the cable, or the radio is off."""


class NotRecognized(oglink.LinkError):
    """Something answered, and it is not a radio with Sentinel6 firmware."""


class UpdateMode(oglink.LinkError):
    """A DM32 in the update mode of its maker."""


@dataclass
class Info:
    """What the radio said about itself."""
    radio: radio_types.RadioType
    revision: bytes
    built: bytes
    features: int
    clock: int                      # UTC seconds; 0 = the radio has no correct time
    hardware_id: bytes
    unit: str                       # hash of the Hardware ID; None = the radio has none

    @property
    def locked(self):
        return bool(self.features & FEATURE_LOCKED)

    @property
    def written(self):
        return bool(self.features & FEATURE_WRITTEN)


def open_port(port):
    """The serial port of a cable, with DTR and RTS off."""
    try:
        import serial
    except ImportError:
        raise oglink.LinkError("The serial library (pyserial) is not installed.")
    try:
        s = serial.Serial(None, 115200, timeout=ANSWER_SECONDS, write_timeout=3, exclusive=True)
        s.dtr = s.rts = False       # before the port is open: neither line is set by us
        s.port = port
        s.open()
        return s
    except Exception as e:
        raise oglink.LinkError("Unable to open %s: %s" % (port, e))


def unit_of(hardware_id):
    """The Hardware ID as a Radio Profile holds it, or None: all 00 or all FF is no ID."""
    if hardware_id in (bytes(16), b"\xff" * 16):
        return None
    return hashlib.sha256(hardware_id).hexdigest()[:12]


class CableLink(gate._WriteLink):
    def __init__(self, port, connection=None):
        """`connection` stands in for the serial port in the offline tests."""
        super().__init__(port, connection=open_port(port) if connection is None else connection)
        self.info = None

    # -- who are you ----------------------------------------------------------

    def ask(self):
        """Send the question one time. Returns Info, or raises NoAnswer, NotRecognized or UpdateMode."""
        self.info = None
        self._send(QUESTION, "identify")
        head = self._some(1)
        if not head:
            raise NoAnswer("%s. %s" % NO_ANSWER)
        if head[0] == LOADER_ANSWER:
            raise UpdateMode("%s. %s" % UPDATE_MODE)
        size = self._some(2) if head == b"R" else b""
        n = struct.unpack(">H", size)[0] if len(size) == 2 else 0
        data = self._some(n) if INFO_SIZE <= n <= INFO_MOST else b""
        if not data or len(data) != n:
            raise NotRecognized("%s. %s" % NOT_RECOGNIZED)
        version, number, revision, built, _, features, clock, hardware_id = struct.unpack(INFO, data[:INFO_SIZE])
        radio = next((t for t in radio_types.TYPES.values()
                      if t.link == radio_types.CABLE and t.number == number), None)
        if radio is None or version < INFO_VERSION:
            raise NotRecognized("%s. %s" % NOT_RECOGNIZED)
        self.info = Info(radio, revision, built, features, clock, hardware_id, unit_of(hardware_id))
        return self.info

    def _some(self, n):
        try:
            return self.s.read(n)
        except Exception as e:
            raise oglink.LinkError("The connection to the radio stopped: %s" % e)

    def _radio(self):
        """No read and no write before the radio said what it is."""
        if self.info is None:
            raise oglink.LinkError("The radio is not identified.")
        return self.info.radio

    # -- read and write, with the addresses of the codeplug -------------------

    def read_once(self, area, address, length):
        if area == oglink.AREA_FLASH:
            address += self._radio().offset
        return super().read_once(area, address, length)

    def write_block(self, address, data):
        if address % gate.BLOCK or len(data) != gate.BLOCK:
            raise ValueError("whole 4 KB blocks only")
        radio = self._radio()
        at, piece = address + radio.offset, radio.piece
        self._write_step(1, struct.pack(">L", at // gate.BLOCK)[1:], "prepare the block at 0x%06x" % address)
        for i in range(0, gate.BLOCK, piece):
            self._write_step(2, struct.pack(">LH", at + i, piece) + data[i:i + piece],
                             "send data for 0x%06x" % (address + i))
        self.s.timeout = STORE_SECONDS
        try:
            self._write_step(3, b"", "write the block at 0x%06x" % address)
        finally:
            self.s.timeout = ANSWER_SECONDS

    def store_typed_key(self, key_id, type_code, key):
        """The radio erases and writes a sector of its flash before it answers."""
        self.s.timeout = STORE_SECONDS
        try:
            super().store_typed_key(key_id, type_code, key)
        finally:
            self.s.timeout = ANSWER_SECONDS

    # -- restart --------------------------------------------------------------

    def restart_and_wait(self, pause=time.sleep):
        self._radio()
        self.restart()
        return self.wait_after_restart(pause)

    def wait_after_restart(self, pause=time.sleep, tries=RESTART_TRIES):
        """After the restart command: wait until the same radio answers again. Returns its Info.

        The port stays while the radio is away, so the CPS keeps it open, sends nothing for a
        time and then asks. A radio that did not restart answers too: the mark "written since the
        start" shows that. Only a session that showed the programming screen can restart."""
        before = self.info
        pause(RESTART_SECONDS)
        for attempt in range(tries):
            if attempt:
                pause(RESTART_PAUSE)
            try:
                now = self.ask()            # _send empties the buffer: the radio can send bytes at its start
            except (NoAnswer, NotRecognized):
                continue
            if (now.radio.key, now.unit) != (before.radio.key, before.unit):
                raise gate.GateError("After the reset, a different radio answered. "
                                     "Make sure that the correct radio is connected.")
            if not now.written:
                return now
        raise gate.GateError("The radio does not answer after the reset. Turn the radio off and on. "
                             "Then perform a Backup.")
