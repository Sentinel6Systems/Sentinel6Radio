# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Help > Update Sentinel6 CPS, with made-up programs, a made-up GitHub and the key of the tests.
tests/cps_update_bench.py does the same with real AppImages."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import errno
import hashlib
import importlib.util
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

import signing
from s6cps import actions
from s6cps.core import cps_update as cu
from s6cps.core import release_sources as rs, signature

ROOT = Path(__file__).resolve().parent.parent
NAME = "Sentinel6-CPS-%s-x86_64.AppImage"
PAGE = "https://github.com/x/"
GITHUB = ["https://github.com/Sentinel6Systems/Sentinel6Radio"]
API = "https://api.github.com/repos/Sentinel6Systems/Sentinel6Radio/releases?per_page=30"
DATA = b"the new program" * 50000


def sig(version="1.6.0", data=DATA, system="linux-x86_64", seed=signing.SEED, purpose=signature.PROGRAM):
    said = cu.statement(version, system, len(data), hashlib.sha256(data).hexdigest())
    return said + b"\n" + signing.ed25519(seed, purpose + said).hex().encode() + b"\n"


class Case(unittest.TestCase):
    def setUp(self):
        for one in (mock.patch.object(cu, "__version__", "1.5.1"), mock.patch.object(cu, "system", lambda: "linux-x86_64"),
                    mock.patch.object(rs, "sources", lambda: GITHUB)):
            one.start()
            self.addCleanup(one.stop)
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.target = self.folder / "my cps"            # a name that the user gave
        self.target.write_bytes(b"the old program")
        self.target.chmod(0o755)

    def offer(self, data=DATA, version="1.6.0", **more):
        return cu.Offer(version, len(data), hashlib.sha256(data).hexdigest(), **dict({"url": PAGE + "f"}, **more))

    def untouched(self):
        self.assertEqual(self.target.read_bytes(), b"the old program")
        self.assertEqual([p.name for p in self.folder.iterdir()], ["my cps"])

    def refused(self, text, job, *args, **more):
        with self.assertRaises(cu.UpdateError) as e:
            job(*args, **more)
        self.assertEqual(str(e.exception), text)


class Check(Case):
    def github(self, files, **release):
        """A GitHub with one release that has these files: {name: bytes}."""
        assets = [{"name": n, "browser_download_url": PAGE + n} for n in files]
        self.asked = []

        def get(url, most):
            self.asked.append(url)
            if url == API:
                return json.dumps([dict({"assets": assets}, **release)]).encode()
            return files[url[len(PAGE):]]
        return get

    def test_a_newer_version(self):
        name = NAME % "1.6.0"
        offer = cu.check(self.github({name: None, name + ".sig": sig(), NAME % "1.5.9": None}))
        self.assertEqual((offer.version, offer.size, offer.url), ("1.6.0", len(DATA), PAGE + name))
        self.assertEqual(self.asked, [API, PAGE + name + ".sig"])       # the program is not read

    def test_numbers_are_compared_as_numbers(self):
        name = NAME % "1.10.0"
        self.assertEqual(cu.check(self.github({NAME % "1.9.0": None, name: None, name + ".sig": sig("1.10.0")})).version, "1.10.0")

    def test_no_newer_version(self):
        for files in ({}, {NAME % "1.5.1": None}, {NAME % "1.5.0": None}, {"Sentinel6-CPS-1.6.0.exe": None},
                      {"x" + NAME % "1.6.0": None}, {NAME % "1.6.0-TEST": None}):
            self.assertIsNone(cu.check(self.github(files)))
        for mark in ("draft", "prerelease"):
            self.assertIsNone(cu.check(self.github({NAME % "1.6.0": None}, **{mark: True})))

    def test_new_files_with_the_same_version(self):
        """A second program 1.5.1 on the page: a program 1.5.1 says that it is the newest, and refuses the file."""
        name = NAME % "1.5.1"
        self.assertIsNone(cu.check(self.github({name: None, name + ".sig": sig("1.5.1")})))
        self.assertEqual(self.asked, [API])

    def test_a_signature_that_is_not_correct(self):
        name = NAME % "1.6.0"
        for bad in (None, b"", b"x", sig()[:-3], sig("1.5.0"), sig("1.6.1"), sig(system="windows-x86_64"),
                    sig(seed=bytes(32)), sig(purpose=signature.PURPOSE), sig(purpose=b""),
                    sig().replace(b"1.6.0", b"1.6.1"), sig() + b"more\n", b"\n" * 5000):
            files = {name: None} if bad is None else {name: None, name + ".sig": bad}
            self.refused("%s is not signed by Sentinel6 Systems. The file is not used." % name, cu.check, self.github(files))

    def test_the_answer_is_not_correct(self):
        for answer in (b"", b"{}", b"\xff", b"<html>"):
            self.refused("The answer from GitHub is not a list of releases.", cu.check, lambda url, most: answer)

    def test_no_connection(self):
        with mock.patch("urllib.request.urlopen", side_effect=urllib.error.URLError("no network")):
            self.refused("GitHub did not answer: no network", cu.check)
            self.refused("GitHub did not answer: no network", cu.bring, self.offer(), self.target)
        self.untouched()

    def test_only_https_is_asked(self):
        self.refused("The address http://example.com/f is not an https address.", cu.bring,
                     self.offer(url="http://example.com/f"), self.target)
        self.untouched()


