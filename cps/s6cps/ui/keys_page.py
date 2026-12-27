# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The Encryption Keys view: the keys by Key, Key Value, Check Value
and Key Alias, like TYT, with the commands Read Keys, Write
Keys, Import Keys and Export Keys. The Key Values are displayed only while
"Show Key Values" is on; it is off each time the program starts. Like the
Channels list: a click opens an editor in the cell (Key Value while
shown, Key Alias), a double click opens the key window. The keys are not part of the Template and are not kept
on the computer: Export Keys saves them in a file that the operator names,
encrypted with a passphrase, and Import Keys opens such a file (core/keys.py).
"""

import copy
import time

from .. import actions
from ..core import keys, paths
from . import theme, words
from .qt import Qt, QtCore, QtGui, QtWidgets
from .widgets import Toggle, label, table


def limit_value(field):
    """The field accepts only the characters and the length of a key value, as they are typed or pasted."""
    pattern, size = keys.TYPING
    field.setValidator(QtGui.QRegularExpressionValidator(QtCore.QRegularExpression(pattern), field))
    field.setMaxLength(size)


class KeyDialog(QtWidgets.QDialog):
    """The form for one key. `was`: the Key of the key that is changed, or None for a new key."""

    def __init__(self, parent, table_, was, colours, show=False):
        super().__init__(parent)
        self.table_, self.was = table_, was
        old = next((k for k in table_["keys"] if k["key_id"] == was), None)
        self.setWindowTitle("Edit Encryption Key" if old else "Add Encryption Key")
        self.setMinimumWidth(560)
        layout = QtWidgets.QVBoxLayout(self)
        form = QtWidgets.QFormLayout()
        form.setHorizontalSpacing(16)
        form.setVerticalSpacing(8)
        self.key_id = QtWidgets.QComboBox()
        used = {k["key_id"] for k in table_["keys"]} - {was}
        self.key_id.addItems([str(n) for n in range(1, keys.KEY_ID_MAX + 1) if n not in used])
        if old:
            self.key_id.setCurrentText(str(was))
        self.alias = QtWidgets.QLineEdit(old.get("alias", "") if old else "")
        self.alias.setMaxLength(keys.ALIAS_SIZE)
        self.value = QtWidgets.QLineEdit(old["value"] if old and show else "")
        self.value.setPlaceholderText("Not changed" if old else "")
        limit_value(self.value)
        generate = QtWidgets.QPushButton("Generate")
        generate.setToolTip("Makes a new random key value.")
        generate.clicked.connect(lambda: self.value.setText(keys.generate()))
        row = QtWidgets.QHBoxLayout()
        row.addWidget(self.value, 1)
        row.addWidget(generate)
        form.addRow("Key", self.key_id)
        form.addRow("Key Alias", self.alias)
        form.addRow("Key Value", row)
        layout.addLayout(form)
        layout.addWidget(label(keys.NOTE, "note", wrap=True))
        self.problem = label(wrap=True)
        self.problem.setStyleSheet("color: %s;" % colours["RED"])
        self.problem.setVisible(False)
        layout.addWidget(self.problem)
        buttons = QtWidgets.QHBoxLayout()
        buttons.addStretch(1)
        cancel = QtWidgets.QPushButton("Cancel")
        ok = QtWidgets.QPushButton("OK")
        ok.setObjectName("primary")
        ok.setDefault(True)
        cancel.clicked.connect(self.reject)
        ok.clicked.connect(self.accept)
        buttons.addWidget(cancel)
        buttons.addWidget(ok)
        layout.addLayout(buttons)

    def accept(self):
        trial = copy.deepcopy(self.table_)
        try:
            keys.put(trial, int(self.key_id.currentText()), self.alias.text(),
                     self.value.text().strip() or None, self.was)
            found = keys.problems(trial)
            if found:
                raise keys.KeysError(found[0])
        except keys.KeysError as e:
            self.problem.setText(str(e))
            self.problem.setVisible(True)
            return
        self.table_.clear()
        self.table_.update(trial)
        self.value.clear()
        super().accept()


def eye_icon(colour, slash):
    """An eye, drawn here so that no picture file is necessary. With `slash`: an eye with a line through it."""
    pixmap = QtGui.QPixmap(40, 40)
    pixmap.fill(Qt.GlobalColor.transparent)
    p = QtGui.QPainter(pixmap)
    p.setRenderHint(QtGui.QPainter.RenderHint.Antialiasing)
    pen = QtGui.QPen(QtGui.QColor(colour))
    pen.setWidthF(3.0)
    pen.setCapStyle(Qt.PenCapStyle.RoundCap)
    p.setPen(pen)
    outline = QtGui.QPainterPath()
    outline.moveTo(4, 20)
    outline.quadTo(20, 2, 36, 20)
    outline.quadTo(20, 38, 4, 20)
    p.drawPath(outline)
    p.setBrush(QtGui.QColor(colour))
    p.drawEllipse(QtCore.QPointF(20, 20), 4.5, 4.5)
    if slash:
        p.drawLine(QtCore.QPointF(7, 34), QtCore.QPointF(33, 6))
    p.end()
    return QtGui.QIcon(pixmap)


class PassphraseBox(QtWidgets.QLineEdit):
    """A field for a passphrase: the characters are hidden until the eye is
    clicked. The eye is a button at the right end, in the middle of the
    height of the field."""
    EYE = 20                # the size of the eye
    GAP = 8                 # between the eye and the right edge

    def __init__(self, colour):
        super().__init__()
        self.setEchoMode(QtWidgets.QLineEdit.EchoMode.Password)
        self.icons = {True: eye_icon(colour, True), False: eye_icon(colour, False)}     # hidden, shown
        self.eye = QtWidgets.QToolButton(self)
        self.eye.setCursor(Qt.CursorShape.PointingHandCursor)
        self.eye.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.eye.setIconSize(QtCore.QSize(self.EYE, self.EYE))
        self.eye.setFixedSize(self.EYE + 4, self.EYE + 4)
        self.eye.setStyleSheet("QToolButton { border: none; background: transparent; padding: 0; margin: 0; }")
        self.eye.clicked.connect(lambda checked=False: self.toggle())
        self.setTextMargins(0, 0, self.EYE + self.GAP + 4, 0)       # the text stops before the eye
        self.show_eye()

    def show_eye(self):
        hidden = self.echoMode() == QtWidgets.QLineEdit.EchoMode.Password
        self.eye.setIcon(self.icons[hidden])
        self.eye.setToolTip("Show the passphrase" if hidden else "Hide the passphrase")

    def toggle(self):
        hidden = self.echoMode() == QtWidgets.QLineEdit.EchoMode.Password
        self.setEchoMode(QtWidgets.QLineEdit.EchoMode.Normal if hidden else QtWidgets.QLineEdit.EchoMode.Password)
        self.show_eye()

    def resizeEvent(self, event):
        super().resizeEvent(event)
        self.eye.move(self.width() - self.eye.width() - self.GAP, (self.height() - self.eye.height()) // 2)


def passphrase_box(colour):
    return PassphraseBox(colour)


def ask_passphrase(parent, title, new):
    """The passphrase of a file of keys, or None. `new`: for a file that is
    made now, the passphrase is typed 2 times."""
    box = QtWidgets.QDialog(parent)
    box.setWindowTitle(title)
    box.setMinimumWidth(440)
    layout = QtWidgets.QVBoxLayout(box)
    form = QtWidgets.QFormLayout()
    form.setHorizontalSpacing(16)
    form.setVerticalSpacing(8)
    colour = parent.host.colours["DIM"]
    first = passphrase_box(colour)
    form.addRow("Passphrase", first)
    second = None
    if new:
        second = passphrase_box(colour)
        form.addRow("Passphrase again", second)
    layout.addLayout(form)
    if new:
        layout.addWidget(label("The file is encrypted with this passphrase. Without the passphrase, the file "
                               "cannot be opened. Minimum %d characters." % keys.PASSPHRASE_MIN, "note", wrap=True))
    problem = label(wrap=True)
    problem.setObjectName("problem")
    problem.setVisible(False)
    layout.addWidget(problem)
    row = QtWidgets.QHBoxLayout()
    row.addStretch(1)
    cancel = QtWidgets.QPushButton("Cancel")
    ok = QtWidgets.QPushButton("OK")
    ok.setObjectName("primary")
    ok.setDefault(True)
    row.addWidget(cancel)
    row.addWidget(ok)
    layout.addLayout(row)

    def check():
        wrong = None
        if new:
            wrong = keys.passphrase_problem(first.text())
            if not wrong and first.text() != second.text():
                wrong = "The 2 passphrases are not identical."
        elif not first.text():
            wrong = "Type the passphrase."
        if wrong:
            problem.setText(wrong)
            problem.setVisible(True)
        else:
            box.accept()

    cancel.clicked.connect(box.reject)
    ok.clicked.connect(check)
    return first.text() if box.exec() else None


class KeysPage(QtWidgets.QWidget):
    """The list as displayed is a working copy: Read Keys fills it from the
    radio, Write Keys sends it, Export Keys saves it in a file that is
    encrypted with a passphrase, Import Keys opens such a file. The keys are
    not kept on this computer between sessions.

    `host` is the window: it gives the colors, the confirm dialog, and runs
    Read Keys and Write Keys on the radio (start_keys)."""

    def __init__(self, host):
        super().__init__()
        self.host = host
        self.keys = keys.empty()            # the list as displayed and edited here
        self.base = keys.empty()            # the list as it was imported, exported, read or written
        self.failure = None
        self.view = None
        layout = QtWidgets.QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(8)
        row = QtWidgets.QHBoxLayout()
        row.setSpacing(4)
        self.buttons = {}
        for name, text, tip, slot in (
                ("add", "Add", "Adds a key to the list.", self.add),
                ("edit", "Edit", "Opens the selected key.", self.edit),
                ("delete", "Delete", "Removes the selected key from the list. "
                                     + words.KEY_DELETE_LINE, self.delete),
                (None, None, None, None),
                ("read", "Read Keys", "Reads the keys from the radio and displays them. "
                                      "The keys are not saved.", self.read_keys),
                ("write", "Write Keys", "Writes the keys as they are displayed to the radio. "
                                        "The write starts immediately.", self.write_keys),
                (None, None, None, None),
                ("import", "Import Keys", "Opens a file of keys and displays the keys. "
                                          "The passphrase of the file is necessary.", self.import_keys),
                ("export", "Export Keys", "Saves the keys in a file. "
                                          "The file is encrypted with a passphrase.", self.export_keys)):
            if name is None:
                row.addSpacing(16)
                continue
            button = QtWidgets.QPushButton(text)
            button.setToolTip(tip)
            button.setProperty("tip", tip)             # the hover text while the button is on
            button.clicked.connect(lambda checked=False, slot=slot: slot())
            row.addWidget(button)
            self.buttons[name] = button
        row.addStretch(1)
        layout.addLayout(row)
        self.state = label(name="value", wrap=True)
        layout.addWidget(self.state)
        # Off each time the program starts.
        self.show_values = Toggle("Show Key Values", lambda: self.host.colours)
        self.show_values.setToolTip("Displays the key values in the list. It goes off when Sentinel6 CPS closes.")
        self.show_values.toggled.connect(lambda _: self.refresh())
        layout.addWidget(self.show_values)
        self.holder = QtWidgets.QVBoxLayout()
        self.holder.setContentsMargins(0, 0, 0, 0)
        layout.addLayout(self.holder, 1)
        self.message = label(wrap=True)
        self.message.setVisible(False)
        layout.addWidget(self.message)
        self.refresh()

    # -- state ---------------------------------------------------------------------

    @property
    def changed(self):
        """Changed after the list was imported, exported, read or written."""
        return not keys.same(self.keys, self.base)

    @property
    def has_keys(self):
        return bool(self.keys["keys"])

    def take(self, table_):
        """Display this list. It replaces the list that was displayed."""
        self.keys = table_
        self.base = copy.deepcopy(table_)
        self.refresh()

    def keep_changes(self, what):
        return not self.changed or self.host.confirm(
            "Replace the changes to the keys?",
            "The list has changes that are not exported. %s replaces them." % what, "Replace", title=what)

    def say(self, text, problem=False):
        """The line under the list: the result of the last command."""
        self.message.setText(text or "")
        self.message.setVisible(bool(text))
        self.message.setStyleSheet("color: %s;" % self.host.colours["RED" if problem else "DIM"])

    def refresh(self):
        at = getattr(self.view, "editing", None)
        if at is not None and self.view.cellWidget(*at) is not None:    # not into the list that comes now
            self.view.cellWidget(*at).blockSignals(True)
        while self.holder.count():
            gone = self.holder.takeAt(0).widget()
            if gone is not None:
                gone.deleteLater()
        selected = self.view.currentRow() if self.view is not None else -1
        entries = self.keys["keys"]
        shown = self.show_values.isChecked()
        self.view = table(keys.COLUMNS, keys.rows(self.keys, shown), None)
        # Like the Channels list: a click opens an editor in the cell
        # when no second click comes; a double click opens the key window.
        view = self.view
        view.setEditTriggers(QtWidgets.QAbstractItemView.EditTrigger.NoEditTriggers)
        view.editing = None
        view.click_timer = QtCore.QTimer(view)
        view.click_timer.setSingleShot(True)
        view.click_timer.setInterval(QtWidgets.QApplication.doubleClickInterval())
        view.click_timer.timeout.connect(lambda: self.edit_cell(*view.click_at))
        view.itemClicked.connect(self.cell_clicked)
        view.itemDoubleClicked.connect(lambda item: self.key_window())
        view.currentCellChanged.connect(lambda *_: self.close_cell())
        if 0 <= selected < len(entries):
            self.view.selectRow(selected)
        self.holder.addWidget(self.view, 1 if entries else 0)
        if not entries:
            self.view.setFixedHeight(theme.ROW + 6)         # the column names only
            self.holder.addWidget(label("The list is empty. To add a key, click Add. To read the keys of a "
                                        "radio, click Read Keys. To open a file of keys, click Import Keys.",
                                        "empty"))
            self.holder.addStretch(1)
        self.host.update_commands()

    # -- a change in one cell, like the Channels list -------------------------------------------

    def cell_clicked(self, item):
        view = self.view
        if time.monotonic() < getattr(view, "quiet_until", 0):   # the release of a double click
            return
        view.click_at = (item.row(), item.column())
        view.click_timer.start()

    def key_window(self):
        view = self.view
        view.click_timer.stop()
        self.close_cell()
        view.quiet_until = time.monotonic() + QtWidgets.QApplication.doubleClickInterval() / 1000
        QtCore.QTimer.singleShot(0, self.edit)      # not inside the event of the list: as in the Channels list

    def edit_cell(self, row, column):
        """An editor in the cell: a line for the Key Value (only while Show Key
        Values is on) or the Key Alias. Key and Check Value have no editor."""
        if not 0 <= row < len(self.keys["keys"]):
            return
        key, name = self.keys["keys"][row], keys.COLUMNS[column]
        if name == "Key Value" and not self.show_values.isChecked():
            return
        if name in ("Key Value", "Key Alias"):
            box = QtWidgets.QLineEdit(key["value"] if name == "Key Value" else key.get("alias") or "")
            if name == "Key Alias":
                box.setMaxLength(keys.ALIAS_SIZE)
            else:
                limit_value(box)
            done = [False]

            def commit():
                if not done[0]:             # a line gives editingFinished more than one time
                    done[0] = True
                    self.save_cell(row, name, box.text())
            box.editingFinished.connect(commit)
        else:
            return
        self.close_cell()
        self.view.setCellWidget(row, column, box)
        self.view.editing = (row, column)
        escape = QtGui.QShortcut(QtGui.QKeySequence(Qt.Key.Key_Escape), box)   # Escape: no change
        escape.setContext(Qt.ShortcutContext.WidgetShortcut)
        escape.activated.connect(lambda: (box.blockSignals(True), self.close_cell()))
        box.setFocus()
        box.selectAll()

    def close_cell(self):
        at = getattr(self.view, "editing", None)
        if at is not None:
            self.view.editing = None
            try:
                self.view.removeCellWidget(*at)
            except RuntimeError:            # the list was replaced
                pass

    def save_cell(self, row, name, text):
        """Keeps a change made in a cell. A value that is not correct is refused
        with the same message as in the key window."""
        QtCore.QTimer.singleShot(0, self.close_cell)
        if not 0 <= row < len(self.keys["keys"]):
            return
        key = self.keys["keys"][row]
        alias, value = key.get("alias") or "", None
        if name == "Key Value":
            if text.strip() == key["value"]:
                return
            value = text.strip()
        else:
            if text == alias:
                return
            alias = text
        trial = copy.deepcopy(self.keys)
        try:
            keys.put(trial, key["key_id"], alias, value, key["key_id"])
            found = keys.problems(trial)
            if found:
                raise keys.KeysError(found[0])
        except keys.KeysError as e:
            self.say(str(e), problem=True)
            return
        self.keys.clear()
        self.keys.update(trial)
        self.say("")
        QtCore.QTimer.singleShot(0, self.refresh)              # not inside the signal of the old list

    def update_buttons(self, read_off, write_off):
        """The window says if a radio can be read and written now: None, or why not (the
        hover text of the dimmed button). Write Keys with no Radio Profile saves one first."""
        entries = self.keys["keys"]
        empty = None if entries else words.OFF_EMPTY
        self.buttons["add"].setEnabled(len(entries) < keys.KEY_ID_MAX)
        self.buttons["export"].setEnabled(bool(entries))
        for name, why in (("edit", empty), ("delete", empty), ("read", read_off), ("write", write_off or empty)):
            button = self.buttons[name]
            button.setEnabled(not why)
            button.setToolTip(why or button.property("tip"))
        n = len(entries)
        found = keys.problems(self.keys)
        self.state.setText("%d key%s%s%s" % (n, "" if n == 1 else "s", ", changes not exported" if self.changed else "",
                                             ". " + found[0] if found else ""))

    def selected(self):
        row = self.view.currentRow()
        if not 0 <= row < len(self.keys["keys"]):
            QtWidgets.QMessageBox.information(self, "Encryption Keys", "Select a key in the list first.")
            return None
        return self.keys["keys"][row]

    # -- changes to the list -------------------------------------------------------------

    def add(self):
        if KeyDialog(self, self.keys, None, self.host.colours).exec():
            self.refresh()

    def edit(self):
        key = self.selected()
        if key is not None and KeyDialog(self, self.keys, key["key_id"], self.host.colours,
                                         self.show_values.isChecked()).exec():
            self.refresh()

    def delete(self):
        key = self.selected()
        if key is None:
            return
        if not self.host.confirm(
                "Delete Key %d (%s)?" % (key["key_id"], key.get("alias") or keys.check_value(key["value"])),
                "The key is removed from the list. " + words.KEY_DELETE_LINE,
                "Delete", title="Delete"):
            return
        keys.remove(self.keys, key["key_id"])
        self.refresh()

    # -- Export Keys, Import Keys, Read Keys, Write Keys -----------------------------------------

    def export_keys(self):
        found = keys.problems(self.keys)
        if found:
            QtWidgets.QMessageBox.warning(self, "Export Keys", found[0])
            return
        path, _ = QtWidgets.QFileDialog.getSaveFileName(
            self, "Export Keys", str(paths.home() / ("keys" + keys.FILE_TYPE)),
            "Encryption Keys (*%s)" % keys.FILE_TYPE)
        if not path:
            return
        if not path.endswith(keys.FILE_TYPE):
            path += keys.FILE_TYPE
        passphrase = ask_passphrase(self, "Export Keys", new=True)
        if passphrase is None:
            return
        try:
            actions.keys_export(self.keys, path, passphrase)
        except actions.ActionError as e:
            self.say("Export failed. %s" % e, True)
            return
        self.base = copy.deepcopy(self.keys)
        self.say("Keys exported to %s." % path)
        self.refresh()

    def import_keys(self):
        if not self.keep_changes("Import Keys"):
            return
        path, _ = QtWidgets.QFileDialog.getOpenFileName(
            self, "Import Keys", str(paths.home()), "Encryption Keys (*%s)" % keys.FILE_TYPE)
        if not path:
            return
        passphrase = ask_passphrase(self, "Import Keys", new=False)
        if passphrase is None:
            return
        try:
            table_ = actions.keys_import(path, passphrase)
        except actions.ActionError as e:
            self.say("Import failed. %s" % e, True)
            return
        self.take(table_)
        n = len(table_["keys"])
        self.say("Keys imported from %s: %d key%s." % (path, n, "" if n == 1 else "s"))
        self.host.keys_changed()

    def read_keys(self):
        if not self.keep_changes("Read Keys"):
            return
        self.say("Reading keys...")
        self.host.start_keys("read", copy.deepcopy(self.keys))

    def write_keys(self):
        found = keys.problems(self.keys)
        if found:
            QtWidgets.QMessageBox.warning(self, "Write Keys", "The keys cannot be written. " + found[0])
            return
        self.say("Writing keys...")
        self.host.start_keys("write", copy.deepcopy(self.keys))

    def finished(self, kind, result, failure, sent=None):
        """The window: Read Keys or Write Keys ended. `sent`: the list that Write Keys sent."""
        if failure == words.CANCELED:               # Close at the question about the firmware
            self.say(failure)
        elif failure:
            self.say(("Read failed. " if kind == "read" and not failure.startswith("Read") else "") + failure, True)
        elif kind == "read":
            table_, identity = result
            self.take(table_)
            self.say(words.keys_read(table_, identity))
        else:
            self.base = copy.deepcopy(sent if sent is not None else self.keys)   # a change made meanwhile is not written
            self.say(words.keys_outcome(result))
        self.refresh()
        self.host.keys_changed()
