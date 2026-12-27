# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Read-only serial link to a radio on our firmware (OpenGD77-family protocol).

On purpose this class can only ask the radio to READ, and take it out of service
while it does. It has no write, erase, store-key or restart method, so nothing built
on it can change a radio. The writing link is behind the write gate.

Request:  'R' <area> <address, 4 bytes, big end first> <length, 2 bytes>
Reply:    'R' <length, 2 bytes> <data>      or a single '-' when refused

The session (the radio is out of service while the CPS is connected):
  'C' 0x00  start: no receive, no PTT, no keys and no scan until the end
  'C' 0x05  end: the radio goes back into service. Only for a session in which nothing was
            written; after a write the end is the restart (gate._WriteLink).
There is no time-out in the radio. close() ends the session, so each operation that uses the
link in a "with" ends it, also when it stops with an error. An operation that is successful calls
end_session() itself first: then an end that does not arrive is an error with its text. The start is sent one time only: a
UV390 puts its programming screen on the screen it has now, and the end takes one screen away (see end_session).
A question of one moment (what are you, the battery report) has no session.
"""

import struct

AREA_FLASH = 1            # the external flash chip (codeplug, settings, keys)
AREA_SCREEN = 6           # the picture on the UV390's screen, 2 bytes for each pixel
AREA_RADIO_INFO = 9       # the firmware's description of itself
AREA_SECURITY = 10        # the flash chip's security registers (factory calibration)

CHUNK = 1024
SCREEN_SIZE = 160 * 128 * 2
MORE_ENDS = 3             # screens that can be between the end of a session and the radio's own screen


# After an operation that could not end the session, and after a Write that could not restart the radio
OUT_OF_SERVICE = "The radio does not operate now. Turn the radio off, then on."
TRANSMITS = "The radio transmits now. Release the PTT button. Then try again."


class LinkError(Exception):
    pass


class Canceled(Exception):
    """The operator clicked Cancel before anything was written. It comes out of `progress` or `stage`, so each
    step ends in its normal way: the session of the radio is ended, nothing is saved."""


def stopped(message, link):
    """The text of an error, with what to do if the radio is still out of service. `link`: closed, or None;
    or the report of the write gate."""
    message = str(message)
    if OUT_OF_SERVICE in message:
        return message
    if not (getattr(link, "session", False) or getattr(link, "out_of_service", False)):
        return message
    return "%s%s %s" % (message, "" if message.endswith((".", "!", "?")) else ".", OUT_OF_SERVICE)


def add_state(error, link):
    """The same error, with what stopped() adds to its text."""
    error.args = (stopped(error, link),) + error.args[1:]
    return error


class OgLink:
    session = False             # True: the radio is out of service and waits for the end of the session
    end_sent = False            # True: the end was sent; with no answer, .session stays True
    looks_at_screen = True      # the end is checked on the screen: see end_session()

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

    # -- the session ----------------------------------------------------------

    def start_session(self):
        """Take the radio out of service. Raises LinkError if it transmits now: the released UV390
        firmware (1.5.0) turns the transmitter off on its transmit screen only, and the session
        takes that screen away, so an FM transmission would stay on until the end."""
        if self.session:
            return
        if self.transmits():
            raise LinkError(TRANSMITS)
        self.end_sent = False
        self._ask_session(b"C\x00", "session start")
        if self.transmits():            # PTT was pressed between the question and the start
            raise LinkError(TRANSMITS)

    def end_session(self):
        """Put the radio back into service. The end takes one screen of a UV390 away, and it is
        out of service while a programming screen is there. That is so after the end too if the lock
        message was on top (a key was pressed with the keypad locked), or if an earlier session did not
        end (cable pulled): then two programming screens are there.
        The CPS sees it: it empties the picture before the end. The radio's own screens draw themselves
        when they come back, the programming screen draws nothing. Only if the picture is still empty,
        the CPS sends one more end."""
        if self.session and not self.end_sent:
            self.end_sent = True
            look = self.looks_at_screen and self._empty_screen()
            self._ask_session(b"C\x05", "session end")
            for more in range(MORE_ENDS + 1):
                if not look or not self._screen_is_empty() or self.transmits():
                    break
                self.session = True
                if more == MORE_ENDS:
                    raise LinkError(OUT_OF_SERVICE)
                self._ask_session(b"C\x05", "session end")
            self.after_session()

    def _empty_screen(self):
        """Empty the picture in the radio's memory; the display itself does not change. False: not possible."""
        try:
            self._send(b"C\x01", "screen")
            self._need(1, "screen")
            return self._screen_is_empty()
        except LinkError:
            return False                # the end itself shows if the radio answers

    def _screen_is_empty(self):
        """True: all of the picture has one color. A screen with something on it needs one or two requests."""
        try:
            first = None
            for at in range(0, SCREEN_SIZE, CHUNK):
                part = self.read_once(AREA_SCREEN, at, CHUNK)
                first = first or part[:2]
                if len(part) != CHUNK or part != first * (CHUNK // 2):
                    return False
            return True
        except LinkError:
            return False

    def after_session(self):
        """The start turns the setting GPS "On, NMEA Output" into "On", and the end does not turn it
        back. This command does; it does nothing if the setting was another one. It comes after the
        end, because from here the radio can send GPS data at any time."""
        try:
            self._send(b"C\x07", "GPS")
            self._need(1, "GPS")
        except LinkError:
            pass                        # the radio is in service: nothing to tell

    def _ask_session(self, command, what):
        self._send(command, what)
        self.session = True             # sent: with no answer, the radio can be out of service
        self._need(1, what)
        self.session = command != b"C\x05"

    def transmits(self):
        """True: the radio says that it transmits now (its battery report)."""
        from . import usbptt
        try:
            return usbptt.battery(self).transmitting
        except (usbptt.Refused, usbptt.NeedsNewFirmware):
            return False                # after Wipe Radio it cannot transmit

    def close(self):
        try:
            self.end_session()
        except LinkError:
            pass                        # .session stays True: see stopped()
        try:
            self.s.close()
        except Exception:
            pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def _send(self, request, what):
        try:
            self.s.reset_input_buffer()
            self.s.write(request)
            self.s.flush()
        except Exception as e:
            raise LinkError("Unable to send to the radio (%s): %s" % (what, e))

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