class SelectFile(Case):
    def setUp(self):
        super().setUp()
        self.stick = self.folder / "stick"
        self.stick.mkdir()
        self.file = self.stick / (NAME % "1.6.0")
        self.file.write_bytes(DATA)

    def test_the_file_and_its_signature(self):
        (self.stick / (self.file.name + ".sig")).write_bytes(sig())
        offer = cu.from_file(self.file)
        self.assertEqual((offer.version, offer.path), ("1.6.0", self.file))
        self.assertEqual(cu.bring(offer, self.target).read_bytes(), DATA)

    def test_both_with_a_new_name(self):
        (self.stick / "a.sig").write_bytes(sig("1.7.0", b"different"))
        (self.stick / "b.sig").write_bytes(sig())
        self.assertEqual(cu.from_file(self.file.rename(self.stick / "cps (1)")).version, "1.6.0")

    def test_what_is_refused(self):
        name = self.file.name
        own = self.stick / (name + ".sig")
        self.refused(cu.NO_SIG % name, cu.from_file, self.file)
        for data, text in ((sig(seed=bytes(32)), cu.NOT_SIGNED % name), (sig(data=b"other"), cu.DAMAGED),
                           (sig(system="windows-x86_64"), "%s is for Windows. The file is not used." % name),
                           (sig("1.5.1"), cu.NOT_NEWER % (name, "1.5.1", "1.5.1")),
                           (sig("1.4.9"), cu.NOT_NEWER % (name, "1.4.9", "1.5.1"))):
            own.write_bytes(data)
            self.refused(text, cu.from_file, self.file)
        with self.assertRaises(cu.UpdateError):
            cu.from_file(self.stick / "not there")


class Slow(io.BytesIO):
    """A connection that breaks after some bytes."""
    def __init__(self, data, most, error=None):
        super().__init__(data[:most])
        self.error = error

    def read(self, n=-1):
        got = super().read(n)
        if not got and self.error:
            raise self.error
        return got


class Bring(Case):
    def test_the_whole_file(self):
        seen = []
        new = cu.bring(self.offer(), self.target, lambda *a: seen.append(a), open_=lambda url: io.BytesIO(DATA))
        self.assertEqual((new.read_bytes(), seen[-1]), (DATA, (len(DATA), len(DATA))))
        self.assertEqual(self.target.read_bytes(), b"the old program")
        if os.name == "posix":
            self.assertEqual(new.stat().st_mode & 0o777, 0o755)

    def test_a_connection_that_stops(self):
        for error in (None, OSError("reset"), TimeoutError("timed out")):
            self.refused(cu.STOPPED, cu.bring, self.offer(), self.target, open_=lambda url: Slow(DATA, 300000, error))
            self.untouched()

    def test_a_file_that_is_different(self):
        for data in (DATA[:-1] + b"X", DATA + b"X"):
            self.refused(cu.DAMAGED, cu.bring, self.offer(), self.target, open_=lambda url: io.BytesIO(data))
            self.untouched()

    def test_cancel(self):
        with self.assertRaises(cu.Canceled):
            cu.bring(self.offer(), self.target, stop=lambda: True, open_=lambda url: io.BytesIO(DATA))
        self.untouched()

    def test_a_full_disk(self):
        text = "The folder %s does not have enough space. Make 1 MB free and update again." % self.folder
        with mock.patch("shutil.disk_usage", return_value=mock.Mock(free=10)):
            self.refused(text, cu.bring, self.offer(), self.target, open_=lambda url: io.BytesIO(DATA))
        self.untouched()
        with mock.patch("os.fsync", side_effect=OSError(errno.ENOSPC, "full")):
            self.refused(text, cu.bring, self.offer(), self.target, open_=lambda url: io.BytesIO(DATA))
        self.untouched()

    @unittest.skipIf(os.name != "posix" or os.geteuid() == 0, "folder permissions are for a normal user of Linux")
    def test_a_folder_that_the_user_cannot_change(self):
        self.folder.chmod(0o555)
        self.addCleanup(self.folder.chmod, 0o755)
        self.refused(cu.NO_WRITE % self.folder, cu.bring, self.offer(), self.target, open_=self.fail)
        self.untouched()

    def test_what_a_stopped_update_left_is_replaced(self):
        (self.folder / "my cps.new").write_bytes(b"old piece")
        self.assertEqual(cu.bring(self.offer(), self.target, open_=lambda url: io.BytesIO(DATA)).read_bytes(), DATA)


