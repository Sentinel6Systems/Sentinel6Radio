# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Put the data of Sentinel6 away from the data chip of a DM32: the last step of Restore to OEM
Firmware (core.restore_cable). Used there and nowhere else.

It is the connection of core.stublink, with one request more: "erase this 4 KB sector and write
these bytes". The helper program takes it only after a radio type is named to it, so this file
names the DM32; core.stublink never does.

What can be written is fixed here, and it is checked again before each request leaves the
computer: the data chip only, from 0x700000 to 0xF1FFFF, without the sector 0x710000. Sentinel6
writes nowhere else in this chip but in its two counters (0xF20000-0xF23FFF). They stay: they hold no
key, and the start numbers must not begin again if Sentinel6 is installed again with the same key. The program chip (with the boot loader), the calibration and the
data of the maker's firmware cannot be written with this file.

The steps are those of RadioFoundry's stub/stubtool.py (MIT, Copyright (c) 2026 The RadioFoundry
Authors), written again for this program.
"""

import zlib

from .stublink import CHIPS, NO_PIN, SECTOR, TIMER, TRIES, WINDOW, StubError, StubLink

OWN = (0x700000, 0xF20000)          # the part of the data chip that Sentinel6 uses, without its counters
LEFT_ALONE = (0x710000, 0x711000)   # a copy of the calibration by other firmware: Sentinel6 only reads it
RADIO_NUMBER = 1                    # the DM32 in the list of the helper program
HARDWARE_ID = b"\x4b" + b"\xff" * 4     # the chip's own number: the Hardware ID of a DM32

STOPPED = "The connection to the radio stopped: %s."
NOT_WRITTEN_WELL = "The memory of the radio does not keep the data (address 0x%06X)."


def permitted(address):
    """True: this sector of the data chip can be written."""
    return (address % SECTOR == 0 and OWN[0] <= address and address + SECTOR <= OWN[1]
            and not LEFT_ALONE[0] <= address < LEFT_ALONE[1])


def own_sectors():
    return [at for at in range(OWN[0], OWN[1], SECTOR) if permitted(at)]


def other_sectors():
    """All the other sectors of the data chip. They must be the same before and after."""
    return [at for at in range(0, CHIPS["data"][2], SECTOR) if not permitted(at)]


class StubWriter(StubLink):
    named = False

    def _read(self, n, seconds):
        try:
            return super()._read(n, seconds)
        except OSError as e:                    # the cable was pulled
            raise StubError(STOPPED % e)

    def _write(self, data):
        try:
            super()._write(data)
        except OSError as e:
            raise StubError(STOPPED % e)

    def start(self):
        try:
            super().start()
        except OSError as e:
            raise StubError(STOPPED % e)

    def hardware_id(self):
        """The 16 bytes of the data chip's own number."""
        if not self.running:
            self.start()
        ask = self._target("data") + len(HARDWARE_ID).to_bytes(2, "big") + (16).to_bytes(2, "big") + HARDWARE_ID
        return self._request(0x05, ask)

    def sector(self, chip, address):
        """One sector, checked with the radio's check value."""
        for _ in range(TRIES):
            got = self._sectors(chip, address, 1, packed=False)
            if got:
                return got[0]
            self._quiet()
        raise StubError("The connection to the radio stopped.")

    def sums(self, chip, addresses, report=None):
        """{address: check value} of these sectors, worked out by the radio."""
        out, addresses = {}, list(addresses)
        at = 0
        while at < len(addresses):
            n = 1
            while (n < WINDOW and at + n < len(addresses)
                   and addresses[at + n] == addresses[at] + n * SECTOR):
                n += 1
            for i, value in enumerate(self._sums(chip, addresses[at], n)):
                out[addresses[at] + i * SECTOR] = value
            at += n
            if report:
                report(at)
        return out

    def _name_the_radio(self):
        """From here the helper takes a write."""
        t0, v0 = self.clock(), int.from_bytes(self._peek(TIMER, 4), "little")
        self.pause(0.3)
        t1, v1 = self.clock(), int.from_bytes(self._peek(TIMER, 4), "little")
        hz = int(round(((v0 - v1) & 0xFFFFFFFF) / (t1 - t0) / 1e6) * 1e6)
        if not 1e6 <= hz < 4e8:
            raise StubError("The read program refused a request (0D).")
        self._request(0x0D, hz.to_bytes(4, "big") * 2
                      + bytes([NO_PIN, NO_PIN, NO_PIN, NO_PIN, RADIO_NUMBER, 0, 3, 0]))
        if self._hello() != (RADIO_NUMBER, 0):
            raise StubError("The read program refused a request (0D).")
        self.named = True

    def write_sector(self, address, data):
        """Erase one sector of the data chip and write `data` (4096 bytes). The radio reads it back:
        its check value must be that of `data`."""
        if not permitted(address) or len(data) != SECTOR:
            raise ValueError("0x%06x is not a place of Sentinel6" % address)
        if not self.running:
            self.start()
        if not self.named:
            self._name_the_radio()
        blank = data == b"\xff" * SECTOR
        frame = self._target("data") + address.to_bytes(4, "big") + (b"" if blank else bytes(data))
        for _ in range(3):
            answer = self._request(0x0E, frame, seconds=5.0)
            if len(answer) == 4 and int.from_bytes(answer, "big") == zlib.crc32(data):
                return
        raise StubError(NOT_WRITTEN_WELL % address)


assert CHIPS["data"][2] >= OWN[1]
