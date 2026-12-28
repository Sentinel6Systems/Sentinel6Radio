# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The Template lists: the Channels, Zones, Contacts and RX Group Lists of the
Template. The window's menu and toolbar call add, edit, delete, save, discard
and new_template; the tree of the window selects the list that is displayed.

No rules live here. What a form offers, how its text becomes a value and what
a delete takes with it are in template_form.py; what is wrong with the lists
is devices/tyt_og_template.problems; the file is core/template.py through
s6cps.actions.
"""

import copy
import html
import time
from pathlib import Path

from .. import actions
from ..core import channel_import, paths, radio_types, template
from ..devices import tyt_cps_file, tyt_og_codeplug as cp, tyt_og_settings as st, tyt_og_template as tp
from . import radio_screen, template_form as form, theme, words
from .keys_page import KeysPage
from .qt import Qt, QtCore, QtGui, QtWidgets
from .widgets import FrozenColumns, Toggle, label, question_box, table

TABS = (("channels", "Channels", form.CHANNEL_COLUMNS, form.channel_rows, "Channel"),
        ("zones", "Zones", form.ZONE_COLUMNS, form.zone_rows, "Zone"),
        ("contacts", "Contacts", form.CONTACT_COLUMNS, form.contact_rows, "Contact"),
        ("rx_group_lists", "RX Group Lists", form.GROUP_COLUMNS, form.group_rows, "RX Group List"))


class RadioScreenPanel(QtWidgets.QWidget):
    """The selected channel as the radio shows it, under the tree, drawn by radio_screen.py. The screen of a UV390
    (160 x 128) has one pixel of the computer for each pixel of the radio. The one of a DM32 (220 x 310) is made
    smaller: as large as the width and the space below the last line of the tree permit. On a low window it does not
    get smaller than LEAST; the tree then scrolls, as it does with the screen of a UV390."""

    WIDTH = 160                                 # the space across, between the margins of the column
    LEAST = 155                                 # the lowest picture that can be read: half of the DM32 screen

    def __init__(self, column, tree):
        """`column`: the layout that holds the tree. This panel goes under it."""
        super().__init__()
        self.tree, self.image = tree, None
        self.box = QtWidgets.QVBoxLayout(self)
        self.box.setContentsMargins(12, 8, 12, 8)
        self.box.setSpacing(6)
        self.title = label("RADIO SCREEN PREVIEW", "section")
        self.box.addWidget(self.title)
        self.picture = QtWidgets.QLabel()
        self.box.addWidget(self.picture)
        self.setVisible(False)
        column.addWidget(self)
        column.parentWidget().installEventFilter(self)

    def eventFilter(self, watched, event):
        if event.type() == QtCore.QEvent.Type.Resize:
            self.fit()
        return False

    def free_height(self):
        """The height for the picture when all lines of the tree are visible."""
        rows, item = 0, self.tree.topLevelItem(0)
        while item is not None:
            rows += self.tree.visualItemRect(item).height()
            item = self.tree.itemBelow(item)
        edges = self.tree.height() - self.tree.viewport().height()
        margins = self.box.contentsMargins()
        return (self.parentWidget().height() - rows - edges - margins.top() - self.title.sizeHint().height()
                - self.box.spacing() - margins.bottom())

    def fit(self):
        """Shows the picture at the size that the window has space for."""
        if self.image is None:
            return
        w, h = self.image.width(), self.image.height()
        smaller = w > self.WIDTH
        if smaller:
            high = min(self.WIDTH * h // w, max(self.LEAST, self.free_height()))
            w, h = round(high * w / h), high
        ratio = self.devicePixelRatioF()
        image = self.image
        if smaller or ratio != 1:               # a screen that is not made smaller keeps its sharp squares
            image = image.scaled(round(w * ratio), round(h * ratio), Qt.AspectRatioMode.IgnoreAspectRatio,
                                 Qt.TransformationMode.SmoothTransformation if smaller
                                 else Qt.TransformationMode.FastTransformation)
            image.setDevicePixelRatio(ratio)
        self.picture.setFixedSize(w, h)
        self.picture.setPixmap(QtGui.QPixmap.fromImage(image))

    def show_channel(self, entry, lists, variant, night, gps=False):
        """`entry` None: nothing to show (an empty codeplug)."""
        self.setVisible(entry is not None)
        if entry is None:
            return
        w, h = radio_screen.size_of(variant)
        data = bytearray()
        for p in radio_screen.draw(entry, lists, variant, night, gps):
            data += bytes((p & 0xFF, p >> 8 & 0xFF, p >> 16 & 0xFF, 0xFF))
        self.image = QtGui.QImage(bytes(data), w, h, QtGui.QImage.Format.Format_RGB32).copy()
        self.fit()


class ModeDelegate(QtWidgets.QStyledItemDelegate):
    """The Channels table, as the radio card: the mode badge (FM, FMN, DMR, SPDR, SPDR+) alone in
    the Type column (no text after it; the text stays
    in the cell for the editor), and a strip in the mode colour at the left edge of the row.
    The badge text is in column 0's UserRole; the colours come from theme.MODE_COLOURS."""
    PAD, STRIP, GAP = 8, 4, 8           # the cell padding of the theme, the strip width, badge to text

    def __init__(self, parent, colours, type_column):
        super().__init__(parent)
        self.colours, self.type_column = colours, type_column      # colours: a function, the look now

    @staticmethod
    def badge_of(index):
        return index.siblingAtColumn(0).data(Qt.ItemDataRole.UserRole)

    @staticmethod
    def badge_font(font):
        bold = QtGui.QFont(font)
        bold.setBold(True)
        bold.setPointSizeF(max(font.pointSizeF() - 1, 7))
        return bold

    def badge_width(self, font, badge=None):
        """One width for every badge, that of the widest text, so the Channel Type text
        after it always starts at the same place (as the radio's fixed mode box)."""
        metrics = QtGui.QFontMetrics(self.badge_font(font))
        return max(metrics.horizontalAdvance(text) for text in theme.MODE_COLOURS["day"]) + 14

    def paint(self, painter, option, index):
        badge = self.badge_of(index)
        colours = self.colours()
        colour = theme.mode_colour(colours, badge) if badge else None
        if colour is None or index.column() != self.type_column:
            super().paint(painter, option, index)
        else:
            opt = QtWidgets.QStyleOptionViewItem(option)
            self.initStyleOption(opt, index)
            opt.text = ""                                       # the badge only, no text after it
            style = opt.widget.style() if opt.widget is not None else QtWidgets.QApplication.style()
            style.drawControl(QtWidgets.QStyle.ControlElement.CE_ItemViewItem, opt, painter, opt.widget)
            rect = opt.rect
            font = self.badge_font(opt.font)
            height = QtGui.QFontMetrics(font).height() + 2
            box = QtCore.QRectF(rect.left() + self.PAD, rect.center().y() - height / 2 + 1,
                                self.badge_width(opt.font, badge), height)
            painter.save()
            painter.setRenderHint(QtGui.QPainter.RenderHint.Antialiasing)
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(QtGui.QColor(colour))
            painter.drawRoundedRect(box, 4, 4)
            painter.setFont(font)
            painter.setPen(QtGui.QColor(colours["BG"]))         # text in the background colour, as on the radio
            painter.drawText(box, Qt.AlignmentFlag.AlignCenter, badge)
            painter.restore()
        if colour is not None and index.column() == 0:
            painter.fillRect(QtCore.QRect(option.rect.left(), option.rect.top(), self.STRIP, option.rect.height()),
                             QtGui.QColor(colour))

    def sizeHint(self, option, index):
        size = super().sizeHint(option, index)
        badge = self.badge_of(index)
        if badge and index.column() == self.type_column:        # the badge only
            size.setWidth(self.badge_width(option.font, badge) + 2 * self.PAD)
        return size


class ModesDelegate(ModeDelegate):
    """The Zones list: in the Modes column, the badges of the modes of the zone's channels,
    side by side (a list of badge texts in the cell's UserRole). No strip: a zone has no one mode."""
    SPACE = 4

    def paint(self, painter, option, index):
        badges = index.data(Qt.ItemDataRole.UserRole) if index.column() == self.type_column else None
        if not badges:
            QtWidgets.QStyledItemDelegate.paint(self, painter, option, index)
            return
        opt = QtWidgets.QStyleOptionViewItem(option)
        self.initStyleOption(opt, index)
        opt.text = ""
        style = opt.widget.style() if opt.widget is not None else QtWidgets.QApplication.style()
        style.drawControl(QtWidgets.QStyle.ControlElement.CE_ItemViewItem, opt, painter, opt.widget)
        colours = self.colours()
        font = self.badge_font(opt.font)
        height = QtGui.QFontMetrics(font).height() + 2
        width = self.badge_width(opt.font)
        painter.save()
        painter.setRenderHint(QtGui.QPainter.RenderHint.Antialiasing)
        painter.setFont(font)
        for i, badge in enumerate(badges):
            box = QtCore.QRectF(opt.rect.left() + self.PAD + i * (width + self.SPACE),
                                opt.rect.center().y() - height / 2 + 1, width, height)
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(QtGui.QColor(theme.mode_colour(colours, badge)))
            painter.drawRoundedRect(box, 4, 4)
            painter.setPen(QtGui.QColor(colours["BG"]))
            painter.drawText(box, Qt.AlignmentFlag.AlignCenter, badge)
        painter.restore()

    def sizeHint(self, option, index):
        size = QtWidgets.QStyledItemDelegate.sizeHint(self, option, index)
        badges = index.data(Qt.ItemDataRole.UserRole) if index.column() == self.type_column else None
        if badges:
            size.setWidth(len(badges) * (self.badge_width(option.font) + self.SPACE) - self.SPACE + 2 * self.PAD)
        return size


