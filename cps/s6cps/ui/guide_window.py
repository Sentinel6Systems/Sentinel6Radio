# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Help > User Guide: the topics in a tree on the left, the selected topic on
the right, in the colors and the forms of the main window."""

from ..core import guide
from . import theme
from .qt import QtCore, QtGui, QtWidgets, Qt

MARGIN = 26                 # around the text, px
SHARP = 2                   # a picture file has 2 pixels for each pixel of the page


class GuideWindow(QtWidgets.QDialog):
    def __init__(self, parent, name, colours):
        super().__init__(parent)
        self.setWindowTitle("%s User Guide" % name)
        self.resize(1040, 700)
        self.setWindowFlag(Qt.WindowType.WindowMaximizeButtonHint, True)
        self.colours = colours
        self.topics = guide.topics()
        self.shown_width = 0                                # the width that the pictures of the page have at most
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
        self.page.document().setDocumentMargin(MARGIN)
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
        self.add_pictures(guide.pictures(self.topics[row][1]))
        self.page.setHtml(guide.html(self.topics[row][1], self.colours))
        bar.setValue(at)

    def picture_width(self):
        room = self.page.width() - 2 * MARGIN - self.page.verticalScrollBar().sizeHint().width() - 2
        return max(300, room)

    def add_pictures(self, names):
        """The pictures of a topic in the colors of the window: at their own size, or as wide as the page has room for."""
        self.shown_width = self.picture_width() if names else 0
        sharp = self.devicePixelRatioF()
        for name in names:
            image = QtGui.QImage(str(guide.picture_file(name, self.colours is theme.NIGHT)))
            wide = min(image.width() // SHARP, self.shown_width)
            image = image.scaledToWidth(round(wide * sharp), Qt.TransformationMode.SmoothTransformation)
            image.setDevicePixelRatio(sharp)
            self.page.document().addResource(QtGui.QTextDocument.ResourceType.ImageResource.value,
                                             QtCore.QUrl(name), image)

    def resizeEvent(self, event):
        super().resizeEvent(event)
        if self.shown_width and self.shown_width != self.picture_width():
            self.show_topic(keep=True)
