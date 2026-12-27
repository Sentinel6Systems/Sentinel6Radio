# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Help > Update Sentinel6 CPS with two real programs and a web server on this computer. No Internet, no radio.

    python3 tests/cps_update_bench.py prepare FOLDER       two copies of the source: 1.5.91 and 1.5.92
    python3 tests/cps_update_bench.py run FOLDER           after both are built: all the cases

The copies are test programs and are never published. Each has a different version, the key of the tests, the
address of the local server, no way to a radio, and a start file that clicks the buttons and writes what the
window says in a file. The program itself has none of these. Build each copy with its own packaging script and
put the two results, with their normal names, in FOLDER."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import hashlib
import http.server
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
import signing                                          # noqa: E402
from s6cps.core import cps_update as cu                 # noqa: E402
from s6cps.core import signature                        # noqa: E402

PORT = 18791
HERE = "http://127.0.0.1:%d/" % PORT
OLD, NEW = "1.5.91", "1.5.92"
WINDOWS = sys.platform == "win32"

# In the start file of a test program: it clicks as the user does.
CLICKS = '''
import os
import no_radio
from pathlib import Path
from s6cps.ui.qt import QtCore, QtWidgets
from s6cps import __version__
from s6cps import actions
from s6cps.ui import app, cps_window

def say(text):
    with open(os.environ["S6_TEST_LOG"], "a", encoding="utf-8") as f:
        f.write("%s %d %s\\n" % (__version__, os.getpid(), text.replace("\\n", " ")))

def clicks():
    window = next(w for w in QtWidgets.QApplication.topLevelWidgets() if isinstance(w, app.Window))
    say("open")
    if __version__ != "OLD_VERSION":
        return
    timer = QtCore.QTimer(window)
    state = {"file": os.environ.get("S6_TEST_FILE"), "go": True, "last": ""}
    def look():
        d = QtWidgets.QApplication.activeModalWidget()
        if not isinstance(d, cps_window.CpsDialog):
            return
        text = d.message.text()
        if text != state["last"] and " MB" not in text:
            say(text)
        state["last"] = text
        if d.worker is not None:
            if " MB" in text and os.environ.get("S6_TEST_CANCEL"):
                d.cancel_button.click()
            return
        if state["file"]:
            name, state["file"] = state["file"], None
            d.look("Examining", lambda: actions.cps_file(name))
        elif d.offer and state["go"]:
            state["go"] = False
            d.go_button.click()
        else:
            say("end")
            timer.stop()
    timer.timeout.connect(look)
    timer.start(50)
    window.commands["cps_update"].trigger()

app.Window.ask_model = lambda self: QtCore.QTimer.singleShot(300, clicks)
'''


def prepare(folder):
    folder.mkdir(parents=True, exist_ok=True)
    for version in (OLD, NEW):
        copy = folder / ("source-" + version)
        shutil.rmtree(copy, ignore_errors=True)
        shutil.copytree(ROOT, copy, ignore=shutil.ignore_patterns(".git", "__pycache__", "build"))
        for name, form, new in (
                ("s6cps/__init__.py", r'__version__ = "[^"]*"', '__version__ = "%s"' % version),
                ("s6cps/core/signature.py", r'PUBLIC_KEY = "[^"]*"', 'PUBLIC_KEY = "%s"' % signature.PUBLIC_KEY),
                ("s6cps/core/release_sources.py", r'if not url\.startswith\("https://"\)', 'if not url.startswith("%s")' % HERE),
                ("s6cps/core/release_sources.py", r"(?s)def sources\(file=None\):.*?\n\n\n",
                 'def sources(file=None):\n    return ["%s"]\n\n\n' % HERE.rstrip("/")),
                ("packaging/s6cps_entry.py", r"from s6cps.__main__ import main\n",
                 "from s6cps.__main__ import main\n" + CLICKS.replace("OLD_VERSION", OLD))):
            path = copy / name
            text, n = re.subn(form, lambda _: new, path.read_text(encoding="utf-8"), count=1)
            assert n == 1, name
            path.write_text(text, encoding="utf-8")
        shutil.copy(ROOT / "tests" / "no_radio.py", copy / "no_radio.py")
    print("Made: two sources in %s. Build each one." % folder)


class Server(http.server.BaseHTTPRequestHandler):
    files, cut = {}, None

    def do_GET(self):
        name = self.path[1:]
        if name == "SHA256SUMS":            # a source that is a folder (core/release_sources.py)
            data = "".join("%s  %s\n" % (hashlib.sha256(d).hexdigest(), n) for n, d in self.files.items()).encode()
        elif name in self.files:
            data = self.files[name]
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        try:
            self.wfile.write(data[:self.cut] if self.cut and len(data) > self.cut else data)
        except OSError:
            pass

    def log_message(self, *args):
        pass


def signed(data, version=NEW):
    said = cu.statement(version, cu.system(), len(data), hashlib.sha256(data).hexdigest())
    return said + b"\n" + signing.ed25519(signing.SEED, signature.PROGRAM + said).hex().encode() + b"\n"