class Picker(QtWidgets.QWidget):
    """Two lists: the entries that can go in (left) and the entries that are in
    (right), for the channels of a zone and the contacts of an RX Group List.
    `pick` is template_form.PICKS[kind]: the texts, the limit and the search.
    Add puts the selected entries at the end; a list never gets only a part
    of a selection (template_form.joined)."""

    def __init__(self, pick, entries, members, colours):
        super().__init__()
        self.pick = pick
        self.channels = {c["number"]: c for c in entries}
        self.members = [n for n in members if n in self.channels]
        grid = QtWidgets.QGridLayout(self)
        grid.setContentsMargins(0, 0, 0, 0)
        grid.setHorizontalSpacing(8)
        self.search = QtWidgets.QLineEdit()
        self.search.setPlaceholderText(pick["search"])
        self.search.setClearButtonEnabled(True)
        self.left_title = label(pick["left"])
        self.right_title = label("")
        self.left, self.right = QtWidgets.QListWidget(), QtWidgets.QListWidget()
        for box in (self.left, self.right):
            box.setSelectionMode(QtWidgets.QAbstractItemView.SelectionMode.ExtendedSelection)
            box.setMinimumHeight(260)
            box.setMinimumWidth(280)
        self.add_button, self.remove_button = QtWidgets.QPushButton("Add →"), QtWidgets.QPushButton("← Remove")
        self.up_button, self.down_button = QtWidgets.QPushButton("Move Up"), QtWidgets.QPushButton("Move Down")
        middle = QtWidgets.QVBoxLayout()
        middle.addStretch(1)
        middle.addWidget(self.add_button)
        middle.addWidget(self.remove_button)
        middle.addStretch(1)
        moves = QtWidgets.QHBoxLayout()
        moves.addWidget(self.up_button)
        moves.addWidget(self.down_button)
        moves.addStretch(1)
        self.problem = label(wrap=True)
        self.problem.setStyleSheet("color: %s;" % colours["RED"])
        grid.addWidget(self.left_title, 0, 0)
        grid.addWidget(self.right_title, 0, 2)
        grid.addWidget(self.search, 1, 0)
        grid.addWidget(self.left, 2, 0)
        grid.addLayout(middle, 2, 1)
        grid.addWidget(self.right, 1, 2, 2, 1)
        grid.addLayout(moves, 3, 2)
        grid.addWidget(self.problem, 4, 0, 1, 3)
        self.search.textChanged.connect(lambda _: self.fill())
        self.add_button.clicked.connect(self.add)
        self.remove_button.clicked.connect(self.remove)
        self.up_button.clicked.connect(lambda: self.move(-1))
        self.down_button.clicked.connect(lambda: self.move(1))
        self.left.itemDoubleClicked.connect(self.add_item)
        self.right.itemDoubleClicked.connect(lambda _: self.remove())
        # A click, a new current row and a new selection all update the buttons: Add must
        # follow the row the operator picked.
        for box in (self.left, self.right):
            box.itemSelectionChanged.connect(self.show_buttons)
            box.itemClicked.connect(lambda _: self.show_buttons())
            box.currentItemChanged.connect(lambda *_: self.show_buttons())
        for keys, slot in (("Ctrl+F", self.search.setFocus), ("Ctrl+Up", lambda: self.move(-1)),
                           ("Ctrl+Down", lambda: self.move(1))):
            shortcut = QtGui.QShortcut(QtGui.QKeySequence(keys), self)
            shortcut.activated.connect(slot)
        self.left.installEventFilter(self)
        self.right.installEventFilter(self)
        self.setTabOrder(self.search, self.left)
        self.setTabOrder(self.left, self.add_button)
        self.setTabOrder(self.add_button, self.remove_button)
        self.setTabOrder(self.remove_button, self.right)
        self.setTabOrder(self.right, self.up_button)
        self.setTabOrder(self.up_button, self.down_button)
        self.fill()

    def eventFilter(self, watched, event):
        if event.type() == QtCore.QEvent.Type.KeyPress:
            key = event.key()
            if watched is self.left and key in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
                self.add()
                return True
            if watched is self.right and key == Qt.Key.Key_Delete:
                self.remove()
                return True
        return super().eventFilter(watched, event)

    def value(self):
        return list(self.members)

    def fill(self, keep=()):
        inside = set(self.members)
        self.left.clear()
        for n, c in sorted(self.channels.items()):
            # An entry that is in already is not offered.
            if n in inside or not self.pick["match"](c, self.search.text()):
                continue
            item = QtWidgets.QListWidgetItem(self.pick["text"](c))
            item.setData(Qt.ItemDataRole.UserRole, n)
            self.left.addItem(item)
        self.right.clear()
        for n in self.members:
            item = QtWidgets.QListWidgetItem(self.pick["text"](self.channels[n]))
            item.setData(Qt.ItemDataRole.UserRole, n)
            self.right.addItem(item)
            item.setSelected(n in keep)
        self.right_title.setText(self.pick["right"] % (len(self.members), self.pick["most"]))
        self.show_buttons()
        if getattr(self, "on_change", None):
            self.on_change()

    def show_buttons(self):
        full = len(self.members) >= self.pick["most"]
        self.add_button.setEnabled(not full and bool(self.to_add()))
        self.add_button.setToolTip(self.pick["full"] if full else "")
        self.remove_button.setEnabled(bool(self.picked(self.right)))
        self.up_button.setEnabled(bool(self.picked(self.right)))
        self.down_button.setEnabled(bool(self.picked(self.right)))
        if not full and self.problem.text() == self.pick["full"]:
            self.problem.setText("")
        elif full:
            self.problem.setText(self.pick["full"])

    @staticmethod
    def picked(box):
        return [box.item(i).data(Qt.ItemDataRole.UserRole) for i in range(box.count()) if box.item(i).isSelected()]

    def to_add(self):
        """The selected entries of the left list; with none selected, its current row."""
        chosen = self.picked(self.left)
        current = self.left.currentItem()
        if not chosen and current is not None and current.flags() & Qt.ItemFlag.ItemIsSelectable:
            chosen = [current.data(Qt.ItemDataRole.UserRole)]
        return chosen

    def add_item(self, item):
        """A double click adds the entry that was double-clicked."""
        if item.flags() & Qt.ItemFlag.ItemIsSelectable:
            self.add([item.data(Qt.ItemDataRole.UserRole)])

    def add(self, new=None):
        new = new or self.to_add()
        if not new:
            return
        try:
            self.members, _ = form.joined(self.members, new, self.pick)
        except form.FormError as e:
            self.problem.setText(str(e))
            return
        self.problem.setText("")
        self.fill(keep=set(new))

    def remove(self):
        gone = set(self.picked(self.right))
        if gone:
            self.members = [n for n in self.members if n not in gone]
            self.problem.setText("")
            self.fill()

    def move(self, by):
        chosen = set(self.picked(self.right))
        if chosen:
            self.members = form.moved(self.members, chosen, by)
            self.fill(keep=chosen)


class ChannelDrag(QtCore.QObject):
    """Drag to move channels in the Channels list. The drag starts on
    the No. cell, so a click on the other cells still opens the cell editor. A line
    shows where the channels go; the page does the move (TemplatePage.drop_channels).
    Only in channel number order: a sorted list says how to get back to it."""

    MIME = "application/x-s6cps-channels"

    def __init__(self, page, table, frozen):
        super().__init__(table)
        self.page, self.table, self.frozen = page, table, frozen
        self.start = None
        self.line = None
        for view in (frozen, table):
            view.viewport().setAcceptDrops(True)
            view.viewport().installEventFilter(self)

    def view_of(self, viewport):
        return self.frozen if viewport is self.frozen.viewport() else self.table

    def before_at(self, view, pos):
        """(the number of the channel in front of which a drop goes, the y of the line)."""
        order = [e["number"] for e in self.page.shown("channels")]
        index = view.indexAt(pos)
        if not index.isValid():
            last = view.visualRect(view.model().index(len(order) - 1, 0)) if order else QtCore.QRect()
            return None, last.bottom()
        rect = view.visualRect(index)
        row = index.row() + (1 if pos.y() > rect.center().y() else 0)
        return (order[row] if row < len(order) else None), (rect.bottom() if row > index.row() else rect.top())

    def show_line(self, viewport, y):
        if self.line is None or self.line.parent() is not viewport:
            self.hide_line()
            self.line = QtWidgets.QFrame(viewport)
            self.line.setStyleSheet("background: %s;" % self.page.host.colours["BLUE"])
        self.line.setGeometry(0, max(0, y - 1), viewport.width(), 2)
        self.line.show()

    def hide_line(self):
        if self.line is not None:
            self.line.deleteLater()
            self.line = None

    def eventFilter(self, viewport, event):
        kind, Type = event.type(), QtCore.QEvent.Type
        try:
            if kind == Type.MouseButtonPress and viewport is self.frozen.viewport():
                index = self.frozen.indexAt(event.position().toPoint())
                left = event.button() == Qt.MouseButton.LeftButton
                self.start = event.position().toPoint() if left and index.isValid() and index.column() == 0 else None
            elif kind == Type.MouseMove and self.start is not None:
                if not event.buttons() & Qt.MouseButton.LeftButton:
                    self.start = None
                elif (event.position().toPoint() - self.start).manhattanLength() >= \
                        QtWidgets.QApplication.startDragDistance():
                    self.start = None
                    if self.page.channel_sort:
                        self.page.host.show_progress(form.MOVE_ONLY_IN_ORDER)
                        return True
                    numbers = self.page.selected_numbers(self.table)
                    if numbers:
                        drag = QtGui.QDrag(viewport)
                        data = QtCore.QMimeData()
                        data.setData(self.MIME, QtCore.QByteArray(",".join(map(str, numbers)).encode()))
                        drag.setMimeData(data)
                        drag.exec(Qt.DropAction.MoveAction)
                        self.hide_line()
                    return True
            elif kind == Type.MouseButtonRelease:
                self.start = None
            elif kind in (Type.DragEnter, Type.DragMove) and event.mimeData().hasFormat(self.MIME):
                view = self.view_of(viewport)
                pos = event.position().toPoint()
                if kind == Type.DragMove:           # near the top or the bottom: the list scrolls
                    bar = self.table.verticalScrollBar()
                    if pos.y() < theme.ROW:
                        bar.setValue(bar.value() - bar.singleStep())
                    elif pos.y() > viewport.height() - theme.ROW:
                        bar.setValue(bar.value() + bar.singleStep())
                self.show_line(viewport, self.before_at(view, pos)[1])
                event.setDropAction(Qt.DropAction.MoveAction)
                event.accept()
                return True
            elif kind == Type.DragLeave:
                self.hide_line()
                return True
            elif kind == Type.Drop and event.mimeData().hasFormat(self.MIME):
                self.hide_line()
                numbers = [int(n) for n in event.mimeData().data(self.MIME).data().decode().split(",") if n]
                before, _ = self.before_at(self.view_of(viewport), event.position().toPoint())
                event.setDropAction(Qt.DropAction.MoveAction)
                event.accept()
                QtCore.QTimer.singleShot(0, lambda: self.page.drop_channels(numbers, before))
                return True
        except RuntimeError:                        # the list was replaced during the drag
            return False
        return False


class EntryDialog(QtWidgets.QDialog):
    """A form for one entry. `check(entry)` gives the reason the entry cannot
    be used, or None; the dialog stays open until the entry can be used."""

    def __init__(self, parent, title, check, colours):
        super().__init__(parent)
        self.setWindowTitle(title)
        self.setMinimumWidth(440)
        self.check = check
        self.entry = None
        layout = QtWidgets.QVBoxLayout(self)
        self.form = QtWidgets.QFormLayout()
        self.form.setHorizontalSpacing(16)
        self.form.setVerticalSpacing(8)
        self.form.setLabelAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter)
        layout.addLayout(self.form)
        self.problem = label(wrap=True)
        self.problem.setStyleSheet("color: %s;" % colours["RED"])
        self.problem.setVisible(False)
        layout.addWidget(self.problem)
        row = QtWidgets.QHBoxLayout()
        row.addStretch(1)
        cancel = QtWidgets.QPushButton("Cancel")
        ok = QtWidgets.QPushButton("OK")
        ok.setObjectName("primary")
        ok.setDefault(True)
        cancel.clicked.connect(self.reject)
        ok.clicked.connect(self.accept)
        row.addWidget(cancel)
        row.addWidget(ok)
        layout.addLayout(row)

    def say(self, title, text=None):
        """For a new entry: its own title, and a line that says where its data came from."""
        self.setWindowTitle(title)
        if text:
            self.layout().insertWidget(0, label(text, "note", wrap=True))

    def number_box(self, value, highest):
        box = QtWidgets.QSpinBox()
        box.setRange(1, highest)
        box.setButtonSymbols(QtWidgets.QAbstractSpinBox.ButtonSymbols.NoButtons)
        box.setValue(value)
        return box

    def name_box(self, value, size=tp.NAME_SIZE):
        """A name box that takes `size` characters. A longer name that the codeplug has already
        stays whole, so it is not cut without a word: the check then asks for a shorter one."""
        box = QtWidgets.QLineEdit(value)
        box.setMaxLength(max(size, len(value or "")))
        return box

    @staticmethod
    def combo(choices, current, keep=False):
        """`keep`: a value that the list does not offer stays in the list, so the form does not change it."""
        box = QuietCombo()
        box.addItems(choices)
        if keep and current not in choices:
            box.addItem(current)
        if current in choices or keep:
            box.setCurrentText(current)
        return box

    @staticmethod
    def pick(choices, current, text_of, tip):
        """A list of (value, text). A value that the list does not offer is shown and kept."""
        box = QuietCombo()
        for value, text in choices:
            box.addItem(text, value)
        if box.findData(current) < 0:
            box.addItem(text_of(current), current)
        box.setCurrentIndex(box.findData(current))
        box.setToolTip("<qt>%s</qt>" % tip)
        return box

    def read(self):
        raise NotImplementedError

    def accept(self):
        try:
            entry = self.read()
            wrong = self.check(entry)
        except form.FormError as e:
            wrong = str(e)
        if wrong:
            self.problem.setText(wrong)
            self.problem.setVisible(True)
            return
        self.entry = entry
        super().accept()


SPDR_RATE_HINT = ("The voice data rate of this channel, in bits per second. 1600 is the standard. "
                  "3200 uses both time slots.")


