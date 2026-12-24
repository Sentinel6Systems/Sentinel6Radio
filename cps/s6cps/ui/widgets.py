# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Small widgets that more than one page of the window uses."""

from . import theme
from .qt import Qt, QtCore, QtGui, QtWidgets


class Toggle(QtWidgets.QCheckBox):
    """An option as a switch: the knob is at the right and the track is green
    when the option is on. `colours` gives the colors of the window at the
    time of the drawing (Day or Night)."""

    TRACK_W, TRACK_H, GAP = 40, 22, 10
    window_colours = theme.DAY          # the window sets this when its colors change

    def __init__(self, text="", colours=None):
        super().__init__(text)
        self.colours = colours or (lambda: Toggle.window_colours)
        self.setCursor(Qt.CursorShape.PointingHandCursor)

    def sizeHint(self):
        text = self.fontMetrics().size(0, self.text())
        return QtCore.QSize(self.TRACK_W + self.GAP + text.width() + 4, max(self.TRACK_H, text.height()) + 4)

    minimumSizeHint = sizeHint

    def hitButton(self, pos):
        return self.rect().contains(pos)

    def paintEvent(self, _event):
        c = self.colours()
        on, live = self.isChecked(), self.isEnabled()
        p = QtGui.QPainter(self)
        p.setRenderHint(QtGui.QPainter.RenderHint.Antialiasing)
        top = (self.height() - self.TRACK_H) / 2
        track = QtCore.QRectF(1, top, self.TRACK_W - 2, self.TRACK_H)
        fill = c.get("BRAND", c["GREEN"]) if on and live else c["GREY"] if live else c["EDGE"]
        p.setPen(QtGui.QPen(QtGui.QColor(c["BLUE"] if self.hasFocus() else fill), 1))
        p.setBrush(QtGui.QColor(fill))
        p.drawRoundedRect(track, self.TRACK_H / 2, self.TRACK_H / 2)
        d = self.TRACK_H - 6
        x = track.right() - d - 3 if on else track.left() + 3
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(QtGui.QColor(c["ON"] if on and live else c["TEXT"] if live else c["MUTED"]))
        p.drawEllipse(QtCore.QRectF(x, top + 3, d, d))
        p.setPen(QtGui.QColor(c["TEXT"] if live else c["MUTED"]))
        p.drawText(QtCore.QRectF(self.TRACK_W + self.GAP, 0, self.width(), self.height()),
                   int(Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft), self.text())


def label(text="", name=None, wrap=False, selectable=False):
    w = QtWidgets.QLabel(text)
    if name:
        w.setObjectName(name)
    w.setWordWrap(wrap)
    if selectable:
        w.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
    return w


class FitTable(QtWidgets.QTableWidget):
    """A table whose stretch column takes the spare width, but is never
    narrower than its text: in a narrow window the table scrolls instead."""
    stretch = None
    frozen = None           # FrozenColumns over the left edge, if the table has them

    def resizeEvent(self, event):
        super().resizeEvent(event)
        if self.frozen is not None:
            self.frozen.fit()
        if self.stretch is None:
            return
        head, modes = self.horizontalHeader(), QtWidgets.QHeaderView.ResizeMode
        others = sum(head.sectionSize(c) for c in range(self.columnCount()) if c != self.stretch)
        needed = max(self.sizeHintForColumn(self.stretch), head.sectionSizeHint(self.stretch))
        mode = modes.Stretch if self.viewport().width() - others >= needed else modes.ResizeToContents
        if head.sectionResizeMode(self.stretch) != mode:
            head.setSectionResizeMode(self.stretch, mode)


class FrozenColumns(QtWidgets.QTableView):
    """The first `count` columns of `table`, drawn again over its left edge, so they stay
    in place while the table scrolls sideways. The same model, selection and delegate as
    the table; the rows scroll together. The table's own copy of these columns is under it."""

    def __init__(self, table, count):
        super().__init__(table)
        self.table, self.count = table, count
        self.setObjectName("frozen")
        self.setModel(table.model())
        self.setSelectionModel(table.selectionModel())
        self.setItemDelegate(table.itemDelegate())
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.verticalHeader().setVisible(False)
        self.verticalHeader().setDefaultSectionSize(table.verticalHeader().defaultSectionSize())
        self.verticalHeader().setMinimumSectionSize(table.verticalHeader().minimumSectionSize())
        head = self.horizontalHeader()
        head.setDefaultAlignment(table.horizontalHeader().defaultAlignment())
        head.setHighlightSections(False)
        head.setSectionResizeMode(QtWidgets.QHeaderView.ResizeMode.Fixed)
        for c in range(count, table.columnCount()):
            self.setColumnHidden(c, True)
        self.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.setVerticalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.setVerticalScrollMode(table.verticalScrollMode())
        self.setShowGrid(False)
        self.setAlternatingRowColors(True)
        self.setWordWrap(False)
        self.setSelectionMode(table.selectionMode())
        self.setSelectionBehavior(table.selectionBehavior())
        self.setEditTriggers(QtWidgets.QAbstractItemView.EditTrigger.NoEditTriggers)
        table.horizontalHeader().sectionResized.connect(self.width_changed)
        self.verticalScrollBar().valueChanged.connect(table.verticalScrollBar().setValue)
        table.verticalScrollBar().valueChanged.connect(self.verticalScrollBar().setValue)
        table.frozen = self
        self.fit()
        self.show()

    def width_changed(self, column, old, new):
        if column < self.count:
            self.fit()

    def fit(self):
        """The same column widths as the table, over its left edge, as high as its rows."""
        for c in range(self.count):
            self.setColumnWidth(c, self.table.columnWidth(c))
        self.horizontalHeader().setFixedHeight(self.table.horizontalHeader().height())
        frame = self.table.frameWidth()
        width = sum(self.table.columnWidth(c) for c in range(self.count)) + 1      # 1: the line at the right
        self.setGeometry(frame, frame, width, self.table.horizontalHeader().height() + self.table.viewport().height())
        self.verticalScrollBar().setValue(self.table.verticalScrollBar().value())