def alive(pid):
    if WINDOWS:
        return str(pid) in subprocess.run(["tasklist", "/FI", "PID eq %d" % pid], capture_output=True, text=True).stdout
    try:
        return Path("/proc/%d/stat" % pid).read_text().rsplit(")", 1)[1].split()[0] != "Z"
    except OSError:
        return False


def end(pid):
    if WINDOWS:
        subprocess.run(["taskkill", "/F", "/PID", str(pid)], capture_output=True)
    else:
        try:
            os.kill(pid, 15)
        except OSError:
            pass


def run(folder):
    form = cu.SYSTEMS[cu.system()][1]
    old, new = (folder / (form % v) for v in (OLD, NEW))
    good, name = new.read_bytes(), new.name
    server = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Server)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    bad = 0

    def case(title, expected, files, updated=False, cut=None, prepare_=lambda place: {}, **more):
        nonlocal bad
        Server.files, Server.cut = files, cut
        with tempfile.TemporaryDirectory(prefix="s6-update-", ignore_cleanup_errors=True) as where:
            where = Path(where)
            place, home, log = where / "programs é", where / "home", where / "log"
            place.mkdir()
            home.mkdir()
            (home / "settings.json").write_text('{"set_clock_at_write": false}')
            target = place / ("my cps" + Path(form).suffix)
            shutil.copy(old, target)
            env = dict(os.environ, S6CPS_HOME=str(home), S6_TEST_LOG=str(log), **{k: str(v) for k, v in more.items()})
            env.update({k: str(v) for k, v in prepare_(place).items()})
            env.setdefault("QT_QPA_PLATFORM", "offscreen")
            first = subprocess.Popen([str(target)], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            stop, lines = time.monotonic() + 200, []
            while time.monotonic() < stop:
                lines = log.read_text(encoding="utf-8").splitlines() if log.exists() else []
                if any(l.endswith(" end") or l == "%s %s open" % (NEW, l.split()[1]) for l in lines):
                    break
                time.sleep(0.2)
            if updated:
                for _ in range(100):                # the old one ends, and its file goes
                    if first.poll() is not None and not (place / (target.name + ".old")).exists():
                        break
                    time.sleep(0.2)
            else:
                time.sleep(0.5)
            pids = {l.split()[0]: int(l.split()[1]) for l in lines}
            checks = {
                "the text": any(expected in l for l in lines),
                "the file": target.read_bytes() == (good if updated else old.read_bytes()),
                "no other files": sorted(p.name for p in place.iterdir()) == [target.name],
                "the old program": (first.poll() is None) != updated,
                "the new program": (NEW in pids and alive(pids[NEW])) == updated,
                "the settings": (home / "settings.json").read_text() == '{"set_clock_at_write": false}',
            }
            for pid in pids.values():
                end(pid)
            first.wait(20)
            time.sleep(1)
            place.chmod(0o755)
        wrong = [k for k, ok in checks.items() if not ok]
        bad += bool(wrong)
        print("%s  %s%s" % ("OK  " if not wrong else "BAD ", title, ": " + ", ".join(wrong) if wrong else ""))
        if wrong:
            print("      " + "\n      ".join(lines))

    both = {name: good, name + ".sig": signed(good)}
    case("an update", "open", both, updated=True)
    case("the same version", "You have the newest version", {form % OLD: b"x"})
    case("no signature file", "is not signed", {name: good})
    case("an older program with a new name", "is not signed", {name: old.read_bytes(), name + ".sig": signed(old.read_bytes(), "1.5.90")})
    case("a file that was changed", "damaged", dict(both, **{name: good[:-1] + b"X"}))
    case("a connection that stops", "connection stopped", both, cut=len(good) // 2)
    case("Cancel", "canceled", both, S6_TEST_CANCEL=1)
    junk = b"#!/bin/sh\nexit 1\n" * 1000
    case("a new version that does not start", "did not start", {name: junk, name + ".sig": signed(junk)})
    liar = old.read_bytes()
    case("a program with a different version in it", "did not start", {name: liar, name + ".sig": signed(liar)})
    if not WINDOWS:
        def locked(place):
            place.chmod(0o555)
            return {}
        case("a folder that the user cannot change", "cannot write in the folder", both, prepare_=locked)
        case("an update with no FUSE", "open", both, updated=True, APPIMAGE_EXTRACT_AND_RUN=1)

    def stick(place):
        other = place.parent / "stick"
        other.mkdir()
        (other / "cps from the stick").write_bytes(good)
        (other / "x.sig").write_bytes(signed(good))
        return {"S6_TEST_FILE": other / "cps from the stick"}
    case("a file on this computer", "open", {}, updated=True, prepare_=stick)
    server.shutdown()
    server.server_close()
    case("no connection", "GitHub did not answer", {})
    print("%d not OK" % bad)
    return bad


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("prepare", "run"):
        sys.exit(__doc__)
    sys.exit((prepare if sys.argv[1] == "prepare" else run)(Path(sys.argv[2]).resolve()))