class ChannelDialog(EntryDialog):
    def __init__(self, parent, entry, lists, check, colours):
        super().__init__(parent, "Channel", check, colours)
        self.setObjectName("channelWindow")
        self.colours = colours
        self.source = entry
        v = form.channel_values(entry)
        contacts = [form.NONE] + [form.choice_text(c) for c in lists["contacts"]]
        groups = [form.NONE] + [form.choice_text(g) for g in lists["rx_group_lists"]]
        current = lambda entries, number: next((form.choice_text(e) for e in entries if e["number"] == number),
                                               form.NONE)
        self.number = self.number_box(v["number"], tp.CHANNELS_MAX)
        self.name = self.name_box(v["name"])
        self.type = self.combo(form.CHANNEL_TYPES, v["type"])
        self.rx = QtWidgets.QLineEdit(v["rx"])
        self.tx = QtWidgets.QLineEdit(v["tx"])
        self.rx_only = Toggle()
        self.rx_only.setChecked(v["rx_only"])
        self.talkaround = Toggle()
        self.talkaround.setChecked(bool(v["talkaround"]))
        self.talkaround.setToolTip("<qt>The channel transmits on its RX frequency. The TX frequency stays in the codeplug.</qt>")
        self.colour_code = QtWidgets.QSpinBox()
        self.colour_code.setRange(0, 15)
        self.colour_code.setButtonSymbols(QtWidgets.QAbstractSpinBox.ButtonSymbols.NoButtons)
        self.colour_code.setValue(v["colour_code"])
        self.slot = self.combo(["1", "2"], v["slot"])
        self.contact = self.combo(contacts, current(lists["contacts"], v["contact"]))
        self.group_list = self.combo(groups, current(lists["rx_group_lists"], v["group_list"]))
        self.encryption = self.combo(form.ENCRYPTION, v["encryption"], keep=True)
        self.spdr_rate = self.combo(form.SPDR_RATES, v["spdr_rate"])
        self.spdr_rate.setToolTip("<qt>%s</qt>" % SPDR_RATE_HINT)
        self.rx_tone = self.combo(form.TONES, v["rx_tone"], keep=True)
        self.tx_tone = self.combo(form.TONES, v["tx_tone"], keep=True)
        for box in (self.rx_tone, self.tx_tone):
            box.setToolTip("None, a CTCSS frequency (CTCSS 88.5) or a DCS code (DCS 065N).")
        self.bandwidth = self.combo(form.BANDWIDTHS, v["bandwidth"])
        self.power = self.pick(form.power_choices(), v["power"], form.power_text,
                               "The transmit power of this channel. Only a 10 W radio has V-HI (10 W).")
        self.tot = self.pick(form.tot_choices(), v["tot"], form.tot_text,
                             "The longest time of one transmission on this channel.")
        self.squelch = self.pick(form.squelch_choices(), v["squelch"], form.squelch_level_text,
                                 "The squelch of this channel. From Radio uses the squelch setting of the radio.")
        self.admit = self.pick(form.admit_choices(True), v["admit"], form.admit_text,
                               "When the radio can transmit on this channel. Always: at any time. "
                               "Channel Free: only when there is no signal on the channel. "
                               "Color Code Free: only when there is no call with the Color Code of this channel. "
                               "If the channel is busy, the radio gives a tone and does not transmit.")
        self.zone_skip = Toggle()
        self.zone_skip.setChecked(bool(v["zone_skip"]))
        self.zone_skip.setToolTip("<qt>A scan of the zone does not stop on this channel.</qt>")
        for text, box in (("Channel Number", self.number), ("Channel Name", self.name),
                          ("Channel Type", self.type), ("RX Frequency (MHz)", self.rx),
                          ("TX Frequency (MHz)", self.tx), ("RX Only", self.rx_only),
                          ("Talkaround", self.talkaround)):
            self.form.addRow(text, box)
        for one in (self.name, self.form.labelForField(self.name)):
            one.setToolTip("<qt>%s</qt>" % CHANNEL_NAME_HINT)
        self.digital = (("Color Code", self.colour_code), ("Time Slot", self.slot), ("Contact", self.contact),
                        ("RX Group List", self.group_list), ("Encryption", self.encryption))
        self.spdr = (("SPDR Rate", self.spdr_rate),)
        self.analog = (("RX Tone", self.rx_tone), ("TX Tone", self.tx_tone),
                       ("Bandwidth (kHz)", self.bandwidth), ("Squelch", self.squelch))
        for text, box in self.digital + self.spdr + self.analog + (
                ("Admit Criteria", self.admit), ("Channel Power", self.power), ("Time-Out Timer", self.tot),
                ("Zone Scan Skip", self.zone_skip)):
            self.form.addRow(text, box)
        self.type.currentTextChanged.connect(self.show_type)
        self.spdr_rate.currentTextChanged.connect(self.show_slot)
        self.show_type()

    def show_type(self):
        spdr = self.type.currentText() == "SPDR"
        digital = spdr or self.type.currentText() == "DMR"
        # The left edge in the mode colour, as each row of the list and the card of the radio.
        colour = theme.mode_colour(self.colours, self.type.currentText())
        self.setStyleSheet("QDialog#channelWindow { border-left: 6px solid %s; }" % colour if colour else "")
        self.offer(self.encryption, form.ENCRYPTION_SPDR if spdr else form.ENCRYPTION)
        tot = self.tot.currentData()
        self.tot.clear()
        for value, text in form.tot_choices(spdr):
            self.tot.addItem(text, value)
        if self.tot.findData(tot) < 0 and not spdr:         # a value the list does not offer is kept
            self.tot.addItem(form.tot_text(tot), tot)
        self.tot.setCurrentIndex(self.tot.findData(form.spdr_tot(tot) if spdr else tot))
        wanted = tp.cp.admit(self.admit.currentData() or 0, digital)       # Color Code Free is Channel Free on analog
        self.admit.clear()
        for value, text in form.admit_choices(digital):
            self.admit.addItem(text, value)
        self.admit.setCurrentIndex(max(0, self.admit.findData(wanted)))
        for rows, visible in ((self.digital, digital), (self.spdr, spdr), (self.analog, not digital)):
            for _, box in rows:
                self.show_row(box, visible)
        self.show_slot()

    def show_slot(self):
        """An SPDR channel at 3200 uses both time slots: no Time Slot. The value stays in its box."""
        kind = self.type.currentText()
        both = kind == "SPDR" and form.rate_value(self.spdr_rate.currentText()) == tp.cp.SPDR_RATE_BOTH_SLOTS
        self.show_row(self.slot, form.MODE_OF[kind] in tp.cp.DIGITAL and not both)
        self.adjustSize()

    def show_row(self, box, visible):
        try:
            self.form.setRowVisible(box, visible)
        except AttributeError:                      # an older Qt: show the row, but not for use
            box.setEnabled(visible)

    @staticmethod
    def offer(box, choices):
        """The Encryption choices of the Channel Type. An SPDR channel has no Off: Off becomes Key 1."""
        current = box.currentText()
        box.clear()
        box.addItems(choices)
        if current not in choices and current != form.OFF:
            box.addItem(current)                            # a value the list does not offer is kept
        box.setCurrentText(current if box.findText(current) >= 0 else choices[0])

    def read(self):
        return form.channel_from(self.source, {
            "number": self.number.value(), "name": self.name.text(), "type": self.type.currentText(),
            "rx": self.rx.text(), "tx": self.tx.text(), "rx_only": self.rx_only.isChecked(),
            "talkaround": self.talkaround.isChecked(),
            "colour_code": self.colour_code.value(), "slot": self.slot.currentText(),
            "contact": form.choice_number(self.contact.currentText()),
            "group_list": form.choice_number(self.group_list.currentText()),
            "encryption": self.encryption.currentText(), "spdr_rate": self.spdr_rate.currentText(),
            "rx_tone": self.rx_tone.currentText(), "tx_tone": self.tx_tone.currentText(),
            "bandwidth": self.bandwidth.currentText(),
            "power": self.power.currentData(), "tot": self.tot.currentData(),
            "squelch": self.squelch.currentData(), "zone_skip": self.zone_skip.isChecked(),
            "admit": self.admit.currentData() or 0})


class ImportDialog(QtWidgets.QDialog):
    """The channels of a list file, before they go into the codeplug. The
    operator selects the lines, can change a Channel Name, and can name a zone."""

    def __init__(self, parent, file_name, kind, rows, like, colours):
        super().__init__(parent)
        self.setWindowTitle("Import Channels")
        self.resize(1280, 560)
        self.rows, self.chosen, self.zone_name = rows, [], ""
        layout = QtWidgets.QVBoxLayout(self)
        usable = sum(1 for r in rows if not r["note"])
        layout.addWidget(label("%s (%s): %d of %d lines can become channels. The Note says why a line cannot."
                               % (file_name, kind, usable, len(rows)), wrap=True))
        layout.addWidget(label("Each new channel is a copy of channel %d (%s) with the frequencies and the squelch "
                               "of its line. A DMR channel gets no Contact: set one before you transmit."
                               % (like["number"], like["name"]), "note", wrap=True))
        t = self.table = QtWidgets.QTableWidget(len(rows), len(form.IMPORT_COLUMNS))
        t.setHorizontalHeaderLabels(form.IMPORT_COLUMNS)
        t.verticalHeader().setVisible(False)
        t.setSelectionMode(QtWidgets.QAbstractItemView.SelectionMode.NoSelection)
        for at, row in enumerate(rows):
            ok = not row["note"]
            for column, text in enumerate(form.import_row(row)):
                item = QtWidgets.QTableWidgetItem(str(text))
                flags = Qt.ItemFlag.ItemIsEnabled if ok else Qt.ItemFlag.NoItemFlags
                if column == 0:
                    if ok:
                        flags |= Qt.ItemFlag.ItemIsUserCheckable | Qt.ItemFlag.ItemIsEditable
                    item.setCheckState(Qt.CheckState.Checked if ok else Qt.CheckState.Unchecked)
                    item.setToolTip("Clear the box to leave the line out. Double-click to change the name.")
                item.setFlags(flags)
                t.setItem(at, column, item)
        t.setTextElideMode(Qt.TextElideMode.ElideNone)
        t.resizeColumnsToContents()
        for column in range(t.columnCount()):               # room for the full name, squelch and column title
            t.setColumnWidth(column, t.columnWidth(column) + (70 if column == 0 else 28))
        t.horizontalHeader().setStretchLastSection(True)
        layout.addWidget(t, 1)
        line = QtWidgets.QHBoxLayout()
        self.zone = QtWidgets.QLineEdit()
        self.zone.setMaxLength(tp.NAME_SIZE)
        self.zone.setPlaceholderText("No zone")
        self.zone.setFixedWidth(220)
        self.zone.setToolTip("<qt>Put the new channels in a new zone with this name. Leave empty for no zone.</qt>")
        line.addWidget(label("Zone Name"))
        line.addWidget(self.zone)
        line.addStretch(1)
        layout.addLayout(line)
        self.problem = label(wrap=True)
        self.problem.setStyleSheet("color: %s;" % colours["RED"])
        self.problem.setVisible(False)
        layout.addWidget(self.problem)
        buttons = QtWidgets.QHBoxLayout()
        buttons.addStretch(1)
        cancel, ok = QtWidgets.QPushButton("Cancel"), QtWidgets.QPushButton("Import")
        ok.setObjectName("primary")
        ok.setDefault(True)
        ok.setEnabled(bool(usable))
        cancel.clicked.connect(self.reject)
        ok.clicked.connect(self.accept)
        buttons.addWidget(cancel)
        buttons.addWidget(ok)
        layout.addLayout(buttons)

    def accept(self):
        chosen, wrong = [], None
        for at, row in enumerate(self.rows):
            item = self.table.item(at, 0)
            if row["note"] or item.checkState() != Qt.CheckState.Checked:
                continue
            name = item.text().strip()
            fault = tp._name_problem(name)
            if fault and not wrong:
                wrong = "Line %d: The Channel Name %s." % (at + 1, fault)
            chosen.append(dict(row, name=name))
        zone = self.zone.text().strip()
        if not wrong and not chosen:
            wrong = "No line is selected."
        if not wrong and zone and tp._name_problem(zone):
            wrong = "The Zone Name %s." % tp._name_problem(zone)
        if wrong:
            self.problem.setText(wrong)
            self.problem.setVisible(True)
            return
        self.chosen, self.zone_name = chosen, zone
        super().accept()


