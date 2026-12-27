# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The step window: the guided firmware update in the window. The same window
shows Install, Restore to OEM Firmware, Recover and Write, each with its own steps.
Step 1 is Confirm: the question before the change, with Cancel and the command
button.

It shows the steps, the instruction for the step in progress, and the
result. The sequence itself is s6cps.actions.update_run or recover_run, the
same ones the command line uses; this file only draws it.
"""

import html
import threading

from .. import actions
from ..core import oglink, paths, radio_types
from . import words
from .qt import Qt, QtCore, QtGui, QtWidgets, Signal
from .widgets import Toggle, label, question_box, table, trash_icon

WAITS = ("turn_on", "mode", "normal", "again")          # the stages that wait for the operator
# Cancel is shown only in a stage that it can stop at once and with no harm: the waits, and each stage before
# the first write to the radio. In all other stages there is no Cancel, and Esc and the X do nothing.
NOT_WRITTEN_YET = ("backup", "check", "read", "compare", "mode")
WRITES = ("send", "write")


class FirmwareWorker(QtCore.QThread):
    """Check for New Firmware and Get Firmware use the Internet: off the window's thread."""
    done = Signal(object)
    failed = Signal(str)

    def __init__(self, job):
        super().__init__()
        self.job = job

    def run(self):
        try:
            self.done.emit(self.job())
        except actions.ActionError as e:
            self.failed.emit(str(e))
        except Exception as e:
            self.failed.emit("Program error: %r." % e)