PROGRAM = """#!%s
import os, sys, time
%s
note = os.environ["S6CPS_UPDATE_STARTED"]
open(note + "x", "w").write(%r)
os.replace(note + "x", note)
time.sleep(%d)
"""


@unittest.skipIf(os.name != "posix", "the made-up programs are for Linux")
class Install(Case):
    def program(self, first="", version="1.6.0", stay=0):
        return (PROGRAM % (sys.executable, first, version, stay)).encode()

    def install(self, data, seconds=20):
        cu.install(self.offer(data), self.target, open_=lambda url: io.BytesIO(data), seconds=seconds)

    def test_the_new_version_starts(self):
        data = self.program()
        self.install(data)
        self.assertEqual(self.target.read_bytes(), data)                # the name of the user stays
        self.assertEqual((self.folder / "my cps.old").read_bytes(), b"the old program")

    def test_the_new_version_does_not_start(self):
        pid = self.folder / "pid"
        stays = "open(%r, 'w').write(str(os.getpid())); time.sleep(60)" % str(pid)
        for data, seconds in ((self.program("sys.exit(1)"), 20), (b"not a program", 20), (self.program(stays), 3),
                              (self.program(version="1.5.0"), 20)):         # not the version of its signature
            self.refused("The new version did not start. You still have Sentinel6 CPS 1.5.1.", self.install, data, seconds)
            if pid.exists():
                time.sleep(0.2)
                with self.assertRaises(ProcessLookupError):             # it is ended
                    os.kill(int(pid.read_text()), 0)
                pid.unlink()
            self.untouched()

    def test_a_file_system_without_links(self):
        with mock.patch("os.link", side_effect=OSError(errno.EPERM, "no")):
            self.install(self.program())
        self.assertEqual((self.folder / "my cps.old").read_bytes(), b"the old program")

    def test_the_new_file_cannot_get_the_name(self):
        real = os.replace

        def replace(a, b):
            if str(a).endswith(".new"):
                raise OSError(errno.EACCES, "no")
            real(a, b)
        for link in (os.link, mock.Mock(side_effect=OSError(errno.EPERM, "no"))):
            with mock.patch("os.replace", replace), mock.patch("os.link", link):
                self.refused(cu.CANNOT_REPLACE % ("no", "1.5.1"), self.install, self.program())
            self.untouched()

    def test_the_environment_of_the_new_version(self):
        old = {"APPDIR": "/tmp/.mount_x", "APPIMAGE": "/x", "OWD": "/", "LD_LIBRARY_PATH": "/tmp/.mount_x/usr/lib/s6cps/_internal",
               "LD_LIBRARY_PATH_ORIG": "/mine:/tmp/.mount_x/usr/lib/s6cps/_internal", "HOME": "/home/user"}
        with mock.patch.dict(os.environ, old, clear=True):
            env = cu.environment("/n")
            self.assertEqual(env, {"LD_LIBRARY_PATH": "/mine", "HOME": "/home/user", cu.STARTED: "/n",
                                   "PYINSTALLER_RESET_ENVIRONMENT": "1"})
            os.environ["APPDIR"] = "/tmp/appimage_extracted_1"
            self.assertEqual(cu.environment("/n")["APPIMAGE_EXTRACT_AND_RUN"], "1")


