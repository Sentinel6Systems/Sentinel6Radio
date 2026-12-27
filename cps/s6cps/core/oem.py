# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""A radio that still has the firmware of its manufacturer (TYT MD-UV390):
read its whole memory chip and keep the copy (the Pre-S6 Backup), before the
Sentinel6 firmware is installed. core.restore writes that copy back with the
erase and write requests here; nothing else here writes to a radio.

The radio is in normal mode (USB 0483:df11, the map of its memory starts at
0x08000000). What is sent, in order (proven on a radio with our
own bench tool):

    start a read session               91 01, a2 01
    the radio names itself             one read of 64 bytes
    the identify blocks                a2 02, a2 03, a2 04, a2 07, each with one read
    set the address to 0               21 00 00 00 00
    read the chip in 1024-byte pieces  piece number 2 + address / 1024
    end the session                    91 05   (the radio restarts)

To write, in the same session after the reads (core.restore; proven on a
radio at 0x050000-0x0CFFFF):

    start writing                      91 01, then a pause of 0.1 s
    erase a 64 KB sector               41 <address>
    set the address to 0               21 00 00 00 00
    write in 1024-byte pieces          piece number 2 + address / 1024
    set the address to 0               21 00 00 00 00   (then the chip can be read again)

The identify blocks follow in the order that the TYT software sends them
(our own USB captures). The a2 07 block (16 bytes)
is different on each radio and stays the same when TYT firmware is flashed:
it shows that a radio with TYT firmware is the radio of a Pre-S6 Backup.

The requests are standard USB DFU requests. This file was written for this
software from our own tool and logs; no code comes from another project. The
erase and write follow our own bench tool.