class FirmwareDialog(QtWidgets.QDialog):
    """The firmware list: the operator selects the firmware for Update Firmware
    or Recover. `variant`: only the firmware for this Radio Type is in the list
    (None: all). After exec(), `package` is the selected update package."""

    def __init__(self, parent, title, variant, ident, colours):
        super().__init__(parent)
        self.setWindowTitle(title)
        self.resize(680, 420)
        self.variant, self.ident, self.colours = variant, ident, colours
        self.package, self.items, self.view, self.worker = None, [], None, None
        self.trash = []                     # the trash can of each row with added firmware
        self.changed = False                # the connected radio changed while the list was open
        self.working = False                # Check for New Firmware or Get Firmware is in progress
        layout = QtWidgets.QVBoxLayout(self)
        layout.setSpacing(8)
        if ident is not None:
            header = label(words.firmware_for(ident))
            header.setStyleSheet("font-weight: bold;")
            layout.addWidget(header)
        self.note = label("", "note", wrap=True)
        layout.addWidget(self.note)
        self.holder = QtWidgets.QVBoxLayout()
        layout.addLayout(self.holder, 1)
        self.message = label(wrap=True)
        self.message.setVisible(False)
        layout.addWidget(self.message)
        row = QtWidgets.QHBoxLayout()
        self.check_button = QtWidgets.QPushButton(words.FIRMWARE_CHECK)
        self.check_button.setToolTip("<qt>Looks on the Internet for new firmware from Sentinel6 Systems. "
                                     "This uses the Internet. No data is written to a radio.</qt>")
        self.import_button = QtWidgets.QPushButton(words.FIRMWARE_IMPORT)
        self.import_button.setToolTip("<qt>Adds the firmware of an update package file (.s6fw) to the list.</qt>")
        self.cancel_button = QtWidgets.QPushButton("Cancel")
        self.ok_button = QtWidgets.QPushButton("Select")
        self.ok_button.setObjectName("primary")
        self.ok_button.setDefault(True)
        self.check_button.clicked.connect(lambda checked=False: self.check())
        self.import_button.clicked.connect(lambda checked=False: self.import_file())
        self.cancel_button.clicked.connect(self.reject)
        self.ok_button.clicked.connect(self.accept)
        row.addWidget(self.check_button)
        row.addWidget(self.import_button)
        row.addStretch(1)
        row.addWidget(self.cancel_button)
        row.addWidget(self.ok_button)
        layout.addLayout(row)
        # The Delete key: a shortcut of the window, so that the list does not take the key for itself.
        self.delete_key = QtGui.QShortcut(QtGui.QKeySequence(Qt.Key.Key_Delete), self)
        self.delete_key.activated.connect(self.remove_selected)
        self.refresh()

    def say(self, text, problem=False):
        self.message.setText(text or "")
        self.message.setVisible(bool(text))
        self.message.setStyleSheet("color: %s;" % self.colours["RED" if problem else "DIM"])

    def refresh(self, select=None):
        """`select`: the Item to select; else the newest."""
        self.items = actions.firmware_list(self.variant)
        while self.holder.count():
            gone = self.holder.takeAt(0).widget()
            if gone is not None:
                gone.deleteLater()
        rows = [row + ("",) for row in words.firmware_rows(self.items, self.ident)]
        self.view = table(words.FIRMWARE_COLUMNS + [""], rows, 2)       # the last column: the trash can
        self.view.itemDoubleClicked.connect(lambda item: self.accept())
        self.trash = []
        for n, item in enumerate(self.items):
            if not item.included:                   # firmware that came with the software has no trash can
                self.view.setCellWidget(n, len(words.FIRMWARE_COLUMNS), self.trash_button(item))
        self.holder.addWidget(self.view)
        keys = [i.key for i in self.items]
        if self.items:
            self.view.selectRow(keys.index(select.key) if select is not None and select.key in keys else 0)
        self.note.setText(words.firmware_note(self.variant, len(self.items)))
        self.ok_button.setEnabled(bool(self.items))

    def trash_button(self, item):
        """The red trash can of one row: it takes that firmware out of the list."""
        button = QtWidgets.QToolButton()
        button.setIcon(trash_icon(self.colours["RED"], 24))
        button.setIconSize(QtCore.QSize(24, 24))
        # No frame and no padding: the padding of a normal button left the picture only a few pixels.
        button.setStyleSheet("QToolButton { border: none; background: transparent; padding: 0; margin: 0; "
                             "min-height: 0; }")
        button.setAutoRaise(True)
        button.setToolTip(words.FIRMWARE_REMOVE_TIP)
        button.setAccessibleName(words.FIRMWARE_REMOVE_TIP)
        button.setCursor(Qt.CursorShape.PointingHandCursor)
        button.setEnabled(not self.working)
        button.clicked.connect(lambda checked=False: self.remove(item))
        self.trash.append(button)
        return button

    def selected(self):
        """The Item of the selected row, or None."""
        row = self.view.currentRow() if self.view is not None else -1
        return self.items[row] if 0 <= row < len(self.items) else None

    def busy(self, on):
        self.working = on
        for button in [self.check_button, self.import_button, self.ok_button] + self.trash:
            button.setEnabled(not on)
        self.cancel_button.setVisible(not on)       # a file that is being received is completed first
        if not on:
            self.ok_button.setEnabled(bool(self.items))

    def remove_selected(self):
        """The Delete key: the same as the trash can of the selected row."""
        self.remove(self.selected())

    def remove_box(self, item):
        """The question before a firmware goes out of the list. Returns (box, Remove from List, Cancel)."""
        return question_box(self, words.FIRMWARE_LIST_TITLE, words.firmware_remove_question(item),
                            [words.FIRMWARE_REMOVE_KEEPS], words.FIRMWARE_REMOVE_GO)

    def remove(self, item):
        """Take one added firmware out of the list, after a question."""
        if self.working or self.worker is not None or item is None or item.included:
            return
        box, _, no = self.remove_box(item)
        no.setFocus()
        if not box.exec() or self.changed:          # Cancel, or the list closed for a radio that changed
            return
        try:
            actions.firmware_remove(item)
        except actions.ActionError as e:
            self.say(str(e), True)
            return
        self.refresh()
        self.say(words.firmware_removed(item))

    def start(self, job, then):
        self.busy(True)
        self.worker = FirmwareWorker(job)
        self.worker.done.connect(then)
        self.worker.failed.connect(lambda text: self.say(text, True))
        self.worker.finished.connect(self.ended)
        self.worker.start()

    def ended(self):
        self.worker.deleteLater()
        self.worker = None
        self.busy(False)
        if self.changed:
            super().reject()

    def radio_changed(self):
        """The radio that this list is for is not connected now: close the list.
        A file that is being received from the Internet is completed first."""
        self.changed = True
        if self.worker is None:
            super().reject()

    def check(self):
        self.say(words.FIRMWARE_LOOKING)
        self.start(actions.firmware_check, self.checked)

    def checked(self, entries):
        mine = [e for e in entries if self.variant in (None, e["variant"])]
        if not mine:
            self.say(words.FIRMWARE_NONE_NEW)
            return
        self.say("")
        headline, explanation, go = words.firmware_found(mine)
        box, _, _ = question_box(self, words.FIRMWARE_CHECK, headline, words.sentences(explanation), go)
        if box.exec() != QtWidgets.QDialog.DialogCode.Accepted:
            return
        self.say("Getting the firmware...")
        # The check is ended here; the worker for it is removed before the next one starts.
        QtCore.QTimer.singleShot(0, lambda: self.start(lambda: actions.firmware_get(mine), self.got))

    def got(self, items):
        self.refresh(items[0] if items else None)
        n = len(items)
        self.say("%d firmware version%s added to the list." % (n, "" if n == 1 else "s"))

    def import_file(self):
        path, _ = QtWidgets.QFileDialog.getOpenFileName(
            self, "Import Firmware", str(paths.home()), "Update package (*.s6fw)")
        if not path:
            return
        try:
            item = actions.firmware_import(path)
        except actions.ActionError as e:
            self.say(str(e), True)
            return
        if self.variant and item.package.variant != self.variant:
            self.refresh()
            self.say("%s is in the list of firmware now. It is for a %s radio, so it is not in this list."
                     % (item.package.text, words.RADIO_TYPE[item.package.variant]))
            return
        self.refresh(item)
        self.say("%s is in the list." % item.package.text)

    def accept(self):
        row = self.view.currentRow() if self.view is not None else -1
        if self.worker or not 0 <= row < len(self.items):
            return
        self.package = self.items[row].package
        super().accept()

    def reject(self):
        if self.worker is None:             # a file from the Internet is being received: wait for it
            super().reject()


