# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Help > Update Sentinel6 CPS. The window looks on the Internet at once. Update is shown only when there is a
newer version. After exec(), `updated` is True if the new version runs: the main window must then close."""

import threading
from pathlib import Path

from .. import __version__, actions
from ..core import cps_update, paths
from . import words
from .qt import QtCore, QtWidgets, Qt, Signal
from .update_dialog import FirmwareWorker
from .widgets import label


class CpsWorker(QtCore.QThread):
    """Gets, examines and starts the new version, off the window's thread."""
    stage = Signal(str)
    progress = Signal(int, int)
    done = Signal()
    canceled = Signal()
    failed = Signal(str)

    def __init__(self, offer):
        super().__init__()
        self.offer, self.stopped = offer, threading.Event()

    def run(self):
        try:
            actions.cps_install(self.offer, stage=self.stage.emit, stop=self.stopped.is_set,
                                progress=lambda done, total: self.progress.emit(done, total))
            self.done.emit()
        except cps_update.Canceled:
            self.canceled.emit()
        except actions.ActionError as e:
            self.failed.emit(str(e))
        except Exception as e:
            self.failed.emit("Program error: %r." % e)


class CpsDialog(QtWidgets.QDialog):
    """`may_go()`: asked at Update, before anything starts. False: the user wants to save first."""

    def __init__(self, parent, colours, may_go=lambda: True):
        super().__init__(parent)
        self.setWindowTitle(words.CPS_COMMAND)
        self.setMinimumWidth(520)
        self.colours, self.may_go, self.worker, self.offer, self.updated = colours, may_go, None, None, False
        layout = QtWidgets.QVBoxLayout(self)
        layout.setSpacing(10)
        self.message = label(wrap=True)
        self.message.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        layout.addWidget(self.message)
        self.bar = QtWidgets.QProgressBar()
        self.bar.setTextVisible(False)
        self.bar.setFixedHeight(4)
        self.bar.setMaximum(1000)
        layout.addWidget(self.bar)
        row = QtWidgets.QHBoxLayout()
        self.file_button = QtWidgets.QPushButton(words.CODEC_SELECT)
        self.cancel_button = QtWidgets.QPushButton("Cancel")
        self.close_button = QtWidgets.QPushButton("Close")
        self.go_button = QtWidgets.QPushButton(words.CPS_GO)
        self.go_button.setObjectName("primary")
        self.file_button.clicked.connect(lambda checked=False: self.select_file())
        self.cancel_button.clicked.connect(lambda checked=False: self.cancel())
        self.close_button.clicked.connect(self.reject)
        self.go_button.clicked.connect(lambda checked=False: self.go())
        row.addWidget(self.file_button)
        row.addStretch(1)
        for button in (self.cancel_button, self.close_button, self.go_button):
            row.addWidget(button)
        layout.addLayout(row)
        self.look(words.CPS_LOOKING, actions.cps_check)

    def say(self, text, problem=False):
        self.message.setText(text or "")
        self.message.setStyleSheet("color: %s;" % self.colours["RED" if problem else "DIM"])

    def show_buttons(self, busy, cancel=False):
        self.bar.setVisible(cancel)
        self.cancel_button.setVisible(cancel)
        self.file_button.setVisible(not busy)
        self.close_button.setVisible(not busy)
        self.go_button.setVisible(not busy and self.offer is not None)
        self.go_button.setDefault(True)

    def begin(self, worker):
        self.worker = worker
        worker.failed.connect(lambda text: self.say(text, True))
        worker.finished.connect(self.ended)
        worker.start()

    def ended(self):
        self.worker.deleteLater()
        self.worker = None
        if self.updated:
            self.accept()
        else:
            self.show_buttons(False)

    # -- look for a newer version ------------------------------------------------------

    def look(self, text, job):
        self.offer = None
        self.say(text)
        self.show_buttons(True)
        worker = FirmwareWorker(job)
        worker.done.connect(self.found)
        self.begin(worker)

    def found(self, offer):
        self.offer = offer
        self.say(words.CPS_FOUND % (offer.version, __version__) if offer else words.CPS_NEWEST % __version__)

    def select_file(self):
        name, _ = QtWidgets.QFileDialog.getOpenFileName(
            self, words.CPS_COMMAND, str(paths.home()),
            "Sentinel6 CPS (*%s);;All files (*)" % Path(cps_update.SYSTEMS[cps_update.system()][1]).suffix)
        if name:
            self.look(words.CPS_EXAMINING, lambda: actions.cps_file(name))

    # -- the update --------------------------------------------------------------------

    def go(self):
        if self.worker is not None or not self.may_go():
            return
        self.bar.setValue(0)
        self.on_progress(0, self.offer.size)
        self.show_buttons(True, cancel=True)
        worker = CpsWorker(self.offer)
        worker.stage.connect(self.on_stage)
        worker.progress.connect(self.on_progress)
        worker.done.connect(self.on_done)
        worker.canceled.connect(lambda: self.say(words.CPS_CANCELED))
        self.begin(worker)

    def on_stage(self, name):
        if name == "start":
            self.say(words.CPS_STARTING % self.offer.version)
            self.show_buttons(True)

    def on_progress(self, done, total):
        self.bar.setValue(done * 1000 // total)
        self.say(words.CPS_EXAMINING if done == total else words.CPS_GETTING % (
            self.offer.version, done // 1000000, -(-total // 1000000)))

    def on_done(self):
        self.updated = True

    def cancel(self):
        if isinstance(self.worker, CpsWorker):
            self.worker.stopped.set()

    def reject(self):
        if self.worker is None:                 # Esc and the X do nothing while it works
            super().reject()
