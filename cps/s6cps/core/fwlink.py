# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Send firmware to a TYT radio that is in Firmware Update mode (USB
0483:df11, the radio's own loader). Used by core.update and nowhere else.

What is sent, in order (proven on three radios):

    two commands that start the session        91 01, 91 31
    erase each area of the firmware space      41 <address>
    for each area that gets data:
        set the address                        21 <address>
        the data in 1024-byte pieces           piece numbers 2, 3, ...

Nothing below 0x0800C000 in the processor is ever addressed: the loader of
the radio lives there, and it is what makes a broken update repairable.

For a TYT firmware file, the fonts (region 1 of the file) can go first, the
way TYT's own firmware tool sends them (recorded on a radio):
after 91 31, erase the ten 64 KB sectors 0x060000-0x0FFFFF of the memory
chip, then set the address and send 1024-byte pieces, as for the firmware.
The pieces are sent as they are stored in the file; the loader deciphers
them. Only these chip addresses are allowed.

Before 91 31 the loader answers questions, as TYT's tool asks them: a2 01,
a2 31, a2 03, a2 07. The answer to a2 07 is the unit block of the radio
(see core.oem), the same that the TYT firmware gives in normal mode. So the
radio can be identified in Firmware Update mode. There is no read
back (the processor is read-protected); core.update proves an update by what
the radio reports after it starts.