class CodecDialog(QtWidgets.QDialog):
    """Asks for the voice codec file of an update package that has no codec:
    Get from the Internet, or Select File. After exec(), `package` is the
    update package with its voice codec, or None."""

    def __init__(self, parent, title, package, colours):
        super().__init__(parent)
        self.setWindowTitle(title)
        self.setMinimumWidth(520)
        self.source, self.colours, self.package, self.worker = package, colours, None, None
        sources = actions.codec_sources(package)
        layout = QtWidgets.QVBoxLayout(self)
        layout.setSpacing(10)
        layout.addWidget(label(words.CODEC_TITLE.upper(), "section"))
        layout.addWidget(label(words.codec_question(sources), wrap=True))
        self.message = label(wrap=True)
        self.message.setVisible(False)
        layout.addWidget(self.message)
        row = QtWidgets.QHBoxLayout()
        self.get_button = QtWidgets.QPushButton(words.CODEC_GET)
        self.get_button.setToolTip("<qt>Gets the file from the site that the text names. This uses the Internet. "
                                   "The file is used only if it is the correct file.</qt>")
        self.get_button.setVisible(bool(sources))
        self.get_button.setObjectName("primary")
        self.file_button = QtWidgets.QPushButton(words.CODEC_SELECT)
        self.file_button.setToolTip("<qt>Uses a file on this computer: the firmware file of the radio "
                                    "manufacturer, or the zip file that holds it.</qt>")
        self.cancel_button = QtWidgets.QPushButton("Cancel")
        self.get_button.clicked.connect(lambda checked=False: self.get())
        self.file_button.clicked.connect(lambda checked=False: self.select_file())
        self.cancel_button.clicked.connect(self.reject)
        row.addStretch(1)
        row.addWidget(self.cancel_button)
        row.addWidget(self.file_button)
        row.addWidget(self.get_button)
        layout.addLayout(row)

    def say(self, text, problem=False):
        self.message.setText(text or "")
        self.message.setVisible(bool(text))
        self.message.setStyleSheet("color: %s;" % self.colours["RED" if problem else "DIM"])

    def busy(self, on):
        for button in (self.get_button, self.file_button):
            button.setEnabled(not on)
        self.cancel_button.setVisible(not on)       # a file that is being received is completed first

    def get(self):
        self.say("Getting the voice codec file...")
        self.busy(True)
        self.worker = FirmwareWorker(lambda: actions.codec_get(self.source))
        self.worker.done.connect(self.ready)
        self.worker.failed.connect(lambda text: self.say(text, True))
        self.worker.finished.connect(self.ended)
        self.worker.start()

    def ended(self):
        self.worker.deleteLater()
        self.worker = None
        self.busy(False)
        if self.package is not None:
            self.accept()

    def ready(self, package):
        self.package = package

    def select_file(self):
        name, _ = QtWidgets.QFileDialog.getOpenFileName(
            self, words.CODEC_TITLE, str(paths.home()), "Firmware file or zip file (*.bin *.zip);;All files (*)")
        if not name:
            return
        try:
            self.package = actions.codec_file(self.source, name)
        except actions.ActionError as e:
            self.say(str(e), True)
            return
        self.accept()

    def reject(self):
        if self.worker is None:             # a file from the Internet is being received: wait for it
            super().reject()


class ModelDialog(QtWidgets.QDialog):
    """Help > Check for a Newer Magnetic Model: looks on the Internet at once. Select File uses
    a model on this computer."""

    def __init__(self, parent, colours):
        super().__init__(parent)
        self.setWindowTitle(words.MODEL_COMMAND)
        self.setMinimumWidth(520)
        self.colours, self.worker = colours, None
        layout = QtWidgets.QVBoxLayout(self)
        layout.setSpacing(10)
        self.message = label(wrap=True)
        self.message.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        layout.addWidget(self.message)
        row = QtWidgets.QHBoxLayout()
        self.file_button = QtWidgets.QPushButton(words.CODEC_SELECT)
        self.close_button = QtWidgets.QPushButton("Close")
        self.file_button.clicked.connect(lambda checked=False: self.select_file())
        self.close_button.clicked.connect(self.reject)
        row.addStretch(1)
        row.addWidget(self.file_button)
        row.addWidget(self.close_button)
        layout.addLayout(row)
        self.say(words.MODEL_LOOKING)
        self.busy(True)
        self.worker = FirmwareWorker(actions.model_check)
        self.worker.done.connect(lambda text: self.say(text))
        self.worker.failed.connect(lambda text: self.say(text, True))
        self.worker.finished.connect(self.ended)
        self.worker.start()

    def say(self, text, problem=False):
        self.message.setText(text or "")
        self.message.setStyleSheet("color: %s;" % self.colours["RED" if problem else "DIM"])

    def busy(self, on):
        for button in (self.file_button, self.close_button):
            button.setEnabled(not on)

    def ended(self):
        self.worker.deleteLater()
        self.worker = None
        self.busy(False)

    def select_file(self):
        name, _ = QtWidgets.QFileDialog.getOpenFileName(
            self, words.MODEL_COMMAND, str(paths.home()), "World Magnetic Model (*.zip *.COF *.cof);;All files (*)")
        if not name:
            return
        try:
            self.say(actions.model_file(name))
        except actions.ActionError as e:
            self.say(str(e), True)

    def reject(self):
        if self.worker is None:             # the Internet is being asked: wait for it
            super().reject()