def sort_key(text):
    """Sorts numbers in a text by their value: '1.3.0' before '1.10.0', Radio ID 1101 before 10000."""
    import re
    return [int(part) if part.isdigit() else part.lower() for part in re.split(r"(\d+)", text)]


class SortItem(QtWidgets.QTableWidgetItem):
    def __lt__(self, other):
        a, b = sort_key(self.text()), sort_key(other.text())
        try:
            return a < b
        except TypeError:           # a number against a text at the same place
            return self.text().lower() < other.text().lower()


def table(headers, rows, stretch, sort=None):
    """A read-only table. `stretch` is the column that takes the spare width.
    `sort`: (column, descending) makes the table one that sorts with a click
    on a column heading, and gives the sort at the start."""
    t = FitTable(len(rows), len(headers))
    t.stretch = stretch
    t.setHorizontalHeaderLabels(headers)
    t.verticalHeader().setVisible(False)
    t.verticalHeader().setDefaultSectionSize(theme.ROW)
    t.verticalHeader().setMinimumSectionSize(theme.ROW)
    t.setShowGrid(False)
    t.setAlternatingRowColors(True)
    t.setWordWrap(False)
    t.setHorizontalScrollMode(QtWidgets.QAbstractItemView.ScrollMode.ScrollPerPixel)
    t.setSelectionMode(QtWidgets.QAbstractItemView.SelectionMode.SingleSelection)
    t.setEditTriggers(QtWidgets.QAbstractItemView.EditTrigger.NoEditTriggers)
    t.setSelectionBehavior(QtWidgets.QAbstractItemView.SelectionBehavior.SelectRows)
    for r, row in enumerate(rows):
        for c, value in enumerate(row):
            t.setItem(r, c, (SortItem if sort else QtWidgets.QTableWidgetItem)(str(value)))
    head = t.horizontalHeader()
    head.setDefaultAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter)
    for c in range(len(headers)):
        head.setSectionResizeMode(c, QtWidgets.QHeaderView.ResizeMode.Stretch if c == stretch
                                  else QtWidgets.QHeaderView.ResizeMode.ResizeToContents)
    head.setHighlightSections(False)
    head.setMinimumSectionSize(48)
    t.setMinimumHeight(160)
    if sort:
        order = Qt.SortOrder.DescendingOrder if sort[1] else Qt.SortOrder.AscendingOrder
        head.setSortIndicator(sort[0], order)
        t.setSortingEnabled(True)
    return t


QUESTION_LINE_MAX = 95              # characters: a longer line of a question box wraps


def question_box(parent, title, headline, lines, go):
    """A question before a command that changes something: the headline and the
    lines, left-aligned, each on one line, with even margins. Returns
    (box, the command button, Cancel). Cancel is the default and has the
    highlighted look; the command button is plain and not an auto-default button,
    so Enter never does the command. The buttons are at the bottom right, as in
    the Update Firmware window, Cancel on the left of the command."""
    box = QtWidgets.QDialog(parent)
    box.setWindowTitle(title)
    layout = QtWidgets.QVBoxLayout(box)
    layout.setContentsMargins(32, 24, 32, 20)
    layout.setSpacing(10)
    top = label(headline)
    font = top.font()
    font.setBold(True)
    top.setFont(font)
    for one in [top] + [label(line) for line in lines]:        # no wrap: the box takes their width
        one.setAlignment(Qt.AlignmentFlag.AlignLeft)
        if len(one.text()) > QUESTION_LINE_MAX:                 # a long sentence or a path: the box stays on the screen
            one.setWordWrap(True)
            one.setMinimumWidth(640)
        layout.addWidget(one)
    layout.addSpacing(8)
    row = QtWidgets.QHBoxLayout()
    no = QtWidgets.QPushButton("Cancel")
    no.setObjectName("primary")
    yes = QtWidgets.QPushButton(go)
    yes.setAutoDefault(False)
    no.setDefault(True)
    yes.clicked.connect(box.accept)
    no.clicked.connect(box.reject)
    row.addStretch(1)
    row.addWidget(no)
    row.addWidget(yes)
    layout.addLayout(row)
    return box, yes, no


