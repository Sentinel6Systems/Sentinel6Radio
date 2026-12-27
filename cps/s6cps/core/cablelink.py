# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The link to a radio on a serial programming cable: DM32 and DB25.

A cable shows only itself on USB. Which radio is on it, and if there is one, is known only
from the answer to one question, ask(). The cable's data line is also the PTT line of these radios, so a
radio that said what it is gets nothing more than that question, and only detect.has_changed() repeats it.

The commands are those of the UV390 (gate._WriteLink). Different here: the port is opened with
RTS on and DTR off, an address of the codeplug gets the offset of the Radio Type, a block goes in
large pieces, and a restart cannot be seen on USB.

What can be on the cable, and how the program knows:
- Sentinel6 firmware: it answers the question with its radio information.
- the maker's update mode: it answers the first byte of the question with 06. Nothing more is sent.
- the maker's firmware: it does not answer the question. Then its own search word is sent
  (maker_firmware()); it changes nothing in the radio. After its answer nothing more is sent.
- off, no radio, or the chip's start program: no answer. The start program listens only for about
  50 ms after power-on, and the program never sends its start bytes.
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
GREETING = bytes.fromhex("02240003")     # the chip's start program sends this at each power-on, with every firmware
INFO_VERSION = 5
INFO_MOST = 256                     # a later version can be longer; more than this is not our answer
FEATURE_LOCKED = 0x10               # wiped: the radio has no codeplug
FEATURE_WRITTEN = 0x20              # a codeplug block was written since the radio started

# RTS on, DTR off, set before the port is open. A DM32 on its cable is heard only this way
# (measured); with both lines on, as a serial library opens a port, no byte comes back.
RTS, DTR = True, False
SETTLE_SECONDS = 0.5                # after the port is open: an adapter can put a false byte on the line
ANSWER_SECONDS = 1.0
REST_SECONDS = 1.5                  # silence between two different questions (measured: with less, the maker's firmware can miss one)
ROUNDS = 2                          # one lost answer is not "no radio"
STORE_SECONDS = 5.0                 # the longest wait for "erase and write the block", and for a key
RESTART_SECONDS = 4.0               # nothing is sent while the radio starts
RESTART_TRIES = 10
RESTART_PAUSE = 2.0


# Shown texts: a headline and what to do
NO_ANSWER = ("The radio does not answer", "Turn on the radio. Make sure that the programming cable is fully connected.")
NOT_RECOGNIZED = ("Radio not recognized", "This radio does not have Sentinel6 firmware, or the cable is connected to a "
                                          "different device.")
UPDATE_MODE = ("Radio in Firmware Update mode", "Turn the radio off, then turn it on.")


def maker_firmware_text(maker):
    """The UV390's text with the maker's name."""
    return ("Radio with %s firmware" % maker,
            "This radio has %s firmware. To use it with Sentinel6 CPS, install the Sentinel6 firmware: "
            "click Install Sentinel6 Firmware. To keep the %s firmware, use the %s software to "
            "program this radio." % (maker, maker, maker))


class NoAnswer(oglink.LinkError):
    """Nothing came back: no radio on the cable, or the radio is off."""


class NotRecognized(oglink.LinkError):
    """Something answered, and it is not a radio with Sentinel6 firmware."""


class UpdateMode(oglink.LinkError):
    """A DM32 in the update mode of its maker."""


class MakerFirmware(oglink.LinkError):
    """A radio with the firmware of its maker. `radio`: the Radio Type that has this firmware."""

    def __init__(self, radio):
        self.radio = radio
        self.headline, self.advice = maker_firmware_text(radio.maker[0])
        super().__init__("%s. %s" % (self.headline, self.advice))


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


_held = None                        # the link that stays open between the questions of detect.has_changed()


def held(port, open_cable):
    """The link that stays open while the window is in front. Some adapters stop after many open and close
    cycles. The caller has detect.RADIO_LOCK."""
    global _held
    if _held is None or _held.port != port:
        let_go()
        link = open_cable(port)
        link.port = port
        _held = link
    return _held


def let_go():
    """Close it: for a command (open_port), or for a different program."""
    global _held
    link, _held = _held, None
    if link is not None:
        link.close()


