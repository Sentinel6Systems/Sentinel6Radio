# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Select Programming Cable: more than one cable is connected, and the program does not guess."""

from .. import detect
from ..core import usbscan
from . import words
from .qt import QtWidgets
from .widgets import label


class CableDialog(QtWidgets.QDialog):
    """The list follows what is connected. With one left there is nothing to select: it closes."""

    def __init__(self, parent, devices):
        super().__init__(parent)
        self.setWindowTitle(words.CABLE_TITLE)
        self.setMinimumWidth(420)
        self.devices, self.selected = [], None
        layout = QtWidgets.QVBoxLayout(self)
        layout.addWidget(label("%s %s" % (detect.CABLES_HEADLINE, detect.CABLES_ADVICE), wrap=True))
        self.list = QtWidgets.QListWidget()
        layout.addWidget(self.list)
        row = QtWidgets.QHBoxLayout()
        row.addStretch(1)
        cancel = QtWidgets.QPushButton("Cancel")
        self.select = QtWidgets.QPushButton("Select")
        self.select.setObjectName("primary")
        self.select.setDefault(True)
        row.addWidget(cancel)
        row.addWidget(self.select)
        layout.addLayout(row)
        cancel.clicked.connect(self.reject)
        self.select.clicked.connect(self.accept)
        self.list.itemSelectionChanged.connect(lambda: self.select.setEnabled(self.row() >= 0))
        self.list.itemDoubleClicked.connect(lambda item: self.accept())
        self.show_devices(devices)

    def row(self):
        """The selected row, or -1. Not currentRow(): Qt makes the first row the current one when
        the list gets the keyboard, and the operator did not select it."""
        chosen = self.list.selectedItems()
        return self.list.row(chosen[0]) if chosen else -1

    def show_devices(self, devices):
        """What is connected now. Nothing is selected until the operator selects it."""
        if len(devices) < 2:
            self.reject()
            return
        n = self.row()
        kept = usbscan.Choice.key(self.devices[n]) if n >= 0 else None
        self.devices = list(devices)
        self.list.clear()
        self.list.addItems([words.cable_row(d) for d in self.devices])
        keys = [usbscan.Choice.key(d) for d in self.devices]
        self.list.setCurrentRow(keys.index(kept) if kept in keys else -1)
        self.select.setEnabled(self.row() >= 0)

    def accept(self):
        n = self.row()
        if n >= 0:
            self.selected = self.devices[n]
            super().accept()
