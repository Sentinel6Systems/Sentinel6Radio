# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The only place Qt is imported. PySide6 when it is there (packaged builds),
otherwise PyQt6 (what this machine has). Enums are always written in their
full form (Qt.AlignmentFlag.AlignLeft), which both accept."""

try:
    from PySide6 import QtCore, QtGui, QtWidgets
    Signal = QtCore.Signal
    BINDING = "PySide6"
except ImportError:
    from PyQt6 import QtCore, QtGui, QtWidgets
    Signal = QtCore.pyqtSignal
    BINDING = "PyQt6"

Qt = QtCore.Qt


def before_end():
    """Call this when the window is closed, before the application object goes.

    PyQt6 deletes every object that Python still owns when the QApplication goes. It does this while it
    walks its table of all objects, and the deletes change that table: it can go on in memory that is free
    already ("Segmentation fault" at the end of the program). Here Python gives up those objects, so
    nothing is deleted during the walk; their memory is freed when the program ends a moment later. The
    QApplication itself ends as usual. PySide6 does not have this fault."""
    if BINDING != "PyQt6":
        return
    import gc
    from PyQt6 import sip
    for thing in gc.get_objects():
        kind = type(thing)              # not isinstance(): that asks the object, and a dead weak reference raises
        if (issubclass(kind, QtCore.QObject) and not issubclass(kind, QtCore.QCoreApplication)
                and not sip.isdeleted(thing) and sip.ispyowned(thing)):
            sip.transferto(thing, None)


__all__ = ["QtCore", "QtGui", "QtWidgets", "Qt", "Signal", "BINDING", "before_end"]
