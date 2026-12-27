# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The window closes and the program ends without a crash (see ui/qt.py, before_end)."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# The real run() in a program of its own: a crash there is an exit code here. No USB and no radio: the
# threads do nothing. The 50 dialogs are what closed dialogs can leave behind: objects that Python owns.
# Without before_end() the program ends with a "Segmentation fault". That depends on the memory, so the
# test also counts what Python still owns: only the application object.
PROGRAM = """
import gc
import sys
import weakref
from s6cps.ui import app
from s6cps.ui.qt import BINDING, QtCore, QtWidgets
for kind in list(vars(app).values()):
    if isinstance(kind, type) and issubclass(kind, QtCore.QThread) and kind is not QtCore.QThread:
        kind.run = lambda self: None
app.Window.ask_model = lambda self: None
run_it = QtWidgets.QApplication.exec

def leave_and_close():
    windows = [w for w in QtWidgets.QApplication.topLevelWidgets() if isinstance(w, app.Window)]
    for _ in range(50):
        box = QtWidgets.QDialog()
        box.finished.connect(lambda _=0, box=box: box.accept())
    for window in windows:
        window.close()

def owned():
    if BINDING != "PyQt6":
        return []
    from PyQt6 import sip
    return [type(o).__name__ for o in gc.get_objects() if issubclass(type(o), QtCore.QObject)
            and not sip.isdeleted(o) and sip.ispyowned(o)]

give_up = app.before_end

def before_end():
    many = len(owned())
    give_up()
    print("owned", many > 50 or BINDING, owned() or ["QApplication"], flush=True)

app.before_end = before_end
dead = weakref.proxy(set())             # a weak reference to an object that is gone

def exec_(*_):
    QtCore.QTimer.singleShot(100, leave_and_close)
    return run_it()

QtWidgets.QApplication.exec = staticmethod(exec_)
code = app.run()
print("window closed", code, flush=True)
sys.exit(code)
"""


class Closing(unittest.TestCase):
    def test_the_program_ends_without_a_crash(self):
        try:
            from s6cps.ui.qt import BINDING
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        with tempfile.TemporaryDirectory() as home:
            env = dict(os.environ, S6CPS_HOME=home, QT_QPA_PLATFORM="offscreen", PYTHONPATH=str(ROOT),
                       PYTHONMALLOC="malloc_debug")         # memory that is free is overwritten: a late read crashes
            done = subprocess.run([sys.executable, "-c", PROGRAM], cwd=str(ROOT), env=env, timeout=120,
                                  capture_output=True, text=True)
        before = "True" if BINDING == "PyQt6" else BINDING
        self.assertEqual((done.returncode, done.stdout.splitlines()),
                         (0, ["owned %s ['QApplication']" % before, "window closed 0"]), done.stderr)


if __name__ == "__main__":
    unittest.main()
