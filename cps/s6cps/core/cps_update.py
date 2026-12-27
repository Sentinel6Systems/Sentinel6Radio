# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Help > Update Sentinel6 CPS: the packaged program (the AppImage or the .exe) gives its place to a newer one.

Each program file of a release has a signature file beside it, "<name of the program>.sig". It is a text of
two lines: a statement in JSON (the program, version, system, size and SHA-256) and the Ed25519 signature
of that line in hexadecimal. Sentinel6 Systems signs it (packaging/sign-cps.py). So nobody can give an old
version a new number, or the file for one system to a different system.

    check()        asks the sources (core/release_sources.py) for the newest version. Only the signature file is
                   read here
    from_file()    the same for a file on this computer
    install()      puts the file beside the program, examines all of it, gives it the place and the name of the
                   program, starts it and waits until its window is open. If it does not start, the old file is
                   put back. Before the file is examined completely, nothing is changed
    started()      the new version calls this when its window is open

The program keeps its name, so the shortcuts of the user stay correct. Nothing here opens the folder of the
codeplugs, backups and settings. The Internet is used only when the user selects the command.
"""

import errno
import hashlib
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from dataclasses import dataclass
from pathlib import Path

from .. import APP_NAME, __version__
from . import firmware, signature
from . import release_sources as rs

SYSTEMS = {"linux-x86_64": ("Linux", "Sentinel6-CPS-%s-x86_64.AppImage"),
           "windows-x86_64": ("Windows", "Sentinel6-CPS-%s.exe")}
VERSION = r"\d{1,4}\.\d{1,4}\.\d{1,4}"
SIG = ".sig"
SIG_MAX = 4096
FILE_MAX = 400 * 1024 * 1024
PIECE = 256 * 1024
NEW, OLD = ".new", ".old"           # the names beside the program while an update runs
STARTED = "S6CPS_UPDATE_STARTED"    # the file that a new version writes when its window is open
START_SECONDS = 120                 # the first start on Windows is slow: the system examines a new file

# The texts that the user sees.
NOT_SIGNED = "%s is not signed by Sentinel6 Systems. The file is not used."
NO_SIG = "The signature file of %s was not found. Put the file that ends in .sig in the same folder."
DAMAGED = "The file is damaged or not complete. The file is not used."
OTHER_SYSTEM = "%s is for %s. The file is not used."
NOT_NEWER = "%s holds Sentinel6 CPS %s. You have %s. Only a newer version can be used."
NO_WRITE = ("Sentinel6 CPS cannot write in the folder %s. Move the Sentinel6 CPS file to a different folder, "
            "for example your home folder. Start it from there and update again.")
NO_SPACE = "The folder %s does not have enough space. Make %d MB free and update again."
STOPPED = "The connection stopped. Sentinel6 CPS was not changed. Click Update to try again."
CANNOT_READ = "%s cannot be opened: %s"
CANNOT_REPLACE = "The new version was not installed: %s. You still have Sentinel6 CPS %s."
NOT_STARTED = "The new version did not start. You still have Sentinel6 CPS %s."
OLD_LEFT = "The new version did not start. Sentinel6 CPS %s is in the file %s."


class UpdateError(Exception):
    pass


class Canceled(Exception):
    pass


@dataclass
class Offer:
    version: str
    size: int
    sha256: str
    url: str = None                 # on the Internet
    path: Path = None               # or on this computer
    source: str = None              # the source of the url


def system():
    return "windows-x86_64" if sys.platform == "win32" else "linux-x86_64"


def program():
    """The file of this program, or None: it was not started from an AppImage or an .exe."""
    if not getattr(sys, "frozen", False):
        return None
    name = sys.executable if sys.platform == "win32" else os.environ.get("APPIMAGE")
    path = Path(name).resolve() if name else None
    return path if path is not None and path.is_file() else None


# -- the signature file ----------------------------------------------------------------

def statement(version, system_, size, sha256):
    """The line that is signed (bytes)."""
    return json.dumps({"program": APP_NAME, "version": version, "system": system_, "size": size,
                       "sha256": sha256}, sort_keys=True).encode()


def signed(data):
    """The statement in the bytes of a signature file, or None: not signed by Sentinel6 Systems."""
    lines = data.split(b"\n")
    if len(data) > SIG_MAX or len(lines) < 2 or lines[2:] not in ([], [b""]):
        return None
    try:
        if not signature.program_ok(lines[0], bytes.fromhex(lines[1].decode("ascii"))):
            return None
        said = json.loads(lines[0])
        ok = (said["program"] == APP_NAME and re.fullmatch(VERSION, said["version"]) and said["system"] in SYSTEMS
              and type(said["size"]) is int and 0 < said["size"] <= FILE_MAX
              and re.fullmatch(r"[0-9a-f]{64}", said["sha256"]))
    except (ValueError, KeyError, TypeError):
        return None
    return said if ok else None


def _newer(version):
    """This release is newer than this program. A test version ("1.5.1-TEST1") is before its release."""
    return (firmware.number(version), True) > (firmware.number(__version__), firmware.plain(__version__))


def _offer(said, name, **where):
    """The Offer of a signed statement. An older version, this version and a different system are refused."""
    if said["system"] != system():
        raise UpdateError(OTHER_SYSTEM % (name, SYSTEMS[said["system"]][0]))
    if not _newer(said["version"]):
        raise UpdateError(NOT_NEWER % (name, said["version"], __version__))
    return Offer(said["version"], said["size"], said["sha256"], **where)


# -- where a newer version can be ------------------------------------------------------

def _programs(source, get):
    """The program files for this system at one source: [(version, name, url, url of the signature file)]."""
    form = re.compile(re.escape(SYSTEMS[system()][1]).replace("%s", "(%s)" % VERSION))
    out = []
    for files in rs.releases(source, get):
        urls = {f["name"]: f["url"] for f in files if not f["prerelease"]}
        out += [(form.fullmatch(name).group(1), name, url, urls.get(name + SIG)) for name, url in urls.items()
                if form.fullmatch(name)]
    return out


def _signed_by(sig, version, name, get):
    said = signed(get(sig, SIG_MAX)) if sig else None
    if said is None or said["version"] != version or said["system"] != system():
        raise UpdateError(NOT_SIGNED % name)
    return said


def check(get=rs.fetch, sources=None):
    """The Offer of the newest version, or None: this is the newest version. The first source that has a
    program for this system, with a correct signature, gives the answer."""
    errors, empty = [], False
    for source in rs.sources() if sources is None else sources:
        try:
            found = _programs(source, get)
            if not found:
                empty = True
                continue
            version, name, url, sig = max(found, key=lambda f: firmware.number(f[0]))
            if not _newer(version):
                return None
            return _offer(_signed_by(sig, version, name, get), name, url=url, source=source)
        except (rs.SourceError, UpdateError) as e:
            errors.append(e)
    if empty and all(isinstance(e, rs.NoFiles) for e in errors):
        return None
    raise UpdateError(rs.problem(errors))


def _copies(offer, get, sources):
    """The offer, then the same file (the same SHA-256) at the other sources. They are asked only when needed."""
    yield offer
    if offer.path:
        return
    for source in rs.sources() if sources is None else sources:
        if source == offer.source:
            continue
        try:
            for version, name, url, sig in _programs(source, get):
                if version == offer.version and _signed_by(sig, version, name, get)["sha256"] == offer.sha256:
                    yield Offer(offer.version, offer.size, offer.sha256, url=url, source=source)
        except (rs.SourceError, UpdateError):
            continue


def from_file(path, stop=lambda: False):
    """The Offer of a program file on this computer. Its signature file is in the same folder. Both can have a
    new name: the SHA-256 finds the signature file."""
    path = Path(path)
    try:
        if path.stat().st_size > FILE_MAX:
            raise UpdateError(NOT_SIGNED % path.name)
        sha = _sha256(path, stop)
        found = [p for p in sorted(path.parent.iterdir()) if p.suffix == SIG and p.is_file()
                 and p.stat().st_size <= SIG_MAX]
        texts = {p.name: p.read_bytes() for p in found}
    except OSError as e:
        raise UpdateError(CANNOT_READ % (path.name, e.strerror or e))
    for text in texts.values():
        said = signed(text)
        if said and said["sha256"] == sha:
            return _offer(said, path.name, path=path)
    own = texts.get(path.name + SIG)
    if own is None:
        raise UpdateError(NO_SIG % path.name)
    raise UpdateError(DAMAGED if signed(own) else NOT_SIGNED % path.name)


def _sha256(path, stop=lambda: False):
    total = hashlib.sha256()
    with open(path, "rb") as f:
        while piece := f.read(PIECE):
            if stop():
                raise Canceled
            total.update(piece)
    return total.hexdigest()


# -- the update itself -----------------------------------------------------------------

def _beside(target, end):
    return target.with_name(target.name + end)


def _remove(path):
    try:
        path.unlink()
    except OSError:
        pass


class _BadSource(UpdateError):
    """The source did not give the file: a different source can."""


def bring(offer, target, progress=lambda done, total: None, stop=lambda: False, open_=rs.open_address,
          get=rs.fetch, sources=None):
    """Put the file of the offer beside the program and examine all of it. Returns its path. If a source stops
    or gives a bad copy, the next one is tried. After an error, the reason of the first source is given."""
    first = None
    for one in _copies(offer, get, sources):
        try:
            return _bring(one, target, progress, stop, open_)
        except _BadSource as e:
            first = first or e
    raise UpdateError(str(first))


def _bring(offer, target, progress, stop, open_):
    """Put the file of the offer beside the program and examine all of it. Returns its path. The program is not
    changed, and after an error or a Cancel the new file is not there."""
    new = _beside(target, NEW)
    try:
        _remove(new)
        out = open(new, "xb")
    except OSError as e:
        raise UpdateError(_space(target, offer) if e.errno == errno.ENOSPC else NO_WRITE % target.parent)
    try:
        with out:
            if shutil.disk_usage(target.parent).free < offer.size:
                raise UpdateError(_space(target, offer))
            done = 0
            with (open(offer.path, "rb") if offer.path else _open(offer.url, open_)) as source:
                while piece := _piece(source, offer):
                    if stop():
                        raise Canceled
                    done += len(piece)
                    if done > offer.size:
                        raise _BadSource(DAMAGED)
                    out.write(piece)
                    progress(done, offer.size)
            if done < offer.size:
                raise _BadSource(DAMAGED if offer.path else STOPPED)
            out.flush()
            os.fsync(out.fileno())
        if new.stat().st_size != offer.size or _sha256(new, stop) != offer.sha256:    # what is on the disk now
            raise _BadSource(DAMAGED)
        os.chmod(new, target.stat().st_mode & 0o777 | 0o500)
        return new
    except rs.SourceError as e:
        _remove(new)
        raise _BadSource(str(e))
    except OSError as e:
        _remove(new)
        if e.errno in (errno.ENOSPC, errno.EDQUOT):
            raise UpdateError(_space(target, offer))
        raise UpdateError(CANNOT_REPLACE % (e.strerror or e, __version__))
    except BaseException:
        _remove(new)
        raise


def _open(url, open_):
    try:
        return open_(url)
    except rs.SourceError:
        raise
    except Exception as e:                      # no answer, an error of the site, a broken connection
        raise rs.SourceError(rs.NO_ANSWER % (rs.host(url), getattr(e, "reason", None) or e))


def _piece(source, offer):
    try:
        return source.read(PIECE)
    except Exception as e:                      # the kinds of http.client and ssl too
        raise _BadSource(CANNOT_READ % (offer.path.name, e) if offer.path else STOPPED)


def _space(target, offer):
    return NO_SPACE % (target.parent, offer.size // 1000000 + 1)


def replace(new, target):
    """The new file gets the name of the program; the old one stays as "<name>.old". After an error the
    program is as it was."""
    old = _beside(target, OLD)
    try:
        _remove(old)
        try:                                    # Linux: there is a program with this name at each moment
            if sys.platform == "win32":
                raise OSError                   # a program that runs can get a new name, but not be replaced
            os.link(target, old)
        except OSError:
            os.rename(target, old)
        try:
            os.replace(new, target)
        except OSError:
            os.replace(old, target)
            _remove(old)                        # Linux: two names of one file both stay after a replace
            raise
    except OSError as e:
        _remove(new)
        raise UpdateError(CANNOT_REPLACE % (e.strerror or e, __version__))


def put_back(target):
    """The old file gets its name again."""
    old = _beside(target, OLD)
    for wait in (0, 1, 2, 4):                   # Windows holds the file of a program for a moment after its end
        time.sleep(wait)
        try:
            os.replace(old, target)
            return
        except OSError:
            continue
    raise UpdateError(OLD_LEFT % (__version__, old))


def environment(note):
    """The environment for the new version: without the library paths and marks of this packaged program."""
    from .linux_setup import _plain_environment
    env = _plain_environment()
    env[STARTED] = str(note)
    env["PYINSTALLER_RESET_ENVIRONMENT"] = "1"
    if "appimage_extracted" in os.environ.get("APPDIR", ""):    # this computer starts an AppImage with no FUSE
        env["APPIMAGE_EXTRACT_AND_RUN"] = "1"
    paths_ = [p for p in env.pop("LD_LIBRARY_PATH", "").split(":") if p and not p.endswith("/usr/lib/s6cps/_internal")]
    if paths_:                                  # the AppImage of this version put its own folder here
        env["LD_LIBRARY_PATH"] = ":".join(paths_)
    for name in ("APPDIR", "APPIMAGE", "ARGV0", "OWD"):
        env.pop(name, None)
    return env


def _start(target, note):
    more = {"start_new_session": True}
    if sys.platform == "win32":
        import ctypes
        ctypes.windll.kernel32.SetDllDirectoryW(None)       # else the new program looks in the folder of this one
        more = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP}
    return subprocess.Popen([str(target)], env=environment(note), cwd=str(Path.home()), stdin=subprocess.DEVNULL,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **more)


def _end(process):
    """End the new version and all that it started."""
    try:
        if sys.platform == "win32":
            subprocess.run(["taskkill", "/T", "/F", "/PID", str(process.pid)], capture_output=True, timeout=30,
                           creationflags=subprocess.CREATE_NO_WINDOW)
        else:
            os.killpg(process.pid, signal.SIGKILL)
        process.wait(10)
    except (OSError, subprocess.SubprocessError):
        pass


def start(version, target, seconds=START_SECONDS, launch=_start):
    """Start the new version and wait until its window is open. False: it did not start, and it is ended."""
    folder = Path(tempfile.mkdtemp(prefix="s6cps-"))
    note = folder / "started"
    try:
        try:
            process = launch(target, note)
        except OSError:
            return False
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            ended = process.poll() is not None
            if note.exists():
                if note.read_text(encoding="utf-8", errors="replace") == version:
                    return True
                break                           # a program with a different version than its signature says
            if ended:
                break
            time.sleep(0.2)
        _end(process)
        return False
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def install(offer, target, stage=lambda name: None, progress=lambda done, total: None, stop=lambda: False,
            open_=rs.open_address, launch=_start, seconds=START_SECONDS, get=rs.fetch, sources=None):
    """All of the update. When this returns, the new version runs and this program must end. Raises UpdateError
    or Canceled: then this program is in its place, as before."""
    stage("get")
    new = bring(offer, target, progress, stop, open_, get, sources)
    stage("start")                              # from here there is no Cancel
    replace(new, target)
    if not start(offer.version, target, seconds, launch):
        put_back(target)
        raise UpdateError(NOT_STARTED % __version__)


# -- in the new version ----------------------------------------------------------------

def started():
    """The window is open: tell the version that started this one, and remove its file. On Windows that file
    can go only when the old program has ended."""
    note = os.environ.pop(STARTED, None)
    if note:
        try:
            note = Path(note)
            new = note.with_name("writing")
            new.write_text(__version__, encoding="utf-8")
            os.replace(new, note)
        except OSError:
            pass
    target = program()
    if target is None or not _beside(target, OLD).exists():
        return None

    def clean():
        end = time.monotonic() + 60
        while note and note.parent.exists() and time.monotonic() < end:     # the old version has not seen it yet
            time.sleep(0.2)
        while _beside(target, OLD).exists() and time.monotonic() < end:
            _remove(_beside(target, OLD))
            time.sleep(0.5)
    thread = threading.Thread(target=clean, daemon=True)
    thread.start()
    return thread