class ZoneDialog(EntryDialog):
    def __init__(self, parent, entry, lists, check, colours):
        super().__init__(parent, "Zone", check, colours)
        self.source = entry
        self.number = self.number_box(entry["number"], form.HIGHEST["zones"])
        self.name = self.name_box(entry["name"])
        self.members = Picker(form.PICKS["zones"], lists["channels"], entry["channels"], colours)
        self.names = {c["number"]: c["name"] for c in lists["channels"]}
        p1, sample = tp.scan_of(entry)
        # Zone scan (firmware 1.3.23): P1 offers None, Selected Channel and the zone's channels.
        self.p1 = self.pick(form.priority_choices(entry["channels"], self.names), p1,
                            lambda v: form.priority_text(v, self.names), words.SCAN_HINTS["p1"])
        self.sample = self.pick(form.sample_choices(), sample, form.sample_text, words.SCAN_HINTS["sample"])
        self.members.on_change = self.offer_members
        self.setMinimumWidth(760)
        self.form.addRow("Zone Number", self.number)
        self.form.addRow("Zone Name", self.name)
        self.form.addRow("Channels", self.members)
        self.form.addRow("P1", self.p1)
        self.form.addRow("Priority Sample Time", self.sample)

    def offer_members(self):
        """P1 offers the channels that are in the zone now; the value stays if it can."""
        box = self.p1
        value = box.currentData()
        box.blockSignals(True)
        box.clear()
        for v, text in form.priority_choices(self.members.value(), self.names):
            box.addItem(text, v)
        box.setCurrentIndex(box.findData(value) if box.findData(value) >= 0 else box.findData(cp.SCAN_SELECTED))
        box.blockSignals(False)

    def read(self):
        new = copy.deepcopy(self.source)
        new.update(number=self.number.value(), name=self.name.text().strip(), channels=self.members.value(),
                   p1=self.p1.currentData(), sample=self.sample.currentData())
        return new


CONTACT_NAME_HINT = ("The name of the contact, 1 to 15 characters. When this contact calls, the radio shows "
                     "the whole name. A name of 1 to 9 characters is large, 10 to 12 characters a little "
                     "smaller, and 13 to 15 characters medium.")
# The sizes: firmware 1.3.41.
CHANNEL_NAME_HINT = ("The name on the display of the radio, 1 to 16 characters. A name of 1 to 6 characters "
                     "is large, 7 to 9 characters a little smaller, and 10 to 13 characters medium. A name "
                     "of 14 to 16 characters is shown on two lines.")


class ContactDialog(EntryDialog):
    def __init__(self, parent, entry, lists, check, colours):
        super().__init__(parent, "Contact", check, colours)
        self.source = entry
        self.number = self.number_box(entry["number"], form.HIGHEST["contacts"])
        self.name = self.name_box(entry["name"], tp.CONTACT_NAME_SIZE)
        self.call_type = self.combo(form.CALL_TYPES, form.cp.CALL_TYPE[entry["call_type"]])
        self.call_id = QtWidgets.QLineEdit(str(entry["call_id"]))
        self.form.addRow("Contact Number", self.number)
        self.form.addRow("Contact Name", self.name)
        for one in (self.name, self.form.labelForField(self.name)):
            one.setToolTip("<qt>%s</qt>" % CONTACT_NAME_HINT)
        self.form.addRow("Call Type", self.call_type)
        self.form.addRow("Call ID", self.call_id)

    def read(self):
        if not form.is_number(self.call_id.text().strip()):
            raise form.FormError("The Call ID must be a number from 1 to 16777215.")
        new = copy.deepcopy(self.source)
        new.update(number=self.number.value(), name=self.name.text().strip(),
                   call_type=form.CALL_TYPE_OF[self.call_type.currentText()],
                   call_id=int(self.call_id.text().strip()))
        return new


class GroupDialog(EntryDialog):
    def __init__(self, parent, entry, lists, check, colours):
        super().__init__(parent, "RX Group List", check, colours)
        self.source = entry
        self.number = self.number_box(entry["number"], form.HIGHEST["rx_group_lists"])
        self.name = self.name_box(entry["name"])
        self.members = Picker(form.PICKS["rx_group_lists"], lists["contacts"], entry["contacts"], colours)
        self.setMinimumWidth(760)
        self.form.addRow("RX Group List Number", self.number)
        self.form.addRow("RX Group List Name", self.name)
        self.form.addRow("Contacts", self.members)

    def read(self):
        new = copy.deepcopy(self.source)
        new.update(number=self.number.value(), name=self.name.text().strip(), contacts=self.members.value())
        return new


DIALOGS = {"channels": ChannelDialog, "zones": ZoneDialog, "contacts": ContactDialog, "rx_group_lists": GroupDialog}


FIELD_MIN, FIELD_MAX = 130, 220         # the width of a settings field


class QuietCombo(QtWidgets.QComboBox):
    """A list box that the mouse wheel does not change: the wheel moves the page."""

    def wheelEvent(self, event):
        event.ignore()


class QuietSpin(QtWidgets.QSpinBox):
    def wheelEvent(self, event):
        event.ignore()


def values(settings):
    """The settings without the option that writes them; None if there are none."""
    return None if settings is None else {k: v for k, v in settings.items() if k != "write"}