What the copy holds: the codeplug, the calibration, the fonts and the voice
data of the manufacturer, and its key table. It is key material. What it does
not hold: the firmware of the manufacturer (the processor cannot be read) and
the factory data, which only the Sentinel6 firmware can read; that is added
to the backup after the first start (add_factory_data).
"""

import hashlib
import json
import os
import re
import struct
import time
from datetime import datetime
from pathlib import Path

from .. import APP_NAME, __version__
from . import fwlink, model, oglink, paths, usbscan

CHIP_SIZE = 0x1000000               # 16 MB
PIECE = 1024
SECTOR = 0x10000                    # the chip is erased in 64 KB sectors
UPLOAD = 2
FORMAT = "s6cps-oem-backup-1"
DESCRIPTION = "oem-backup.json"
CHIP_FILE = "chip-16mb.bin"
FACTORY_FILE = "factory-data.bin"
NOT_WRITTEN = "No data was written to the radio."
# (request, length) after a2 01; the answers are kept in the backup as hex,
# except a2 04: it is the PC Programming Password of the radio, in clear. It is asked for, to keep the order of the TYT
# software, and then dropped.
IDENTIFY = ((b"\xa2\x02", 4), (b"\xa2\x03", 24), (b"\xa2\x04", 8), (b"\xa2\x07", 16))
NOT_KEPT = ("a204",)
UNIT_BLOCK = "a207"
NOT_IDENTICAL = ("Verification failed. The 2 copies are not identical. No data was written to the radio. "
                 "Perform the installation again.")


class OemError(Exception):
    pass


def folder():
    return paths.home() / "pre-s6-backups"


class OemLink(fwlink.UpdateLink):
    """One radio with the firmware of its manufacturer, in normal mode.
    `device` stands in for the USB device in tests (it needs ctrl_transfer)."""

    def __init__(self, usb_port=None, device=None):
        self.interface = 0
        self.claimed = None
        self.blocks = {}
        if device is not None:
            self.dev = device
            return
        try:
            import usb.core
            import usb.util
            import usb
        except ImportError:
            raise OemError("The USB library (pyusb) is not installed.")
        found = list(usb.core.find(find_all=True, idVendor=usbscan.TYT_ID[0], idProduct=usbscan.TYT_ID[1],
                                   backend=usbscan.usb_backend()))
        if len(found) != 1:
            raise OemError("Connect one radio only. Connected now: %d. %s" % (len(found), NOT_WRITTEN))
        dev = found[0]
        maker, _, alts = usbscan._read_tyt(dev, usb)
        if usbscan.classify_tyt(maker, alts) != model.TYT_OEM:
            raise OemError("The radio is not in normal mode. " + NOT_WRITTEN)
        if usb_port and fwlink.usb_port_of(dev) != usb_port:
            raise OemError("The radio is not on the USB port of the radio that was found. " + NOT_WRITTEN)
        try:
            dev.set_configuration()
            usb.util.claim_interface(dev, self.interface)
            dev.set_interface_altsetting(self.interface, 0)
        except Exception as e:
            raise OemError("Unable to open the radio: %s" % e)
        self.dev, self.claimed = dev, usb

    def upload(self, number, length):
        return bytes(self.dev.ctrl_transfer(fwlink.IN, UPLOAD, number, self.interface, length))

    def start(self, **timing):
        """Start a read session. Returns the text with which the radio names itself."""
        self.to_idle("start", **timing)
        self.request(0, b"\x91\x01", "command 9101", **timing)
        self.request(0, b"\xa2\x01", "command a201", **timing)
        name = self.upload(0, 64)
        self.to_idle("the name of the radio", **timing)
        for command, length in IDENTIFY:
            self.request(0, command, "command " + command.hex(), **timing)
            answer = self.upload(0, length)
            if command.hex() not in NOT_KEPT:
                self.blocks[command.hex()] = answer.hex()
            self.to_idle("the answer to " + command.hex(), **timing)
        self.request(0, b"\x21\x00\x00\x00\x00", "address 0", **timing)
        return name.split(b"\x00")[0].split(b"\xff")[0].decode("ascii", "replace")

    def read(self, start, length, progress=None, done=0, total=None, text="Reading radio"):
        """`length` bytes of the chip from `start`, whole 1024-byte pieces."""
        if start % PIECE or length % PIECE or length <= 0 or start + length > CHIP_SIZE:
            raise ValueError("whole 1024-byte pieces inside the chip only")
        out = bytearray()
        first = start // PIECE
        for i in range(length // PIECE):
            piece = self.upload(2 + first + i, PIECE)
            if len(piece) != PIECE:
                raise OemError("The radio sent only a part of the data (at 0x%06x). %s"
                               % (start + i * PIECE, NOT_WRITTEN))
            out += piece
            self.status()
            if progress and (i % 64 == 63 or i == length // PIECE - 1):
                progress(done + len(out), total or length, text)
        return bytes(out)

    def begin_write(self, **timing):
        """After the reads: the radio is ready for erases and writes."""
        self.to_idle("the end of the read", **timing)
        self.request(0, b"\x91\x01", "command 9101", **timing)
        (timing.get("pause") or time.sleep)(0.1)

    def erase(self, address, **timing):
        """Erase one 64 KB sector of the chip."""
        if address % SECTOR or not 0 <= address < CHIP_SIZE:
            raise ValueError("whole 64 KB sectors inside the chip only")
        self.request(0, b"\x41" + struct.pack("<L", address), "erase 0x%06x" % address, **timing)

    def address_zero(self, **timing):
        self.request(0, b"\x21\x00\x00\x00\x00", "address 0", **timing)

    def write(self, address, piece, **timing):
        """Write one 1024-byte piece into an erased sector."""
        if address % PIECE or len(piece) != PIECE or not 0 <= address < CHIP_SIZE:
            raise ValueError("whole 1024-byte pieces inside the chip only")
        self.request(2 + address // PIECE, piece, "data at 0x%06x" % address, **timing)

    def end(self):
        """End the session: the radio restarts. Never raises."""
        try:
            self.to_idle("the end of the session", limit=5.0)
            self.dev.ctrl_transfer(fwlink.OUT, fwlink.DNLOAD, 0, self.interface, b"\x91\x05")
            try:
                self.status()
            except Exception:
                pass
        except Exception:
            pass


def name_problem(name):
    """Why a radio cannot have this name, or None."""
    if not isinstance(name, str) or not 1 <= len(name) <= 32 or name != name.strip():
        return "The Radio Name must have 1 to 32 characters, with no space at the start or end."
    if not all(c.isalnum() or c in " -_()&+," for c in name):
        return "The Radio Name can have letters, digits, spaces and the signs - _ ( ) & + , only."
    return None


def take(name, usb_port=None, root=None, progress=None, open_link=None, size=CHIP_SIZE, now=None, **timing):
    """Read the whole chip two times, compare, save. Returns the folder of the
    backup. Nothing is saved unless the 2 copies are identical. The radio
    restarts at the end of the read."""
    wrong = name_problem(name)
    if wrong:
        raise OemError(wrong)
    open_link = open_link or OemLink
    link = open_link(usb_port)
    try:
        try:
            said = link.start(**timing)
            first = link.read(0, size, progress, 0, size * 2, "Reading radio (1 of 2)")
            second = link.read(0, size, progress, size, size * 2, "Reading radio (2 of 2)")
        finally:
            link.end()
    except (OemError, oglink.Canceled):
        raise
    except Exception as e:
        raise OemError("Unable to read the radio: %s. %s" % (str(e).rstrip("."), NOT_WRITTEN))
    finally:
        link.close()
    if progress:
        progress(size * 2, size * 2, "Comparing")
    if first != second:
        raise OemError(NOT_IDENTICAL)
    taken = now or datetime.now()
    root = Path(root) if root else folder()
    paths.make_private_dir(root)
    target = root / ("%s-%s" % (re.sub(r"[^A-Za-z0-9_-]+", "-", name).strip("-") or "radio",
                                taken.strftime("%Y-%m-%d-%H%M%S")))
    partial = target.with_name(target.name + ".partial")
    paths.make_private_dir(partial)
    paths.write_private(partial / CHIP_FILE, first)
    description = {
        "format": FORMAT, "program": "%s %s" % (APP_NAME, __version__),
        "taken": taken.isoformat(timespec="seconds"), "name": name, "radio_says": said,
        "usb_port": usb_port, "read_twice": True, "identify": dict(link.blocks),
        "files": [{"name": CHIP_FILE, "size": len(first), "sha256": hashlib.sha256(first).hexdigest()}],
    }
    paths.write_private(partial / DESCRIPTION, json.dumps(description, indent=2).encode("utf-8"))
    os.replace(partial, target)
    return target


def load(target):
    """The description of a saved backup, with its files checked against their checksums."""
    target = Path(target)
    try:
        description = paths.read_json(target / DESCRIPTION)
    except ValueError as e:
        raise OemError("Unable to read the backup %s. %s" % (target, e))
    except OSError as e:
        raise OemError("%s is not a backup of a radio with TYT firmware: %s" % (target, e))
    if description.get("format") != FORMAT:
        raise OemError("%s is not a backup of a radio with TYT firmware." % target)
    for entry in description.get("files", []):
        try:
            data = (target / entry["name"]).read_bytes()
        except OSError as e:
            raise OemError("The backup %s is not complete: %s" % (target, e))
        if len(data) != entry["size"] or hashlib.sha256(data).hexdigest() != entry["sha256"]:
            raise OemError("The backup %s is damaged: %s is not the file that was saved." % (target, entry["name"]))
    return description


def hardware_id(registers):
    """The Hardware ID from the factory data, as devices.tyt_og.identify() makes it."""
    return hashlib.sha256(bytes(registers)).hexdigest()[:12]


def unit_block(description):
    """The a2 07 block that the radio gave when the backup was made, or None
    (a backup made before the block was kept)."""
    return (description.get("identify") or {}).get(UNIT_BLOCK) or None


def add_factory_data(target, registers, unit, firmware=None, variant=None):
    """After the first start with the Sentinel6 firmware: the factory data of
    the radio and its Hardware ID go into the backup."""
    target = Path(target)
    description = load(target)
    if any(entry["name"] == FACTORY_FILE for entry in description["files"]):
        return description
    paths.write_private(target / FACTORY_FILE, bytes(registers))
    description["files"].append({"name": FACTORY_FILE, "size": len(registers),
                                 "sha256": hashlib.sha256(bytes(registers)).hexdigest()})
    description["hardware_id"] = unit
    if variant:
        description["variant"] = variant
    if firmware:
        description["installed"] = firmware
    text = json.dumps(description, indent=2).encode("utf-8")
    fresh = target / (DESCRIPTION + ".new")
    fresh.unlink(missing_ok=True)
    paths.write_private(fresh, text)
    os.replace(fresh, target / DESCRIPTION)
    return description