class UpdateWorker(QtCore.QThread):
    """The guided update, off the window's thread."""
    stage = Signal(str)
    progress = Signal(int, int, str)
    done = Signal(object)               # the lines of the result
    failed = Signal(str)
    canceled = Signal(str)              # the operator clicked Cancel: not a fault

    def __init__(self, sequence, outcome_text=None, first=None):
        super().__init__()
        self.at, self.wrote = first, False      # the stage now; a write to the radio started
        self.lock = threading.Lock()            # a click on Cancel and the start of a stage, one after the other
        self.sequence = sequence            # sequence(stage, progress, canceled) -> (ticket, outcome)
        self.outcome_text = outcome_text or words.update_outcome
        self.cancel = threading.Event()
        self.ticket = None                  # what the steps established so far

    def can_cancel(self):
        return self.at in WAITS or (self.at in NOT_WRITTEN_YET and not self.wrote)

    def stop(self):
        """Cancel. False: a stage started that cannot be stopped, and the click has no effect."""
        with self.lock:
            if self.can_cancel():
                self.cancel.set()
            return self.cancel.is_set()

    def look(self):
        """Stop here if Cancel was clicked and nothing is written yet. The waits look for themselves."""
        if self.cancel.is_set() and self.at in NOT_WRITTEN_YET:
            raise oglink.Canceled(words.CANCELED)

    def nap(self, seconds):
        """The pauses of the steps: Cancel ends them."""
        self.cancel.wait(seconds)

    def tell(self, name, ticket):
        with self.lock:
            self.look()
            self.at, self.wrote = name, self.wrote or name in WRITES
            if not self.can_cancel():
                self.cancel.clear()             # clicked when the radio was found already: the steps go on
        if ticket is not None:
            self.ticket = ticket
        self.stage.emit(name)

    def on_step(self, done, total, text):
        self.look()
        self.progress.emit(done, total, text)

    def run(self):
        try:
            ticket, outcome = self.sequence(self.tell, self.on_step, self.cancel.is_set)
        except (actions.ActionError, oglink.Canceled) as e:
            (self.canceled if self.cancel.is_set() else self.failed).emit(str(e))
        except Exception as e:
            self.failed.emit("Program error: %r." % e)
        else:
            self.done.emit(self.outcome_text(ticket, outcome))