class TemplatePage(QtWidgets.QWidget):
    """The Codeplug of the window: the one working set of Channels, Zones,
    Contacts and RX Group Lists, and the settings (Radio ID and Radio
    Alias too). Read fills it from a radio, Open Template fills it from the saved
    Template, Write sends it, Save Template saves its lists as the Template.

    `host` is the window: it gives the colors and the confirm dialog."""

    def __init__(self, host):
        super().__init__()
        self.host = host
        self.template = None            # the codeplug as displayed and edited here
        self.base = None                # the same, as it was opened, read or saved
        self.saved = None               # the Template as it is in the file
        self.origin = None              # where the codeplug came from, in words
        self.radio_has = None           # after a Read or a Write: (unit, its codeplug record or None, the codeplug)
        self.tables = {}
        self.channel_sort = None        # (column name, descending) of a heading click, or None: number order
        self.compared = None            # (differs, problems of the lists): found again after each refresh
        layout = QtWidgets.QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(8)
        self.title = label("CODEPLUG", "pagetitle")     # the name of the part that is displayed
        layout.addWidget(self.title)
        self.about = label("", "about", wrap=True)      # words.SCREEN_DESCRIPTIONS of the part
        self.about.setVisible(False)
        layout.addWidget(self.about)
        self.summary = label(name="value", wrap=True)
        self.problem = label(wrap=True)
        layout.addWidget(self.summary)
        layout.addWidget(self.problem)

        self.stack = QtWidgets.QStackedWidget()
        self.holders = {}
        self.buttons = {}               # the Add, Edit and Delete buttons of each list
        for kind, *_ in TABS:
            page = QtWidgets.QWidget()
            whole = QtWidgets.QVBoxLayout(page)
            whole.setContentsMargins(0, 0, 0, 0)
            whole.setSpacing(8)
            row = QtWidgets.QHBoxLayout()
            row.setSpacing(4)
            self.buttons[kind] = []
            for text, tip, slot in (
                    ("Add", "Adds an entry to the list. A new channel is a copy of the selected channel."
                     if kind == "channels" else "Adds an entry to the list.", self.add),
                    ("Edit", "Opens the selected entry.", self.edit),
                    ("Delete", "Removes the selected entry from the codeplug.", self.delete)):
                button = QtWidgets.QPushButton(text)
                button.setToolTip(tip)
                button.clicked.connect(lambda checked=False, slot=slot, k=kind: slot(k))
                row.addWidget(button)
                self.buttons[kind].append(button)
            if kind == "channels":
                button = QtWidgets.QPushButton("Import Channels")
                button.setToolTip("<qt>Adds channels from a RepeaterBook or CHIRP list file (CSV) to the codeplug.</qt>")
                button.clicked.connect(lambda checked=False: self.import_channels())
                row.addSpacing(12)
                row.addWidget(button)
            row.addStretch(1)
            whole.addLayout(row)
            holder = QtWidgets.QVBoxLayout()
            holder.setContentsMargins(0, 0, 0, 0)
            whole.addLayout(holder, 1)
            self.holders[kind] = holder
            self.stack.addWidget(page)

        # The Codeplug Display Name, the Radio ID and the Radio Alias: the window shows this part in the
        # Radio view.
        self.identity_area = QtWidgets.QWidget()
        self.identity_area.setObjectName("identityArea")
        self.identity_area.setStyleSheet("#identityArea { background: transparent; }")      # the color of the card
        box = QtWidgets.QVBoxLayout(self.identity_area)
        box.setContentsMargins(0, 0, 0, 0)
        box.setSpacing(8)
        self.display_name = QtWidgets.QLineEdit()
        self.display_name.setMaxLength(template.DISPLAY_MAX)
        self.display_name.setValidator(QtGui.QRegularExpressionValidator(
            QtCore.QRegularExpression("[ -~]{0,%d}" % template.DISPLAY_MAX), self.display_name))
        self.display_name.setMaximumWidth(320)
        self.display_name.setToolTip(words.DISPLAY_NAME_HINT)
        self.display_name.textEdited.connect(self.display_edited)
        shown = QtWidgets.QFormLayout()
        shown.setHorizontalSpacing(16)
        shown.addRow(words.DISPLAY_NAME, self.display_name)
        shown.labelForField(self.display_name).setToolTip(words.DISPLAY_NAME_HINT)
        box.addLayout(shown)
        box.addSpacing(12)
        self.radio_write = Toggle(words.WRITE_RADIO, lambda: self.host.colours)
        self.radio_id = QtWidgets.QLineEdit()
        self.radio_id.setMaxLength(8)
        self.radio_id.setMaximumWidth(220)
        self.radio_alias = QtWidgets.QLineEdit()
        self.radio_alias.setMaxLength(tp.ALIAS_SIZE)
        self.radio_alias.setMaximumWidth(220)
        fields = QtWidgets.QFormLayout()
        fields.setHorizontalSpacing(16)
        fields.setVerticalSpacing(8)
        fields.addRow("Radio ID", self.radio_id)
        fields.addRow("Radio Alias", self.radio_alias)
        box.addWidget(self.radio_write)
        box.addLayout(fields)
        box.addWidget(label("If the option is off, a Write keeps the Radio ID and the Radio Alias that the radio has. "
                            "The option goes on when you type in these fields. It goes off after each Write "
                            "and after each Read. "
                            "The Radio ID and the Radio Alias are not saved with the codeplug.", "note", wrap=True))
        self.identity_problem = label("", "problem", wrap=True)
        self.identity_problem.setVisible(False)
        box.addWidget(self.identity_problem)

        # The settings views: one group of the radio settings each. The option that writes them is
        # here and in the Write window; both show the same.
        general = self.settings_area = QtWidgets.QScrollArea()
        general.setWidgetResizable(True)
        inner = QtWidgets.QWidget()
        general.setWidget(inner)
        box = QtWidgets.QVBoxLayout(inner)
        box.setContentsMargins(0, 0, 12, 0)
        box.setSpacing(4)
        self.settings_write = Toggle(words.WRITE_SETTINGS, lambda: self.host.colours)
        self.settings_write.toggled.connect(lambda on: self.set_option("settings", on))
        box.addWidget(self.settings_write)
        self.settings_note = label(words.SETTINGS_NONE, "note", wrap=True)
        box.addWidget(self.settings_note)
        self.buttons_note = label("The functions work on the channel screen and on the VFO screen of the radio. "
                                  "A side button that is held together with a key does what it did before.", "note", wrap=True)
        box.addWidget(self.buttons_note)
        self.setting_boxes, self.setting_labels = {}, {}
        self.setting_groups = []
        self.group = st.GROUPS[0]       # the group that is displayed
        self.setting_parts = []         # (frame, the names of its settings)
        for group in st.GROUPS:
            page = QtWidgets.QWidget()
            column = QtWidgets.QVBoxLayout(page)
            column.setContentsMargins(0, 0, 0, 0)
            column.setSpacing(4)
            fields = {f[0]: f for f in st.FIELDS if f[1] == group}
            for heading, names in st.PARTS.get(group, (("", tuple(fields)),)):
                frame = QtWidgets.QGroupBox(heading)
                if not heading:         # the title of the view names it: no space for a heading
                    frame.setStyleSheet("QGroupBox { margin-top: 0; }")
                halves = QtWidgets.QHBoxLayout(frame)       # two columns, down and then across
                halves.setSpacing(36)                       # less to scroll
                half = (len(names) + 1) // 2
                for part in (names[:half], names[half:]):
                    rows = QtWidgets.QFormLayout()
                    rows.setHorizontalSpacing(16)
                    rows.setVerticalSpacing(4)
                    for name in part:
                        self.add_setting(rows, fields[name])
                    halves.addLayout(rows)
                halves.addStretch(1)
                self.setting_parts.append((frame, names))
                column.addWidget(frame)
            wide = max(self.setting_labels[name].sizeHint().width() for name in fields)
            for name in fields:         # the fields of all parts start in one column
                self.setting_labels[name].setMinimumWidth(wide)
            self.fit_fields([self.setting_boxes[name] for name in fields])
            self.setting_groups.append(page)
            box.addWidget(page)
        box.addStretch(1)
        self.radio_write.toggled.connect(self.radio_edited)
        self.radio_id.textEdited.connect(self.identity_edited)
        self.radio_alias.textEdited.connect(self.identity_edited)
        self.stack.addWidget(general)
        self.keys_page = KeysPage(host)         # Encryption Keys: their own file, not part of the Template
        self.stack.addWidget(self.keys_page)
        layout.addWidget(self.stack, 1)
        self.open_template(ask=False)

    def add_setting(self, rows, field):
        """One setting: its name and its field, with the hint on both."""
        values = field[5]
        if field[3] == "text":
            one = QtWidgets.QLineEdit()
            one.setMaxLength(values)
            one.textEdited.connect(self.settings_edited)
        elif isinstance(values, tuple):
            one = QuietSpin()
            one.setRange(values[0], values[1])
            if values[2]:
                one.setSuffix(" " + values[2])
            one.valueChanged.connect(self.settings_edited)
        else:
            one = QuietCombo()
            one.setPlaceholderText(words.SETTING_KEPT)
            for value in st.allowed(field):
                one.addItem(st.value_text(field, value), value)
            one.currentIndexChanged.connect(self.settings_edited)
        rows.addRow(field[2], one)
        hint = "<qt>%s</qt>" % html.escape(st.HINTS[field[0]])     # rich text: long hints wrap
        one.setToolTip(hint)
        rows.labelForField(one).setToolTip(hint)
        self.setting_boxes[field[0]] = one
        self.setting_labels[field[0]] = rows.labelForField(one)

    @staticmethod
    def fit_fields(boxes):
        """The fields of one view have one width, for the longest value; a longer one has its own."""
        def need(box):
            texts = [box.itemText(i) for i in range(box.count())] if isinstance(box, QtWidgets.QComboBox) else \
                ["0" * box.maxLength()] if isinstance(box, QtWidgets.QLineEdit) else []
            return max([box.fontMetrics().horizontalAdvance(text) for text in texts] or [0]) + 44     # border and arrow
        common = max([FIELD_MIN] + [need(box) for box in boxes if need(box) <= FIELD_MAX])
        for box in boxes:
            box.setFixedWidth(max(common, need(box)))

    def show_title(self, title, view):
        """The title of the part, and its plain description under it, if it has one."""
        self.title.setText(title)
        self.about.setText(words.SCREEN_DESCRIPTIONS.get(view, ""))
        self.about.setVisible(view in words.SCREEN_DESCRIPTIONS)

    def show_list(self, kind):
        self.show_title(next(t[1] for t in TABS if t[0] == kind).upper(), kind)
        self.stack.setCurrentIndex([t[0] for t in TABS].index(kind))

    def show_settings(self, group):
        """One group of the settings (st.GROUPS)."""
        if group != self.group:
            self.settings_area.verticalScrollBar().setValue(0)
        self.group = group
        self.show_title(group.upper(), group)
        self.show_settings_of(self.power_names)
        self.stack.setCurrentIndex(len(TABS))

    def show_keys(self):
        self.show_title("ENCRYPTION KEYS", "keys")
        self.summary.setVisible(False)
        self.stack.setEnabled(True)
        self.stack.setCurrentIndex(len(TABS) + 1)

    def leave_keys(self):
        self.summary.setVisible(True)
        self.stack.setEnabled(self.template is not None or self.stack.currentIndex() == len(TABS) + 1)

    # -- state ---------------------------------------------------------------------

    @property
    def changed(self):
        """Edited here after it was opened, read or saved."""
        def plain(codeplug):                # an option that is off is not a change
            out = dict(codeplug or {})
            if not (out.get("radio") or {}).get("write"):
                out.pop("radio", None)
            out["settings"] = values(out.get("settings"))
            return out
        return self.template is not None and plain(self.template) != plain(self.base)

    def compare(self):
        """(the lists are not those of the saved Template, the problems of the lists). The
        comparison examines each entry, so the result is kept until the next refresh()."""
        if self.compared is None:
            lists = self.lists()
            self.compared = (self.saved is None or not tp.same(lists, template.lists_of(self.saved)),
                             tp.problems(lists))
        return self.compared

    @property
    def differs(self):
        """The lists, or the Codeplug Display Name, are not those of the saved Template."""
        if self.template is None:
            return False
        mine, saved = self.template.get("display_name") or "", (self.saved or {}).get("display_name") or ""
        return self.compare()[0] or mine != saved

    @property
    def settings_differ(self):
        """The settings are not those of the saved Template. The option is not a change."""
        mine, saved = values((self.template or {}).get("settings")), values((self.saved or {}).get("settings"))
        return mine is not None and mine != saved

    @property
    def can_save(self):
        return (self.differs or (self.template is not None and self.settings_differ)) and not self.compare()[1]

    def problems(self):
        if self.template is None:
            return []
        return (self.compare()[1] + tp.radio_problems(self.template.get("radio"))
                + st.problems(self.template.get("settings")))

    def take(self, codeplug, origin):
        """Display this codeplug. It replaces the one that was displayed."""
        if codeplug.get("settings"):        # the option is off until the operator turns it on in the Write window
            codeplug["settings"]["write"] = False
        self.template = codeplug
        self.base = copy.deepcopy(codeplug)
        self.origin = origin
        self.radio_has = None
        self.refresh()

    def keep_changes(self, what, go="Replace"):
        """False if the operator does not want to lose the changes that were made here.
        `go`: the text of the button; for a Read it is "Read"."""
        return not self.changed or self.host.confirm(
            "Replace the changes to the codeplug?",
            "The codeplug has changes that are not saved. %s replaces them." % what,
            go, title=what)

    @property
    def name(self):
        """The name of the open Template."""
        return template.name()

    def open_template(self, ask=True):
        """Open Codeplug: the operator selects a saved codeplug file. Without `ask` (at the
        start): the default codeplug, not saved."""
        if not ask:
            self.saved = None
            self.take(actions.codeplug_new(), "new codeplug")
            return
        if not self.keep_changes("Open Codeplug"):
            return
        start = template.folder() if template.folder().is_dir() else paths.home()
        path, _ = QtWidgets.QFileDialog.getOpenFileName(self, "Open Codeplug", str(start),
                                                        "Codeplug (*%s)" % template.EXT)
        if not path:
            return
        try:
            self.saved = actions.template_open(path)
        except actions.ActionError as e:
            QtWidgets.QMessageBox.warning(self, "Open Codeplug", str(e))
            return
        self.take(copy.deepcopy(self.saved), "Template")
        self.host.template_saved()

    def new_codeplug(self):
        """New Codeplug: the default codeplug. It is not saved: Save Codeplug asks for a name."""
        if not self.keep_changes("New Codeplug"):
            return
        self.saved = None
        self.take(actions.codeplug_new(), "new codeplug")
        self.host.template_saved()

    def import_tyt(self):
        """Import TYT Codeplug: a file of the TYT CPS becomes a new codeplug. It is not saved."""
        title = words.TYT_IMPORT_TITLE
        if not self.keep_changes(title):
            return
        path, _ = QtWidgets.QFileDialog.getOpenFileName(self, title, str(Path.home()), words.TYT_IMPORT_FILES)
        if not path:
            return
        try:
            result = tyt_cps_file.convert(tyt_cps_file.read(path))
        except channel_import.ImportProblem as e:
            QtWidgets.QMessageBox.warning(self, title, str(e))
            return
        self.saved = None
        self.take(dict(template.new(result.lists, {"tyt_cps": True}), settings=result.settings, radio=result.radio),
                  "imported from %s" % Path(path).name)
        self.host.template_saved()
        self.host.show_view("channels")
        box, ok, cancel = question_box(self, title, words.TYT_IMPORT_DONE, words.tyt_import_lines(result), "OK")
        cancel.hide()                                   # nothing to decide: it only tells
        ok.setObjectName("primary")
        ok.setDefault(True)
        box.exec()

    def take_read(self, read):
        """Display the codeplug that was read from a radio (actions.read_connected)."""
        r = read.manifest["radio"]
        if r.get("radio_id") is None:                # a radio with no Radio ID: its name only
            origin = "read from radio %s" % (r.get("label") or "with no Radio ID")
        else:
            origin = "read from radio %s%s" % (r["radio_id"], " (%s)" % r["label"] if r.get("label") else "")
        self.take(actions.codeplug_of(read), origin)
        if r.get("unit") and not getattr(read, "empty", False):
            self.radio_has = (r["unit"], actions.radio_record(read), copy.deepcopy(self.template))

    def record_for(self, unit, settings=True):
        """The codeplug record for a Write of a codeplug that is not a saved one (actions.write_connected). As it
        was read or written last: the radio keeps its record, and a different radio gets a copy of it. With a
        change: no record, or only the Codeplug Display Name that was entered (revision 0: not a saved
        revision). `settings` False: the Write does not send the settings."""
        if self.radio_has is not None:
            of, record, has = self.radio_has
            if ((self.template.get("display_name") or "") == (has.get("display_name") or "")
                    and (not settings or values(self.template.get("settings")) == values(has.get("settings")))
                    and tp.same(self.lists(), template.lists_of(has))):
                return actions.KEEP_RECORD if unit and unit == of else record or actions.NO_RECORD
        name = template.display_name(self.template, "")
        return (name, 0, None) if name else actions.NO_RECORD

    def note_written(self, unit, record):
        """A Write of a codeplug that is not a saved one is completed."""
        if record is actions.KEEP_RECORD:
            record = self.radio_has[1]
        now = copy.deepcopy(self.template)
        if not (now.get("settings") or {}).get("write"):        # not sent: the radio has the settings it had
            now["settings"] = (self.radio_has[2] if self.radio_has else {}).get("settings")
        self.radio_has = (unit, None if record is actions.NO_RECORD else record, now)

    def written(self):
        """A Write is completed: both options go off."""
        for codeplug in (self.template, self.base):
            if (codeplug or {}).get("settings"):
                codeplug["settings"]["write"] = False
        radio = (self.template or {}).get("radio")
        if radio and radio.get("write"):
            radio["write"] = False
            if self.base and self.base.get("radio"):
                self.base["radio"] = copy.deepcopy(radio)
        self.refresh()

    def lists(self):
        return template.lists_of(self.template)

    def describe(self):
        """Where the displayed codeplug came from, for the line above the lists and the status bar."""
        if self.template is None:
            return "No codeplug"
        title = words.template_title(self.name, self.saved["revision"]) if self.saved else "New codeplug"
        if not self.differs:
            text = title
        elif self.origin and self.origin != "Template":
            text = self.origin[0].upper() + self.origin[1:]
        else:
            text = title
        if self.differs:
            text += ", not saved" if self.origin != "Template" else ", changes not saved"
        return text

    def radio_variant(self):
        """The key of the Radio Type ("5w", "dm32", ...): the type of the connected radio, else that of the
        radio that the codeplug was read from, else 5 W."""
        status = getattr(self.host, "status", None)
        ident = getattr(status, "identity", None)
        connected = getattr(ident, "roster_variant", None)
        said = getattr(ident, "variant_firmware", None)
        if said in radio_types.TYPES and radio_types.TYPES[said].link == radio_types.CABLE:
            connected = said                # a radio on a cable says its type; it needs no Radio Profile for that
        if connected in tp.cp.POWER_LEVELS:
            return connected
        unit = template.source_of(self.template).get("unit")
        try:
            entry = actions._radios().get(unit) if unit else None
        except actions.ActionError:
            entry = None
        return entry["variant"] if entry and entry.get("variant") in tp.cp.POWER_LEVELS else "5w"

    gps = None                  # the answer that the settings are shown for

    def radio_gps(self):
        """False: the connected radio says that it has no GPS receiver. True: it has one. None: not known."""
        return getattr(getattr(getattr(self.host, "status", None), "identity", None), "gps", None)

    def show_power_names(self, redraw=False):
        """The Channel Power levels of this type of radio: 4 on a 5 W radio, 5 on a 10 W radio.
        And only the settings that the radio uses."""
        variant, gps = self.radio_variant(), self.radio_gps()
        if gps != self.gps:
            self.gps = gps
            self.show_settings_of(variant)
            if redraw:
                self.show_screen()                          # its GPS icon
        if variant == getattr(self, "power_names", None):
            return
        self.power_names = variant
        form.POWER_VARIANT[0] = variant                      # the Channel Power column and form use the same names
        self.show_settings_of(variant)
        if redraw and self.template is not None:
            self.refresh()

    def show_settings_of(self, variant):
        """Only the settings that this Radio Type uses are shown."""
        for name, one in self.setting_boxes.items():
            for part in (one, self.setting_labels[name]):
                part.setVisible(st.used(name, variant, self.gps))
        self.buttons_note.setVisible(self.group == st.GROUPS[-1] and st.used("sb1_short", variant))
        self.show_gps_choices(variant)
        for frame, names in self.setting_parts:
            frame.setVisible(any(st.used(name, variant, self.gps) for name in names))
        for page, group in zip(self.setting_groups, st.GROUPS):
            page.setVisible(group == self.group and any(st.used(f[0], variant, self.gps)
                                                              for f in st.FIELDS if f[1] == group))

    def show_gps_choices(self, variant):
        """The GPS values that this Radio Type has. No value of the codeplug changes."""
        field, one = next(f for f in st.FIELDS if f[0] == "gps"), self.setting_boxes["gps"]
        offered = st.choices(field, variant)
        settings = (self.template or {}).get("settings") or {}
        value = st.shown("gps", settings.get("gps"), variant)
        if value is not None and value not in offered:         # a value that the radio's menu does not give
            offered = offered + [value]
        one.blockSignals(True)
        if [one.itemData(n) for n in range(one.count())] != offered:
            one.clear()
            for each in offered:
                one.addItem(st.value_text(field, each), each)
        one.setCurrentIndex(one.findData(value) if value is not None else -1 if settings else 0)
        one.blockSignals(False)
        for part in (one, self.setting_labels["gps"]):
            part.setToolTip("<qt>%s</qt>" % html.escape(st.hint("gps", variant)))

    def settings_edited(self, *_):
        """A radio setting changed."""
        settings = (self.template or {}).get("settings")
        if settings is None:
            return
        changed = self.sender()             # only the setting that was changed: the others keep their values
        for name, one in self.setting_boxes.items():
            if one is changed:
                settings[name] = (one.text() if isinstance(one, QtWidgets.QLineEdit) else
                                  one.value() if isinstance(one, QtWidgets.QSpinBox) else one.currentData())
        self.dim_settings()
        self.show_state()
        if changed is self.setting_boxes["gps"]:
            self.show_screen()                              # its GPS icon

    def dim_settings(self):
        """A setting that has no effect while another one is off is dimmed."""
        for name, other in st.NEEDS.items():
            on = self.setting_boxes[other].currentIndex() < 0 or bool(self.setting_boxes[other].currentData())
            self.setting_boxes[name].setEnabled(on)
            self.setting_labels[name].setEnabled(on)

    def set_option(self, part, on):
        """The option for the "radio" (Radio ID and Radio Alias) or the "settings", set in a view or in
        the Write window: the other one follows."""
        data = (self.template or {}).get(part)
        if data and data.get("write") != on:
            data["write"] = on
            self.refresh()

    def display_edited(self, text):
        """The Codeplug Display Name changed: it is saved with the codeplug."""
        if self.template is None:
            return
        self.template["display_name"] = text
        self.compared = None
        self.show_state()

    def identity_edited(self, *_):
        """The Radio ID or the Radio Alias was typed: its option goes on. It can be turned off again."""
        self.radio_write.blockSignals(True)
        self.radio_write.setChecked(True)
        self.radio_write.blockSignals(False)
        self.radio_edited()

    def radio_edited(self, *_):
        """The Radio ID, the Radio Alias or their option changed."""
        if self.template is None:
            return
        number = self.radio_id.text().strip()
        self.template["radio"] = {"radio_id": int(number) if form.is_number(number) else number or None,
                                  "alias": self.radio_alias.text(), "write": self.radio_write.isChecked()}
        self.show_state()

    def show_state(self):
        """The lines above the lists, the Radio ID fields, and the commands of the window."""
        tpl = self.template
        found = self.problems()
        if tpl is None:
            self.summary.setText("There is no codeplug. Click New Codeplug, Open Codeplug or Read.")
        else:
            self.summary.setText(self.describe())
        self.problem.setText("\n".join(found[:4]))
        self.problem.setVisible(bool(found))
        self.problem.setStyleSheet("color: %s;" % self.host.colours["RED"])
        for kind, (_, change, delete) in self.buttons.items():
            some = bool(tpl and tpl[kind])
            change.setEnabled(some)
            delete.setEnabled(some)
        wrong = tp.radio_problems((tpl or {}).get("radio"))
        self.identity_problem.setText("\n".join(wrong))
        self.identity_problem.setVisible(bool(wrong))
        self.host.update_commands()

    def refresh(self):
        self.settle_cell()
        tpl = self.template
        self.compared = None
        self.stack.setEnabled(tpl is not None or self.stack.currentIndex() == len(TABS) + 1)
        self.identity_area.setEnabled(tpl is not None)
        radio = (tpl or {}).get("radio") or {}
        self.display_name.blockSignals(True)
        if self.display_name.text() != ((tpl or {}).get("display_name") or ""):   # typing does not move the cursor
            self.display_name.setText((tpl or {}).get("display_name") or "")
        self.display_name.setPlaceholderText(template.display_name(None, self.name) if self.saved else "")
        self.display_name.setEnabled(tpl is not None)
        self.display_name.blockSignals(False)
        for box in (self.radio_write, self.radio_id, self.radio_alias):
            box.blockSignals(True)
        self.radio_write.setChecked(bool(radio.get("write")))
        self.radio_id.setText("" if radio.get("radio_id") is None else str(radio["radio_id"]))
        self.radio_alias.setText(radio.get("alias") or "")
        for box in (self.radio_write, self.radio_id, self.radio_alias):
            box.blockSignals(False)
        settings = (tpl or {}).get("settings")
        boxes = list(self.setting_boxes.values())
        for one in boxes:
            one.blockSignals(True)
        for frame in self.setting_groups:
            frame.setEnabled(settings is not None)
        for field in st.FIELDS:
            one, value = self.setting_boxes[field[0]], (settings or {}).get(field[0])
            if isinstance(one, QtWidgets.QLineEdit):
                if one.text() != (value or ""):         # typing does not move the cursor
                    one.setText(value or "")
            elif isinstance(one, QtWidgets.QSpinBox):
                one.setValue(value if isinstance(value, int) else one.minimum())
            else:
                if value is not None and one.findData(value) < 0:      # a value that the radio's menu does not give
                    one.addItem(st.value_text(field, value), value)
                # A setting that the codeplug does not have (a TYT import): "From Radio", a Write keeps it.
                missing = settings is not None and value is None
                one.setCurrentIndex(-1 if missing else max(one.findData(value), 0))
        for one in boxes:
            one.blockSignals(False)
        self.show_power_names()
        self.show_gps_choices(self.radio_variant())
        self.dim_settings()
        self.settings_note.setVisible(settings is None)
        self.settings_write.blockSignals(True)
        self.settings_write.setChecked(bool(settings and settings.get("write")))
        self.settings_write.blockSignals(False)
        self.settings_write.setEnabled(settings is not None)
        for kind, _, columns, rows, _ in TABS:
            holder = self.holders[kind]
            old = self.tables.get(kind)
            selected = old.currentRow() if old is not None else -1
            scroll = (old.horizontalScrollBar().value(), old.verticalScrollBar().value()) if old is not None else None
            while holder.count():
                gone = holder.takeAt(0).widget()
                if gone is not None:
                    gone.hide()                 # a window that is open can delay the delete
                    gone.deleteLater()
            entries = self.shown(kind)
            # The Channels list: each column as wide as its content, no column takes the spare width.
            # Every list: no column takes the spare width.
            t = table(columns, rows(entries, tpl["channels"]) if kind == "zones" else rows(entries), None)
            for c, full in enumerate(columns):   # short titles; the full name is the hover text
                title, hint = form.LIST_TITLES[kind][full]
                t.horizontalHeaderItem(c).setText(title)
                t.horizontalHeaderItem(c).setToolTip(hint)
            if kind == "zones":                  # the mode badges of the zone's channels
                modes = columns.index("Modes")
                for row, entry in enumerate(entries):
                    t.item(row, modes).setData(Qt.ItemDataRole.UserRole, form.zone_modes(entry, tpl["channels"]))
                t.setItemDelegate(ModesDelegate(t, lambda: self.host.colours, modes))
            if kind == "channels":               # a click changes one cell; a double click opens the Channel window
                t.click_timer = QtCore.QTimer(t)
                t.click_timer.setSingleShot(True)
                t.click_timer.setInterval(QtWidgets.QApplication.doubleClickInterval())
                t.click_timer.timeout.connect(lambda t=t: self.edit_cell(t, *t.click_at))
                t.itemClicked.connect(lambda item, t=t: self.cell_clicked(t, item))
                t.itemDoubleClicked.connect(lambda item, t=t: self.channel_window(t))
                t.currentCellChanged.connect(lambda *_, t=t: self.close_cell(t))
                t.currentCellChanged.connect(lambda *_: self.show_screen())
            else:
                t.itemDoubleClicked.connect(lambda item, k=kind: QtCore.QTimer.singleShot(0, lambda: self.edit(k)))
            if kind == "channels":               # the radio's mode badge and strip (theme.MODE_COLOURS)
                for row, entry in enumerate(entries):
                    t.item(row, 0).setData(Qt.ItemDataRole.UserRole, form.mode_badge(entry))
                t.setItemDelegate(ModeDelegate(t, lambda: self.host.colours, columns.index("Channel Type")))
                frozen = FrozenColumns(t, form.CHANNEL_FROZEN)      # No., Name and Type stay at the left
                frozen.clicked.connect(lambda index, t=t: self.cell_clicked(t, t.item(index.row(), index.column())))
                frozen.doubleClicked.connect(lambda index, t=t: self.channel_window(t))
                frozen.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu)
                frozen.customContextMenuRequested.connect(lambda at, t=t, f=frozen: self.channel_menu(
                    t, t.viewport().mapFromGlobal(f.viewport().mapToGlobal(at))))
            if kind == "channels":               # several channels at once, for Add to Zone
                t.setSelectionMode(QtWidgets.QAbstractItemView.SelectionMode.ExtendedSelection)
                t.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu)
                t.customContextMenuRequested.connect(lambda at, t=t: self.channel_menu(t, at))
                menu_key = QtGui.QShortcut(QtGui.QKeySequence("Shift+F10"), t)
                menu_key.setContext(Qt.ShortcutContext.WidgetShortcut)
                menu_key.activated.connect(lambda t=t: self.channel_menu(
                    t, t.visualItemRect(t.currentItem()).center() if t.currentItem() else QtCore.QPoint(0, 0)))
                # 1.3.44: a heading click sorts the view; Ctrl+Up / Ctrl+Down move; a drag by No. moves.
                for head in (t.horizontalHeader(), frozen.horizontalHeader()):
                    head.setSectionsClickable(True)
                    head.sectionClicked.connect(self.sort_click)
                    head.setSortIndicatorShown(bool(self.channel_sort))
                    if self.channel_sort:
                        name, down = self.channel_sort
                        head.setSortIndicator(form.CHANNEL_COLUMNS.index(name), Qt.SortOrder.DescendingOrder
                                              if down else Qt.SortOrder.AscendingOrder)
                for keys, by in (("Ctrl+Up", -1), ("Ctrl+Down", 1)):
                    move_key = QtGui.QShortcut(QtGui.QKeySequence(keys), t)
                    move_key.setContext(Qt.ShortcutContext.WidgetWithChildrenShortcut)
                    move_key.activated.connect(lambda by=by: self.move_channels(by))
                t.drag = ChannelDrag(self, t, frozen)
            if 0 <= selected < len(entries):
                t.selectRow(selected)
            empty = tpl is not None and not entries
            holder.addWidget(t, 0 if empty else 1)
            if empty:
                t.setFixedHeight(theme.ROW + 6)             # the column names only
                holder.addWidget(label("The list is empty. To add an entry, click Add.", "empty"))
                holder.addStretch(1)
            self.tables[kind] = t
            if scroll:              # after the layout and after a selectRow of the caller, which scrolls to column 1
                QtCore.QTimer.singleShot(0, lambda t=t, scroll=scroll: self.keep_scroll(t, scroll))
        self.show_state()
        self.show_screen()

    def show_screen(self):
        """The Radio Screen in the left column: the selected channel, else the first one."""
        panel = getattr(self.host, "radio_screen", None)
        if panel is None:
            return
        entries = self.shown("channels")
        t = self.tables.get("channels")
        row = t.currentRow() if t is not None else -1
        if not 0 <= row < len(entries):
            row = 0
        panel.show_channel(entries[row] if entries else None, self.lists() if entries else {},
                           self.radio_variant(), bool(getattr(self.host, "night", False)), self.gps_on())

    def gps_on(self):
        """The radio shows its GPS icon: GPS is on in this codeplug, and the radio does not say that it has none."""
        return ((self.template or {}).get("settings") or {}).get("gps") in (st.GPS_ON, st.GPS_NMEA) and self.radio_gps() is not False

    @staticmethod
    def keep_scroll(t, scroll):
        """The new table shows the same part of the list as the old one. A selected row
        that is out of view comes into view, without a move to the side."""
        try:
            t.horizontalScrollBar().setValue(scroll[0])
            t.verticalScrollBar().setValue(scroll[1])
            row, column = t.currentRow(), t.columnAt(1)
            if row >= 0 and column >= 0:
                t.scrollTo(t.model().index(row, column))
        except RuntimeError:        # the table was replaced again before this ran
            pass

    # -- a change in one cell of the Channels table --------------------------------------

    @staticmethod
    def cell_clicked(t, item):
        """A click: the cell editor opens when no second click (a double click) comes.
        A click with Ctrl or Shift only selects (several channels, for Add to Zone)."""
        if QtWidgets.QApplication.keyboardModifiers() != Qt.KeyboardModifier.NoModifier:
            return
        if time.monotonic() < getattr(t, "quiet_until", 0):     # the release of a double click
            return
        t.click_at = (item.row(), item.column())
        t.click_timer.start()

    def channel_window(self, t):
        """A double click: the Channel window. Each window that a double click on a list opens comes from
        a timer, not inside the event of the list: while the window is open, a radio that is connected or
        a Read that ends replaces the list, and Qt must not go back into a list that is deleted."""
        def quiet():
            t.click_timer.stop()
            t.quiet_until = time.monotonic() + QtWidgets.QApplication.doubleClickInterval() / 1000

        def show():
            self.edit("channels")
            try:                            # the table can have been replaced after a change
                quiet()
            except RuntimeError:
                pass
        quiet()                             # the release of the double click is not a click on a cell
        self.close_cell(t)
        QtCore.QTimer.singleShot(0, show)

    def edit_cell(self, t, row, column):
        """An editor in the cell: a list, or a line to type in. The number, and a field
        that the Channel Type does not have ("-"), have no editor."""
        entries = self.shown("channels")
        if not 0 <= row < len(entries):
            return
        entry, name = entries[row], form.CHANNEL_COLUMNS[column]
        choices = form.cell_choices(self.lists(), entry, name)
        if choices is None:
            return
        self.close_cell(t)
        current = form.cell_text(self.lists(), entry, name)
        done = [False]

        def commit(text):
            if done[0]:                     # a line gives editingFinished more than one time
                return True
            done[0] = True
            return self.commit_cell(t, row, column, entry, name, current, text)

        if choices is form.TYPED:
            box = QtWidgets.QLineEdit(current)
            if name == "Channel Name":
                box.setMaxLength(tp.NAME_SIZE)
            box.editingFinished.connect(lambda: commit(box.text()))
            self.place_editor(t, row, column, box)
            t.finish = lambda: commit(box.text())
            box.setFocus()
            box.selectAll()
        else:
            box = QtWidgets.QComboBox()
            box.addItems(choices)
            if current not in choices:      # a value the list does not offer is shown and kept
                box.addItem(current)
            box.setCurrentText(current)
            box.activated.connect(lambda i: commit(box.itemText(i)))
            self.place_editor(t, row, column, box)
            t.finish = lambda: commit(current)          # nothing was selected: no change
            box.setFocus()
            box.showPopup()
        t.editing, t.edited, t.editor = (row, column), entry, box
        escape = QtGui.QShortcut(QtGui.QKeySequence(Qt.Key.Key_Escape), box)     # Escape: no change
        escape.setContext(Qt.ShortcutContext.WidgetShortcut)
        escape.activated.connect(lambda: (done.__setitem__(0, True), self.close_cell(t)))

    @staticmethod
    def place_editor(t, row, column, box):
        """The cell editor on the table, or on the frozen columns that are drawn over it."""
        frozen = getattr(t, "frozen", None)
        if frozen is not None and column < frozen.count:
            frozen.setIndexWidget(t.model().index(row, column), box)
        else:
            t.setCellWidget(row, column, box)

    @staticmethod
    def close_cell(t):
        """Takes away an open cell editor (Escape, or a click in another row)."""
        at = getattr(t, "editing", None)
        if at is not None:
            t.editing = None
            try:
                frozen = getattr(t, "frozen", None)
                if frozen is not None and at[1] < frozen.count:
                    # The view lets go of the editor itself (and deletes it later). A widget that is
                    # deleted while the view still lists it is shown again at the next layout of
                    # the view: Qt then uses a deleted widget (a crash).
                    frozen.setIndexWidget(t.model().index(*at), None)
                else:
                    t.removeCellWidget(*at)
            except RuntimeError:            # the table was replaced
                pass

    def end_edit(self):
        """Ends an open cell editor before a command, as Enter does. False: the value is not correct (its
        message comes next)."""
        t = self.tables.get("channels")
        return t is None or getattr(t, "editing", None) is None or t.finish()

    def settle_cell(self):
        """The list is replaced now. An open editor first keeps its value, if its channel is still the
        same. If not (a Read ended), the editor must not put the old channel into the new codeplug."""
        t = self.tables.get("channels")
        if t is None or getattr(t, "editing", None) is None:
            return
        try:
            if any(c == t.edited for c in (self.template or {}).get("channels") or []):
                t.finish()
            else:
                t.editor.blockSignals(True)
        except RuntimeError:                # the editor is deleted already
            pass
        t.editing = None

    def commit_cell(self, t, row, column, entry, name, current, text):
        """True: the value is kept, or did not change. False: it is not correct."""
        if text.strip() == current.strip():
            QtCore.QTimer.singleShot(0, lambda: self.close_cell(t))
            return True
        try:
            new = form.channel_cell(entry, name, text)
            wrong = self.problem_of("channels", new, entry["number"])
        except form.FormError as e:
            wrong = str(e)
        if wrong:
            QtCore.QTimer.singleShot(0, lambda: self.refuse_cell(t, wrong))
            return False
        self.save_entry("channels", new, entry["number"])
        return True

    def refuse_cell(self, t, wrong):
        """The message for a value that is not correct. Not inside the signal of the editor: the message
        runs its own event loop, which deletes the closed editor. Qt then went back into the event of a
        deleted widget: CPS 1.5.0 crashed after the message when Tab or a click ended the edit."""
        self.close_cell(t)
        try:
            t.click_timer.stop()            # no editor of a next cell below the message
        except RuntimeError:
            pass
        QtWidgets.QMessageBox.warning(self, "Channel", wrong)

    def problem_of(self, kind, new, was):
        """The first problem of entry `new` in the lists, or None."""
        what = next(tab[4] for tab in TABS if tab[0] == kind)
        trial = copy.deepcopy(self.lists())
        form.put(trial, kind, new, was)
        mine = "%s %s" % (what, new["number"])
        return next((p for p in tp.problems(trial) if p.startswith(mine + ":") or p.startswith(mine + " ")), None)

    def save_entry(self, kind, entry, was):
        """Puts the changed entry into the codeplug and shows it selected."""
        lists = self.lists()
        form.put(lists, kind, entry, was)
        said = form.scan_cleanup(lists)
        self.template.update(lists)
        self.refresh()
        if said:
            self.host.show_progress(" ".join(said))
        numbers = [e["number"] for e in self.shown(kind)]
        self.tables[kind].selectRow(numbers.index(entry["number"]))

    def shown(self, kind):
        """The entries in the order of the list on the screen: the Channels list can be
        sorted by a heading (only the view); the other lists are in number order."""
        entries = (self.template or {}).get(kind) or []
        if kind == "channels" and self.channel_sort:
            return form.sorted_channels(entries, *self.channel_sort)
        return list(entries)

    def selected(self, kind):
        entries = self.shown(kind)
        row = self.tables[kind].currentRow()
        if not 0 <= row < len(entries):
            QtWidgets.QMessageBox.information(self, "Codeplug", "Select an entry in the list first.")
            return None
        return entries[row]

    # -- changes ----------------------------------------------------------------------

    def open_form(self, kind, entry, was, like=None):
        what = next(t[4] for t in TABS if t[0] == kind)

        def check(new):
            return self.problem_of(kind, new, was)

        dialog = DIALOGS[kind](self, entry, self.lists(), check, self.host.colours)
        if was is None:
            dialog.say("Add %s" % what, like and "The data of this channel is a copy of channel %d (%s). "
                                                 "Change the data that is different." % (like["number"], like["name"]))
        if not dialog.exec():
            return
        self.save_entry(kind, dialog.entry, was)

    def add(self, kind):
        if kind == "keys":
            return self.keys_page.add()
        try:
            entries = self.shown(kind)
            row = self.tables[kind].currentRow()
            like = None
            if kind == "channels" and entries:      # the selected channel, or the first one
                like = entries[row] if 0 <= row < len(entries) else entries[0]
            entry = form.new_entry(self.lists(), kind, like)
        except form.FormError as e:
            QtWidgets.QMessageBox.warning(self, "Codeplug", str(e))
            return
        self.open_form(kind, entry, None, like)

    def channel_menu(self, t, at):
        """The right-click menu of the Channels list: Add to Zone."""
        if self.template is None:
            return
        item = t.itemAt(at)
        if item is not None and not item.isSelected():
            t.selectRow(item.row())
        numbers = self.selected_numbers(t)
        if not numbers:
            return
        menu = QtWidgets.QMenu(self)
        menu.setToolTipsVisible(True)
        for text, keys, slot, tip in ((form.DUPLICATE, "Ctrl+D", self.duplicate, form.DUPLICATE_TIP),
                                      (form.MOVE_UP, "Ctrl+Up", lambda: self.move_channels(-1), None),
                                      (form.MOVE_DOWN, "Ctrl+Down", lambda: self.move_channels(1), None)):
            action = menu.addAction(text)
            action.setShortcut(QtGui.QKeySequence(keys))     # shown in the menu; the keys work in the list
            if tip:
                action.setToolTip(tip)
            action.triggered.connect(lambda checked=False, slot=slot: slot())
        if self.channel_sort:                   # a sort is only the view until this makes it the numbers
            renumber = menu.addAction(form.RENUMBER)
            renumber.triggered.connect(lambda checked=False: self.renumber_in_view())
        menu.addSeparator()
        zones = menu.addMenu("Add to Zone")
        zones.setToolTipsVisible(True)
        for z in self.template["zones"]:
            action = zones.addAction(form.choice_text(z))
            action.triggered.connect(lambda checked=False, z=z: self.add_to_zone(z["number"], numbers))
        if self.template["zones"]:
            zones.addSeparator()
        new = zones.addAction("New Zone…")
        if form.zones_full(self.lists()):
            new.setEnabled(False)
            new.setToolTip(form.ZONES_FULL_TIP)
        new.triggered.connect(lambda checked=False: self.new_zone(numbers))
        menu.exec(t.viewport().mapToGlobal(at))

    # -- Duplicate, sort, Move Up / Move Down, drag, Renumber (1.3.44) ----------------------

    def selected_numbers(self, t=None):
        """The numbers of the selected channels, in the order of the list."""
        t = t or self.tables.get("channels")
        if t is None or self.template is None:
            return []
        entries = self.shown("channels")
        rows = sorted({i.row() for i in t.selectionModel().selectedRows()})
        return [entries[r]["number"] for r in rows if 0 <= r < len(entries)]

    def select_numbers(self, numbers):
        """Select the channels `numbers`; the first comes into view."""
        t = self.tables.get("channels")
        order = [e["number"] for e in self.shown("channels")]
        rows = [order.index(n) for n in numbers if n in order]
        if t is None or not rows:
            return
        t.selectRow(rows[0])
        model, flags = t.selectionModel(), (QtCore.QItemSelectionModel.SelectionFlag.Select
                                            | QtCore.QItemSelectionModel.SelectionFlag.Rows)
        for r in rows[1:]:
            model.select(t.model().index(r, 0), flags)
        t.scrollTo(t.model().index(rows[0], 1))

    def duplicate(self):
        """Duplicate (Ctrl+D): a copy of each selected channel at the next free number. The
        copies are selected, so Ctrl+D again copies the copies."""
        if self.template is None:
            return
        numbers = self.selected_numbers()
        if not numbers:
            QtWidgets.QMessageBox.information(self, "Codeplug", "Select an entry in the list first.")
            return
        try:
            lists, added = form.duplicate_channels(self.lists(), numbers)
        except form.FormError as e:
            QtWidgets.QMessageBox.warning(self, form.DUPLICATE, str(e))
            return
        self.template.update(lists)
        self.refresh()
        self.select_numbers(added)

    def sort_click(self, column):
        """A click on a heading: No. gives channel number order; Name, Type, RX and TX sort
        up, then down, then back to number order. Only the view changes."""
        name = form.CHANNEL_COLUMNS[column] if 0 <= column < len(form.CHANNEL_COLUMNS) else None
        if self.template is None or name not in form.SORT_KEYS:
            return
        now = self.channel_sort
        if name == "No.":
            new = None
        elif now and now[0] == name:
            new = None if now[1] else (name, True)
        else:
            new = (name, False)
        chosen = self.selected_numbers()
        self.channel_sort = new
        self.refresh()
        self.select_numbers(chosen)

    def move_channels(self, by):
        """Move Up (-1) or Move Down (1): the selected channels change place with the next one."""
        numbers = self.selected_numbers()
        if not numbers or not self.end_edit():
            return
        if self.channel_sort:
            self.host.show_progress(form.MOVE_ONLY_IN_ORDER)
            return
        order = [c["number"] for c in self.template["channels"]]
        self.renumber(form.moved(order, set(numbers), by), numbers)

    def drop_channels(self, numbers, before):
        """A drag: the channels `numbers` go in front of channel `before` (None: at the end)."""
        if self.channel_sort:
            self.host.show_progress(form.MOVE_ONLY_IN_ORDER)
            return
        order = [c["number"] for c in self.template["channels"]]
        self.renumber(form.dropped(order, set(numbers), before), numbers)

    def renumber_in_view(self):
        """Renumber in This Order: the sorted view becomes the channel numbers."""
        chosen = self.selected_numbers()
        order = [c["number"] for c in self.shown("channels")]
        self.channel_sort = None
        self.renumber(order, chosen)

    def renumber(self, order, chosen):
        """The channels get the numbers of `order`; zones and P1 follow (form.renumber_channels)."""
        lists, new_of = form.renumber_channels(self.lists(), order)
        self.template.update(lists)
        self.refresh()
        self.select_numbers([new_of[n] for n in chosen])

    def add_to_zone(self, zone_number, numbers):
        try:
            lists = form.add_to_zone(self.lists(), zone_number, numbers)
        except form.FormError as e:
            QtWidgets.QMessageBox.warning(self, "Add to Zone", str(e))
            return
        self.keep_zone_change(lists, zone_number)

    def new_zone(self, numbers):
        name, ok = QtWidgets.QInputDialog.getText(self, "New Zone", "Zone Name")
        if not ok:
            return
        try:
            lists, zone_number = form.new_zone_with(self.lists(), name, numbers)
        except form.FormError as e:
            QtWidgets.QMessageBox.warning(self, "New Zone", str(e))
            return
        self.keep_zone_change(lists, zone_number)

    def keep_zone_change(self, lists, zone_number):
        rows = sorted({i.row() for i in self.tables["channels"].selectionModel().selectedRows()})
        self.template.update(lists)
        self.refresh()
        for r in rows:
            self.tables["channels"].selectionModel().select(
                self.tables["channels"].model().index(r, 0),
                QtCore.QItemSelectionModel.SelectionFlag.Select | QtCore.QItemSelectionModel.SelectionFlag.Rows)
        name = next(z["name"] for z in self.template["zones"] if z["number"] == zone_number)
        self.host.show_progress("Channels added to zone %s." % name)

    def import_channels(self):
        """Import Channels: channels from a RepeaterBook or CHIRP list file go into the codeplug."""
        title = "Import Channels"
        if self.template is None:
            return
        entries = self.shown("channels")
        if not entries:
            QtWidgets.QMessageBox.warning(self, title, "The codeplug has no channel to copy. Read a radio that "
                                                       "has a channel first.")
            return
        path, _ = QtWidgets.QFileDialog.getOpenFileName(self, "Select Channel List", str(paths.home()),
                                                        "Channel list (*.csv);;All files (*)")
        if not path:
            return
        row = self.tables["channels"].currentRow() if self.host.view == "channels" else -1
        like = entries[row] if 0 <= row < len(entries) else entries[0]
        try:
            kind, rows = channel_import.rows(path)
            form.import_notes(self.lists(), rows)
            dialog = ImportDialog(self, path.replace("\\", "/").split("/")[-1], kind, rows, like, self.host.colours)
            if not dialog.exec():
                return
            lists, added = form.add_channels(self.lists(), dialog.chosen, like, dialog.zone_name)
        except (channel_import.ImportProblem, form.FormError) as e:
            QtWidgets.QMessageBox.warning(self, title, str(e))
            return
        before = set(tp.problems(self.lists()))
        new = [p for p in tp.problems(lists) if p not in before]
        if new:
            QtWidgets.QMessageBox.warning(self, title, new[0])
            return
        self.template.update(lists)
        self.host.show_view("channels")
        self.refresh()
        numbers = [e["number"] for e in self.shown("channels")]
        self.tables["channels"].selectRow(numbers.index(added[0]))
        self.host.show_progress("%s added to the codeplug. Save Codeplug or Write to keep them."
                                % form.cp.count(len(added), "channel"))

    def edit(self, kind):
        if kind == "keys":
            return self.keys_page.edit()
        entry = self.selected(kind)
        if entry is not None:
            self.open_form(kind, entry, entry["number"])

    def delete(self, kind):
        if kind == "keys":
            return self.keys_page.delete()
        entry = self.selected(kind)
        if entry is None:
            return
        what = form.WHAT[kind]
        used = form.uses(self.lists(), kind, entry["number"])
        if not self.host.confirm("Delete %s %d (%s)?" % (what, entry["number"], entry["name"]),
                                 used or "The %s is not used in a different list." % what,
                                 "Delete", title="Delete"):
            return
        lists = self.lists()
        form.remove(lists, kind, entry["number"])
        said = form.scan_cleanup(lists)
        self.template.update(lists)
        self.refresh()
        if said:
            self.host.show_progress(" ".join(said))

    def save(self):
        """Save Template: the lists as displayed become the next revision of the open Template.
        With no Template yet, it is Save Template As."""
        if self.saved is None:
            return self.save_as()
        if self.origin != "Template" and not self.host.confirm(
                "Replace the saved codeplug %s?" % self.name,
                "The displayed codeplug did not come from this file. Save Codeplug makes it the next "
                "revision of %s. To make a new file, select Save Codeplug As... "
                "in the File menu." % self.name, "Replace", title="Save Codeplug"):
            return
        try:
            self.saved = actions.template_save(copy.deepcopy(self.template))
        except actions.ActionError as e:
            QtWidgets.QMessageBox.warning(self, "Save Codeplug", str(e))
            return
        self.after_save()

    def save_as(self):
        """Save Codeplug As: the file window of the system, as for Open Codeplug.
        The file name is the Codeplug Name. True when it was saved."""
        if self.template is None:
            return False
        title = "Save Codeplug As"
        start = paths.make_private_dir(template.folder()) / (self.name + template.EXT if self.saved else "")
        while True:
            path, _ = QtWidgets.QFileDialog.getSaveFileName(self, title, str(start),
                                                            "Codeplug (*%s)" % template.EXT)
            if not path:
                return False
            asked = path.endswith(template.EXT) and Path(path).exists()     # the file window asked already
            path = start = Path(path if path.endswith(template.EXT) else path + template.EXT)
            name, home = path.name[:-len(template.EXT)], path.parent.resolve() == template.folder().resolve()
            existing = actions.saved_named(name)
            if existing is not None and not (asked and home):
                known = template.name(existing)
                if not self.host.confirm(words.REPLACE_QUESTION % known,
                                         words.REPLACE_LINE % ((template.revisions().get(known) or 0) + 1, known),
                                         "Replace", title=title):
                    continue
            elif path.exists() and not asked:
                if not self.host.confirm("Replace %s?" % name, str(path), "Replace", title=title):
                    continue
            try:
                if existing is None:
                    self.saved = actions.template_save_as(copy.deepcopy(self.template), name)
                else:
                    self.saved = actions.template_replace(copy.deepcopy(self.template), template.name(existing))
            except actions.ActionError as e:
                QtWidgets.QMessageBox.warning(self, title, str(e))
                continue
            break
        self.after_save()
        if not home:
            try:
                actions.template_copy_to(path)
            except actions.ActionError as e:
                QtWidgets.QMessageBox.warning(self, title, str(e))
        return True

    def after_save(self):
        self.template.update(revision=self.saved["revision"], saved=self.saved["saved"])
        self.base = copy.deepcopy(self.template)
        self.origin = "Template"
        self.radio_has = None
        self.refresh()
        self.host.template_saved()

    def discard(self):
        if self.host.confirm("Discard the changes to the codeplug?",
                             "The changes that were made after the codeplug was opened, read or saved are removed.",
                             "Discard Changes", title="Discard Changes"):
            self.template = copy.deepcopy(self.base)
            self.refresh()