class Started(Case):
    def test_the_note_and_the_old_file(self):
        note = self.folder / "s6" / "started"
        note.parent.mkdir()
        old = self.folder / "my cps.old"
        old.write_bytes(b"x")
        with mock.patch.dict(os.environ, {cu.STARTED: str(note)}), mock.patch.object(cu, "program", lambda: self.target):
            thread = cu.started()
            self.assertNotIn(cu.STARTED, os.environ)
        self.assertEqual(note.read_text(), "1.5.1")
        time.sleep(0.3)
        self.assertTrue(old.exists())                   # the old version has not seen the note yet
        shutil.rmtree(note.parent)
        thread.join(10)
        self.untouched()

    def test_a_normal_start(self):
        self.assertIsNone(cu.started())                 # from the source: nothing is looked at
        with mock.patch.object(cu, "program", lambda: self.target):
            self.assertIsNone(cu.started())
        self.untouched()

    def test_the_file_of_the_program(self):
        self.assertIsNone(cu.program())                 # from the source folder: no Update
        with mock.patch.object(sys, "frozen", True, create=True), mock.patch.object(sys, "platform", "linux"):
            with mock.patch.dict(os.environ, {"APPIMAGE": str(self.target)}):
                self.assertEqual(cu.program(), self.target.resolve())
            with mock.patch.dict(os.environ):
                os.environ.pop("APPIMAGE", None)
                self.assertIsNone(cu.program())


@unittest.skipUnless(shutil.which("openssl") and (ROOT / "packaging" / "sign-cps.py").exists(), "no signing tool here")
class Sign(Case):
    """packaging/sign-cps.py with a key that is made for this test."""

    def test_the_tool(self):
        run = lambda *args: subprocess.run(args, cwd=self.folder, capture_output=True, text=True)
        if run("openssl", "genpkey", "-algorithm", "ed25519", "-out", "key.pem").returncode:
            self.skipTest("this openssl has no Ed25519")
        public = subprocess.run(["openssl", "pkey", "-in", "key.pem", "-pubout", "-outform", "DER"], cwd=self.folder,
                                capture_output=True).stdout[-32:].hex()
        tool = lambda *args: run(sys.executable, str(ROOT / "packaging" / "sign-cps.py"), "--key", "key.pem", *args)
        name = NAME % "1.6.0"
        file, made = self.folder / name, self.folder / (name + ".sig")
        file.write_bytes(DATA)
        self.assertNotEqual(tool(name).returncode, 0)                   # not the key of the CPS
        self.assertFalse(made.exists())
        self.assertNotEqual(tool("--public-key", public, name, "my cps").returncode, 0)
        self.assertFalse(made.exists())                                 # one wrong name: nothing is signed
        done = tool("--public-key", public, name)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertNotEqual(tool("--public-key", public, name).returncode, 0)       # not replaced
        with mock.patch.object(signature, "PUBLIC_KEY", public):
            self.assertEqual(cu.from_file(file).version, "1.6.0")

    def test_the_check_of_the_release_files(self):
        spec = importlib.util.spec_from_file_location("publish", ROOT / "packaging" / "make-publish-copy.py")
        publish = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(publish)
        file = self.folder / (NAME % "1.6.0")
        file.write_bytes(DATA)
        own = self.folder / (file.name + ".sig")
        self.assertIn("is missing", publish.program_signature(file)[0])
        for data, text in ((sig(seed=bytes(32)), "not signed"), (sig(data=b"x"), "a different file"),
                           (sig("1.6.1"), "for version 1.6.1"), (sig(system="windows-x86_64"), "for windows")):
            own.write_bytes(data)
            self.assertIn(text, publish.program_signature(file)[0])
        own.write_bytes(sig())
        self.assertEqual(publish.program_signature(file), [])
        self.assertTrue(publish.RELEASE_FILE.fullmatch(own.name) and publish.RELEASE_FILE.fullmatch("Sentinel6-CPS-1.6.0.exe.sig"))
        self.assertFalse(publish.RELEASE_FILE.fullmatch("Sentinel6-UV390-1.6.0-5w.s6fw.sig"))