The requests are standard USB DFU requests. This file was written for this
software from our own tool and logs; no code comes from another project.
"""

import struct
import time

from . import model, usbscan

DNLOAD, UPLOAD, GETSTATUS, CLRSTATUS, ABORT = 1, 2, 3, 4, 6
OUT, IN = 0x21, 0xA1
IDLE, DOWNLOAD_IDLE, UPLOAD_IDLE, ERROR = 2, 5, 9, 10

PIECE = 1024
BASE = 0x0800C000
END = 0x08100000
# The loader's own map: one area of 16 KB, one of 64 KB, seven of 128 KB.
AREAS = [(0x0800C000, 0x4000), (0x08010000, 0x10000)] + [(0x08020000 + i * 0x20000, 0x20000) for i in range(7)]
# The fonts on the memory chip, as TYT's tool erases and writes them.
FONTS_AT = 0x060000
FONT_AREAS = [(FONTS_AT + i * 0x10000, 0x10000) for i in range(10)]       # 0x060000-0x0FFFFF
FONTS_END = 0x100000
# The questions before 91 31, in TYT's order, and the length of each answer.
QUESTIONS = ((b"\xa2\x01", 32), (b"\xa2\x31", 4), (b"\xa2\x03", 24), (b"\xa2\x07", 16))

NOT_STARTED, ERASING, WRITING, COMPLETE = "not started", "erasing", "writing", "complete"


class UpdateLinkError(Exception):
    """The transfer stopped. `stage` says how far it got: before the first
    erase the radio still has its old firmware; after it, the radio has no
    complete firmware and must be updated again."""

    def __init__(self, message, stage=NOT_STARTED):
        super().__init__(message)
        self.stage = stage

    @property
    def firmware_incomplete(self):
        return self.stage in (ERASING, WRITING)


def _areas(out, areas, data):
    for address, _ in areas:
        out.append(("erase", address, b"\x41" + struct.pack("<L", address)))
    at = 0
    for address, size in areas:
        if at >= len(data):
            break
        out.append(("address", address, b"\x21" + struct.pack("<L", address)))
        part = data[at:at + size]
        for i in range(0, len(part), PIECE):
            piece = part[i:i + PIECE]
            out.append(("data", (2 + i // PIECE, address + i), piece.ljust(PIECE, b"\xff")))
        at += len(part)


def plan(data, fonts=None, started=False):
    """The whole transfer as a list of (kind, where, bytes). No USB.
    `fonts`: region 1 of a TYT file, as stored, for the memory chip.
    `started`: 91 01 was sent already (by identify())."""
    if not 0 < len(data) <= END - BASE:
        raise ValueError("the firmware does not fit")
    if fonts is not None and not 0 < len(fonts) <= FONTS_END - FONTS_AT:
        raise ValueError("the fonts do not fit")
    out = [] if started else [("command", None, b"\x91\x01")]
    out.append(("command", None, b"\x91\x31"))
    if fonts is not None:
        _areas(out, FONT_AREAS, fonts)
    _areas(out, AREAS, data)
    for kind, where, _ in out:                          # the last line of defence
        address = where[1] if kind == "data" else where
        if address is None:
            continue
        if not (BASE <= address < END or (fonts is not None and FONTS_AT <= address < FONTS_END)):
            raise ValueError("address 0x%08x is outside the firmware space" % address)
    return out


def usb_port_of(dev):
    return "%s-%s" % (dev.bus, ".".join(str(n) for n in (dev.port_numbers or ())))


class UpdateLink:
    """One radio in Firmware Update mode. `device` stands in for the USB
    device in tests (it needs ctrl_transfer)."""

    def __init__(self, usb_port=None, device=None):
        self.interface = 0
        self.claimed = None
        if device is not None:
            self.dev = device
            return
        try:
            import usb.core
            import usb.util
            import usb
        except ImportError:
            raise UpdateLinkError("The USB library (pyusb) is not installed.")
        found = list(usb.core.find(find_all=True, idVendor=usbscan.TYT_ID[0], idProduct=usbscan.TYT_ID[1],
                                   backend=usbscan.usb_backend()))
        if len(found) != 1:
            raise UpdateLinkError("Connect one radio only, in Firmware Update mode. Connected now: %d." % len(found))
        dev = found[0]
        maker, _, alts = usbscan._read_tyt(dev, usb)
        if usbscan.classify_tyt(maker, alts) != model.TYT_DOWNLOAD:
            raise UpdateLinkError("The radio is not in Firmware Update mode. No data was sent.")
        if usb_port and usb_port_of(dev) != usb_port:
            raise UpdateLinkError("The radio in Firmware Update mode is not on the USB port of the radio "
                                  "that was identified. No data was sent.")
        try:
            dev.set_configuration()
            usb.util.claim_interface(dev, self.interface)
            dev.set_interface_altsetting(self.interface, 0)
        except Exception as e:
            raise UpdateLinkError("Unable to open the radio: %s" % e)
        self.dev, self.claimed = dev, usb

    def close(self):
        if self.claimed:
            try:
                self.claimed.util.release_interface(self.dev, self.interface)
            except Exception:
                pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def status(self):
        s = bytes(self.dev.ctrl_transfer(IN, GETSTATUS, 0, self.interface, 6))
        return s[0], s[4], s[1] | (s[2] << 8) | (s[3] << 16)        # error, state, wait in ms

    def to_idle(self, what, limit=30.0, pause=time.sleep, clock=time.time):
        """Wait until the radio is ready for the next request, as its own
        status asks: it gives a wait time, and a state to leave."""
        started, seen = clock(), []
        while clock() - started < limit:
            try:
                error, state, wait = self.status()
            except Exception as e:
                seen.append("no status: %s" % e)
                pause(0.05)
                continue
            seen.append((error, state))
            if wait:
                pause(min(wait, 5000) / 1000.0)
            if state == IDLE:
                return
            try:
                if state in (DOWNLOAD_IDLE, UPLOAD_IDLE):
                    self.dev.ctrl_transfer(OUT, ABORT, 0, self.interface, None)
                elif state == ERROR:
                    self.dev.ctrl_transfer(OUT, CLRSTATUS, 0, self.interface, None)
                else:
                    pause(0.01)
            except Exception as e:
                seen.append("no answer: %s" % e)
        raise RuntimeError("the radio was not ready after %s (%s)" % (what, seen[-4:]))

    def request(self, number, payload, what, **timing):
        self.dev.ctrl_transfer(OUT, DNLOAD, number, self.interface, payload)
        self.to_idle(what, **timing)

    def upload(self, number, length):
        return bytes(self.dev.ctrl_transfer(IN, UPLOAD, number, self.interface, length))


def identify(link, **timing):
    """In Firmware Update mode, before anything is erased: 91 01 and the
    questions that TYT's tool asks. Returns the unit block (the answer to
    a2 07) as hex. Then send(..., started=True)."""
    try:
        link.to_idle("start", **timing)
        link.request(0, b"\x91\x01", "command 9101", **timing)
        block = None
        for command, length in QUESTIONS:
            link.request(0, command, "command " + command.hex(), **timing)
            answer = link.upload(0, length)
            link.to_idle("the answer to " + command.hex(), **timing)
            if command == b"\xa2\x07":
                block = answer.hex() if len(answer) == length else None
        return block
    except Exception as e:
        raise UpdateLinkError("The radio did not answer (%s)." % e)


def send(link, data, progress=None, log=None, fonts=None, started=False, **timing):
    """Erase the firmware space and write `data` (and the `fonts`, first, if
    given). Raises UpdateLinkError with the stage it reached."""
    steps = plan(data, fonts, started)
    total = sum(1 for kind, _, _ in steps if kind == "data")
    done, stage = 0, NOT_STARTED
    note = log or (lambda text: None)
    try:
        link.to_idle("start", **timing)
        for kind, where, payload in steps:
            if kind == "command":
                link.request(0, payload, "command " + payload.hex(), **timing)
                note("command %s" % payload.hex())
            elif kind == "erase":
                stage = ERASING
                if progress:
                    progress(0, total, "Erasing")
                link.request(0, payload, "erase 0x%08x" % where, **timing)
                note("erased 0x%08x" % where)
            elif kind == "address":
                stage = WRITING
                link.request(0, payload, "address 0x%08x" % where, **timing)
                note("address 0x%08x" % where)
            else:
                number, address = where
                link.request(number, payload, "data at 0x%08x" % address, **timing)
                done += 1
                if progress and (done % 8 == 0 or done == total):
                    progress(done, total, "Writing firmware")
        note("complete: %d pieces" % total)
    except UpdateLinkError:
        raise
    except Exception as e:
        note("stopped while %s: %s" % (stage, e))
        raise UpdateLinkError("The transfer stopped (%s)." % e, stage)
    return total
