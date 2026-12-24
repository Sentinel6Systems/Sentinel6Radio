# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Radio > Debug > USB PTT and Battery (firmware 1.3.43).

One small window: the USB PTT setting of the radio (Turn On asks first, Turn Off does not),
and the battery report. The lines show what the radio answered, never what was expected.
The radio is asked off the window's thread; the commands take the radio lock as every other
radio command does. There is no PTT button: the CPS never makes the radio transmit."""

from .. import actions
from . import words
from .qt import Qt, QtCore, QtWidgets, Signal
from .widgets import label, question_box


class DebugWorker(QtCore.QThread):
    done = Signal(str, object, object)          # command, identity, result
    failed = Signal(str, str)                   # command, why

    def __init__(self, command, ask=actions.debug_connected):
        super().__init__()
        self.command, self.ask = command, ask

    def run(self):
        try:
            ident, result = self.ask(self.command)
        except actions.ActionError as e:
            self.failed.emit(self.command, str(e))
        except Exception as e:
            self.failed.emit(self.command, "Program error: %r." % e)
        else:
            self.done.emit(self.command, ident, result)


class DebugWindow(QtWidgets.QDialog):
    def __init__(self, parent, colours, ask=actions.debug_connected, start=True, usb_ptt=True):
        """`usb_ptt` False: a radio on a programming cable. It has no USB PTT, only the battery report."""
        super().__init__(parent)
        self.setWindowTitle(words.DEBUG_TITLE if usb_ptt else words.BATTERY_TITLE)
        self.setMinimumWidth(460)
        self.ask, self.worker, self.state = ask, None, None
        layout = QtWidgets.QVBoxLayout(self)
        layout.setContentsMargins(24, 20, 24, 16)
        layout.setSpacing(8)
        self.identity = label("")
        layout.addWidget(self.identity)

        layout.addSpacing(8)
        heading = label(words.USB_PTT_HEADING.upper(), "section")
        layout.addWidget(heading)
        self.ptt = label("")
        self.ptt.setToolTip("<qt>%s</qt>" % words.USB_PTT_HINT)
        layout.addWidget(self.ptt)
        row = QtWidgets.QHBoxLayout()
        self.turn_on = QtWidgets.QPushButton(words.TURN_ON)
        self.turn_off = QtWidgets.QPushButton(words.TURN_OFF)
        for button in (self.turn_on, self.turn_off):
            button.setAutoDefault(False)
            row.addWidget(button)
        row.addStretch(1)
        layout.addLayout(row)
        self.turn_on.clicked.connect(self.on_turn_on)
        self.turn_off.clicked.connect(lambda: self.run("off"))

        for part in (heading, self.ptt, self.turn_on, self.turn_off):
            part.setVisible(usb_ptt)

        layout.addSpacing(8)
        layout.addWidget(label(words.BATTERY_HEADING.upper(), "section"))
        self.battery_form = QtWidgets.QFormLayout()
        self.battery_form.setHorizontalSpacing(16)
        self.battery_values = {}
        for name in words.BATTERY_LINES:
            value = label("–")
            self.battery_values[name] = value
            self.battery_form.addRow(name, value)
        layout.addLayout(self.battery_form)
        self.read_battery = QtWidgets.QPushButton(words.READ_BATTERY)
        self.read_battery.setAutoDefault(False)
        self.read_battery.clicked.connect(lambda: self.run("battery"))
        row = QtWidgets.QHBoxLayout()
        row.addWidget(self.read_battery)
        row.addStretch(1)
        layout.addLayout(row)

        self.problem = label(wrap=True)
        self.problem.setStyleSheet("color: %s;" % colours["RED"])
        self.problem.setVisible(False)
        layout.addWidget(self.problem)
        layout.addSpacing(8)
        row = QtWidgets.QHBoxLayout()
        row.addStretch(1)
        close = QtWidgets.QPushButton("Close")
        close.setObjectName("primary")
        close.setDefault(True)
        close.clicked.connect(self.reject)
        row.addWidget(close)
        layout.addLayout(row)
        self.show_buttons()
        if start:
            self.run("read" if usb_ptt else "battery")

    # --- the radio -----------------------------------------------------------------

    def run(self, command):
        if self.worker is not None:
            return
        self.problem.setText("")
        self.problem.setVisible(False)
        self.worker = DebugWorker(command, self.ask)
        self.worker.done.connect(self.on_done)
        self.worker.failed.connect(self.on_failed)
        self.worker.finished.connect(self.on_finished)
        self.show_buttons()
        self.worker.start()

    def on_turn_on(self):
        headline, rest = words.USB_PTT_QUESTION.split("? ", 1)
        box, _, _ = question_box(self, words.DEBUG_TITLE, headline + "?", [rest], words.TURN_ON)
        if box.exec() == QtWidgets.QDialog.DialogCode.Accepted:
            self.run("on")

    def on_done(self, command, ident, result):
        self.identity.setText(words.identity_line(ident))
        if command == "battery":
            values, hover = words.battery_values(result)
            for name, value in zip(words.BATTERY_LINES, values):
                self.battery_values[name].setText(value)
            self.battery_values["Voltage"].setToolTip(hover)
        else:
            self.state = result[0]
            self.ptt.setText(words.usb_ptt_line(self.state))

    def on_failed(self, command, why):
        self.problem.setText(why)
        self.problem.setVisible(True)
        if why in (actions.USB_PTT_LOCKED, actions.USB_PTT_OLD):
            self.state = None
            self.ptt.setText("")

    def on_finished(self):
        self.worker.deleteLater()
        self.worker = None
        self.show_buttons()

    def show_buttons(self):
        """Only the button that changes the state is on; nothing while the radio is asked."""
        free = self.worker is None
        known = self.state is not None
        self.turn_on.setEnabled(free and known and not self.state)
        self.turn_off.setEnabled(free and known and bool(self.state))
        self.read_battery.setEnabled(free and self.problem.text() not in (actions.USB_PTT_LOCKED,
                                                                          actions.USB_PTT_OLD))

    def reject(self):
        if self.worker is not None:                 # the radio is answering: wait for it
            self.worker.wait(5000)
        super().reject()