def open_port(port, pause=time.sleep):
    """The serial port of a cable, with RTS on and DTR off from the first moment."""
    let_go()
    try:
        import serial
    except ImportError:
        raise oglink.LinkError("The serial library (pyserial) is not installed.")
    try:
        s = serial.Serial(None, 115200, timeout=ANSWER_SECONDS, write_timeout=3, exclusive=True)
        s.rts, s.dtr = RTS, DTR     # before the port is open, so that opening makes no other level
        s.port = port
        s.open()
        pause(SETTLE_SECONDS)
        s.reset_input_buffer()      # what came in before the question is not an answer
        return s
    except Exception as e:
        raise oglink.LinkError("Unable to open %s: %s" % (port, e))


def unit_of(hardware_id):
    """The Hardware ID as a Radio Profile holds it, or None: 16 equal bytes are no ID."""
    if len(set(hardware_id)) == 1:
        return None
    return hashlib.sha256(hardware_id).hexdigest()[:12]


class CableLink(gate._WriteLink):
    looks_at_screen = False     # this firmware keeps the session as one mark, not as a screen

    def __init__(self, port, connection=None):
        """`connection` stands in for the serial port in the offline tests."""
        super().__init__(port, connection=open_port(port) if connection is None else connection)
        self.info, self._heard = None, b""
        self.canceled = lambda: False       # True: find() sends nothing more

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

    def was_turned_on(self):
        """True: the greeting of the chip's start program came in. Only listens; nothing is sent."""
        try:
            n = self.s.in_waiting
        except Exception as e:
            raise oglink.LinkError("The connection to the radio stopped: %s" % e)
        self._heard = (self._heard + (self._some(n) if n else b""))[-INFO_MOST:]
        found = GREETING in self._heard
        if found:
            self._heard = b""
        return found

    def wait_quiet(self, seconds=ANSWER_SECONDS):
        """Wait until nothing comes in for this time. A question that is sent while the radio answers
        can lock its data line until it is turned off. True: nothing came in at all."""
        self.s.timeout = seconds
        try:
            for turn in range(5):
                if not self._some(INFO_MOST):
                    return turn == 0
            return False
        finally:
            self.s.timeout = ANSWER_SECONDS

    def maker_firmware(self):
        """After no answer to ask(): the search word of the maker's firmware, one time. Returns the
        Radio Type whose maker's firmware answered, or None. The word only asks for the model name."""
        makers = [t for t in radio_types.TYPES.values() if t.link == radio_types.CABLE and t.maker]
        for question in sorted({t.maker[1] for t in makers})[:1]:      # one word only, never a list of tries
            self._send(question, "identify")
            size = max(len(t.maker[2]) for t in makers if t.maker[1] == question)
            answer = self._some(size)
            if answer == bytes([LOADER_ANSWER]):    # the word has an R in it: the start signal of the update mode
                raise UpdateMode("%s. %s" % UPDATE_MODE)
            if len(answer) == size and not any(t.maker[2] == answer for t in makers):
                answer += self._some(size)          # false bytes came before it
            found = next((t for t in makers if t.maker[1] == question and t.maker[2] in answer), None)
            if found:
                self.wait_quiet()                   # false bytes can come after it, too
            return found
        return None

    def find(self):
        """ask(), and with no answer the one question to the maker's firmware; both ROUNDS times. Returns
        Info, or raises NoAnswer, NotRecognized, UpdateMode or MakerFirmware."""
        for turn in range(ROUNDS):
            if turn:
                self.wait_quiet(REST_SECONDS)
            if self.canceled():
                break
            try:
                return self.ask()
            except NoAnswer:
                pass
            radio = self.maker_answers()
            if radio is not None:
                raise MakerFirmware(radio)
        raise NoAnswer("%s. %s" % NO_ANSWER)

    def maker_answers(self):
        """After no answer to ask(): maker_firmware() with the necessary silence before it. A late answer: the
        word is not sent, and the question comes again at the next turn."""
        quiet = self.wait_quiet(REST_SECONDS)
        return self.maker_firmware() if quiet and not self.canceled() else None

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

    def transmits(self):
        """Not asked: this firmware ends a transmission by itself before the session starts."""
        return False

    def after_session(self):
        """This firmware has no GPS output on the cable."""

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
