# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The firmware update, as a guided sequence for one radio. The command line
and the window both drive these four steps and nothing else sends firmware.

 1. prepare()   normal mode: one radio, identified, with a Radio Profile; the
                update package is for its radio type; a backup is made and
                verified. Returns a Ticket.
 2. find()      the operator puts the radio in Firmware Update mode. In that
                mode a radio cannot say which radio it is, so it must be the
                only radio, on the USB port where the identified radio was.
 3. send()      erase and write (core.fwlink).
 4. confirm()   the operator turns the radio off and on. The radio must be the
                same radio (Hardware ID), report the firmware of the package,
                and be of the right type. Its codeplug is compared with the
                backup from step 1.

A 5 watt package is never sent to a 10 watt radio, or the reverse: the type
comes from the Radio Profile, which the operator set from the label.

Recover is the same update for a radio that does not start in normal mode
(for example after an update that stopped). Such a radio cannot be identified
and cannot be backed up, so step 1 is replaced by recover_ticket(): the
operator names the Radio Profile of the connected radio, and the package must
be for the radio type of that profile. Steps 3 and 4 are the same; step 4
then finds out if the operator named the right radio.
"""

from dataclasses import dataclass, field

from . import backup, fwlink, gate, model, oem, oglink, roster, stockbackup, usbscan
from .package import WORDS

NOT_WRITTEN = "No data was written to the radio."
ANOTHER_RADIO = "Another radio is connected. " + NOT_WRITTEN


class UpdateError(Exception):
    """A step stopped. `firmware_incomplete` is True when the radio now has no
    complete firmware and the update must be done again."""

    not_in_mode = False         # (cable) nothing was changed: Firmware Update mode can be started again

    def __init__(self, message, firmware_incomplete=False):
        super().__init__(message)
        self.firmware_incomplete = firmware_incomplete


@dataclass
class Ticket:
    """What step 1 established, carried through the other steps."""
    package: object
    identity: object
    usb_port: str
    backup_folder: object               # None for a Recover: no backup is possible
    before: bytes                       # the codeplug as backed up; None for a Recover
    install: object = None              # a first install: {"variant", "name"}; the backup folder is that of oem.take
    port: str = None                    # a radio on a programming cable: the serial port of the cable
    not_in_mode: bool = False           # (cable) Continue was clicked, and the radio was not in Firmware Update mode

    @property
    def recover(self):
        return self.before is None


@dataclass
class Outcome:
    identity: object = None
    changed: list = field(default_factory=list)     # codeplug blocks that differ from the backup
    compared: bool = True               # False for a Recover: there is no backup to compare with
    installed: bool = False             # True after a first install: the radio has no codeplug yet
    out_of_service: bool = False        # True: all is verified, but the radio did not get the end of the session
    radio_id: object = None             # the Radio ID that the install gave the radio, with an empty codeplug
    notes: list = field(default_factory=list)


def check_package(ident, package):
    """Refuse a package that is not for this radio. Before anything is sent."""
    if not ident.unit:
        raise UpdateError("Unable to read the factory data of this radio. The radio cannot be identified. "
                          + NOT_WRITTEN)
    if not ident.in_roster:
        raise UpdateError("This radio has no Radio Profile. Save the Radio Profile first. " + NOT_WRITTEN)
    if package.variant != ident.roster_variant:
        raise UpdateError("Wrong firmware. This update package is for %s radios. This radio is a %s radio. %s"
                          % (WORDS[package.variant], WORDS.get(ident.roster_variant, "?"), NOT_WRITTEN))


def _link_for(rules, open_link):
    """How the radio of these rules is opened: on its own USB port, or on a programming cable."""
    if open_link:
        return open_link
    if rules.kind == model.CABLE:
        from ..devices import cable_radio
        return cable_radio.CableMemory
    return oglink.OgLink


def _one_normal(scan, kind=model.OUR_FIRMWARE):
    try:
        return gate._one_radio(scan, kind)
    except gate.GateError as e:
        raise UpdateError(str(e))


def prepare(package, radios, rules, progress=None, backups_root=None, scan=usbscan.scan,
            open_link=None, lock=None):
    """Step 1. Identify the radio, check the package against it, make a backup."""
    open_link = _link_for(rules, open_link)
    device = _one_normal(scan(), rules.kind)
    port = device.port if rules.kind == model.CABLE else None
    if lock:
        lock.acquire()
    link = None
    try:
        with open_link(device.port) as link:
            ident = roster.check(rules.identify(link), radios)
            check_package(ident, package)
            link.start_session()
            if getattr(ident, "locked", False):     # a wiped radio: nothing to back up
                parts = rules.parts(link)
                before = backup.read_once(parts, progress)[parts[0].name][:rules.size]
                link.end_session()
                return Ticket(package, ident, device.usb_port, None, before, port=port)
            result = backup.take(ident, rules.parts(link), root=backups_root, progress=progress)
            link.end_session()
    except oglink.Canceled as e:
        raise oglink.add_state(e, link)
    except (oglink.LinkError, backup.BackupError) as e:
        raise UpdateError("%s %s" % (oglink.stopped(e, link), NOT_WRITTEN))
    finally:
        if lock:
            lock.release()
    before = result.data[result.manifest["files"][0]["name"]][:rules.size]
    return Ticket(package, ident, device.usb_port, result.folder, before, port=port)


def recover_ticket(package, unit, radios, scan):
    """Step 1 of a Recover. `unit` is the Hardware ID of the Radio Profile that
    the operator selected for the radio that is in Firmware Update mode."""
    entry = radios.get(unit)
    if entry is None:
        raise UpdateError("This radio has no Radio Profile. " + NOT_WRITTEN)
    if package.variant != entry.get("variant"):
        raise UpdateError("Wrong firmware. This update package is for %s radios. The Radio Profile is for a %s "
                          "radio. %s" % (WORDS[package.variant], WORDS.get(entry.get("variant"), "?"), NOT_WRITTEN))
    from . import radio_types
    devices, port = scan.devices, None
    if radio_types.TYPES[package.variant].link == radio_types.CABLE:
        if len(devices) != 1 or devices[0].kind != model.CABLE:
            raise UpdateError("Connect one programming cable only. Connected now: %s. %s"
                              % (", ".join(d.text for d in devices) or "none", NOT_WRITTEN))
        port = devices[0].port
    elif len(devices) != 1 or devices[0].kind != model.TYT_DOWNLOAD:
        raise UpdateError("Connect one radio only, in Firmware Update mode. Connected now: %s. %s"
                          % (", ".join(d.text for d in devices) or "none", NOT_WRITTEN))
    ident = model.Identity()
    ident.unit, ident.radio_id, ident.label = unit, entry.get("radio_id"), entry.get("label")
    ident.in_roster, ident.roster_variant = True, entry.get("variant")
    return Ticket(package, ident, devices[0].usb_port, None, None, port=port)


def install_ticket(package, variant, name, backup_folder, usb_port):
    """Step 1 of a first install, after oem.take(): the radio has the firmware
    of its manufacturer, so it has no Hardware ID yet and no Radio Profile.
    `variant` is the radio type that the operator selected."""
    if package.variant != variant:
        raise UpdateError("Wrong firmware. This update package is for %s radios. You selected a %s radio. %s"
                          % (WORDS[package.variant], WORDS.get(variant, "?"), NOT_WRITTEN))
    ident = model.Identity()
    ident.label, ident.roster_variant = name, variant
    return Ticket(package, ident, usb_port, backup_folder, None, install={"variant": variant, "name": name})


def _installed(ticket, ident, link, rules):
    """Step 4 of a first install: the radio answers with the Sentinel6 firmware
    for the first time. Its factory data goes into the backup, and it gets its
    Radio Profile with the mark "no codeplug yet". Returns its identity."""
    if not ident.unit:
        raise UpdateError("Unable to read the factory data of this radio. The radio cannot be identified. "
                          "The firmware was written to the radio.")
    registers = rules.factory_data(link) if rules.factory_data else None
    try:
        if registers and ticket.backup_folder:
            oem.add_factory_data(ticket.backup_folder, registers, ident.unit, ticket.package.text,
                                     ticket.install["variant"])
        elif ticket.backup_folder and rules.kind == model.CABLE:
            stockbackup.add_unit(ticket.backup_folder, ident.unit, ticket.package.text)
        if not ident.in_roster:
            ident.radio_id = None           # the radio holds the data of the other firmware there
            roster.add(ident, ticket.install["variant"], ticket.install["name"])
        roster.set_first_install(ident.unit, True)
    except (OSError, ValueError, oem.OemError, stockbackup.StockBackupError) as e:
        raise UpdateError("The firmware was written to the radio. The Radio Profile was not saved: %s" % e)
    return roster.check(rules.identify(link), roster.load())


def _not_the_selected_radio(ticket, ident):
    """After a Recover the radio is not the radio of the selected Radio Profile."""
    text = ("The radio that was updated is not radio %s. Its Hardware ID is %s. "
            % (ticket.identity.radio_id, ident.unit))
    wanted = WORDS[ticket.package.variant]
    if not ident.in_roster:
        return text + ("This radio has no Radio Profile. Do not transmit until you are sure that it is a %s radio."
                       % wanted)
    if ident.roster_variant != ticket.package.variant:
        actual = WORDS.get(ident.roster_variant, "?")
        return text + ("Wrong firmware. This radio is a %s radio. It has the %s firmware. Do not transmit. "
                       "Update the radio with the %s firmware." % (actual, wanted, actual))
    return text + "The firmware is of the correct type for this radio (%s)." % wanted


def unit_of(device, rules, open_link=None, lock=None):
    """The Hardware ID of a radio in normal mode. Used while step 2 waits: a
    radio that is in normal mode again must be the radio of the ticket."""
    open_link = _link_for(rules, open_link)
    if lock:
        lock.acquire()
    try:
        with open_link(device.port) as link:
            return rules.identify(link).unit
    except oglink.LinkError as e:
        raise UpdateError("%s %s" % (e, NOT_WRITTEN))
    finally:
        if lock:
            lock.release()


def find(ticket, scan):
    """Step 2. The radio in Firmware Update mode, or None while it is not there
    yet. Raises if what is connected cannot be the radio of the ticket."""
    devices = scan.devices
    waiting = [d for d in devices if d.kind == model.TYT_DOWNLOAD]
    if not waiting:
        return None
    if len(devices) != 1:
        raise UpdateError("Connect one radio only. " + NOT_WRITTEN)
    device = waiting[0]
    if ticket.usb_port and device.usb_port and device.usb_port != ticket.usb_port:
        raise UpdateError("The radio in Firmware Update mode is not on the USB port of radio %s. "
                          "Connect the radio to the same USB port. %s" % (ticket.identity.radio_id, NOT_WRITTEN))
    return device


def not_this_radio(ident):
    return ("This radio is not radio %s. Select the Radio Profile of the connected radio. %s"
            % (ident.label or ident.radio_id or ident.unit, NOT_WRITTEN))


def send(ticket, progress=None, log=None, open_update_link=None, unit_block=None, **timing):
    """Step 3. Erase and write the firmware of the package. `unit_block`: the
    a2 07 block (hex) that the radio's loader must give first (a Recover of a
    radio with a Pre-S6 Backup); None: no check."""
    open_update_link = open_update_link or fwlink.UpdateLink
    if not ticket.package.complete:                 # never send firmware that has no voice codec
        raise UpdateError("The firmware has no voice codec. " + NOT_WRITTEN)
    try:
        with open_update_link(ticket.usb_port) as link:
            if unit_block:
                if fwlink.identify(link) != unit_block:
                    raise UpdateError(not_this_radio(ticket.identity))
            return fwlink.send(link, ticket.package.data, progress, log, started=bool(unit_block), **timing)
    except fwlink.UpdateLinkError as e:
        if e.firmware_incomplete:
            raise UpdateError(
                "Update failed. %s The radio has no complete firmware and does not start in normal mode. "
                "Put the radio in Firmware Update mode and update it again." % e, True)
        raise UpdateError("%s The firmware in the radio was not changed." % e)


def send_cable(ticket, port, progress=None, log=None, open_loader_link=None):
    """Step 3 for a radio on a programming cable (DM32): the update loader of its maker. The loader
    cannot be asked first what it is (it answers one time for each power-on), so there is no find():
    the operator starts Firmware Update mode, and this begins with the loader's own first step. The
    loader's name must be that of the package's Radio Type. The radio starts the new firmware by itself."""
    from . import loaderlink, radio_types
    radio = radio_types.TYPES[ticket.package.variant]
    if radio.link != radio_types.CABLE or not radio.loader:
        raise UpdateError("This update package is not for a radio on a programming cable. " + NOT_WRITTEN)
    if not ticket.package.complete:                 # never send firmware that has no voice codec
        raise UpdateError("The firmware has no voice codec. " + NOT_WRITTEN)
    try:
        with (open_loader_link or loaderlink.LoaderLink)(port) as link:
            return loaderlink.send(link, ticket.package.data, radio.loader, radio.limit, progress, log)
    except fwlink.UpdateLinkError as e:
        if e.firmware_incomplete:
            raise UpdateError(
                "Update failed. %s The radio has no complete firmware and does not start in normal mode. "
                "Put the radio in Firmware Update mode and update it again." % e, True)
        error = UpdateError("%s The firmware in the radio was not changed." % e)
        error.not_in_mode = isinstance(e, loaderlink.NotInMode)
        raise error


def confirm(ticket, radios, rules, progress=None, scan=usbscan.scan, open_link=None, lock=None):
    """Step 4. After the radio is on again in normal mode: verify the update."""
    open_link = _link_for(rules, open_link)
    package = ticket.package
    device = _one_normal(scan(), rules.kind)
    if lock:
        lock.acquire()
    link = None
    try:
        with open_link(device.port) as link:
            ident = roster.check(rules.identify(link), radios)
            link.start_session()
            if ticket.install is not None:
                pass                        # its Radio Profile is made below, after the firmware is checked
            elif ident.unit != ticket.identity.unit:
                if ticket.recover:
                    raise UpdateError(_not_the_selected_radio(ticket, ident))
                raise UpdateError("This radio is not radio %s. Connect the radio that was updated."
                                  % ticket.identity.radio_id)
            m = package.manifest
            if (ident.firmware_built, ident.firmware_revision) != (m["built"], m["revision"]):
                raise UpdateError("Verification failed. The radio does not report the firmware of the "
                                  "update package. Update the radio again.")
            if ticket.install is not None:
                # After the check of the firmware: a radio that has another firmware gets no
                # Radio Profile and no mark "no codeplug yet" from this install (review, 1.3.12).
                if progress:
                    progress(0, 1, "Reading the factory data")
                ident = _installed(ticket, ident, link, rules)
            if ident.variant_firmware != package.variant or ident.variants_agree is not True:
                raise UpdateError("Verification failed. The Firmware Type of the radio is not %s."
                                  % WORDS[package.variant])
            after = bytearray()
            while not ticket.recover and len(after) < rules.size:
                n = min(oglink.CHUNK, rules.size - len(after))
                after += link.read(oglink.AREA_FLASH, len(after), n)
                if progress:
                    progress(len(after), rules.size, "Verifying codeplug")
    except oglink.LinkError as e:
        raise UpdateError("Verification failed. %s" % oglink.stopped(e, link))
    except UpdateError as e:
        raise oglink.add_state(e, link)
    finally:
        if lock:
            lock.release()
    outcome = Outcome(identity=ident, installed=ticket.install is not None, out_of_service=link.session)
    if ticket.recover:
        outcome.compared = False
    else:
        outcome.changed = gate.blocks_that_differ(ticket.before, bytes(after))
    return outcome
