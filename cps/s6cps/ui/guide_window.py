# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Help > User Guide: the topics in a tree on the left, the selected topic on
the right, in the colors and the forms of the main window."""

from ..core import guide
from .qt import QtWidgets, Qt


class GuideWindow(QtWidgets.QDialog):
    def __init__(self, parent, name, colours):
        super().__init__(parent)
        self.setWindowTitle("%s User Guide" % name)
        self.resize(1040, 700)
        self.setWindowFlag(Qt.WindowType.WindowMaximizeButtonHint, True)
        self.colours = colours
        self.topics = guide.topics()
        layout = QtWidgets.QHBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)
        self.tree = QtWidgets.QTreeWidget()                 # the same tree as in the main window
        self.tree.setHeaderHidden(True)
        self.tree.setFixedWidth(220)
        self.tree.setRootIsDecorated(False)
        self.tree.setIndentation(12)
        for title, _ in self.topics:
            self.tree.addTopLevelItem(QtWidgets.QTreeWidgetItem([title]))
        self.page = QtWidgets.QTextBrowser()
        self.page.setOpenLinks(False)
        self.page.setFrameShape(QtWidgets.QFrame.Shape.NoFrame)
        self.page.document().setDocumentMargin(26)
        layout.addWidget(self.tree)
        layout.addWidget(self.page, 1)
        self.tree.currentItemChanged.connect(lambda *_: self.show_topic())
        self.tree.setCurrentItem(self.tree.topLevelItem(0))

    def set_colours(self, colours):
        self.colours = colours
        self.show_topic(keep=True)

    def show_topic(self, keep=False):
        row = self.tree.indexOfTopLevelItem(self.tree.currentItem())
        if not 0 <= row < len(self.topics):
            return
        bar = self.page.verticalScrollBar()
        at = bar.value() if keep else 0
        self.page.setStyleSheet("QTextBrowser { background: %s; border: none; }" % self.colours["BG"])
        self.page.setHtml(guide.html(self.topics[row][1], self.colours))
        bar.setValue(at)
