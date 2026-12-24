# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The write gate: the only way this program changes a radio.

Every change goes through run(), in this order, and stops at the first step
that fails:

 1. exactly one radio, on our firmware, in normal mode
 2. it is the radio the caller expects (by its fingerprint), it is remembered
    with its type, the firmware on it is a release on record and of that type
 3. the radio is read. A Restore takes a backup: read twice, compared and
    saved. A Write of the Template (keep_backup=False) reads one time and
    saves nothing
 4. the wanted contents are worked out FROM what was read by the caller's
    operation, so anything the operation does not touch stays as the radio
    has it
 5. only whole 4 KB blocks that differ are written; blocks the radio type
    marks as off limits are left alone and reported. With no backup, each
    block that will be written is read a second time and compared, because
    the unchanged bytes of such a block are written back as they were read
 6. each block is read back and compared
 7. the radio is restarted, identified again, and read once more

Without write=True the gate stops after step 5 and reports what it would do.

The writing link is private to this module on purpose: nothing else in the
program can send a write to a radio.
"""

import os
import struct
import time
from dataclasses import dataclass, field

from . import backup, model, oglink, paths, roster, usbscan

BLOCK = 4096
WRITE_CHECK_LOG_MAX = 256 * 1024    # bytes: write-check.log starts again when it is larger
# What became of Set Clock at Write (Report.clock). None: the clock was not part of this change.
CLOCK_SET = "set"                   # the radio shows the time that was sent
CLOCK_SENT = "sent"                 # sent; this firmware cannot show its time
CLOCK_DIFFERENT = "different"       # sent, and the radio shows a different time
CLOCK_NO_ANSWER = "no answer"
CLOCK_COMPUTER = "computer"         # not sent: this computer's clock shows a wrong date
CLOCK_TOLERANCE = 5                 # seconds between the time sent and the time the radio shows
PIECE = 32          # bytes of data per write request: one small USB packet, as the firmware's own tools send


class GateError(Exception):
    """A step failed. `report` says how far the gate got."""

    def __init__(self, message, report=None):
        super().__init__(message)
        self.report = report


@dataclass
class Rules:
    """What a radio type allows. The device layer supplies this."""
    size: int                       # bytes the gate may consider, from address 0
    off_limits: tuple = ()          # (start, end, why): blocks touching these are never written
    always_kept: tuple = ()         # (start, end): bytes the firmware refuses to change
    # (start, end): bytes that the radio can set by itself. Where the new data has nothing
    # there (all 0xFF) the radio keeps its bytes and they are not compared. Where the new
    # data has bytes (a Restore, or a Write that keeps what the radio has) they are written
    # and compared after the reset. A read of a block in the session can give the radio's
    # RAM copy of them, so the check of each block does not compare them.
    radio_owned: tuple = ()
    factory_data: object = None     # factory_data(link) -> the factory data of the radio, or None
    parts: object = None            # parts(link) -> backup parts; the first is the flash image
    identify: object = None         # identify(link) -> Identity
    radio_time: object = None       # radio_time(link) -> the radio's clock in UTC seconds, None if it cannot say
    kind: str = model.OUR_FIRMWARE  # how the radio is connected; model.CABLE: its port stays while it restarts


@dataclass
class Report:
    identity: object = None
    backup_folder: object = None
    to_write: list = field(default_factory=list)       # block start addresses
    left_alone: list = field(default_factory=list)     # (address, why)
    written: list = field(default_factory=list)
    writing_started: bool = False
    done: bool = False                                  # written, restarted and verified
    notes: list = field(default_factory=list)
    clock: object = None                                # one of the CLOCK_ values, after a verified write
    warnings: list = field(default_factory=list)        # what the caller found about the data it wrote
    extra: object = None                                # (address, 4 KB, name): the block outside the codeplug
    extra_written: bool = None                          # True: written and read back; False: the radio refused it


class _WriteLink(oglink.OgLink):
    """The read-only link plus the three things a write needs."""

    def _send(self, request, what):
        try:
            self.s.reset_input_buffer()
            self.s.write(request)
            self.s.flush()
        except Exception as e:
            raise oglink.LinkError("Unable to send to the radio (%s): %s" % (what, e))

    def _write_step(self, step, body, what):
        self._send(b"X" + bytes([step]) + body, what)
        reply = self._need(1, what)
        if reply == b"-":
            raise oglink.LinkError("The radio rejected the command (%s)." % what)
        if reply != b"X" or self._need(1, what) != bytes([step]):
            raise oglink.LinkError("The radio sent an incorrect reply (%s)." % what)

    def show_busy_screen(self):
        """The radio shows its programming screen and stops its own activity."""
        self._send(b"C\x00", "programming screen")
        self._need(1, "programming screen")

    def write_block(self, address, data):
        """Replace one 4 KB block: the radio loads it, takes the new bytes,
        erases the block and writes it."""
        if address % BLOCK or len(data) != BLOCK:
            raise ValueError("whole 4 KB blocks only")
        self._write_step(1, struct.pack(">L", address // BLOCK)[1:], "prepare the block at 0x%06x" % address)
        for at in range(0, BLOCK, PIECE):
            self._write_step(2, struct.pack(">LH", address + at, PIECE) + data[at:at + PIECE],
                             "send data for 0x%06x" % (address + at))
        self._write_step(3, b"", "write the block at 0x%06x" % address)

    def store_key(self, key_id, key):
        """The radio stores one 32-byte key for a Key. The radio does not say if it did."""
        if len(key) != 32:
            raise ValueError("a key has 32 bytes")
        self._send(b"C\x80" + bytes([key_id]) + bytes(key), "key")
        self._need(1, "key")

    def store_typed_key(self, key_id, type_code, key):
        """Firmware 1.3.44, 'C' 0x87: the radio stores a key with its Encryption Type (MOTOTRBO Basic,
        Vertex Enhanced Privacy). Reply ['C', 0x87, stored 1/0, key id, type]; an older firmware
        answers '-'. Either refusal is "rejected": nothing was written."""
        if len(key) != 32:
            raise ValueError("a key has 32 bytes")
        self._send(b"C\x87" + bytes([key_id, type_code]) + bytes(key), "key")
        head = self._need(1, "key")
        if head != b"C":
            raise oglink.LinkError("The radio rejected the command (key).")
        reply = self._need(4, "key")
        if reply != bytes([0x87, 1, key_id, type_code]):
            raise oglink.LinkError("The radio rejected the command (key).")

    def set_clock(self, seconds):
        """The radio sets its clock to this time: seconds since 1970, UTC. The
        radio gives the same answer to every command, so the answer proves nothing."""
        self._send(b"C\x06\x07" + struct.pack("<L", seconds), "clock")
        self._need(1, "clock")

    def restart(self, answer=True):
        """Restart without the radio saving its settings over what was written.
        `answer` False: a wiped radio that got its codeplug cleans its memory
        and restarts at this command, and it possibly sends no answer first."""
        self._send(b"C\x06\x01", "reset")
        if answer:
            self._need(1, "restart")
            return
        try:
            self._need(1, "restart")
        except oglink.LinkError:
            pass


def blocks_that_differ(a, b):
    return [at for at in range(0, len(a), BLOCK) if a[at:at + BLOCK] != b[at:at + BLOCK]]


def _one_radio(scan, kind=model.OUR_FIRMWARE):
    ours = [d for d in scan.devices if d.kind == kind]
    if len(scan.devices) != 1 or len(ours) != 1:
        raise GateError("Connect one radio only. Turn on the radio in normal mode. Connected now: %s."
                        % (", ".join(d.text for d in scan.devices) or "none"))
    return ours[0]


def _open(port):
    return _WriteLink(port, timeout=3)


WIPED_RESTART = 180         # seconds: a wiped radio cleans its memory before it comes back
WIPED_CABLE_TRIES = 60      # the same on a cable: questions, 3 seconds apart
AFTER_RESTART_TRIES = 5     # how many times the radio is asked who it is after a reset
AFTER_RESTART_PAUSE = 2.0   # seconds between 2 of those


def _wait_for_restart(old_port, scan=usbscan.scan, pause=time.sleep, seconds=40):
    """Wait until the radio has gone from USB and come back; return its device."""
    gone = False
    for _ in range(int(seconds / 0.5)):
        pause(0.5)
        ours = [d for d in scan().devices if d.kind == model.OUR_FIRMWARE]
        if not ours:
            gone = True
        elif gone:
            pause(1.5)          # let the radio finish starting before the first request
            return ours[0]
    raise GateError("The radio does not answer after the reset. Turn the radio off and on. "
                    "Then perform a Backup.")


def _set_clock(link, rules, clock, pause):
    """Set Clock at Write, after a verified write. Never raises: the write
    that came before it stays successful, whatever happens here."""
    try:
        seconds = clock()
        if seconds is None:
            return CLOCK_COMPUTER
        link.set_clock(seconds)
        pause(1.0)              # the radio finishes with the command before the operator disconnects it
        shown = rules.radio_time(link) if rules.radio_time else None
    except Exception:
        return CLOCK_NO_ANSWER
    if shown is None:
        return CLOCK_SENT
    return CLOCK_SET if abs(shown - seconds) <= CLOCK_TOLERANCE else CLOCK_DIFFERENT


def check_identity(ident, expect_unit):
    """Step 2. Raises GateError with a plain reason."""
    if ident.problems:
        raise GateError(ident.problems[0])
    if not ident.unit:
        raise GateError("Unable to read the factory data of this radio. The radio cannot be "
                        "identified. No data was written to the radio.")
    if expect_unit and ident.unit != expect_unit:
        raise GateError("This radio is not the radio that you selected. Radio ID %s is connected now. "
                        "No data was written to the radio." % ident.radio_id)
    if not ident.in_roster:
        raise GateError("This radio has no Radio Profile. Save the Radio Profile first. "
                        "No data was written to the radio.")
    if not ident.radio_type or ident.variants_agree is not True:
        raise GateError("The Firmware Type of this radio is not known. No data was written to the radio.")
    if not ident.firmware_confirmed:
        raise GateError("The firmware in this radio is not a recognized release. "
                        "No data was written to the radio.")


def run(operation, rules, radios, expect_unit=None, write=False, progress=None, backups_root=None,
        scan=usbscan.scan, open_link=_open, wait_for_restart=_wait_for_restart, lock=None, keep_backup=True,
        clock=None, pause=time.sleep, check=None, stage=None, extra=None):
    """Run one change through the gate. `operation(before) -> wanted` works on
    the bytes of the backup just taken and returns bytes of the same length.
    Returns a Report; raises GateError (carrying the report so far).

    `clock`: Set Clock at Write. A function that gives this computer's time in
    UTC seconds, or None if that clock shows a wrong date. With write=True the
    time is sent last: after the data was written and verified, or after the
    gate found that the radio has the data already. Report.clock says what
    became of it. It is a command to the radio, not a write of a block.

    `check(identity)`: a reason of the caller not to change this radio (a
    text), or None. It is asked after the gate's own checks of the radio.

    `stage(name)`: told when each step starts, for the step list of the Write
    window: "check", "read", "compare", "write", "reset", "verify", "clock".

    `extra(link, identity)`: one 4 KB block outside the codeplug to send with this change
    (the magnetic model, firmware 1.3.56), as (address, data, name), or None. It is asked
    after step 5 and never for a wiped radio. It is written after the codeplug's blocks and
    read back; if the radio refuses it, Report.extra_written is False and the change goes on:
    the block never stops a Write."""
    report = Report()

    def step(name):
        if stage:
            stage(name)

    def say(done, total, text):
        if progress:
            progress(done, total, text)

    def fail(message):
        raise GateError(message, report)

    def where():
        """Where the backup from before the write is, if this change took one."""
        return " The backup from before the write is in %s." % report.backup_folder if report.backup_folder else ""

    if lock:
        lock.acquire()
    held, usbscan.CHOICE.held = usbscan.CHOICE.held, True       # the selected radio can go away for its restart
    try:
        step("check")
        device = _one_radio(scan(), rules.kind)
        link = open_link(device.port)
        restarted = False
        try:
            # 2. the right radio, of a known type, on known firmware
            ident = report.identity = roster.check(rules.identify(link), radios)
            check_identity(ident, expect_unit)
            reason = check(ident) if check else None
            if reason:
                fail(reason)

            # A wiped radio reads as empty: no backup of it, and every block of the new data is sent.
            # What is not sent in this session is empty after the reset.
            locked = bool(getattr(ident, "locked", False))
            keep_backup = keep_backup and not locked

            # 3. what the radio holds now
            step("read")
            if keep_backup:                 # read twice, compared, saved
                result = backup.take(ident, rules.parts(link), root=backups_root, progress=say)
                report.backup_folder = result.folder
                before = result.data[result.manifest["files"][0]["name"]]
            else:                           # read one time, nothing saved
                parts = rules.parts(link)
                before = backup.read_once(parts, say)[parts[0].name]

            # 4. the wanted contents, from what the radio holds now
            step("compare")
            wanted = bytearray(operation(before))
            if len(wanted) != len(before):
                fail("The new data does not have the correct size for this radio. No data was written to the radio.")
            for start, end in rules.always_kept:
                wanted[start:end] = before[start:end]
            kept = list(rules.always_kept)              # not compared after the reset
            for start, end in rules.radio_owned:
                if locked or all(b == 0xFF for b in wanted[start:end]):
                    wanted[start:end] = before[start:end]
                    kept.append((start, end))
            in_session = tuple(rules.always_kept) + tuple(rules.radio_owned)    # not compared block by block
            wanted = bytes(wanted)

            # 5. which blocks change, and which of those are off limits
            for at in blocks_that_differ(before, wanted):
                why = next((w for s, e, w in rules.off_limits if at < e and at + BLOCK > s), None)
                if why:
                    report.left_alone.append((at, why))
                else:
                    report.to_write.append(at)
            if not keep_backup:
                for at in report.to_write:
                    if link.read(oglink.AREA_FLASH, at, BLOCK) != before[at:at + BLOCK]:
                        fail("Verification failed. 2 reads of the radio at 0x%06x are not identical. Make sure "
                             "that the programming cable is connected. Then try again. "
                             "No data was written to the radio." % at)
            if extra and not locked:
                report.extra = extra(link, ident)
            if not write or not (report.to_write or report.extra):
                if write and clock:         # the radio has the data already: the time is still sent
                    step("clock")
                    report.clock = _set_clock(link, rules, clock, pause)
                return report

            def as_sent(at, got):
                """`got` (a block read back) is the block that was sent. The bytes that the
                firmware keeps for itself are not compared: the firmware drops writes to them,
                and on a radio with no codeplug it sets them itself (0x7000)."""
                got = bytearray(got)
                for start, end in in_session:
                    lo, hi = max(start, at), min(end, at + BLOCK)
                    if lo < hi:
                        got[lo - at:hi - at] = wanted[lo:hi]
                return bytes(got) == wanted[at:at + BLOCK]

            def note_difference(at, got):
                """A block that did not read back as it was sent: which bytes differ, in the
                file write-check.log of the program's folder (B, 2026-12-15). The file gets
                addresses and counts only, no bytes of the radio: a block can hold keys, the
                Radio ID or a boot password."""
                sent = wanted[at:at + BLOCK]
                ranges, start = [], None
                for i in range(BLOCK + 1):
                    differs = i < BLOCK and i < len(got) and got[i] != sent[i]
                    if differs and start is None:
                        start = i
                    elif not differs and start is not None:
                        ranges.append((start, i))
                        start = None
                lines = ["%s  block 0x%06x: %d bytes differ" % (time.strftime("%Y-%m-%d %H:%M:%S"), at,
                                                                  sum(e - s for s, e in ranges))]
                for s, e in ranges:
                    blank = all(b == 0xFF for b in sent[s:e])
                    bits = sum(bin(a ^ b).count("1") for a, b in zip(sent[s:e], got[s:e]))
                    lines.append("  0x%06x-0x%06x  sent %s, %d bits differ"
                                 % (at + s, at + e - 1, "blank (FF)" if blank else "data", bits))
                try:
                    path = paths.home() / "write-check.log"
                    paths.make_private_dir(path.parent)
                    if path.exists() and path.stat().st_size > WRITE_CHECK_LOG_MAX:
                        path.unlink()                   # the file does not grow without limit
                    fd = os.open(str(path), os.O_WRONLY | os.O_CREAT | os.O_APPEND, 0o600)
                    with os.fdopen(fd, "a", encoding="utf-8") as f:
                        f.write("\n".join(lines) + "\n")
                except OSError:
                    pass                    # the log is a help, the Write report does not depend on it

            # 6. write each block and read it back
            step("write")
            link.show_busy_screen()
            report.writing_started = True
            total = len(report.to_write)
            for n, at in enumerate(report.to_write):
                say(n, total, "Writing radio")
                link.write_block(at, wanted[at:at + BLOCK])
                if not as_sent(at, link.read(oglink.AREA_FLASH, at, BLOCK)):
                    link.write_block(at, wanted[at:at + BLOCK])            # once more
                    got = link.read(oglink.AREA_FLASH, at, BLOCK)
                    if not as_sent(at, got):
                        note_difference(at, got)
                        fail("The data in the radio at 0x%06x is not the data that was "
                             "sent.%s" % (at, where()))
                report.written.append(at)
            if report.extra:
                at, block, _ = report.extra
                say(total, total, "Writing radio")
                try:
                    link.write_block(at, block)
                    report.extra_written = link.read(oglink.AREA_FLASH, at, BLOCK) == block
                except oglink.LinkError:
                    report.extra_written = False        # refused ('-'): nothing was written there
            step("reset")
            say(total, total, "Resetting radio")
            link.restart(answer=not locked)
            restarted = True
            if rules.kind == model.CABLE:       # the port shows nothing of the restart: the radio is asked
                link.wait_after_restart(pause, *([WIPED_CABLE_TRIES] if locked else []))
        finally:
            if report.writing_started and not restarted:    # stopped part-way: the radio leaves its
                try:                                        # programming screen, as after Write Keys
                    link.restart()
                except Exception:
                    pass
            link.close()

        # 7. restart, identify again, read once more
        if rules.kind == model.CABLE:
            pass                                # the radio answered already, on the same port
        elif locked and wait_for_restart is _wait_for_restart:
            device = _wait_for_restart(device.port, seconds=WIPED_RESTART)
        else:
            device = wait_for_restart(device.port)
        # The radio is on USB again, but it possibly does not answer yet: a radio that got its
        # first codeplug makes its settings before it answers. Ask again for a time.
        tries = AFTER_RESTART_TRIES * (4 if locked else 1)
        for attempt in range(tries):
            link = None
            try:                    # a radio that still cleans its memory is on USB and answers nothing;
                link = open_link(device.port)       # then it leaves USB for its restart
                again = rules.identify(link)
                break
            except oglink.LinkError:
                if link is not None:
                    link.close()
                if attempt == tries - 1:
                    raise
                pause(AFTER_RESTART_PAUSE)
        try:
            if again.unit != ident.unit:
                fail("After the reset, a different radio answered. Make sure that the correct radio is connected.")
            if locked and getattr(again, "locked", False):
                fail(model.NOT_ACCEPTED)
            step("verify")
            after = bytearray()
            while len(after) < len(wanted):
                after += link.read(oglink.AREA_FLASH, len(after), min(oglink.CHUNK, len(wanted) - len(after)))
                say(len(after), len(wanted), "Verifying radio")
            # The bytes that the radio kept for itself are not compared: the firmware can set
            # them at its start (a VFO out of band).
            for start, end in kept:
                after[start:end] = wanted[start:end]
            wrong = [at for at in report.written if after[at:at + BLOCK] != wanted[at:at + BLOCK]]
            for at in wrong:
                note_difference(at, bytes(after[at:at + BLOCK]))     # write-check.log: which bytes, both values
            if wrong:
                fail("After the reset, the data in the radio is not the data that was written "
                     "(%d of %d parts).%s" % (len(wrong), len(report.written), where()))
            other = [at for at in blocks_that_differ(wanted, bytes(after))
                     if at not in report.written and at not in [a for a, _ in report.left_alone]]
            if other:
                report.notes.append("During the reset, the radio changed %d other part%s of its memory (%s). "
                                    "This is normal operation of the radio."
                                    % (len(other), "" if len(other) == 1 else "s",
                                       ", ".join("0x%06x" % a for a in other[:6])))
            report.done = True
            if clock:
                step("clock")
                report.clock = _set_clock(link, rules, clock, pause)
        finally:
            link.close()
        return report
    except GateError as e:
        if e.report is None:            # from the wait for the restart: the caller must know what was written
            e.report = report
        raise
    except oglink.LinkError as e:
        raise GateError("%s%s" % (e, where() if report.writing_started
                                  else " No data was written to the radio."), report)
    except backup.BackupError as e:
        raise GateError(str(e), report)
    finally:
        usbscan.CHOICE.held = held
        if lock:
            lock.release()
