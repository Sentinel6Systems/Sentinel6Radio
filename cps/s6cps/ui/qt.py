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

__all__ = ["QtCore", "QtGui", "QtWidgets", "Qt", "Signal", "BINDING"]