class WindowTest(Case):
    def setUp(self):
        super().setUp()
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui import app, cps_window, theme
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.app, self.cps_window, self.QtWidgets, self.theme = app, cps_window, QtWidgets, theme
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])

    def wait(self, dialog):
        end = time.monotonic() + 10
        while dialog.worker is not None and time.monotonic() < end:
            self.qt.processEvents()
            time.sleep(0.01)
        self.assertIsNone(dialog.worker)

    def dialog(self, check, **more):
        with mock.patch.object(actions, "cps_check", check):
            dialog = self.cps_window.CpsDialog(None, self.theme.DAY, **more)
            self.addCleanup(dialog.deleteLater)
            dialog.show()
            self.assertEqual(self.buttons(dialog), [])
            self.wait(dialog)
        return dialog

    def buttons(self, dialog):
        return [b.text() for b in dialog.findChildren(self.QtWidgets.QPushButton) if not b.isHidden()]

    def test_the_newest_version(self):
        dialog = self.dialog(lambda: None)
        self.assertIn("You have the newest version", dialog.message.text())
        self.assertEqual(self.buttons(dialog), ["Select File…", "Close"])

    def test_no_connection(self):
        dialog = self.dialog(mock.Mock(side_effect=actions.ActionError("GitHub did not answer: x")))
        self.assertEqual(dialog.message.text(), "GitHub did not answer: x")
        self.assertEqual(self.buttons(dialog), ["Select File…", "Close"])

    def update(self, install, **more):
        dialog = self.dialog(self.offer, **more)
        self.assertEqual(self.buttons(dialog), ["Select File…", "Close", "Update"])
        with mock.patch.object(actions, "cps_install", install):
            dialog.go_button.click()
            self.seen = self.buttons(dialog)
            if self.seen == ["Cancel"]:
                dialog.reject()                                         # Esc and the X do nothing
                self.assertTrue(dialog.isVisible())
                dialog.cancel_button.click()
            self.wait(dialog)
        return dialog

    def test_update(self):
        dialog = self.update(lambda offer, stage, progress, stop: stage("start"))
        self.assertTrue(dialog.updated)
        self.assertFalse(dialog.isVisible())

    def test_cancel(self):
        def install(offer, stage, progress, stop):
            while not stop():
                time.sleep(0.01)
            raise cu.Canceled
        dialog = self.update(install)
        self.assertEqual((dialog.message.text(), dialog.updated), ("The update was canceled. Sentinel6 CPS was not changed.", False))
        self.assertEqual(self.buttons(dialog), ["Select File…", "Close", "Update"])

    def test_it_did_not_start(self):
        dialog = self.update(mock.Mock(side_effect=actions.ActionError("The new version did not start.")))
        self.assertEqual((dialog.message.text(), dialog.updated), ("The new version did not start.", False))

    def test_the_user_wants_to_save_first(self):
        install = mock.Mock()
        dialog = self.update(install, may_go=lambda: False)
        install.assert_not_called()
        self.assertEqual(self.buttons(dialog), ["Select File…", "Close", "Update"])

    def main_window(self):
        with mock.patch.object(self.app.Watcher, "run", lambda self: None), \
                mock.patch.dict(os.environ, S6CPS_HOME=str(self.folder / "home")):
            window = self.app.Window()
        self.addCleanup(window.deleteLater)
        return window

    def menu(self, window):
        return [a.text() for a in window.menuBar().actions()[-1].menu().actions()]

    def test_the_menu(self):
        self.assertNotIn("Update Sentinel6 CPS", self.menu(self.main_window()))     # started from the source folder
        with mock.patch.object(actions, "cps_program", lambda: self.target):
            window = self.main_window()
        self.assertIn("Update Sentinel6 CPS", self.menu(window))
        command = window.commands["cps_update"]
        self.assertTrue(command.isEnabled())
        window.worker = object()                                                    # a Read, Write or update runs
        window.update_commands()
        self.assertFalse(command.isEnabled())
        with mock.patch.object(self.app, "CpsDialog", self.fail):
            window.update_cps()
        window.worker = None

    def test_changes_that_are_not_saved(self):
        window = self.main_window()
        with mock.patch.object(window, "confirm", return_value=False) as confirm:
            with mock.patch.object(window, "lost_changes", lambda: "The codeplug has changes."):
                self.assertFalse(window.may_update_cps())
                self.assertEqual(confirm.call_args.args, ("Update Sentinel6 CPS?", "The codeplug has changes.", "Update"))
            confirm.reset_mock()
            self.assertTrue(window.may_update_cps())                                # no changes: no question
            confirm.assert_not_called()

    def test_after_the_update_the_window_closes_without_a_question(self):
        window = self.main_window()
        window.show()
        with mock.patch.object(self.app, "CpsDialog", lambda *a: mock.Mock(updated=True)), \
                mock.patch.object(window, "lost_changes", self.fail), \
                mock.patch.object(self.QtWidgets.QApplication, "quit"):
            window.update_cps()
        self.assertFalse(window.isVisible())


if __name__ == "__main__":
    unittest.main()
