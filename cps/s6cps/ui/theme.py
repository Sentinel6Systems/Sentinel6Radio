# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The design system of the window: colors, type, spacing and the style of
every control. One place, so that all views and dialogs look like one product.

Colors (the names are roles, not hues):
    BG      the window behind everything        CARD    a panel, a table, a bar
    ALT     every second row, a hover           RAISED  a selected row, a pressed control
    EDGE    separators and control borders      GREY    a stronger border (a control at rest)
    TEXT    primary text      DIM  secondary text      MUTED  hints and dimmed controls
    GREEN   connected, normal, successful
    BRAND   selected, the primary action, a switch that is on (the blue of Sentinel6 Systems)
    AMBER   pay attention     RED  stop, failed, destructive     BLUE  information, keyboard focus
    ON      text on a GREEN, BRAND or RED fill

A color is never the only sign of a state: a status has its words beside it.

Spacing is in steps of 4 px. Controls are 28 px high. Corners are 3 px.
The night palette is the red one of the radio; it keeps the same roles.
"""

DAY = dict(BG="#10141B", CARD="#171E28", ALT="#1D2733", RAISED="#232E3B", EDGE="#303C4B", GREY="#445264",
           TEXT="#E5EAF0", DIM="#A0ADBC", MUTED="#718096",
           GREEN="#32C985", AMBER="#E8AD50", RED="#E45D65", BLUE="#65A7E8", ON="#08130D",
           BRAND="#00A8FF", SELECT="#0B6E75", SELECT_TEXT="#FFFFFF")     # SELECT: the selected row, teal

NIGHT = dict(BG="#000000", CARD="#120000", ALT="#1A0000", RAISED="#260000", EDGE="#300000", GREY="#480000",
             TEXT="#E00000", DIM="#A00000", MUTED="#700000",
             GREEN="#C00000", AMBER="#D00000", RED="#FF5000", BLUE="#903000", ON="#000000",
             BRAND="#C00000", SELECT="#580000", SELECT_TEXT="#FF3000")      # the night colors stay red only, as on the radio

# The mode colours of the radio,
# by the text of the radio's mode badge. The only place in the CPS that has them: a radio colour
# change is one edit here. At night the radio's reds; the badge text tells the modes apart.
MODE_COLOURS = {
    "day": {"FM": "#35D07F", "FMN": "#35D07F", "DMR": "#3BA7FF", "SPDR": "#C040FF", "SPDR+": "#C040FF"},
    "night": {"FM": "#C00000", "FMN": "#C00000", "DMR": "#903000", "SPDR": "#B00040", "SPDR+": "#B00040"},
}


def mode_colour(colours, badge):
    """The colour of a mode badge in the look `colours` (DAY or NIGHT)."""
    return MODE_COLOURS["night" if colours is NIGHT else "day"].get(badge)


FONT = "Noto Sans"          # its digits all have one width, so numbers line up in the lists
SIZE = 10                   # points, for normal text
RADIUS = 3
ACCENT_WIDTH = 3
ROW = 26                    # the height of a row in a list, px
PAD = 16                    # the margin inside a panel, px


def stylesheet(c):
    return """
    QWidget {{ background: {BG}; color: {TEXT}; font-family: "{font}"; font-size: {size}pt; }}
    QLabel {{ background: transparent; }}
    QLabel#appName {{ font-size: 12pt; font-weight: 500; }}
    QLabel#headline {{ font-size: 15pt; font-weight: 500; }}
    QLabel#subline {{ color: {DIM}; }}
    QLabel#advice {{ color: {DIM}; }}
    QLabel#key {{ color: {DIM}; }}
    QLabel#value {{ font-weight: 500; }}
    QLabel#section {{ color: {MUTED}; font-size: 8pt; font-weight: 600; }}
    QLabel#problem {{ color: {RED}; }}
    QLabel#note {{ color: {DIM}; }}
    QLabel#pagetitle {{ color: {MUTED}; font-size: 10pt; font-weight: 600; }}
    QLabel#about {{ color: {MUTED}; }}
    QLabel#empty {{ color: {MUTED}; padding: 12px 8px; }}

    QMenuBar {{ background: {CARD}; border-bottom: 1px solid {EDGE}; padding: 2px 4px; }}
    QMenuBar::item {{ background: transparent; color: {TEXT}; padding: 4px 10px; border-radius: {radius}px; }}
    QMenuBar::item:selected {{ background: {ALT}; }}
    QMenuBar::item:pressed {{ background: {RAISED}; }}
    QMenu {{ background: {ALT}; border: 1px solid {GREY}; padding: 4px 0; }}
    QMenu::item {{ background: transparent; padding: 5px 28px 5px 24px; }}
    QMenu::item:selected {{ background: {SELECT}; color: {SELECT_TEXT}; }}
    QMenu::item:disabled {{ color: {MUTED}; }}
    QMenu::separator {{ background: {EDGE}; height: 1px; margin: 4px 0; }}
    QMenu::indicator {{ width: 10px; height: 10px; left: 8px; border: 1px solid {GREY}; border-radius: 2px; }}
    QMenu::indicator:checked {{ background: {BRAND}; border-color: {BRAND}; }}

    QToolBar {{ background: {CARD}; border: none; border-bottom: 1px solid {EDGE}; padding: 6px 8px; spacing: 4px; }}
    QToolBar::separator {{ background: {EDGE}; width: 1px; margin: 3px 8px; }}
    QToolButton {{ background: {ALT}; color: {TEXT}; border: 1px solid {GREY}; border-radius: {radius}px;
                  padding: 4px 12px; min-height: 18px; }}
    QToolButton:hover {{ background: {RAISED}; border-color: {DIM}; }}
    QToolButton:pressed {{ background: {EDGE}; }}
    QToolButton:focus {{ border-color: {BLUE}; }}
    QToolButton:disabled {{ background: transparent; color: {MUTED}; border-color: {EDGE}; }}

    QPushButton {{ background: {ALT}; color: {TEXT}; border: 1px solid {GREY}; border-radius: {radius}px;
                  padding: 4px 14px; min-height: 18px; min-width: 56px; }}
    QPushButton:hover {{ background: {RAISED}; border-color: {DIM}; }}
    QPushButton:pressed {{ background: {EDGE}; }}
    QPushButton:focus {{ border-color: {BLUE}; }}
    QPushButton:disabled {{ background: transparent; color: {MUTED}; border-color: {EDGE}; }}
    QPushButton#primary {{ background: {BRAND}; color: {ON}; border-color: {BRAND}; font-weight: 600; }}
    QFrame#setup {{ border: 1px solid {BRAND}; border-radius: {radius}px; }}
    QPushButton#primary:hover {{ border-color: {TEXT}; }}
    QPushButton#primary:focus {{ border-color: {TEXT}; }}
    QPushButton#primary:disabled {{ background: transparent; color: {MUTED}; border-color: {EDGE}; }}
    QPushButton#danger {{ background: {RED}; color: {ON}; border-color: {RED}; font-weight: 600; }}
    QPushButton#danger:hover {{ border-color: {TEXT}; }}
    QPushButton#danger:focus {{ border-color: {TEXT}; }}

    QLineEdit, QComboBox, QSpinBox {{ background: {BG}; color: {TEXT}; border: 1px solid {GREY};
                                     border-radius: {radius}px; padding: 3px 6px; min-height: 20px;
                                     selection-background-color: {BLUE}; selection-color: {ON}; }}
    QLineEdit:hover, QComboBox:hover, QSpinBox:hover {{ border-color: {DIM}; }}
    QLineEdit:focus, QComboBox:focus, QSpinBox:focus {{ border-color: {BRAND}; }}
    QGroupBox QLabel:disabled {{ color: {MUTED}; }}
    QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled {{ color: {MUTED}; border-color: {EDGE}; }}
    QComboBox QAbstractItemView {{ background: {ALT}; color: {TEXT}; border: 1px solid {GREY};
                                  selection-background-color: {SELECT}; selection-color: {SELECT_TEXT}; outline: none; }}
    QCheckBox::indicator {{ width: 16px; height: 16px; background: {BG}; border: 1px solid {DIM};
                           border-radius: {radius}px; }}
    QCheckBox::indicator:hover {{ border-color: {TEXT}; }}
    QCheckBox::indicator:focus {{ border-color: {BLUE}; }}
    QCheckBox::indicator:checked {{ background: {BRAND}; border-color: {BRAND}; }}

    QWidget#leftColumn {{ background: {CARD}; border-right: 1px solid {EDGE}; }}
    QTreeWidget {{ background: {CARD}; border: none; padding: 8px 0 0 0;
                  outline: none; show-decoration-selected: 1; }}
    QTreeWidget::item {{ padding: 4px 4px; border: none; color: {DIM}; }}
    QTreeWidget::item:hover, QTreeWidget::branch:hover {{ background: {ALT}; }}
    QTreeWidget::item:selected {{ background: {SELECT}; color: {SELECT_TEXT}; border-right: {accent}px solid {BRAND}; }}
    QTreeWidget::branch:selected {{ background: {SELECT}; }}

    QTableWidget {{ background: {CARD}; alternate-background-color: {ALT}; border: 1px solid {EDGE};
                   gridline-color: {EDGE}; selection-background-color: {SELECT}; selection-color: {SELECT_TEXT};
                   outline: none; }}
    QTableWidget::item {{ padding: 0 8px; border: none; }}
    QTableWidget::item:selected {{ background: {SELECT}; color: {SELECT_TEXT}; }}
    QTableWidget:focus {{ border-color: {GREY}; }}
    QTableView#frozen {{ background: {CARD}; alternate-background-color: {ALT}; border: none;
                        border-right: 1px solid {EDGE}; selection-background-color: {SELECT};
                        selection-color: {SELECT_TEXT}; outline: none; }}
    QTableView#frozen::item {{ padding: 0 8px; border: none; }}
    QTableView#frozen::item:selected {{ background: {SELECT}; color: {SELECT_TEXT}; }}
    QHeaderView {{ background: {CARD}; }}
    QHeaderView::section {{ background: {CARD}; color: {DIM}; border: none; border-bottom: 1px solid {GREY};
                           border-right: 1px solid {EDGE}; padding: 4px 8px; font-size: 9pt; font-weight: 500; }}
    QTableCornerButton::section {{ background: {CARD}; border: none; }}
    QListWidget {{ background: {CARD}; color: {TEXT}; border: 1px solid {EDGE}; border-radius: {radius}px;
                  padding: 2px; outline: none; }}
    QListWidget::item {{ padding: 3px 6px; }}
    QListWidget::item:selected {{ background: {SELECT}; color: {SELECT_TEXT}; }}

    QTabWidget::pane {{ border: 1px solid {EDGE}; top: -1px; }}
    QTabBar::tab {{ background: transparent; color: {DIM}; padding: 5px 14px; border: none;
                   border-bottom: 2px solid transparent; }}
    QTabBar::tab:hover {{ color: {TEXT}; }}
    QTabBar::tab:selected {{ color: {TEXT}; border-bottom: 2px solid {BRAND}; }}

    QGroupBox {{ border: 1px solid {EDGE}; margin-top: 18px; padding: 12px 10px 8px 10px; }}
    QGroupBox::title {{ subcontrol-origin: margin; subcontrol-position: top left; padding: 0 2px; color: {DIM}; }}
    QScrollArea {{ border: none; background: transparent; }}
    QScrollArea > QWidget > QWidget {{ background: transparent; }}
    QScrollBar:vertical {{ background: {BG}; width: 14px; border-left: 1px solid {EDGE}; }}
    QScrollBar:horizontal {{ background: {BG}; height: 14px; border-top: 1px solid {EDGE}; }}
    QScrollBar::handle:vertical {{ background: {MUTED}; border-radius: 3px; min-height: 40px; margin: 3px; }}
    QScrollBar::handle:horizontal {{ background: {MUTED}; border-radius: 3px; min-width: 40px; margin: 3px; }}
    QScrollBar::handle:hover {{ background: {DIM}; }}
    QScrollBar::add-line, QScrollBar::sub-line {{ width: 0; height: 0; }}
    QScrollBar::add-page, QScrollBar::sub-page {{ background: transparent; }}

    QProgressBar {{ background: {EDGE}; border: none; border-radius: 2px; }}
    QProgressBar::chunk {{ background: {GREEN}; border-radius: 2px; }}

    QStatusBar {{ background: {CARD}; border-top: 1px solid {EDGE}; }}
    QStatusBar::item {{ border: none; }}
    QStatusBar QLabel {{ color: {DIM}; padding: 2px 8px; font-size: 9pt; }}
    QToolTip {{ background: {RAISED}; color: {TEXT}; border: 1px solid {GREY}; padding: 4px 6px; }}
    QMessageBox QLabel, QInputDialog QLabel {{ color: {TEXT}; }}
    """.format(font=FONT, size=SIZE, radius=RADIUS, accent=ACCENT_WIDTH, **c)