class UpdateDialog(QtWidgets.QDialog):
    def __init__(self, parent, package, radio_name, colours, recover_unit=None, install=None, restore=None,
                 finish=False, confirm=None, still_ok=None, write=None, about=None, options=()):
        """`recover_unit`: the Hardware ID of the selected Radio Profile, for a
        Recover; None for an update of an identified radio. `install`: (Radio
        Type, Radio Name) for a first install on a radio with TYT firmware.
        `restore`: Restore to OEM Firmware, ("run", Pre-S6 Backup folder, TytFile),
        ("fresh", TytFile) for Factory Defaults, or ("resume", Hardware ID, fresh;
        for a radio on a programming cable also its Radio Type, if its firmware was
        sent, and the maker's file or None);
        `package` is then None. `finish`: steps 4 and 5 of an install that stopped
        after its firmware was sent (actions.install_finish).

        `confirm`: (headline, lines, command button) for step 1, Confirm. The
        steps start only after a click on the command button; Cancel at step 1
        closes the window and nothing changes. `still_ok()`: asked at that
        click; a text (the reason not to go on) or None. `write`: (sequence,
        outcome_text) of a Write; the steps are words.WRITE_STEPS. `about`: the
        line under the title, in place of the one from the package. `options`: the
        switches of step 1, each (text, on, describe, turn): describe() gives
        (the line under it, True if it can be used), and turn(on) gives the new
        `confirm`."""
        super().__init__(parent)
        self.colours = colours
        self.current = None
        self.successful = False
        self.install = install is not None or finish
        self.restore = restore is not None
        self.fresh = restore is not None and (restore[0] == "fresh" or (restore[0] == "resume" and restore[2]))
        outcome_text = None
        self.stage_text = None              # the texts of the steps, if not the ones of a firmware update
        self.on_cable = False               # a Recover or a Restore to OEM Firmware for a radio on a programming cable
        self.cable_install = False          # an install for a radio on a programming cable
        self.skip_marks = write is not None     # steps that did not run get "–" (a Write that sends nothing)
        tyt = restore[2] if restore and restore[0] == "run" else restore[1] if restore and restore[0] == "fresh" else None
        if write is not None:
            sequence, outcome_text = write
            self.names, self.step_of, first = words.WRITE_STEPS, words.WRITE_STEP_OF, "check"
            self.stage_text = words.write_stage_text
            self.setWindowTitle(words.WRITE_TITLE)
        elif restore is not None:
            variant = tyt.variant if tyt else restore[3] if len(restore) > 3 else None
            self.on_cable = words.on_cable(variant)
            self.maker = words.maker_of(variant)
            self.names = words.restore_steps(variant, self.fresh)
            self.step_of = words.RESTORE_TYT_STEP_OF
            if self.on_cable:               # the operator turns the radio off and on: a part of this step
                self.step_of = dict(self.step_of, turn_on=self.step_of["write"])
            if restore[0] in ("run", "fresh"):
                first = "backup"
                folder = restore[1] if restore[0] == "run" else None
                if self.on_cable:
                    sequence = lambda stage, progress, canceled: actions.restore_cable_run(
                        folder, tyt, stage, progress, canceled, pause=self.nap, started=self.mode_is_on)
                else:
                    sequence = lambda stage, progress, canceled: actions.restore_tyt_run(
                        folder, tyt, stage, progress, canceled, pause=self.nap)
            elif self.on_cable:             # ("resume", Hardware ID, fresh, Radio Type, sent, the maker's file or None)
                first = "turn_on" if restore[4] else "mode"
                sequence = lambda stage, progress, canceled: actions.restore_cable_resume(
                    restore[1], restore[5], stage, progress, canceled, pause=self.nap, started=self.mode_is_on)
            else:
                first = "write"
                sequence = lambda stage, progress, canceled: actions.restore_tyt_resume(restore[1], stage, progress)
            outcome_text = words.restore_tyt_outcome
            self.setWindowTitle(words.RESTORE_TYT_TITLE)
        elif finish:
            self.names, self.step_of, first = words.INSTALL_STEPS, words.INSTALL_STEP_OF, "normal"
            if finish == "send":                # a radio on a cable whose transfer stopped: it is sent again
                self.cable_install, first = True, "mode"
            sequence = lambda stage, progress, canceled: actions.install_finish(
                stage, progress, canceled, started=self.mode_is_on, pause=self.nap)
            self.setWindowTitle(words.INSTALL_TITLE)
        elif install is not None:
            self.names, self.step_of, first = words.INSTALL_STEPS, words.INSTALL_STEP_OF, "backup"
            if radio_types.TYPES[install[0]].link == radio_types.CABLE:
                self.cable_install, first = True, "turn_on"
                self.step_of = dict(self.step_of, turn_on=self.step_of["backup"])
                sequence = lambda stage, progress, canceled: actions.install_run_cable(
                    package, install[1], stage, progress, canceled, started=self.mode_is_on,
                    radio_id=install[2], pause=self.nap)
            else:
                sequence = lambda stage, progress, canceled: actions.install_run(
                    package, install[0], install[1], stage, progress, canceled, radio_id=install[2],
                    pause=self.nap)
            self.setWindowTitle(words.INSTALL_TITLE)
        elif recover_unit is None:
            self.names, self.step_of, first = words.UPDATE_STEPS, words.UPDATE_STEP_OF, "backup"
            sequence = lambda stage, progress, canceled: actions.update_run(
                package, stage, progress, canceled, started=self.mode_is_on, pause=self.nap)
            self.setWindowTitle(words.UPDATE_TITLE)
        else:
            self.names, self.step_of, first = words.RECOVER_STEPS, words.RECOVER_STEP_OF, "send"
            if package is not None and radio_types.TYPES[package.variant].link == radio_types.CABLE:
                self.names, self.step_of, first = words.RECOVER_CABLE_STEPS, words.RECOVER_CABLE_STEP_OF, "mode"
                self.on_cable = True
            sequence = lambda stage, progress, canceled: actions.recover_run(
                package, recover_unit, stage, progress, canceled, started=self.mode_is_on, pause=self.nap)
            self.setWindowTitle(words.RECOVER_TITLE)
        self.recover = recover_unit is not None
        self.mode_started = threading.Event()   # a radio on a cable: the operator clicked Continue
        self.done_before = set()            # a stopped install or restore that goes on: the steps it did
        self.reached = set()                # the steps that started
        self.failed_at = None
        self.canceled_at = None
        if confirm is not None:
            if finish or (restore is not None and restore[0] == "resume"):
                self.done_before = set(range(1, self.step_of[first] + 1))
            self.names = (words.CONFIRM_STEP,) + tuple(self.names)
            self.step_of = dict({k: v + 1 for k, v in self.step_of.items()}, confirm=0)
        self.confirm, self.still_ok = confirm, still_ok
        self.sequence, self.outcome_text, self.first = sequence, outcome_text, first
        self.worker = None
        self.setMinimumWidth(560)
        layout = QtWidgets.QVBoxLayout(self)
        layout.setSpacing(12)

        title = QtWidgets.QLabel(words.sentence(radio_name))
        title.setObjectName("appName")
        about = QtWidgets.QLabel(about if about is not None else
                                 words.package_text(package) if package is not None else
                                 "%s, %s" % (words.sentence(words.firmware_name(tyt)), words.RADIO_TYPE[tyt.variant])
                                 if tyt is not None else "")
        about.setObjectName("note")
        layout.addWidget(title)
        layout.addWidget(about)

        # The steps in a column on the left (7 step names do not fit in
        # one row); the text and the progress of the current step on the right.
        body = QtWidgets.QHBoxLayout()
        body.setSpacing(24)
        column = QtWidgets.QVBoxLayout()
        column.setSpacing(10)
        self.steps = []
        for n, name in enumerate(self.names, 1):
            step = QtWidgets.QLabel(self.step_text(n, name, ""))
            bold = step.font()                      # the widest look of the step: bold, with a mark
            bold.setWeight(QtGui.QFont.Weight.DemiBold)
            step.setMinimumWidth(QtGui.QFontMetrics(bold).horizontalAdvance(self.step_text(n, name, "✓")) + 12)
            self.steps.append(step)
            column.addWidget(step)
        column.addStretch(1)
        body.addLayout(column)
        line = QtWidgets.QFrame()
        line.setFrameShape(QtWidgets.QFrame.Shape.VLine)
        line.setStyleSheet("color: %s;" % colours["EDGE"])
        body.addWidget(line)

        right = QtWidgets.QVBoxLayout()
        right.setSpacing(12)
        self.text = QtWidgets.QLabel()
        self.text.setWordWrap(True)
        self.text.setMinimumHeight(200)
        self.text.setMinimumWidth(420)
        self.text.setAlignment(Qt.AlignmentFlag.AlignTop | Qt.AlignmentFlag.AlignLeft)
        right.addWidget(self.text, 1)

        self.options = QtWidgets.QWidget()      # at step 1 only
        switches = QtWidgets.QVBoxLayout(self.options)
        switches.setContentsMargins(0, 0, 0, 0)
        switches.setSpacing(2)
        self.switches = []
        for text, on, describe, turn in options:
            switch = Toggle(text, lambda: self.colours)
            switch.setChecked(on)
            note = QtWidgets.QLabel()
            note.setObjectName("note")
            note.setWordWrap(True)
            note.setContentsMargins(Toggle.TRACK_W + Toggle.GAP, 0, 0, 10)
            switch.toggled.connect(lambda state, turn=turn: self.on_switch(turn, state))
            switches.addWidget(switch)
            switches.addWidget(note)
            self.switches.append((switch, note, describe))
        self.options.setVisible(False)
        right.addWidget(self.options)

        # Shown while the steps wait for Firmware Update mode and the computer is not set up.
        self.setup_row = QtWidgets.QFrame()
        self.setup_row.setObjectName("setup")
        line = QtWidgets.QHBoxLayout(self.setup_row)
        line.setContentsMargins(12, 8, 8, 8)
        line.addWidget(label(words.SETUP_NEEDED, "advice", wrap=True), 1)
        self.setup_button = QtWidgets.QPushButton(words.SETUP_TITLE)
        self.setup_button.setAutoDefault(False)
        self.setup_button.clicked.connect(lambda checked=False: self.parent().setup_computer(
            wanted=lambda: self.current == "mode" and self.worker is not None))
        line.addWidget(self.setup_button)
        self.setup_row.setVisible(False)
        right.addWidget(self.setup_row)
        self.waited = 0
        self.setup_timer = QtCore.QTimer(self)
        self.setup_timer.timeout.connect(self.look_for_setup)
        self.turn_on_timer = QtCore.QTimer(self)        # the radio was not turned on in this time
        self.turn_on_timer.setSingleShot(True)
        self.turn_on_timer.setInterval(words.CABLE_TURN_ON_SECONDS * 1000)
        self.turn_on_timer.timeout.connect(self.not_turned_on)

        self.bar = QtWidgets.QProgressBar()
        self.bar.setRange(0, 1000)
        self.bar.setTextVisible(False)
        self.bar.setFixedHeight(8)
        self.bar_text = QtWidgets.QLabel()
        self.bar_text.setObjectName("note")
        right.addWidget(self.bar)
        right.addWidget(self.bar_text)
        body.addLayout(right, 1)
        layout.addLayout(body, 1)

        # The buttons at the bottom right. At step 1: Cancel (the default, so Enter never
        # starts the change), then the command. After it: Cancel in the stages that it can stop, then Close.
        buttons = QtWidgets.QHBoxLayout()
        buttons.addStretch(1)
        self.button = QtWidgets.QPushButton("Cancel")
        self.button.clicked.connect(self.reject)
        place = self.button.sizePolicy()
        place.setRetainSizeWhenHidden(True)     # the window does not move when Cancel goes away
        self.button.setSizePolicy(place)
        buttons.addWidget(self.button)
        self.proceed = QtWidgets.QPushButton(words.CABLE_CONTINUE)     # a radio on a cable, in the mode step
        self.proceed.setAutoDefault(False)
        self.proceed.setVisible(False)
        self.proceed.clicked.connect(self.on_proceed)
        buttons.addWidget(self.proceed)
        self.go = None
        if confirm is not None:
            self.button.setObjectName("primary")
            self.button.setDefault(True)
            self.go = QtWidgets.QPushButton(confirm[2])
            self.go.setAutoDefault(False)
            if confirm[2] in words.DESTRUCTIVE:            # Recover: the red look
                self.go.setObjectName("danger")
            self.go.clicked.connect(self.on_go)
            buttons.addWidget(self.go)
        layout.addLayout(buttons)
        self.setMinimumWidth(max(560, self.minimumSizeHint().width()))      # the text is not cut at the right

        if confirm is not None:
            self.show_confirm()
        else:
            self.begin()

    def show_confirm(self):
        """Step 1: the question, on the right; nothing is sent to the radio yet."""
        headline, lines, _ = self.confirm
        self.current = "confirm"
        self.show_steps(0)
        self.text.setTextFormat(Qt.TextFormat.RichText)
        self.text.setText("<b>%s</b><br><br>%s" % (html.escape(headline),
                                                  "<br><br>".join(html.escape(line) for line in lines)))
        self.bar.setVisible(False)
        self.bar_text.setText("")
        self.options.setVisible(bool(self.switches))
        for switch, note, describe in self.switches:
            line, usable = describe()
            note.setText(line)
            switch.setEnabled(usable)
            if not usable:
                switch.blockSignals(True)
                switch.setChecked(False)
                switch.blockSignals(False)

    def on_switch(self, turn, state):
        self.confirm = turn(state)
        self.show_confirm()

    def on_go(self):
        self.options.setVisible(False)
        problem = self.still_ok() if self.still_ok else None
        if problem:                             # the radio changed while the question was open
            self.go.setVisible(False)
            self.on_failed(problem)
            self.button.setText("Close")
            return
        self.go.setVisible(False)
        self.button.setObjectName("")           # Cancel is not the highlighted button any more
        self.button.setDefault(False)
        self.button.style().unpolish(self.button)
        self.button.style().polish(self.button)
        self.reached.add(0)
        self.bar.setVisible(True)
        self.begin()

    def nap(self, seconds):
        self.worker.nap(seconds)

    def begin(self):
        self.worker = UpdateWorker(self.sequence, self.outcome_text, self.first)
        self.worker.stage.connect(self.on_stage)
        self.worker.progress.connect(self.on_progress)
        self.worker.done.connect(self.on_done)
        self.worker.failed.connect(self.on_failed)
        self.worker.canceled.connect(self.on_canceled)
        self.worker.finished.connect(self.on_finished)
        self.on_stage(self.first)
        self.worker.start()

    @staticmethod
    def step_text(number, name, mark):
        """'✓  1  Pre-S6 Backup' (done), '▸  4  Normal mode' (now), '✗  5  Update'
        (failed), '–  7  Set Clock' (did not run) or '    5  Radio Profile'."""
        return "%s  %d  %s" % (mark or "\u2007", number, name)

    def mark_of(self, n, at, all_done):
        """(mark, colour, bold) of step n while step `at` is in progress."""
        if n == self.failed_at:
            return "✗", "RED", False
        if n == self.canceled_at:
            return "–", "DIM", False
        if n in self.done_before:
            return "✓", "GREEN", False
        if all_done or n < at:
            if self.skip_marks and n not in self.reached:
                return "–", "DIM", False
            return "✓", "GREEN", False
        if n == at:
            return "▸", "TEXT", True
        return "", "DIM", False

    def show_steps(self, at, all_done=False):
        for n, step in enumerate(self.steps):
            mark, colour, bold = self.mark_of(n, at, all_done)
            step.setText(self.step_text(n + 1, self.names[n], mark))
            step.setStyleSheet("color: %s; font-weight: %d;" % (self.colours[colour], 600 if bold else 400))

    def on_stage(self, stage):
        self.current = stage
        self.reached.add(self.step_of[stage])
        self.show_steps(self.step_of[stage])
        self.text.setStyleSheet("")
        self.text.setTextFormat(Qt.TextFormat.PlainText)
        ticket = getattr(self.worker, "ticket", None)
        cable = self.cable_install or self.on_cable or getattr(ticket, "port", None) is not None    # on a programming cable
        again = getattr(ticket, "not_in_mode", False)
        if self.stage_text:
            self.text.setText(self.stage_text(stage))
        elif self.restore:
            self.text.setText(words.restore_cable_stage_text(stage, self.maker, self.fresh, again) if self.on_cable
                              else words.restore_tyt_stage_text(stage, self.fresh))
        else:
            self.text.setText(words.update_stage_text(
                stage, recover=self.recover or self.install,
                backup_folder=ticket.backup_folder if self.install and ticket is not None else None,
                install=self.install, cable=cable, again=again))
        self.proceed.setText(words.CABLE_CONTINUE)
        self.proceed.setVisible(cable and stage == "mode")
        self.proceed.setEnabled(True)
        self.setup_row.setVisible(False)
        self.waited = 0
        if stage == "mode" and self.parent() is not None and not cable:
            self.setup_timer.start(1000)
        else:
            self.setup_timer.stop()
        if stage == "turn_on" or cable and stage == "normal":
            self.turn_on_timer.start()
        else:
            self.turn_on_timer.stop()
        waiting = stage in WAITS
        self.bar.setRange(0, 0 if waiting else 1000)        # a moving bar while the operator acts
        if not waiting:
            self.bar.setValue(0)                            # not the full bar of the step before
        self.bar_text.setText(words.CABLE_WAITING if cable and waiting else
                              {"mode": "Waiting for the radio in Firmware Update mode...",
                               "normal": "Waiting for the radio in normal mode...",
                               "again": "Waiting for the radio in normal mode..."}.get(stage, ""))
        self.button.setVisible(bool(self.worker and self.worker.can_cancel() and not self.worker.cancel.is_set()))

    def not_turned_on(self):
        """The time is over. The steps still listen: a radio that is turned on now is found too."""
        if self.current not in ("turn_on", "normal") or self.worker is None or self.worker.cancel.is_set():
            return
        self.text.setText(words.CABLE_NOT_TURNED_ON)
        self.bar.setRange(0, 1000)
        self.bar.setValue(0)
        self.bar_text.setText("")
        self.proceed.setText(words.CABLE_TRY_AGAIN)
        self.proceed.setVisible(True)

    def mode_is_on(self):
        """Asked by the steps: was Continue clicked? One click counts one time: the mode step can come again."""
        clicked = self.mode_started.is_set()
        self.mode_started.clear()
        return clicked

    def on_proceed(self):
        """Continue: the operator says that the radio is in Firmware Update mode."""
        if self.current in ("turn_on", "normal"):       # Try Again
            self.on_stage(self.current)
            return
        self.proceed.setEnabled(False)
        self.mode_started.set()

    def look_for_setup(self):
        """Once a second while the steps wait. Not at once: a radio that is found starts the update."""
        self.waited += 1
        self.setup_row.setVisible(self.waited >= 3 and actions.setup_needed())
        self.setup_button.setEnabled(not getattr(self.parent(), "setup_worker", None))

    def on_progress(self, done, total, text):
        if self.current in WAITS:
            return
        self.bar.setValue(done * 1000 // max(total, 1))
        self.bar_text.setText("%s  ·  %d%%" % (text, done * 100 // max(total, 1)))

    def on_done(self, lines):
        self.successful = True
        self.show_steps(len(self.steps), all_done=True)
        self.text.setTextFormat(Qt.TextFormat.PlainText)
        self.text.setText("\n\n".join(lines))

    def on_failed(self, text):
        self.failed_at = self.step_of.get(self.current)
        if self.failed_at is not None:
            self.show_steps(self.failed_at)
        self.text.setTextFormat(Qt.TextFormat.PlainText)
        self.text.setStyleSheet("color: %s;" % self.colours["RED"])
        self.text.setText(text)

    def on_canceled(self, text):
        self.canceled_at = self.step_of.get(self.current)
        if self.canceled_at is not None:
            self.show_steps(self.canceled_at)
        self.text.setTextFormat(Qt.TextFormat.PlainText)
        self.text.setStyleSheet("")
        self.text.setText(text)

    def on_finished(self):
        self.proceed.setVisible(False)
        self.turn_on_timer.stop()
        self.setup_timer.stop()
        self.setup_row.setVisible(False)
        self.worker.deleteLater()
        self.worker = None
        self.bar.setRange(0, 1000)
        self.bar.setValue(1000 if self.successful else 0)
        self.bar.setVisible(self.successful)
        self.bar_text.setText("")
        self.button.setText("Close")
        self.button.setVisible(True)

    def reject(self):
        """Cancel, Close, Esc and the window's close button all come here."""
        if self.worker is None:
            super().reject()
        elif self.button.isVisibleTo(self):     # Cancel: the worker ends at its next look; then Close
            self.worker.stop()
            self.button.setVisible(False)
        # No Cancel button: the radio is being written, no way out.