def choice_box(parent, title, headline, lines, choices, cancel, chosen=None):
    """A question with more than one answer (Save Radio Profile: UV390 5W, UV390 10W):
    the look of question_box, the cancel button on the left. `chosen`: the answer with
    the highlighted look. Returns the index of the clicked answer, or None."""
    box, first, no = question_box(parent, title, headline, lines, choices[0])
    no.setText(cancel)
    buttons = [first]
    layout = box.layout().itemAt(box.layout().count() - 1).layout()        # the row of buttons
    for text in choices[1:]:
        one = QtWidgets.QPushButton(text)
        one.setAutoDefault(False)
        one.clicked.connect(box.accept)
        layout.addWidget(one)
        buttons.append(one)
    clicked = []
    for one in buttons:
        one.clicked.connect(lambda checked=False, one=one: clicked.append(one))
    if chosen is not None:
        no.setObjectName("")
        no.setDefault(False)
        buttons[chosen].setObjectName("primary")
        buttons[chosen].setDefault(True)
    if box.exec() != QtWidgets.QDialog.DialogCode.Accepted or not clicked:
        return None
    return buttons.index(clicked[0])


class ButtonFit(QtCore.QObject):
    """Each push button is at least as wide as its text in the font of its screen
    (fonts differ between computers), and each dialog is tall enough for its wrapped text, also when a
    line appears after it opened. Set on the application, so every window
    and dialog has it."""

    PADDING = 2 * 14 + 2 + 8            # the padding and border of theme.py, and room to spare
    EVENTS = (QtCore.QEvent.Type.Polish, QtCore.QEvent.Type.Show, QtCore.QEvent.Type.StyleChange,
              QtCore.QEvent.Type.FontChange)

    DIALOG_EVENTS = (QtCore.QEvent.Type.Show, QtCore.QEvent.Type.LayoutRequest)

    def eventFilter(self, target, event):
        kind = event.type()
        if kind in self.EVENTS and isinstance(target, QtWidgets.QPushButton):
            fit_button(target)
        elif kind in self.DIALOG_EVENTS and isinstance(target, QtWidgets.QDialog) \
                and not target.property("fit_pending"):
            target.setProperty("fit_pending", True)         # one fit after the layout settles
            QtCore.QTimer.singleShot(0, lambda dialog=target: fit_dialog(dialog))
        return False


def fit_dialog(dialog):
    """Makes a dialog as tall as its layout needs at its width: a wrapped label is taller on
    a screen with a larger font. Never taller than 90 % of the screen."""
    try:
        dialog.setProperty("fit_pending", False)
        layout = dialog.layout()
        if layout is None or not dialog.isVisible():
            return
        width = max(dialog.width(), layout.totalMinimumSize().width())
        need = layout.totalHeightForWidth(width) if layout.hasHeightForWidth() else layout.totalSizeHint().height()
        need = max(need, layout.totalMinimumSize().height())
        screen = dialog.screen()
        if screen is not None:
            need = min(need, int(screen.availableGeometry().height() * 0.9))
        if dialog.height() < need or dialog.width() < width:
            dialog.resize(width, max(need, dialog.height()))
    except RuntimeError:                    # the dialog was closed and removed meanwhile
        pass


def fit_button(button):
    text = button.text().replace("&&", "\0").replace("&", "").replace("\0", "&")
    if not text:
        return
    need = button.fontMetrics().horizontalAdvance(text) + ButtonFit.PADDING
    if not button.icon().isNull():
        need += button.iconSize().width() + 4
    if button.minimumWidth() < need:
        button.setMinimumWidth(need)


def trash_icon(colour, size=16):
    """A trash can in this colour, drawn here: no picture file, the same on every system."""
    pixmap = QtGui.QPixmap(size * 2, size * 2)                  # two times the size: sharp on a dense screen
    pixmap.fill(Qt.GlobalColor.transparent)
    painter = QtGui.QPainter(pixmap)
    painter.setRenderHint(QtGui.QPainter.RenderHint.Antialiasing)
    painter.scale(size / 8.0, size / 8.0)                       # the shape is drawn on a 16 by 16 grid
    pen = QtGui.QPen(QtGui.QColor(colour))
    pen.setWidthF(1.4)
    pen.setCapStyle(Qt.PenCapStyle.RoundCap)
    pen.setJoinStyle(Qt.PenJoinStyle.RoundJoin)
    painter.setPen(pen)
    point = QtCore.QPointF
    for line in (
            [(3, 4.5), (13, 4.5)],                                  # the lid
            [(6.5, 4.5), (6.5, 2.5), (9.5, 2.5), (9.5, 4.5)],       # its handle
            [(4.5, 4.5), (5.2, 13.5), (10.8, 13.5), (11.5, 4.5)],   # the can
            [(7, 7), (7, 11)], [(9, 7), (9, 11)]):                  # two ribs
        painter.drawPolyline(QtGui.QPolygonF([point(x, y) for x, y in line]))
    painter.end()
    return QtGui.QIcon(pixmap)
