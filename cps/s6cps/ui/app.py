# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The window: says what is connected, backs it up, shows what the backup
holds, and can restore a backup. Every change to a radio is shown first and
needs a yes.

No radio logic lives here: background threads call s6cps.detect and
s6cps.actions and hand the window plain objects to draw.
"""

import copy
import sys
import threading
import time
from pathlib import Path

from .. import APP_NAME, __version__, actions, detect
from ..core import (cablelink, cps_update, linux_setup, model, oglink, radio_types, release_sources, restore, roster,
                    settings, template, usbscan)
from ..devices import tyt_og_codeplug as codeplug
from ..devices.tyt_og_settings import GROUPS
from . import theme, words
from .template_page import RadioScreenPanel, TemplatePage
from .cable_window import CableDialog
from .cps_window import CpsDialog
from .widgets import ButtonFit, Toggle, choice_box, label, question_box, table
from .update_dialog import CodecDialog, FirmwareDialog, FirmwareWorker, ModelDialog, UpdateDialog
from .qt import Qt, QtCore, QtGui, QtWidgets, Signal, before_end

POLL_SECONDS = 1.5
ASK_SECONDS = 5.0          # between two questions to the radio on a cable
STRANGE_MOST = 3
BRAND = Path(__file__).resolve().parent.parent / "data" / "brand"     # the pictures of Sentinel6 Systems
WEBSITE = "https://github.com/Sentinel6Systems"     # shown in the About box
ACCENT = {detect.OK: "GREEN", detect.ATTENTION: "AMBER", detect.PROBLEM: "RED", detect.NONE: "MUTED"}
WORDS = model.RADIO_TYPE                    # "UV390 5W"


class Watcher(QtCore.QThread):
    """Looks at USB every 1.5 s (a listing only) and identifies the radio once
    each time something is plugged in, removed or changes mode.

    A cable stays on USB when its radio is off. So a radio on a cable is asked every 5 s if it is still
    there, but only while the window is in front and no command runs (set_front). For a radio with its maker's
    firmware or in the update mode, the program only listens (detect.only_listen)."""
    changed = Signal(object)

    def __init__(self):
        super().__init__()
        self._stop = threading.Event()
        self._again = threading.Event()
        self._front = False
        self._next = 0.0                # when the radio on a cable is asked next
        self._steps = False             # a step window is open
        self._started = None            # when a radio that was turned on is ready to be asked
        self._strange = 0               # questions to something that is not a Sentinel6 radio

    def set_front(self, front):
        """`front`: the window is in front and no command runs. When it comes to the front, the
        question is sent at the next look."""
        if front and not self._front:
            self._next = 0.0
        self._front = front

    def set_steps(self, open_):
        """`open_`: a window with the steps of an install, an update or a restore is open. The program does not ask
        the radio on a cable then: a question uses up the one start of the update mode."""
        self._steps = open_

    def ask_cable(self, st):
        """True: the radio on the cable went away, came back or is a different one. detect.UPDATE: it is in the
        update mode now."""
        if self._front and self._started is not None:           # it was turned on: nothing is sent while it starts
            if time.monotonic() < self._started:
                return False
            self._started = None
            return True
        if not self._front or time.monotonic() < self._next or not detect.can_change(st):
            return False
        if st.headline == cablelink.NOT_RECOGNIZED[0]:      # a radio that was starting, or a different device
            if self._strange >= STRANGE_MOST:
                return False
            self._strange += 1
        try:
            found = detect.has_changed(st, canceled=lambda: self._stop.is_set() or not self._front)
            if found == detect.TURNED_ON:
                self._started = time.monotonic() + cablelink.RESTART_SECONDS
                return False
            return found
        finally:
            self._next = time.monotonic() + ASK_SECONDS

    def check_again(self):
        self._again.set()

    def stop(self):
        self._stop.set()
        self._again.set()

    def run(self):
        last, st = None, detect.Status()
        while not self._stop.is_set():
            try:
                scan = usbscan.scan()
                sig = (scan.signature(), tuple(scan.problems))
                if not self._front:
                    detect.let_go()             # the cable is free for a command or a different program
                if self._steps and any(d.kind == model.CABLE for d in scan.devices):
                    look = False                # the look comes after the steps: `last` stays as it is
                elif sig != last or self._again.is_set():
                    self._strange, self._started = 0, None
                    look = True
                else:
                    look = self.ask_cable(st)
                    if self._stop.is_set():
                        break                   # the window closes and waits for this thread
                if look == detect.UPDATE:
                    st = detect.in_update_mode(st)
                    self.changed.emit(st)
                elif look:
                    self._again.clear()
                    last = sig
                    radios, problem = detect.load_roster()
                    st = detect.describe(scan, radios=radios, canceled=self._stop.is_set)
                    if problem:
                        st.scan.problems.append(problem)
                    self.changed.emit(st)
            except Exception as e:          # never let the watcher die silently
                st = detect.Status(state=detect.PROBLEM, headline="The check failed", advice=str(e))
                last = None
                self.changed.emit(st)
            (self._stop if self._steps else self._again).wait(POLL_SECONDS)     # a Refresh waits for the end of the steps
        detect.let_go()


class BackupWorker(QtCore.QThread):
    """Reads the radio twice and saves the backup, off the window's thread."""
    progress = Signal(int, int, str)
    done = Signal(object, object)       # backup.Result, Listing
    failed = Signal(str)

    def __init__(self, save=True):
        super().__init__()
        self.save = save                # False: Read, which displays the codeplug and saves nothing

    def run(self):
        try:
            if self.save:
                result, listing = actions.backup_connected(False, self.progress.emit)
            else:
                result, listing = actions.read_connected(self.progress.emit)
        except actions.ActionError as e:
            self.failed.emit(str(e))
        except Exception as e:
            self.failed.emit("Program error: %r" % e)
        else:
            self.done.emit(result, listing)


class ChangeWorker(QtCore.QThread):
    """A Restore From S6 Backup through the write gate, off the window's thread.
    With write False it only looks: backs up and works out what would change.
    (A Write has its own step window: Window.start_write.)"""
    progress = Signal(int, int, str)
    done = Signal(object)               # gate.Report
    failed = Signal(str, object)        # why, and the report so far (or None)

    def __init__(self, kind, folder=None, write=False, set_clock=False):
        super().__init__()
        self.kind, self.folder, self.write = kind, folder, write
        self.set_clock = set_clock      # Set Clock at Write, as the Radio menu has it

    def run(self):
        try:
            report = actions.restore_connected(self.folder, self.write, self.progress.emit,
                                               set_clock=self.set_clock)
        except actions.ActionError as e:
            self.failed.emit(str(e), e.report)
        except Exception as e:
            self.failed.emit("Program error: %r." % e, None)
        else:
            self.done.emit(report)


class KeysWorker(QtCore.QThread):
    """Read Keys or Write Keys, off the window's thread."""
    done = Signal(object)
    failed = Signal(str)

    def __init__(self, kind, table_):
        super().__init__()
        self.kind, self.table_ = kind, table_

    def run(self):
        try:
            if self.kind == "read":
                result = actions.read_keys_connected(self.table_)
            else:
                result = actions.write_keys_connected(self.table_)
        except (actions.ActionError, oglink.Canceled) as e:
            self.failed.emit(str(e))
        except Exception as e:
            self.failed.emit("Program error: %r." % e)
        else:
            self.done.emit(result)


class Card(QtWidgets.QFrame):
    """A flat panel with an optional colored edge on the left. Panels are
    set apart by their surface color, not by a border."""

    def __init__(self, parent=None):
        super().__init__(parent)
        self.colours = theme.DAY
        self.accent = None

    def set_look(self, colours, accent=None):
        self.colours, self.accent = colours, accent
        self.update()

    def paintEvent(self, event):
        p = QtGui.QPainter(self)
        p.fillRect(self.rect(), QtGui.QColor(self.colours["CARD"]))
        if self.accent:
            p.fillRect(QtCore.QRectF(0, 0, theme.ACCENT_WIDTH, self.height()), QtGui.QColor(self.accent))
        p.end()


class Pill(QtWidgets.QLabel):
    """The status of the radio in words, in the color of that status."""

    def set_look(self, text, colour, dark_text):
        self.setText(text)
        self.setStyleSheet("background: transparent; color: %s; border: 1px solid %s; border-radius: %dpx;"
                           "padding: 1px 8px; font-size: 8pt; font-weight: 600;" % (colour, colour, theme.RADIUS))


LISTS = ("channels", "zones", "contacts", "rx_group_lists")
TREE = (("radio", ()), ("Settings", GROUPS), ("Codeplug", LISTS + ("keys",)), ("fleet", ()))     # the left menu
VIEWS = (("radio", "Radio"), *((group, group) for group in GROUPS), ("channels", "Channels"), ("zones", "Zones"),
         ("contacts", "Contacts"), ("rx_group_lists", "RX Group Lists"), ("keys", "Encryption Keys"),
         ("fleet", "Fleet"))


