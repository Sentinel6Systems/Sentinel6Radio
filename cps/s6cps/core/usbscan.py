# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Find radios on USB and say what mode each is in. Sends nothing to a radio.

Serial ports are listed from the operating system. A TYT device (0483:df11)
is classified from its USB descriptor text alone, read once per connection:
no interface is claimed and no DFU request is made.
"""

import threading

from . import model, radio_types

OUR_FIRMWARE_ID = (0x1FC9, 0x0094)     # USB serial port of the OpenGD77 family
TYT_ID = (0x0483, 0xDF11)              # TYT bootloader and TYT firmware alike
TYT_MAKER = "AnyRoad Technology"

CABLES = radio_types.CABLE_OFFERED     # False: serial adapters are not looked at

paused = threading.Event()             # set: no radio in Firmware Update mode is reported. While the computer is
                                       # set up from an update window, its update must not start: the setup
                                       # connects the radio again
_dfu_seen = {}                         # (bus, address) -> Detected, so strings are read once


def classify_tyt(manufacturer, alt_texts):
    """Download mode or TYT firmware, from the descriptor text. `alt_texts` is
    the text of each alternate setting, in order. Proven on a radio:
    download mode lists the application area from 0x0800C000 and has two
    alternate settings; TYT's firmware lists the whole flash from 0x08000000."""
    first = alt_texts[0] if alt_texts else ""
    if manufacturer == TYT_MAKER and "Internal Flash" in first and "/0x0800C000/" in first \
            and len(alt_texts) == 2:
        return model.TYT_DOWNLOAD
    if manufacturer == TYT_MAKER and "/0x08000000/" in first:
        return model.TYT_OEM
    return model.TYT_UNKNOWN


def _serial_radios(result):
    try:
        from serial.tools import list_ports
    except ImportError:
        result.problems.append("The serial library (pyserial) is not installed. "
                               "A radio in normal mode cannot be found.")
        return
    for p in list_ports.comports():
        if (p.vid, p.pid) == OUR_FIRMWARE_ID:
            result.devices.append(model.Detected(
                kind=model.OUR_FIRMWARE, where=p.device, vid=p.vid, pid=p.pid, port=p.device,
                manufacturer=p.manufacturer, product=p.product, detail=p.location,
                usb_port=(p.location or "").split(":")[0] or None))
        elif CABLES and p.vid is not None:      # each other serial adapter on USB can be a programming cable
            result.devices.append(model.Detected(
                kind=model.CABLE, where=p.device, vid=p.vid, pid=p.pid, port=p.device,
                manufacturer=p.manufacturer, product=p.product or p.description, detail=p.location,
                serial=p.serial_number, usb_port=(p.location or "").split(":")[0] or None))


def _read_tyt(dev, usb):
    text = lambda index: usb.util.get_string(dev, index) if index else None
    try:
        config = dev.get_active_configuration()
    except Exception:
        config = dev[0]
    alts = sorted((intf.bAlternateSetting, text(intf.iInterface) or "") for intf in config)
    maker, product = text(dev.iManufacturer), text(dev.iProduct)
    return maker, product, [t for _, t in alts]


def usb_backend():
    """The libusb of pyusb. On Windows there is no system libusb: the one of the package
    `libusb-package` is used (in the packaged program: libusb-1.0.dll beside it).
    None lets pyusb search by itself."""
    import os
    import sys
    if sys.platform != "win32":
        return None
    try:
        import usb.backend.libusb1 as libusb1
        beside = os.path.join(getattr(sys, "_MEIPASS", ""), "libusb-1.0.dll")
        if os.path.exists(beside):
            return libusb1.get_backend(find_library=lambda _: beside)
        import libusb_package
        return libusb_package.get_libusb1_backend()
    except Exception:
        return None


def _tyt_radios(result):
    if paused.is_set():
        return
    try:
        import usb.core
        import usb.util
        import usb
    except ImportError:
        result.problems.append("The USB library (pyusb) is not installed. "
                               "A radio in Firmware Update mode cannot be found.")
        return
    try:
        found = list(usb.core.find(find_all=True, idVendor=TYT_ID[0], idProduct=TYT_ID[1], backend=usb_backend()))
    except Exception as e:          # no libusb backend, for example
        result.problems.append("Unable to search USB: %s" % e)
        return
    present = set()
    for dev in found:
        key = (dev.bus, dev.address)
        present.add(key)
        if key not in _dfu_seen:
            where = "bus %s port %s" % (dev.bus, ".".join(str(n) for n in (dev.port_numbers or ())))
            try:
                maker, product, alts = _read_tyt(dev, usb)
                _dfu_seen[key] = model.Detected(
                    kind=classify_tyt(maker, alts), where=where, vid=TYT_ID[0], pid=TYT_ID[1],
                    manufacturer=maker, product=product, detail=" | ".join(alts),
                    usb_port="%s-%s" % (dev.bus, ".".join(str(n) for n in (dev.port_numbers or ()))))
            except Exception as e:
                # Not cached: the next scan tries again (permissions can change).
                result.devices.append(model.Detected(
                    kind=model.UNREADABLE, where=where, vid=TYT_ID[0], pid=TYT_ID[1],
                    detail="%s" % e))
                continue
        result.devices.append(_dfu_seen[key])
    if paused.is_set():                 # it was set during this scan
        result.devices[:] = [d for d in result.devices if (d.vid, d.pid) != TYT_ID]
    for key in list(_dfu_seen):
        if key not in present:
            del _dfu_seen[key]


class Choice:
    """One radio at a time. With a programming cable and something more connected, the operator selects
    one. The choice holds while the same things stay connected; after that they are asked again."""

    def __init__(self):
        self.chosen, self.others = None, frozenset()
        self.held = False           # a command runs: the chosen radio can go away for its restart

    @staticmethod
    def key(d):
        """The USB socket; for a cable also its adapter. A UV390 keeps its key in each mode."""
        socket = d.usb_port or d.where
        return (socket, d.vid, d.pid, d.serial) if d.kind == model.CABLE else (socket,)

    def choose(self, device, devices):
        self.chosen = self.key(device)
        self.others = frozenset(self.key(d) for d in devices) - {self.chosen}

    def forget(self):
        self.chosen, self.others = None, frozenset()

    def apply(self, result):
        """Leave only the chosen one in result.devices, or all of them if there is no choice."""
        if self.chosen is None:
            return
        keys = {self.key(d) for d in result.devices}
        if keys - {self.chosen} != self.others or (self.chosen not in keys and not self.held):
            self.forget()
            return
        result.others = [d for d in result.devices if self.key(d) != self.chosen]
        result.devices = [d for d in result.devices if self.key(d) == self.chosen]


CHOICE = Choice()
_SCAN_LOCK = threading.Lock()          # the watcher and a worker both scan; _dfu_seen is shared


def scan():
    result = model.ScanResult()
    with _SCAN_LOCK:
        _serial_radios(result)
        _tyt_radios(result)
        if CABLES:
            CHOICE.apply(result)
    return result