class Window(QtWidgets.QMainWindow):
    """A menu bar and a toolbar with the commands, a tree on the left that
    selects what is displayed, and a status bar with the connected radio."""

    def __init__(self):
        super().__init__()
        self.setWindowTitle(APP_NAME)
        self.resize(1180, 720)
        self.setMinimumSize(1020, 520)         # two columns of settings fit
        self.night = False
        self.view = "radio"
        self.status = detect.Status()
        self.cable_dialog, self.cables_asked = None, None
        self.backup = None              # (backup.Result, Listing) of the last backup made here
        self.worker = None
        self.failure = None             # why the last backup attempt made no backup
        self.change = None              # (kind, backup folder, when it was taken) of a change under way
        self.report = None              # the gate's report from the worker that just ran
        self.message = None             # (text, is it a problem) left under the buttons
        self.template_page = None
        self.read = None                # what a Read that just ended gave

        # --- the commands: one object each, used by the menu and by the toolbar ---
        c = self.commands = {}
        c["new_codeplug"] = self.command("New Codeplug", "Opens the default codeplug: 4 zones with GMRS/FRS, MURS, HAM and NOAA channels. "
                                 "No radio is necessary.",
                                         lambda: self.template_page.new_codeplug(), "Ctrl+N")
        c["open"] = self.command("Open Codeplug…", "Opens a saved codeplug and displays it.",
                                 lambda: self.template_page.open_template(), "Ctrl+O")
        c["import_tyt"] = self.command(words.TYT_IMPORT, words.TYT_IMPORT_TIP, lambda: self.template_page.import_tyt())
        c["save"] = self.command("Save Codeplug", "Saves the displayed codeplug as the next revision of the saved "
                                 "codeplug. The revision before it is kept.",
                                 lambda: self.template_page.save(), "Ctrl+S")
        c["save_as"] = self.command("Save Codeplug As…", "Saves the displayed codeplug as a new file. "
                                    "You enter the name.", lambda: self.template_page.save_as(), "Ctrl+Shift+S")
        c["discard"] = self.command("Discard Changes", "Removes the changes that were made after the codeplug "
                                    "was opened, read or saved.", lambda: self.template_page.discard())
        c["exit"] = self.command("Exit", "", self.close, "Ctrl+Q")
        c["read"] = self.command("Read", "Reads the codeplug from the radio and displays it. The codeplug is "
                                 "not saved. Does not write to the radio.", self.start_read)
        c["write"] = self.command("Write", "Writes the displayed codeplug to the radio. A window asks first. "
                                  "No backup is taken. To keep changes made on the radio, "
                                  "Read the radio first.", self.start_write)
        c["backup"] = self.command("Backup", "Reads the radio 2 times, compares the 2 copies, and saves a backup. "
                                   "Does not write to the radio.", self.start_backup)
        c["restore"] = self.command("Restore From S6 Backup…", "Writes a Sentinel6 backup to the radio that it came from. "
                                    "The changes are displayed before the write.", self.choose_restore)
        c["update"] = self.command("Update Firmware…", "Writes firmware from the firmware list to the radio. "
                                   "A backup is taken before the update.", self.choose_update)
        c["recover"] = self.command("Recover…", "Writes firmware to a radio that does not start in normal mode. "
                                    "The radio must be in Firmware Update mode.", self.choose_recover)
        c["install"] = self.command(words.INSTALL_COMMAND, words.INSTALL_TIP, self.choose_install)
        c["restore_tyt"] = self.command(words.RESTORE_TYT_COMMAND, words.RESTORE_TYT_TIP, self.choose_restore_tyt)
        c["profile"] = self.command("Save Radio Profile…", "Saves the name and the Radio Type (UV390 5W or UV390 10W) "
                                    "of this radio.", lambda: self.add_to_roster())
        c["refresh"] = self.command("Refresh", "Examines the connection to the radio again.",
                                    lambda: self.watcher.check_again(), "F5")
        if usbscan.CABLES:              # a radio with a programming cable is offered
            c["cable"] = self.command(words.CABLE_COMMAND, words.CABLE_TIP, self.select_cable)
        c["new"] = self.command("Add", "Adds an entry to the list. A new channel is a copy of the selected channel.",
                                lambda: self.template_page.add(self.view))
        c["duplicate"] = self.command("Duplicate", "Makes a copy of each selected channel, at the next free number.",
                                      lambda: self.template_page.duplicate(), "Ctrl+D")     # 1.3.44
        c["edit"] = self.command("Edit…", "Opens the selected entry.", self.edit_selected)
        c["delete"] = self.command("Delete", "Removes the selected entry from the codeplug.", self.delete_selected)
        c["import"] = self.command("Import Channels…", "Adds channels from a RepeaterBook or CHIRP list file "
                                   "(CSV) to the codeplug.", lambda: self.template_page.import_channels())
        c["night"] = self.command("Night Colors", "Sets the night colors, as on the radio.", self.toggle_night)
        c["night"].setCheckable(True)
        c["set_clock"] = self.command(words.SET_CLOCK, words.SET_CLOCK_TIP, self.toggle_set_clock)
        c["set_clock"].setCheckable(True)
        c["set_clock"].setChecked(settings.get(settings.SET_CLOCK))
        c["debug"] = self.command(words.DEBUG_COMMAND, words.DEBUG_TIP, self.show_debug)
        c["guide"] = self.command("User Guide", "Opens the guide for %s." % APP_NAME, self.show_guide, "F1")
        c["about"] = self.command("About %s" % APP_NAME, "", self.about)
        c["model"] = self.command(words.MODEL_COMMAND, words.MODEL_TIP, self.check_model)
        c["cps_update"] = self.command(words.CPS_COMMAND, words.CPS_TIP, self.update_cps)
        c["setup"] = self.command("Set Up This Computer…", words.SETUP_HINT[linux_setup.applies()], self.setup_computer)
        self.view_commands = {}
        group = QtGui.QActionGroup(self)
        for key, name in VIEWS:
            action = self.command(name, "", lambda key=key: self.show_view(key))
            action.setCheckable(True)
            group.addAction(action)
            self.view_commands[key] = action

        bar = self.menuBar()
        for title, keys in (("File", ("new_codeplug", "open", "import_tyt", "save", "save_as", "discard", None, "exit")),
                            ("Radio", ("read", None, "write", None, "backup", "restore", None, "set_clock", None,
                                       "update", "recover", "install", "restore_tyt", None, "profile",
                                       *(["cable"] if usbscan.CABLES else []), "refresh")),
                            ("Codeplug", ("new", "duplicate", "edit", "delete", None, "import"))):
            menu = bar.addMenu(title)
            self.fill(menu, [c[k] if k else None for k in keys])
            if title == "Radio":                # Radio > Debug, at the bottom
                menu.addSeparator()
                self.debug_menu = menu.addMenu(words.DEBUG_MENU)
                self.fill(self.debug_menu, [c["debug"]])
        self.fill(bar.addMenu("View"), [self.view_commands[key] for key, _ in VIEWS] + [None, c["night"]])
        self.fill(bar.addMenu("Help"), [c["guide"], None] + ([c["setup"], None] if actions.pc_setup.applies() else [])
                  + [c["model"], None] + ([c["cps_update"]] if actions.cps_program() else []) + [c["about"]])

        tools = self.addToolBar("Commands")
        tools.setMovable(False)
        tools.setContextMenuPolicy(Qt.ContextMenuPolicy.PreventContextMenu)
        tools.setToolButtonStyle(Qt.ToolButtonStyle.ToolButtonTextOnly)
        self.fill(tools, [c[k] if k else None for k in ("read", None, "write", None, "backup", "restore", "update", None,
                                                        "save")])

        # --- the tree on the left and the views beside it -------------------------
        central = QtWidgets.QWidget()
        across = QtWidgets.QHBoxLayout(central)
        across.setContentsMargins(0, 0, 0, 0)
        across.setSpacing(0)
        self.tree = QtWidgets.QTreeWidget()
        self.tree.setHeaderHidden(True)
        self.tree.setIndentation(16)
        self.tree.setItemsExpandable(False)
        self.tree_items = {}
        names = dict(VIEWS)
        for top, parts in TREE:                     # a heading (Settings, Codeplug) opens its first part
            item = QtWidgets.QTreeWidgetItem(self.tree, [names.get(top, top)])
            item.setData(0, Qt.ItemDataRole.UserRole, parts[0] if parts else top)
            if not parts:
                self.tree_items[top] = item
            for key in parts:
                self.tree_items[key] = QtWidgets.QTreeWidgetItem(item, [names[key]])
                self.tree_items[key].setData(0, Qt.ItemDataRole.UserRole, key)
        self.tree.expandAll()
        self.tree.currentItemChanged.connect(self.on_tree)
        left = QtWidgets.QWidget()                  # the tree, and the Radio Screen in the space under it
        left.setObjectName("leftColumn")            # one background and one dividing line for both
        left.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        left.setFixedWidth(184)
        column = QtWidgets.QVBoxLayout(left)
        column.setContentsMargins(0, 0, 1, 0)       # the 1 px line on the right stays visible
        column.setSpacing(0)
        column.addWidget(self.tree, 1)
        self.radio_screen = RadioScreenPanel()
        column.addWidget(self.radio_screen)
        across.addWidget(left)
        holder = QtWidgets.QWidget()
        frame = QtWidgets.QVBoxLayout(holder)
        frame.setContentsMargins(12, 12, 12, 12)
        across.addWidget(holder, 1)
        self.setCentralWidget(central)

        scroll = QtWidgets.QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QtWidgets.QFrame.Shape.NoFrame)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        body = QtWidgets.QWidget()
        outer = QtWidgets.QVBoxLayout(body)
        outer.setContentsMargins(0, 0, 0, 0)
        outer.setSpacing(8)
        scroll.setWidget(body)
        self.pages = QtWidgets.QStackedWidget()
        self.pages.addWidget(scroll)
        frame.addWidget(self.pages, 1)

        # --- the radio card -------------------------------------------------
        self.radio_card = Card()
        box = QtWidgets.QVBoxLayout(self.radio_card)
        box.setContentsMargins(theme.PAD + theme.ACCENT_WIDTH, 12, theme.PAD, 12)
        box.setSpacing(4)
        row = QtWidgets.QHBoxLayout()
        self.pill = Pill()
        row.addWidget(self.pill)
        row.addStretch(1)
        box.addLayout(row)
        self.headline = label(name="headline", wrap=True)
        self.subline = label(name="subline", wrap=True)
        self.advice = label(name="advice", wrap=True)
        for w in (self.headline, self.subline, self.advice):
            box.addWidget(w)
        self.page_command = QtWidgets.QPushButton()  # the command that the text names (Status.command)
        self.page_command.clicked.connect(lambda checked=False: self.commands[self.status.command].trigger())
        self.page_command.setVisible(False)
        box.addSpacing(4)
        box.addWidget(self.page_command, 0, Qt.AlignmentFlag.AlignLeft)
        self.setup_row = QtWidgets.QFrame()         # shown while actions.setup_needed()
        self.setup_row.setObjectName("setup")       # an outline in the brand color (theme.py)
        line = QtWidgets.QHBoxLayout(self.setup_row)
        line.setContentsMargins(12, 8, 8, 8)
        line.addWidget(label(words.SETUP_NEEDED, "advice", wrap=True), 1)
        button = QtWidgets.QPushButton(words.SETUP_TITLE)
        button.clicked.connect(lambda checked=False: self.setup_computer())
        line.addWidget(button)
        self.setup_row.setVisible(False)
        box.addWidget(self.setup_row)
        self.progress = QtWidgets.QProgressBar()
        self.progress.setTextVisible(False)
        self.progress.setFixedHeight(4)
        self.progress.setMaximum(1000)
        self.progress_text = label(wrap=True)
        box.addWidget(self.progress)
        box.addWidget(self.progress_text)
        outer.addWidget(self.radio_card)

        # --- details ----------------------------------------------------------
        self.details_card = Card()
        grid_box = QtWidgets.QVBoxLayout(self.details_card)
        grid_box.setContentsMargins(theme.PAD + theme.ACCENT_WIDTH, 12, theme.PAD, 12)
        grid_box.setSpacing(8)
        grid_box.addWidget(label("DEVICE INFORMATION", "section"))
        self.grid = QtWidgets.QGridLayout()
        self.grid.setHorizontalSpacing(24)
        self.grid.setVerticalSpacing(4)
        self.grid.setColumnStretch(1, 1)
        grid_box.addLayout(self.grid)
        outer.addWidget(self.details_card)

        # --- notes ------------------------------------------------------------
        self.notes_card = Card()
        self.notes_box = QtWidgets.QVBoxLayout(self.notes_card)
        self.notes_box.setContentsMargins(theme.PAD + theme.ACCENT_WIDTH, 12, theme.PAD, 12)
        self.notes_box.setSpacing(4)
        outer.addWidget(self.notes_card)

        # --- the last backup and what it holds --------------------------------
        self.backup_card = Card()
        self.backup_box = QtWidgets.QVBoxLayout(self.backup_card)
        self.backup_box.setContentsMargins(theme.PAD + theme.ACCENT_WIDTH, 12, theme.PAD, 12)
        self.backup_box.setSpacing(4)
        outer.addWidget(self.backup_card)

        outer.addStretch(1)

        self.status_radio = label()
        self.status_radio.setTextFormat(Qt.TextFormat.RichText)
        self.status_template = label()
        status_bar = self.statusBar()
        status_bar.setSizeGripEnabled(False)
        status_bar.addWidget(self.status_radio, 1)
        status_bar.addPermanentWidget(self.status_template)

        self.template_page = TemplatePage(self)
        self.pages.addWidget(self.template_page)
        card = Card()                       # in the Radio view, under the Device Information
        card_box = QtWidgets.QVBoxLayout(card)
        card_box.setContentsMargins(theme.PAD + theme.ACCENT_WIDTH, 12, theme.PAD, 12)
        card_box.setSpacing(8)
        card_box.addWidget(label("RADIO IDENTITY", "section"))
        card_box.addWidget(self.template_page.identity_area)
        outer.insertWidget(outer.indexOf(self.notes_card), card)
        fleet = QtWidgets.QWidget()
        self.fleet_box = QtWidgets.QVBoxLayout(fleet)
        self.fleet_box.setContentsMargins(0, 0, 0, 0)
        self.fleet_box.setSpacing(10)
        self.pages.addWidget(fleet)

        self.profile_asked = None           # the radio that was asked for a Radio Profile on this connection
        self.replaced = False               # a new version of this program is open: close without a question
        self.watcher = Watcher()
        self.watcher.changed.connect(self.show_status)
        self.front_timer = QtCore.QTimer(self)
        self.front_timer.timeout.connect(self.note_front)
        if usbscan.CABLES:
            self.front_timer.start(500)
        self.show_progress(None)
        self.show_status(self.status)
        self.show_backup()
        self.show_view("radio")
        self.watcher.start()

    def note_front(self):
        """Tell the watcher if it can ask the radio on a cable: only while this window, and not a window
        of a command, is in front."""
        self.watcher.set_front(self.isActiveWindow() and not self.isMinimized() and self.worker is None
                               and QtWidgets.QApplication.activeModalWidget() is None)
        self.watcher.set_steps(any(isinstance(w, UpdateDialog) and w.isVisible()
                                   for w in QtWidgets.QApplication.topLevelWidgets()))

    # -- commands and views --------------------------------------------------------

    def command(self, text, tip, slot, shortcut=None):
        action = QtGui.QAction(text, self)
        action.setIconText(text.rstrip("…"))        # the text of the toolbar button
        action.setData(tip or "")                   # the hover text while the command is on
        if tip:
            action.setToolTip(tip)
        if shortcut:
            action.setShortcut(QtGui.QKeySequence(shortcut))
        action.triggered.connect(lambda checked=False: self.run_command(action, slot))
        return action

    def run_command(self, action, slot):
        """A value that is typed in a cell and not yet entered counts for the command. If it is not
        correct, its message comes and the command does not start (a view or a color does)."""
        if self.template_page is None or self.template_page.end_edit() or action.isCheckable():
            slot()

    def show_debug(self):
        """Radio > Debug > USB PTT and Battery. The window asks the radio itself; while it is
        open the window is modal, so no other radio command starts."""
        from .debug_window import DebugWindow
        if self.worker:
            return
        DebugWindow(self, self.colours, usb_ptt=self.status.device.kind != model.CABLE).exec()

    def offer(self, key, why_off):
        """A command is on (`why_off` None), or dimmed with the reason as its hover text."""
        action = self.commands[key]
        action.setEnabled(not why_off)
        action.setToolTip(why_off or action.data() or action.iconText())

    @staticmethod
    def fill(target, actions_):
        """Puts the commands in a menu or in the toolbar; None is a separator."""
        if isinstance(target, QtWidgets.QMenu):
            target.setToolTipsVisible(True)
        for action in actions_:
            if action is None:
                target.addSeparator()
            else:
                target.addAction(action)

    def on_tree(self, item, _before=None):
        if item is not None:
            self.show_view(item.data(0, Qt.ItemDataRole.UserRole))

    def show_view(self, key):
        """Displays the Radio, one part of the Settings or the Codeplug, or the Fleet."""
        self.view = key
        if key in LISTS:
            self.template_page.show_list(key)
        elif key in GROUPS:
            self.template_page.show_settings(key)
        elif key == "fleet":
            self.show_fleet()
        if key == "keys":
            self.template_page.show_keys()
        else:
            self.template_page.leave_keys()
        self.pages.setCurrentIndex(0 if key == "radio" else 2 if key == "fleet" else 1)
        if self.tree.currentItem() is not self.tree_items[key]:
            self.tree.blockSignals(True)
            self.tree.setCurrentItem(self.tree_items[key])
            self.tree.blockSignals(False)
        self.view_commands[key].setChecked(True)
        self.update_commands()

    def update_commands(self):
        """Dims the commands that do not apply now, in the menu and in the toolbar."""
        page = self.template_page
        if page is None:
            return
        c, st = self.commands, self.status
        i = st.identity
        busy = self.worker is not None
        W = words
        # Each dimmed command says why it is off in its hover text.
        radio = None if i else W.OFF_NO_RADIO                   # a radio in normal mode
        if busy:
            radio = W.OFF_BUSY
        unit = radio or (None if i.unit else W.OFF_NO_RADIO)    # a radio that can be identified
        one = bool(st.device and len(st.scan.devices) == 1)
        for key in ("read", "backup", "debug"):
            self.offer(key, radio)
        self.debug_menu.setEnabled(not radio)
        self.offer("profile", unit or (W.OFF_HAS_PROFILE if i.in_roster is not False else None))
        for key in ("restore", "write", "update"):     # no Radio Profile: the command saves one first
            self.offer(key, unit)
        self.offer("recover", W.OFF_BUSY if busy else None if (
            one and (st.device.kind == model.TYT_DOWNLOAD
                     # A radio on a cable with no complete firmware does not answer, or it answers in its update mode.
                     or (st.device.kind == model.CABLE and not i and not getattr(st, "maker_firmware", None)))
            ) else W.OFF_RECOVER)
        self.offer("install", W.OFF_BUSY if busy else None if one and (
            st.device.kind == model.TYT_OEM                                     # a new install
            or (st.device.kind == model.CABLE and getattr(st, "maker_firmware", None))
            or (st.device.kind in (model.OUR_FIRMWARE, model.CABLE)
                and actions.install_pending_for(st.identity, st.device))) else W.OFF_INSTALL)
        self.offer("restore_tyt", W.OFF_BUSY if busy else None if (
            (i and i.unit) or (one and st.device.kind == model.TYT_OEM)) else W.OFF_RESTORE_TYT % "TYT")
        cable = bool(st.device and st.device.kind == model.CABLE)
        c["debug"].setText(words.BATTERY_COMMAND if cable else words.DEBUG_COMMAND)
        if cable:                                           # not for a radio on a cable
            kind = radio_types.TYPES.get(i.variant_firmware) if i else None
            if kind is not None and not kind.program:
                self.offer("restore_tyt", W.OFF_RESTORE_CABLE % kind.name)
            else:
                ready = (i and i.unit) or (one and not i and (getattr(st, "maker_firmware", None)
                                                              or self.cable_restore_pending()))
                self.offer("restore_tyt", W.OFF_BUSY if busy else None if ready else W.OFF_RESTORE_TYT % "Baofeng")
                if ready and not busy:
                    c["restore_tyt"].setToolTip(W.RESTORE_CABLE_TIP)
            if kind is not None and not kind.battery:       # a DB25: no battery, and no USB PTT
                c["debug"].setEnabled(False)
                self.debug_menu.setEnabled(False)
            elif not radio:
                c["debug"].setToolTip(words.BATTERY_TIP)
        if "cable" in c:
            c["cable"].setEnabled(not busy and len(st.scan.devices) + len(st.scan.others) > 1)
        for key in ("refresh", "open", "new_codeplug", "import_tyt"):
            self.offer(key, W.OFF_BUSY if busy else None)
        self.offer("cps_update", W.OFF_BUSY if busy else None)
        self.offer("save", None if page.can_save else W.OFF_NO_CHANGES)
        found = page.problems() if page.template is not None else []
        self.offer("save_as", W.OFF_NO_CODEPLUG if page.template is None else found[0] if found else None)
        self.offer("discard", None if page.changed else W.OFF_NO_CHANGES)
        in_list = self.view in LISTS and page.template is not None
        in_keys = self.view == "keys"
        in_fleet = self.view == "fleet"
        no_list = W.OFF_NO_CODEPLUG if self.view in LISTS else W.OFF_NO_LIST
        self.offer("new", None if in_list or in_keys else no_list)
        self.offer("duplicate", None if (self.view == "channels" and page.template is not None
                                         and page.template["channels"]) else W.OFF_DUPLICATE)
        if in_fleet:
            entries = None if self.fleet_unit() else W.OFF_NO_FLEET_ROW
        elif in_list:
            entries = None if page.template[self.view] else W.OFF_EMPTY
        elif in_keys:
            entries = None if page.keys_page.has_keys else W.OFF_EMPTY
        else:
            entries = no_list
        for key in ("edit", "delete"):
            self.offer(key, entries)
        self.offer("import", W.OFF_BUSY if busy else None if page.template is not None else W.OFF_NO_CODEPLUG)
        page.keys_page.update_buttons(radio, unit)
        page.show_power_names(redraw=True)

        key = st.command
        show = key in c and c[key].isEnabled() and not (key == "setup" and (     # its own row is there already
            not self.setup_row.isHidden() or not actions.pc_setup.applies()))
        self.page_command.setText(c[key].text() if show else "")
        self.page_command.setVisible(show)

        self.status_radio.setText(words.status_line(st, self.colours[ACCENT[st.state]]))
        self.status_template.setText("Codeplug: %s" % page.describe())

    @staticmethod
    def cable_restore_pending():
        try:
            return bool(actions.restore_cable_pending())
        except (actions.ActionError, KeyError):
            return False

    def check_model(self):
        """Help > Check for a Newer Magnetic Model."""
        ModelDialog(self, self.colours).exec()

    def ask_model(self):
        """At the start: the question when the magnetic model has passed its last day, by this
        computer's date (the radios' clocks are not used). Not Now: not asked again until the next start."""
        text = actions.model_expired()
        if not text:
            return
        box, _, no = question_box(self, words.MODEL_COMMAND, text, [], words.MODEL_GET)
        no.setText(words.MODEL_NOT_NOW)
        if box.exec() == QtWidgets.QDialog.DialogCode.Accepted:
            self.check_model()

    def update_cps(self):
        """Help > Update Sentinel6 CPS. While the window is open it is modal: no radio command can start."""
        if self.worker:
            return
        dialog = CpsDialog(self, self.colours, self.may_update_cps)
        dialog.exec()
        if dialog.updated:                  # the new version is open: this one ends
            self.replaced = True
            self.close()
            QtWidgets.QApplication.quit()
        elif not self.watcher.isRunning():
            self.start_watcher()

    def may_update_cps(self):
        """At Update: the changes that are not saved, and then the radio is free for the new version."""
        lost = self.lost_changes()
        if lost and not self.confirm(words.CPS_COMMAND + "?", lost, words.CPS_GO, title=words.CPS_COMMAND):
            return False
        self.watcher.stop()
        self.watcher.wait(8000)
        return True

    def start_watcher(self):
        self.watcher = Watcher()
        self.watcher.changed.connect(self.show_status)
        self.watcher.start()

    def show_guide(self):
        """The guide stays open beside the window, so that a procedure can be followed."""
        from .guide_window import GuideWindow
        if getattr(self, "guide_window", None) is None:
            try:
                self.guide_window = GuideWindow(self, APP_NAME, self.colours)
            except OSError:
                QtWidgets.QMessageBox.warning(self, "User Guide", "Unable to open the User Guide.")
                return
        self.guide_window.set_colours(self.colours)
        self.guide_window.show()
        self.guide_window.raise_()
        self.guide_window.activateWindow()

    def about(self):
        box = QtWidgets.QDialog(self)
        box.setWindowTitle("About %s" % APP_NAME)
        layout = QtWidgets.QVBoxLayout(box)
        layout.setContentsMargins(36, 28, 36, 24)
        layout.setSpacing(10)
        centre = Qt.AlignmentFlag.AlignHCenter
        # The stacked logo of the branding kit (mark over SENTINEL6 / SYSTEMS), for a dark
        # background: the day colors use the kit's Charcoal. Not in the night colors (red only).
        logo = QtGui.QPixmap(str(BRAND / "s6-logo-stacked-900.png"))
        if not logo.isNull() and not self.night:
            picture = QtWidgets.QLabel()
            picture.setPixmap(logo.scaledToWidth(300, Qt.TransformationMode.SmoothTransformation))
            layout.addWidget(picture, 0, centre)
            layout.addSpacing(14)
        layout.addWidget(label("%s %s" % (APP_NAME, __version__), "appName"), 0, centre)
        layout.addWidget(label("Codeplug programming software for Sentinel6 firmware", "note"), 0, centre)
        if not logo.isNull() and self.night:
            layout.addWidget(label("Sentinel6 Systems", "note"), 0, centre)
        layout.addWidget(label("BSD 3-clause licence with a clause that forbids commercial use. "
                               "There is no warranty.", "note"), 0, centre)
        if WEBSITE:
            link = QtWidgets.QLabel('<a href="%s" style="color:%s">%s</a>'
                                    % (WEBSITE, self.colours["BRAND"], WEBSITE.split("//")[-1]))
            link.setOpenExternalLinks(True)
            link.setToolTip("Opens the page in your web browser.")
            layout.addWidget(link, 0, centre)
        layout.addSpacing(8)
        layout.addWidget(label("BUILT WITH", "section"))
        layout.addWidget(label("Sentinel6 CPS and the Sentinel6 firmware are built with the work of these projects. "
                               "Thank you to the people who make them.", "note", wrap=True))
        credits = QtWidgets.QTextBrowser()          # a list that can grow: it scrolls
        credits.setOpenExternalLinks(True)
        credits.setHtml(words.built_with_html(self.colours["BRAND"]))
        credits.setFixedHeight(230)
        credits.setMinimumWidth(560)
        layout.addWidget(credits)
        layout.addSpacing(8)
        close = QtWidgets.QPushButton("Close")
        close.clicked.connect(box.accept)
        layout.addWidget(close, 0, centre)
        box.exec()

    # -- drawing ---------------------------------------------------------------

    @property
    def colours(self):
        return theme.NIGHT if self.night else theme.DAY

    def toggle_set_clock(self):
        """Set Clock at Write: the choice stays for the next start of the program."""
        settings.put(settings.SET_CLOCK, self.commands["set_clock"].isChecked())

    def toggle_night(self):
        self.night = self.commands["night"].isChecked()
        self.show_status(self.status)
        self.show_backup()
        self.template_page.refresh()
        if self.view == "fleet":
            self.show_fleet()
        if getattr(self, "guide_window", None) is not None:
            self.guide_window.set_colours(self.colours)

    def show_fleet(self):
        """The Radio Profiles, and which revision of the Template each radio has."""
        self._clear(self.fleet_box)
        radios, problem = detect.load_roster()
        saved = self.template_page.saved
        self.fleet_box.addWidget(label("FLEET", "pagetitle"))
        if "fleet" in words.SCREEN_DESCRIPTIONS:        # the plain description under the title
            self.fleet_box.addWidget(label(words.SCREEN_DESCRIPTIONS["fleet"], "about", wrap=True))
        if saved:
            text = "The open codeplug is %s." % words.template_title(self.template_page.name, saved["revision"])
        else:
            text = "There is no saved codeplug."
        self.fleet_box.addWidget(label(problem or text, "value", wrap=True))
        self.fleet_box.addWidget(label("To add a radio, connect it and select Save Radio Profile... in the Radio menu. "
                                       "To change or delete a Radio Profile, select it and click Edit… or Delete. "
                                       "To write a saved codeplug to a radio, select Open Codeplug... in the File menu, connect the radio "
                                       "and click Write.",
                                       "note", wrap=True))
        rows = words.fleet_rows(radios or {}, self.template_page.keys_page.keys)
        fleet = table(words.FLEET_COLUMNS, rows, 0, sort=getattr(self, "fleet_sort", (0, False)))
        fleet.horizontalHeader().sortIndicatorChanged.connect(
            lambda column, order: setattr(self, "fleet_sort", (column, order == Qt.SortOrder.DescendingOrder)))
        fleet.itemSelectionChanged.connect(self.update_commands)
        fleet.itemDoubleClicked.connect(        # a timer: see TemplatePage.channel_window
            lambda item: QtCore.QTimer.singleShot(0, self.edit_selected))
        self.fleet_table = fleet
        self.fleet_box.addWidget(fleet, 1)
        self.update_commands()

    FLEET_UNIT = words.FLEET_COLUMNS.index("Hardware ID")

    def fleet_unit(self):
        """The Hardware ID of the radio selected in the Fleet view, or None."""
        t = getattr(self, "fleet_table", None)
        try:
            rows = t.selectionModel().selectedRows() if t is not None else []
        except RuntimeError:                # the table of an earlier display, already removed
            return None
        return t.item(rows[0].row(), self.FLEET_UNIT).text() if rows else None

    def edit_selected(self):
        if self.view == "fleet":
            self.edit_profile()
        else:
            self.template_page.edit(self.view)

    def delete_selected(self):
        if self.view == "fleet":
            self.delete_profile()
        else:
            self.template_page.delete(self.view)

    def edit_profile(self):
        """Edit Radio Profile: the name only. The Radio Type is set only by Save Radio Profile,
        with the radio connected and its label examined."""
        unit = self.fleet_unit()
        entry = (roster.load() or {}).get(unit) if unit else None
        if entry is None:
            return
        box = QtWidgets.QDialog(self)
        box.setWindowTitle(words.PROFILE_EDIT_TITLE)
        layout = QtWidgets.QVBoxLayout(box)
        layout.setContentsMargins(32, 24, 32, 20)
        layout.setSpacing(10)
        layout.addWidget(label(words.PROFILE_NAME))
        name = QtWidgets.QLineEdit(entry.get("label") or "")
        name.setMinimumWidth(320)
        layout.addWidget(name)
        layout.addWidget(label(words.PROFILE_EDIT_NOTE, "note", wrap=True))
        row = QtWidgets.QHBoxLayout()
        row.addStretch(1)
        cancel, ok = QtWidgets.QPushButton("Cancel"), QtWidgets.QPushButton("OK")
        ok.setObjectName("primary")
        ok.setDefault(True)
        cancel.clicked.connect(box.reject)
        ok.clicked.connect(box.accept)
        row.addWidget(cancel)
        row.addWidget(ok)
        layout.addLayout(row)
        if not box.exec():
            return
        try:
            roster.set_label(unit, name.text().strip() or None)
        except (OSError, ValueError) as e:
            QtWidgets.QMessageBox.warning(self, words.PROFILE_EDIT_TITLE, str(e))
        self.watcher.check_again()
        self.show_fleet()

    def delete_profile(self):
        """Delete: the Radio Profile only. Backups, codeplugs and keys stay. Refused while an
        Install or a Restore to OEM Firmware of the radio is not complete: they need the profile."""
        unit = self.fleet_unit()
        entry = (roster.load() or {}).get(unit) if unit else None
        if entry is None or self.worker:
            return
        radio_id = entry.get("radio_id") if entry.get("radio_id") is not None else unit
        note = actions.install_pending()
        if entry.get("restoring") or entry.get("first_install") or (note and note.get("name") == entry.get("label")
                                                                     and entry.get("label")):
            QtWidgets.QMessageBox.warning(self, "Delete", words.profile_busy(radio_id))
            return
        if not self.confirm(words.profile_delete(radio_id, entry.get("label")), words.PROFILE_DELETE_TEXT,
                            "Delete", title="Delete"):
            return
        try:
            roster.remove(unit)
        except (OSError, ValueError) as e:
            QtWidgets.QMessageBox.warning(self, "Delete", str(e))
        self.profile_asked = unit           # no question at once for the connected radio: Delete was the choice
        self.watcher.check_again()
        self.show_fleet()

    def keys_changed(self):
        """The list of the Encryption Keys changed."""
        if self.view == "fleet":
            self.show_fleet()

    def template_saved(self):
        """The Template page saved a new revision."""
        if self.view == "fleet":
            self.show_fleet()

    @staticmethod
    def _clear(layout):
        while layout.count():
            item = layout.takeAt(0)
            if item.widget():
                item.widget().hide()          # a window that is open can delay the delete
                item.widget().deleteLater()

    def select_cable(self):
        """Radio > Select Programming Cable: the question again, with all that is connected."""
        self.ask_cable(self.status.scan.devices + self.status.scan.others)

    def ask_cable(self, devices):
        if self.worker is not None or self.cable_dialog is not None or len(devices) < 2:
            return
        self.cable_dialog = dialog = CableDialog(self, devices)
        try:
            chosen = dialog.exec() and dialog.selected
        finally:
            self.cable_dialog = None
        if chosen:
            usbscan.CHOICE.choose(chosen, dialog.devices)
            self.watcher.check_again()

    def show_status(self, st):
        self.status = st
        if self.cable_dialog is not None:                   # open: its list follows what is connected
            self.cable_dialog.show_devices(st.scan.devices + st.scan.others)
        elif st.choices and self.worker is None:
            keys = {usbscan.Choice.key(d) for d in st.choices}
            if keys != self.cables_asked:                   # one time for the same cables
                self.cables_asked = keys
                QtCore.QTimer.singleShot(0, lambda: self.ask_cable(self.status.choices))
        if not st.choices:
            self.cables_asked = None
        if self.worker is not None and st.device is None:
            # A Write or a Restore restarts the radio: for some seconds no radio is connected.
            # The card stays as it is. The end of the command displays the status again.
            return
        # The line under the bar is about one radio: it goes when a different radio is connected.
        # It stays while that radio is away, for example during its restart.
        if st.device is not None:
            key = st.identity.unit if st.identity and st.identity.unit else st.device.kind
            if getattr(self, "radio_key", key) != key and self.worker is None:
                self.show_progress(None)
            self.radio_key = key
        if st.device is None and self.worker is None:
            self.profile_asked = None           # the next connection is asked again
        i = st.identity
        if (st.device is not None and st.device.kind in (model.OUR_FIRMWARE, model.CABLE) and self.worker is None
                and i and i.unit and i.in_roster is False and self.profile_asked != i.unit
                and not actions.install_pending_for(i, st.device)):     # a stopped Install completes it
            QtCore.QTimer.singleShot(0, lambda unit=i.unit: self.ask_profile(unit))
        picker = getattr(self, "picker", None)          # an open Update Firmware list is for one radio only
        if picker is not None and not actions.same_radio(picker.ident, st.identity):
            picker.radio_changed()
        i = st.identity                     # the Fleet view shows the firmware each radio had when last connected
        seen = (i.unit, i.firmware_version) if i and i.unit and i.in_roster else None
        if seen and seen != getattr(self, "firmware_seen", None):
            self.firmware_seen = seen
            try:
                if roster.note_firmware(*seen) and self.view == "fleet":
                    self.show_fleet()
            except (OSError, ValueError):       # a Radio Profile file that cannot be read or written
                pass
        c = self.colours
        self.setStyleSheet(theme.stylesheet(c))
        Toggle.window_colours = c
        accent = c[ACCENT[st.state]]
        self.radio_card.set_look(c, accent)
        self.details_card.set_look(c)
        self.notes_card.set_look(c)

        pill = "NOT CONNECTED"
        if st.device:
            pill = {model.OUR_FIRMWARE: "NORMAL MODE", model.TYT_DOWNLOAD: "FIRMWARE UPDATE MODE",
                    model.TYT_OEM: "TYT FIRMWARE", model.CABLE: words.cable_badge(st)}.get(st.device.kind, "NOT RECOGNIZED")
        elif st.state == detect.PROBLEM:
            pill = "CAUTION"
        self.pill.set_look(pill, accent, c["BG"])

        self.headline.setText(st.headline)
        i = st.identity
        sub = ""
        if i:
            parts = ["Radio ID %s" % (i.radio_id if i.radio_id is not None else "not programmed")]
            if i.new_radio_id is not None:
                parts.append(words.not_written(i.new_radio_id))
            if i.label:
                parts.insert(0, i.label)
            if i.radio_name:
                parts.append("“%s”" % i.radio_name)
            if i.firmware_version:
                parts.append("Firmware Version %s" % i.firmware_version)
            sub = "  ·  ".join(parts)
        self.subline.setText(sub)
        self.subline.setVisible(bool(sub))
        self.advice.setText(st.advice)
        self.advice.setVisible(bool(st.advice))
        self.setup_row.setVisible(actions.setup_needed())

        self.update_commands()

        rows = []
        if st.device:
            rows.append(("Connection", "%s  (%04x:%04x)" % (st.device.where, st.device.vid, st.device.pid)))
            rows.append(("Mode", st.device.text))
        if i:
            if i.in_roster:
                on_record = ((i.label + ", ") if i.label else "") + words.RADIO_TYPE.get(i.roster_variant, "?")
            else:
                on_record = "not saved"       # no Radio Profile
            rows += [
                ("Firmware Version", i.firmware_version or "-"),
                ("Firmware Type", WORDS.get(i.variant_firmware, "not known")),
                ("Radio Profile", on_record),
                ("Hardware ID", i.unit or "none"),
                ("Firmware Revision", i.firmware_revision or "-"),
                ("Firmware Date", words.firmware_date(i.firmware_built)),
            ]
        elif st.device and st.device.detail:
            rows.append(("USB Description", st.device.detail))
        self._clear(self.grid)
        for n, (key, value) in enumerate(rows):
            self.grid.addWidget(label(key, "key"), n, 0, Qt.AlignmentFlag.AlignTop)
            self.grid.addWidget(label(str(value), "value", wrap=True, selectable=True), n, 1)
        self.details_card.setVisible(bool(rows))

        self._clear(self.notes_box)
        problems = (i.problems if i else []) + list(st.scan.problems)
        shown = [p for p in problems if p != st.advice]
        notes = i.notes if i else []
        if shown or notes:
            self.notes_box.addWidget(label("NOTES", "section"))
        for text in shown:
            self.notes_box.addWidget(label(text, "problem", wrap=True))
        for text in notes:
            self.notes_box.addWidget(label(text, "note", wrap=True))
        if i and i.in_roster is False and self.commands["profile"].isEnabled() and not st.command:
            button = QtWidgets.QPushButton(self.commands["profile"].text())     # the note names this command
            button.clicked.connect(lambda checked=False: self.commands["profile"].trigger())
            self.notes_box.addWidget(button, 0, Qt.AlignmentFlag.AlignLeft)
        self.notes_card.setVisible(self.notes_box.count() > 0)

        # The listing below belongs to one radio: drop it when another one is connected.
        if self.backup and i and i.unit and i.unit != self.backup[0].manifest["radio"].get("unit"):
            self.backup = None
            self.show_backup()

    def show_progress(self, text, done=0, total=1, problem=False):
        """The bar and the line under it. text None hides both."""
        self.progress.setVisible(self.worker is not None)
        self.progress.setValue(done * 1000 // max(total, 1))
        self.progress_text.setText(text or "")
        self.progress_text.setVisible(bool(text))
        self.progress_text.setStyleSheet("color: %s;" % self.colours["RED" if problem else "DIM"])

    def show_backup(self):
        c = self.colours
        self._clear(self.backup_box)
        self.backup_card.setVisible(self.backup is not None)
        if not self.backup:
            return
        result, lst = self.backup
        radio = result.manifest["radio"]
        self.backup_card.set_look(c, c["GREEN"])
        self.backup_box.addWidget(label("BACKUP", "section"))
        self.backup_box.addWidget(label(
            "Backup of radio %s, %s" % (radio.get("radio_id"), words.when(result.manifest)),
            "value"))
        self.backup_box.addWidget(label(words.VERIFIED, "note"))
        if result.out_of_service:
            self.backup_box.addWidget(label(words.OUT_OF_SERVICE, "problem", wrap=True))
        self.backup_box.addWidget(label(str(result.folder), "note", wrap=True, selectable=True))

        count = codeplug.count
        summary = "  ·  ".join([count(len(lst.channels), "channel"), count(len(lst.zones), "zone"),
                                count(len(lst.contacts), "contact"),
                                count(lst.group_lists, "RX Group List")])
        self.backup_box.addSpacing(8)
        self.backup_box.addWidget(label("CODEPLUG", "section"))
        self.backup_box.addWidget(label(summary, "value", wrap=True))
        if lst.leftovers:
            self.backup_box.addWidget(label("NOTE: " + codeplug.leftover_text(lst), "note", wrap=True))
        for p in lst.problems:
            self.backup_box.addWidget(label(p, "problem", wrap=True))

    # -- actions -----------------------------------------------------------------

    def start_read(self):
        """Read: the codeplug of the radio replaces the codeplug that is displayed."""
        if self.template_page.keep_changes("Read", go="Read"):
            self.start_backup(save=False)

    def start_backup(self, save=True):
        if self.worker:
            return
        self.failure = self.message = None
        self.show_view("radio")
        self.worker = BackupWorker(save)
        self.worker.progress.connect(self.on_backup_progress)
        self.worker.done.connect(self.on_backup_done)
        self.worker.failed.connect(self.on_backup_failed)
        self.worker.finished.connect(self.on_backup_finished)
        self.show_progress("Reading radio...")
        self.show_status(self.status)
        self.worker.start()

    def on_backup_progress(self, done, total, text):
        self.show_progress("%s  ·  %d%%" % (text, done * 100 // max(total, 1)), done, total)

    def on_backup_done(self, result, listing):
        if result.folder is None:           # a Read: it goes to the Codeplug, not to this view
            self.read = result
        else:
            self.backup = (result, listing)

    def on_backup_failed(self, text):
        self.failure = text

    def on_backup_finished(self):
        saved = self.worker.save
        self.worker.deleteLater()
        self.worker = None
        read, self.read = self.read, None
        if self.failure:
            self.show_progress(("Backup failed. " if saved else "Read failed. ") + self.failure, problem=True)
        elif read is not None:
            try:
                self.template_page.take_read(read)
            except actions.ActionError as e:
                self.show_progress("Read failed. %s" % e, problem=True)
            else:
                line = words.read_record_line(actions.radio_record(read))
                self.show_progress(words.READ_EMPTY if getattr(read, "empty", False)
                                   else words.read_headline(read.manifest) + "." + (" " + line if line else ""))
                self.show_view("channels")
        else:
            self.show_progress(None)
        self.show_status(self.status)
        self.show_backup()

    # -- changes to the radio: look first, ask, then do it ------------------------

    def choose_restore(self):
        if self.worker or not self.has_profile():
            return
        i = self.status.identity
        saved = actions.backups_of(i.unit)
        if not saved:
            QtWidgets.QMessageBox.information(
                self, "Restore From S6 Backup", "There are no backups of this radio.")
            return
        names = [words.when(m) for _, m in saved]
        box = QtWidgets.QDialog(self)
        box.setWindowTitle("Restore From S6 Backup")
        box.setMinimumWidth(420)
        layout = QtWidgets.QVBoxLayout(box)
        layout.addWidget(label("Select the backup for %s. The newest backup is first." % words.radio(i), wrap=True))
        choices = QtWidgets.QListWidget()
        choices.addItems(names)
        choices.setCurrentRow(0)
        layout.addWidget(choices)
        row = QtWidgets.QHBoxLayout()
        row.addStretch(1)
        cancel = QtWidgets.QPushButton("Cancel")
        select = QtWidgets.QPushButton("Select")
        select.setObjectName("primary")
        select.setDefault(True)
        cancel.clicked.connect(box.reject)
        select.clicked.connect(box.accept)
        choices.itemDoubleClicked.connect(lambda item: box.accept())
        row.addWidget(cancel)
        row.addWidget(select)
        layout.addLayout(row)
        if box.exec() and choices.currentRow() >= 0:
            n = choices.currentRow()
            self.start_change(words.RESTORE, saved[n][0], names[n])

    def start_write(self):
        """Write the codeplug to the radio, in the step window: Confirm, then check,
        read, compare, write, reset, verify and the clock (decision 17, one click with no question, is rescinded)."""
        if self.worker:
            return
        page = self.template_page
        if page.template is None:
            QtWidgets.QMessageBox.information(
                self, "Write", "There is no codeplug. Read a radio or open a saved codeplug first.")
            return
        found = page.problems()
        if found:
            QtWidgets.QMessageBox.warning(self, "Write", "The codeplug cannot be written. " + found[0])
            return
        if self.status.identity is not None and not self.has_profile():
            return
        # One copy serves the question, the save and the write, so all use the same data.
        to_write = copy.deepcopy(page.template)
        name, save = page.name, None
        # Save before Write, only for a saved codeplug (opened or saved in this window): a radio never says that it
        # has a saved revision that it does not have. A codeplug from a Read, or a new one, is written as it is.
        is_saved = page.origin == "Template" and page.saved is not None
        if is_saved and (page.differs or page.settings_differ):
            revision = max(page.saved.get("revision", 0), template.revisions().get(name) or 0) + 1
            save = (revision, name)
            if revision > template.REVISION_MAX:            # no Write: a new name first
                QtWidgets.QMessageBox.warning(self, "Write", actions.REVISION_LIMIT % (name, template.REVISION_MAX))
                return
        i = self.status.identity
        plan = {}                           # "change", a change of the Radio ID: its lines are in the Confirm step

        def find_change():
            plan["change"] = actions.radio_id_change(to_write, i) if i is not None else None

        try:
            find_change()
        except actions.ActionError as e:
            QtWidgets.QMessageBox.warning(self, words.WRITE_TITLE, str(e))
            return
        unit = i.unit if i is not None else None

        def shown(record):
            """(name, revision) of a record, for the texts. No saved revision: (None, None)."""
            if record is actions.KEEP_RECORD:
                record = page.radio_has[1]
            return record[:2] if isinstance(record, tuple) and record[1] else (None, None)

        if is_saved:
            taken = save[0] if save else page.saved["revision"]
        else:
            name, taken = shown(page.record_for(unit))
        set_clock = self.commands["set_clock"].isChecked()
        result = {}

        def sequence(stage, progress, canceled):
            try:
                saved = page.saved
                if save:                    # file work only: the window is updated after the Write
                    saved = result["saved"] = actions.template_save(copy.deepcopy(to_write))
                if is_saved:
                    record = (template.display_name(to_write, name), saved.get("revision", 0), saved.get("saved"))
                else:
                    record = result["record"] = page.record_for(unit, bool(own and own.get("write")))
                report, _ = actions.write_connected(True, progress, tpl=to_write, radio_change=plan["change"],
                                                    set_clock=set_clock, record=record,
                                                    stage=lambda step: stage(step, None))
            except oglink.Canceled as e:
                result["report"] = getattr(e, "report", None)
                raise oglink.Canceled(words.canceled(result["report"]))
            except actions.ActionError as e:
                result["report"] = e.report
                raise actions.ActionError(words.stopped(str(e), e.report, words.WRITE))
            result["report"], result["completed"] = report, True
            return report, report

        def outcome_text(report, _):
            if not is_saved:
                return words.write_outcome(report, *shown(result["record"]))
            return words.write_outcome(report, name, result["saved"]["revision"] if "saved" in result else taken)

        # The two options of a Write, in the Confirm step. The options in the views follow them.
        radio, own = to_write.get("radio"), to_write.get("settings")

        def question():
            return words.write_question(i, save, set_clock, plan["change"])

        def turn_radio(on):
            radio["write"] = on
            try:
                find_change()
                plan["stop"] = None
            except actions.ActionError as e:
                radio["write"], plan["stop"] = False, str(e)
                find_change()
            page.set_option("radio", radio["write"])
            return question()

        def about_radio():
            wrong = plan.get("stop") or actions.write_option_problem(to_write, "radio")
            return (wrong, False) if wrong else (words.write_radio_line(radio), True)

        def turn_settings(on):
            own["write"] = on
            page.set_option("settings", on)
            return question()

        def about_settings():
            wrong = actions.write_option_problem(to_write, "settings")
            return (wrong, False) if wrong else (words.WRITE_SETTINGS_LINE, True)

        UpdateDialog(self, None, words.radio(i) if i is not None else words.WRITE_TITLE, self.colours,
                     write=(sequence, outcome_text), about=words.codeplug_line(name, taken), confirm=question(),
                     options=((words.WRITE_SETTINGS, bool(own and own.get("write")), about_settings, turn_settings),
                              (words.WRITE_RADIO, bool(radio and radio.get("write")), about_radio, turn_radio)),
                     still_ok=lambda: None if i is None or actions.same_radio(i, self.status.identity)
                     else words.RADIO_CHANGED_WRITE).exec()
        if "saved" in result:                   # the save before the Write: the window shows the new revision
            page.saved = result["saved"]
            page.after_save()
        report = result.get("report")
        if "completed" in result and not is_saved and (report.done or not report.to_write):    # not a Write that stopped
            page.note_written(unit or report.identity.unit, result["record"])
        if report is not None and report.done:
            page.written()
            self.backup = None              # a listing from before the Write is not shown as current
            self.show_backup()
        self.show_status(self.status)
        self.watcher.check_again()

    def start_keys(self, kind, table_):
        """Read Keys or Write Keys of the Encryption Keys view. One click, no question."""
        if self.worker or (kind == "write" and not self.has_profile()):
            return
        self.failure = self.report = self.message = None
        self.worker = KeysWorker(kind, table_)
        self.worker.done.connect(self.on_change_done)
        self.worker.failed.connect(self.on_keys_failed)
        self.worker.finished.connect(self.on_keys_finished)
        self.show_status(self.status)
        self.worker.start()

    def on_keys_failed(self, text):
        self.failure = text

    def on_keys_finished(self):
        kind, sent = self.worker.kind, self.worker.table_
        self.worker.deleteLater()
        self.worker = None
        self.template_page.keys_page.finished(kind, self.report, self.failure, sent)
        self.failure = None
        self.show_status(self.status)
        if kind == "write":
            self.watcher.check_again()
            self.keys_changed()

    def start_change(self, kind, folder=None, taken=None, write=False):
        if self.worker:
            return
        self.change = (kind, folder, taken)
        self.failure = self.report = self.message = None
        self.show_view("radio")
        self.worker = ChangeWorker(kind, folder, write, set_clock=self.commands["set_clock"].isChecked())
        self.worker.progress.connect(self.on_backup_progress)
        self.worker.done.connect(self.on_change_done)
        self.worker.failed.connect(self.on_change_failed)
        self.worker.finished.connect(self.on_change_finished)
        self.show_progress("Writing radio..." if write else "Taking a backup...")
        self.show_status(self.status)
        self.worker.start()

    def on_change_done(self, report):
        self.report = report

    def on_change_failed(self, text, report):
        self.failure = words.stopped(text, report, self.change[0])

    def on_change_finished(self):
        wrote = self.worker.write
        self.worker.deleteLater()
        self.worker = None
        kind, folder, taken = self.change
        report = self.report
        go_on = False
        if self.failure:
            self.message = (self.failure, True)
        elif not report.to_write:
            self.message = (words.nothing_to_do(kind, report), False)
        elif wrote:
            self.message = (words.outcome(kind, taken, self.template_page.name, report), False)
            self.backup = None              # the listing below is of the radio before the change
            self.show_backup()
        else:
            go_on = self.ask(kind, report, taken)
            self.message = None if go_on else (words.canceled(report), False)
        text, problem = self.message or (None, False)
        self.show_progress(text, problem=problem)
        self.show_status(self.status)
        self.watcher.check_again()
        if go_on:
            self.start_change(kind, folder, taken, write=True)

    # -- Set Up This Computer: the access to the radio -----------------

    def setup_computer(self, wanted=None):
        """`wanted()`: from an update window that waits for the radio; False when it does not wait
        any more. That update finds no radio until the setup is complete."""
        if getattr(self, "setup_worker", None):
            return
        if wanted:
            usbscan.paused.set()
        headline, explanation, go = words.SETUP_QUESTION if linux_setup.applies() else words.SETUP_QUESTION_WINDOWS
        if linux_setup.applies():
            explanation %= linux_setup.RULE_FILE
        if not self.confirm(headline, explanation, go, title=words.SETUP_TITLE) or (wanted and not wanted()):
            usbscan.paused.clear()
            return
        worker = self.setup_worker = FirmwareWorker(actions.setup_computer)     # the password window: off this thread
        if wanted and not linux_setup.applies():    # the update goes on by itself: a box only if there is more to do
            worker.done.connect(lambda text: None if text == actions.pc_setup.DONE else
                                QtWidgets.QMessageBox.information(self, words.SETUP_TITLE, text))
        else:
            worker.done.connect(lambda text: QtWidgets.QMessageBox.information(self, words.SETUP_TITLE, text))
        worker.failed.connect(self.setup_by_hand)
        worker.finished.connect(self.setup_ended)
        worker.start()

    def setup_ended(self):
        self.setup_worker.deleteLater()
        self.setup_worker = None
        usbscan.paused.clear()
        self.setup_row.setVisible(actions.setup_needed())
        self.watcher.check_again()

    def setup_by_hand(self, reason):
        """The setup did not run. Linux: the commands, as text that can be copied."""
        if not linux_setup.applies():
            QtWidgets.QMessageBox.warning(self, words.SETUP_TITLE, reason)
            return
        box = QtWidgets.QDialog(self)
        box.setWindowTitle(words.SETUP_TITLE)
        box.setMinimumWidth(640)
        layout = QtWidgets.QVBoxLayout(box)
        layout.addWidget(label(reason, wrap=True))
        layout.addWidget(label(words.SETUP_BY_HAND, "note", wrap=True))
        text = QtWidgets.QPlainTextEdit(linux_setup.commands())
        text.setReadOnly(True)
        text.setLineWrapMode(QtWidgets.QPlainTextEdit.LineWrapMode.NoWrap)
        text.setMinimumHeight(220)
        layout.addWidget(text)
        row = QtWidgets.QHBoxLayout()
        copy_button, close = QtWidgets.QPushButton("Copy"), QtWidgets.QPushButton("Close")
        copy_button.clicked.connect(lambda: QtWidgets.QApplication.clipboard().setText(text.toPlainText()))
        close.clicked.connect(box.accept)
        row.addStretch(1)
        row.addWidget(copy_button)
        row.addWidget(close)
        layout.addLayout(row)
        box.exec()

    # -- firmware update: select the package, ask, then the guided dialog ----------

    def choose_update(self):
        if self.worker or not self.has_profile():
            return
        i = self.status.identity
        picker = self.picker = FirmwareDialog(self, words.UPDATE_TITLE, i.roster_variant if i.in_roster else None,
                                              i, self.colours)
        try:
            chosen = picker.exec()
        finally:
            self.picker = None
        if picker.changed or (chosen and not actions.same_radio(i, self.status.identity)):
            QtWidgets.QMessageBox.warning(self, words.UPDATE_TITLE, words.RADIO_CHANGED)
            return
        if not chosen:
            return
        package = picker.package
        i = self.status.identity            # the radio as it is now, for the question and the steps
        try:
            actions.update_allowed(i, package)
        except actions.ActionError as e:
            QtWidgets.QMessageBox.warning(self, words.UPDATE_TITLE, str(e))
            return
        package = self.with_codec(package, words.UPDATE_TITLE)
        if package is None:
            return
        if not actions.same_radio(i, self.status.identity):
            QtWidgets.QMessageBox.warning(self, words.UPDATE_TITLE, words.RADIO_CHANGED)
            return
        headline, explanation, go = words.update_question(i, package)
        UpdateDialog(self, package, words.radio(i), self.colours, confirm=(headline, words.paragraphs(explanation), go),
                     still_ok=lambda: None if actions.same_radio(i, self.status.identity)
                     else words.RADIO_CHANGED).exec()
        self.backup = None                  # a listing from before the update is not shown as current
        self.show_backup()
        self.watcher.check_again()

    # -- Recover: a radio in Firmware Update mode that does not start -----------------

    def choose_install(self):
        """A radio with TYT firmware gets the Sentinel6 firmware: Radio Type, firmware, name, yes."""
        if self.worker:
            return
        title = words.INSTALL_TITLE
        connected = self.status.device
        pending = (actions.install_pending_for(self.status.identity, connected)
                   if connected and connected.kind in (model.OUR_FIRMWARE, model.CABLE) else None)
        if pending:
            headline, go = words.INSTALL_FINISH_QUESTION
            sent = actions.install_was_sent(pending)
            UpdateDialog(self, None, pending["name"], self.colours, finish=True if sent else "send",
                         confirm=(headline % pending["name"],
                                  words.INSTALL_FINISH_LINES if sent else words.INSTALL_AGAIN_LINES, go)).exec()
            self.watcher.check_again()
            return
        maker = getattr(self.status, "maker_firmware", None)       # "dm32": on a cable, with its maker's firmware
        if maker:
            kinds, n = [maker], 0               # the radio said what it is
        else:
            kinds = list(radio_types.USB_OFFERED)
            n = self.choose(title, words.INSTALL_TYPE, [words.RADIO_TYPE[k] for k in kinds], selected=None)
            if n is None:
                return
        picker = FirmwareDialog(self, title, kinds[n], None, self.colours)
        if not picker.exec():
            return
        name = ""
        while True:
            name, ok = QtWidgets.QInputDialog.getText(self, title, words.INSTALL_NAME, text=name)
            if not ok:
                return
            name = name.strip()
            wrong = actions.radio_name_problem(name)
            if not wrong:
                break
            QtWidgets.QMessageBox.warning(self, title, wrong)
        from ..core import oem, radio_ids
        entry = ""
        while True:                             # the Radio ID: empty for the default; All Call is refused
            entry, ok = QtWidgets.QInputDialog.getText(self, title, words.INSTALL_RADIO_ID % radio_ids.DEFAULT,
                                                       text=entry)
            if not ok:
                return
            wrong = actions.install_radio_id_problem(entry)
            if not wrong:
                break
            QtWidgets.QMessageBox.warning(self, title, wrong)
        radio_id = actions.install_radio_id(entry)
        headline, go = words.INSTALL_QUESTION
        if maker:                               # its voice codec comes from its own backup, during the install
            lines = words.install_lines_cable(radio_types.TYPES[maker].maker[0], oem.folder(), radio_id)
            UpdateDialog(self, picker.package, name, self.colours, install=(maker, name, radio_id),
                         confirm=(headline, lines, go)).exec()
            self.watcher.check_again()
            return
        package = self.with_codec(picker.package, title)     # as Update Firmware and Recover do
        if package is None:
            return
        UpdateDialog(self, package, name, self.colours, install=(kinds[n], name, radio_id),
                     confirm=(headline, words.install_lines(oem.folder(), radio_id), go)).exec()
        self.watcher.check_again()

    def choose_restore_path(self, found, maker=None):
        """The first page of Restore to OEM Firmware: "pre-s6", "fresh" or None.
        `found`: the Pre-S6 Backups of the radio, newest first. `maker`: for a radio
        on a programming cable, whose second way is the maker's firmware file."""
        box = QtWidgets.QDialog(self)
        box.setWindowTitle(words.RESTORE_TYT_TITLE)
        box.setMinimumWidth(480)
        layout = QtWidgets.QVBoxLayout(box)
        layout.addWidget(label(words.RESTORE_HOW, wrap=True))
        pre = QtWidgets.QRadioButton(words.PRE_S6_CHOICE)
        fresh = QtWidgets.QRadioButton(words.FILE_CHOICE % maker if maker else words.FRESH_CHOICE)
        pre_line = label(words.pre_s6_line(found[0][1].get("taken")) if found else words.NO_PRE_S6_BACKUP, wrap=True)
        fresh_line = label(words.FILE_LINE % (maker, maker) if maker else words.FRESH_LINE, wrap=True)
        for line in (pre_line, fresh_line):
            line.setObjectName("note")
            line.setContentsMargins(24, 0, 0, 8)
        pre.setEnabled(bool(found))
        (pre if found else fresh).setChecked(True)
        for widget in (pre, pre_line, fresh, fresh_line):
            layout.addWidget(widget)
        row = QtWidgets.QHBoxLayout()
        row.addStretch(1)
        cancel = QtWidgets.QPushButton("Cancel")
        select = QtWidgets.QPushButton("Select")
        select.setObjectName("primary")
        select.setDefault(True)
        cancel.clicked.connect(box.reject)
        select.clicked.connect(box.accept)
        row.addWidget(cancel)
        row.addWidget(select)
        layout.addLayout(row)
        if box.exec() != QtWidgets.QDialog.DialogCode.Accepted:
            return None
        return "pre-s6" if pre.isChecked() else "fresh"

    def choose_tyt_file(self, i, title):
        """The firmware file of the maker (TYT or Baofeng) for this radio, checked, or None."""
        maker = words.maker_of(i.roster_variant)
        QtWidgets.QMessageBox.information(self, words.TYT_FILE_TITLE % maker, words.tyt_file_text(i.roster_variant))
        path, _ = QtWidgets.QFileDialog.getOpenFileName(self, words.TYT_FILE_TITLE % maker, str(Path.home()),
                                                        "%s firmware file (*.bin);;All files (*)" % maker)
        if not path:
            return None
        try:
            check = actions.restore_cable_file if words.on_cable(i.roster_variant) else actions.restore_tyt_file
            tyt = check(path, i.roster_variant)
        except actions.ActionError as e:
            QtWidgets.QMessageBox.warning(self, title, str(e))
            return None
        if tyt.variant != i.roster_variant:
            QtWidgets.QMessageBox.warning(self, title, restore.wrong_file(
                tyt.variant, i.label or i.radio_id, i.roster_variant))
            return None
        return tyt

    def choose_restore_tyt(self):
        """A Sentinel6 radio gets the TYT firmware and its Pre-S6 Backup, or
        Factory Defaults: backup, TYT file, yes. A radio with TYT firmware whose
        restore stopped gets the rest of it."""
        if self.worker:
            return
        title, st = words.RESTORE_TYT_TITLE, self.status
        if st.device and st.device.kind == model.TYT_OEM:
            self.resume_restore_tyt()
            return
        if st.device and st.device.kind == model.CABLE and not st.identity:
            self.resume_restore_cable()
            return
        if not self.has_profile():
            return
        i = st.identity
        if words.on_cable(i.roster_variant):
            self.choose_restore_cable(i)
            return
        found = actions.restore_backups(i.unit)
        path = self.choose_restore_path(found)
        if path is None:
            return
        if path == "fresh":
            tyt = self.choose_tyt_file(i, title)
            if tyt is None:
                return
            self.restore_window(i, ("fresh", tyt), words.restore_fresh_question(i, tyt))
            return
        folder, about = found[0]                    # the newest
        if len(found) > 1:
            n = self.choose(title, "Select the Pre-S6 Backup.", [words.long_date(a.get("taken")) for _, a in found])
            if n is None:
                return
            folder, about = found[n]
        tyt = self.choose_tyt_file(i, title)
        if tyt is None:
            return
        self.restore_window(i, ("run", folder, tyt), words.restore_tyt_question(i, tyt, about))

    def restore_window(self, ident, way, question):
        """The steps of a Restore to OEM Firmware. After it, the Radio page shows what is connected now."""
        headline, explanation, go = question
        dialog = UpdateDialog(self, None, words.restore_tyt_name(ident), self.colours, restore=way,
                              confirm=(headline, words.paragraphs(explanation), go))
        dialog.exec()
        self.watcher.check_again()
        if dialog.successful:
            self.show_view("radio")

    def choose_restore_cable(self, i):
        """Restore to OEM Firmware for a DM32. The newest Pre-S6 Backup is the one before the last install:
        the maker's codeplug in the radio is of that day, so no other backup is offered."""
        title = words.RESTORE_TYT_TITLE
        found = actions.restore_cable_backups(i.unit)
        path = self.choose_restore_path(found, words.maker_of(i.roster_variant))
        if path is None:
            return
        if path == "fresh":
            tyt = self.choose_tyt_file(i, title)
            if tyt is None:
                return
            question, restore_way = words.restore_file_question(i, tyt), ("fresh", tyt)
        else:
            folder, about = found[0]
            try:
                tyt = actions.restore_cable_firmware(folder, i.unit, i.roster_variant)
            except actions.ActionError as e:
                QtWidgets.QMessageBox.warning(self, title, str(e))
                return
            question, restore_way = words.restore_tyt_question(i, tyt, about), ("run", folder, tyt)
        self.restore_window(i, restore_way, question)

    def resume_restore_cable(self):
        """A radio on a cable that has no Sentinel6 firmware: the rest of a restore that stopped."""
        from types import SimpleNamespace
        title = words.RESTORE_TYT_TITLE
        try:
            pending = actions.restore_cable_pending()
        except actions.ActionError as e:
            QtWidgets.QMessageBox.warning(self, title, str(e))
            return
        if not pending:
            QtWidgets.QMessageBox.warning(self, title, "This radio already has the Baofeng firmware. "
                                          "There is nothing to restore.")
            return
        n = 0
        if len(pending) > 1:
            n = self.choose(title, "Select the Radio Profile of the connected radio.",
                            [words.profile_text(u, e) for u, e in pending], selected=None)
            if n is None:
                return
        unit, entry = pending[n]
        variant, sent = entry["variant"], actions.restore_cable_was_sent(entry)
        fresh = bool(entry["restoring"].get("fresh"))
        ident = SimpleNamespace(label=entry.get("label"), radio_id=entry.get("radio_id"), unit=unit,
                                roster_variant=variant)
        tyt = None
        if fresh and not sent:              # no Pre-S6 Backup: the file is needed again
            tyt = self.choose_tyt_file(ident, title)
            if tyt is None:
                return
        self.restore_window(ident, ("resume", unit, fresh, variant, sent, tyt), words.restore_cable_resume_question(ident, variant, sent, fresh))

    def resume_restore_tyt(self):
        """The radio has TYT firmware: write the Pre-S6 Backup of a restore that stopped."""
        from types import SimpleNamespace
        title = words.RESTORE_TYT_TITLE
        try:
            pending = [(u, e) for u, e in actions.restore_tyt_pending() if not words.on_cable(e.get("variant"))]
        except actions.ActionError as e:
            QtWidgets.QMessageBox.warning(self, title, str(e))
            return
        if not pending:
            QtWidgets.QMessageBox.warning(self, title, "This radio already has the TYT firmware. "
                                          "There is nothing to restore.")
            return
        unit, entry = pending[0]
        if len(pending) > 1:
            n = self.choose(title, "Select the Radio Profile of the connected radio.",
                            [words.profile_text(u, e) for u, e in pending], selected=None)
            if n is None:
                return
            unit, entry = pending[n]
        ident = SimpleNamespace(label=entry.get("label"), radio_id=entry.get("radio_id"), unit=unit)
        fresh = bool((entry.get("restoring") or {}).get("fresh"))
        question = words.restore_fresh_resume_question if fresh else words.restore_tyt_resume_question
        self.restore_window(ident, ("resume", unit, fresh), question(ident))

    def choose_recover(self):
        if self.worker:
            return
        picker = FirmwareDialog(self, words.RECOVER_TITLE, None, None, self.colours)
        if not picker.exec():
            return
        package = picker.package
        try:
            profiles = actions.profiles_for(package)
        except actions.ActionError as e:
            QtWidgets.QMessageBox.warning(self, words.RECOVER_TITLE, str(e))
            return
        if not profiles:
            QtWidgets.QMessageBox.warning(
                self, words.RECOVER_TITLE,
                "There is no Radio Profile for a %s radio. This update package is for %s radios."
                % (WORDS[package.variant], WORDS[package.variant]))
            return
        n = self.choose(words.RECOVER_TITLE,
                        "Select the Radio Profile of the connected radio. "
                        "Only the Radio Profiles of %s radios are in the list." % WORDS[package.variant],
                        [words.profile_text(unit, entry) for unit, entry in profiles], selected=None)
        if n is None:
            return
        unit, entry = profiles[n]
        package = self.with_codec(package, words.RECOVER_TITLE)
        if package is None:
            return
        headline, explanation, go = words.recover_question(unit, entry, package)
        UpdateDialog(self, package, words.profile_radio(unit, entry), self.colours, recover_unit=unit,
                     confirm=(headline, words.paragraphs(explanation), go)).exec()
        self.watcher.check_again()

    def with_codec(self, package, title):
        """The update package with its voice codec, or None (a message was shown).
        The file on this computer is used; if there is none, the operator is asked."""
        try:
            ready = actions.codec_kept(package)
        except actions.ActionError as e:
            QtWidgets.QMessageBox.warning(self, title, str(e))
            return None
        if ready is not None:
            return ready
        asked = CodecDialog(self, title, package, self.colours)
        if asked.exec() and asked.package is not None:
            return asked.package
        self.statusBar().showMessage(words.CODEC_NONE, 8000)
        return None

    def choose(self, title, text, names, selected=0):
        """A list to select one item from. Returns its number, or None."""
        box = QtWidgets.QDialog(self)
        box.setWindowTitle(title)
        box.setMinimumWidth(420)
        layout = QtWidgets.QVBoxLayout(box)
        layout.addWidget(label(text, wrap=True))
        choices = QtWidgets.QListWidget()
        choices.addItems(names)
        if selected is not None:
            choices.setCurrentRow(selected)
        layout.addWidget(choices)
        row = QtWidgets.QHBoxLayout()
        row.addStretch(1)
        cancel = QtWidgets.QPushButton("Cancel")
        select = QtWidgets.QPushButton("Select")
        select.setObjectName("primary")
        select.setDefault(True)
        select.setEnabled(selected is not None)
        choices.currentRowChanged.connect(lambda row_number: select.setEnabled(row_number >= 0))
        cancel.clicked.connect(box.reject)
        select.clicked.connect(box.accept)
        choices.itemDoubleClicked.connect(lambda item: box.accept())
        row.addWidget(cancel)
        row.addWidget(select)
        layout.addLayout(row)
        if box.exec() and choices.currentRow() >= 0:
            return choices.currentRow()
        return None

    def ask(self, kind, report, taken):
        return self.confirm(*words.question(kind, report, taken), title=kind.capitalize())

    def confirm(self, headline, explanation, go, title=APP_NAME):
        """A question before a command, in the question box of widgets.py (the message box of the system keeps room for an icon)."""
        box, yes, _ = question_box(self, title, headline, words.sentences(explanation), go)
        if go in words.DESTRUCTIVE:             # Delete, Discard Changes, Replace, Exit, Recover: the red look
            yes.setObjectName("danger")
        return box.exec() == QtWidgets.QDialog.DialogCode.Accepted

    def add_to_roster(self, cancel="Cancel"):
        """Save Radio Profile: from the Radio menu, by itself when a radio with no profile is
        connected (cancel "Not Now"), and before a command that needs a profile. The Radio Type
        is the type that the firmware reports, as a highlighted answer only: the label of the
        radio is the proof (there is no hardware power mark). Returns True when it is saved."""
        i = self.status.identity
        if not (i and i.unit) or self.worker:
            return False
        from ..devices.tyt_og import looks_like_text
        lines = [one for one in (looks_like_text(i), words.PROFILE_NEEDED,
                                 words.profile_firmware(i.variant_firmware), words.PROFILE_LABEL) if one]
        # The firmware is made for one DM32 or DB25; a UV390 has 2 types, and the label is the proof.
        kinds = list(radio_types.USB_OFFERED)
        if i.variant_firmware not in [None] + kinds:
            kinds = [i.variant_firmware]
        n = choice_box(self, words.PROFILE_TITLE, words.profile_missing(i.radio_id), lines,
                       [words.RADIO_TYPE[k] for k in kinds], cancel,
                       chosen=kinds.index(i.variant_firmware) if i.variant_firmware in kinds else None)
        if n is None:
            return False
        name, ok = QtWidgets.QInputDialog.getText(self, words.PROFILE_TITLE, words.PROFILE_NAME)
        if not ok:
            return False
        try:
            ident = actions.add_to_roster(kinds[n], name.strip() or None, window=self.template_page.template)
        except actions.ActionError as e:
            QtWidgets.QMessageBox.warning(self, words.PROFILE_TITLE, str(e))
            return False
        finally:
            self.watcher.check_again()
        if not actions.same_radio(i, ident):
            return False
        self.status.identity = ident
        self.update_commands()
        return True

    def has_profile(self):
        """Before Write, Restore, Update Firmware, Restore to OEM Firmware and Write Keys: the
        connected radio has a Radio Profile, or gets one now."""
        i = self.status.identity
        if i and i.unit and i.in_roster:
            return True
        return self.add_to_roster()

    def ask_profile(self, unit):
        """The question when a radio with no Radio Profile is connected: once for each
        connection. Not Now: not asked again until the radio is connected again."""
        i = self.status.identity
        if (self.worker or not i or i.unit != unit or i.in_roster is not False
                or self.profile_asked == unit or QtWidgets.QApplication.activeModalWidget() is not None):
            return
        self.profile_asked = unit
        self.add_to_roster(cancel=words.MODEL_NOT_NOW)

    def lost_changes(self):
        """The text about the changes that are lost when the program ends, or None."""
        page = self.template_page
        lost = [what for what, changed in (("codeplug", page.changed), ("keys", page.keys_page.changed)) if changed]
        if not lost:
            return None
        return "The %s %s changes that are not saved or exported. The changes are removed." % (
            " and the ".join(lost), "have" if lost[-1] == "keys" else "has")

    def closeEvent(self, event):
        page = self.template_page
        if self.replaced:
            self.watcher.stop()
            self.watcher.wait(4000)
            super().closeEvent(event)
            return
        if not page.end_edit():             # a value in a cell is not correct: the message, and the window stays
            event.ignore()
            return
        lost = self.lost_changes()
        if not self.worker and lost and not self.confirm("Exit %s?" % APP_NAME, lost, "Exit", title=APP_NAME):
            event.ignore()
            return
        if self.worker:
            QtWidgets.QMessageBox.information(
                self, APP_NAME, "The radio is being read or written. Wait until the operation is completed.")
            event.ignore()
            return
        self.watcher.stop()
        self.watcher.wait(4000)
        super().closeEvent(event)


def show_errors():
    """An error that no command handles: a message, and the window stays open.
    Without this, such an error in a command of the window ends the session."""
    import traceback
    busy = []

    def hook(kind, error, trace):
        traceback.print_exception(kind, error, trace)
        if busy or QtWidgets.QApplication.instance() is None:
            return
        busy.append(1)
        try:
            QtWidgets.QMessageBox.critical(
                None, APP_NAME, "An error occurred. The command was not completed.\n\n%s: %s"
                % (kind.__name__, error))
        finally:
            busy.clear()
    sys.excepthook = hook


def run():
    app = QtWidgets.QApplication(sys.argv)
    show_errors()
    app.setApplicationName(APP_NAME)
    app.setFont(QtGui.QFont(theme.FONT, theme.SIZE))
    icon = QtGui.QIcon()
    # The app icon of the branding kit in each size: the desktop takes the sharp one.
    for name in ["s6-app-icon-%d.png" % n for n in (16, 32, 48, 64, 128, 256, 512)] + ["s6-app-icon.png"]:
        if (BRAND / name).exists():
            icon.addFile(str(BRAND / name))
    app.setWindowIcon(icon)
    app.setDesktopFileName("s6cps")
    app.button_fit = ButtonFit(app)
    app.installEventFilter(app.button_fit)
    release_sources.sources()               # makes the list of the sources, for a user who wants to change it
    window = Window()
    window.show()
    QtCore.QTimer.singleShot(0, cps_update.started)     # before the question, which waits for the user
    QtCore.QTimer.singleShot(0, window.ask_model)
    code = app.exec()
    before_end()
    return code
