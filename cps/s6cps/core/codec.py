# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The voice codec file. The Sentinel6 firmware has no voice codec of its own:
an update package (core/package.py, format 2) leaves that area empty and names
the file of the radio manufacturer that the codec comes from, by its SHA-256.
This software holds no part of that file. It finds the file in this order:

    1. the copy that it kept before      <data folder>/codec/<sha256>.bin
    2. the Internet: the operator's own sources in <data folder>/sources.txt, then
       the sources in data/codec_sources.json, in order
    3. a file that the operator selects  (the file itself, or a zip with it)

A file is used only if its SHA-256 is the one that the update package names;
a name is never enough. The Internet is used only when the operator asks.
"""

import hashlib
import io
import json
import time
import urllib.error
import urllib.request
import zipfile
import zlib
from pathlib import Path

from . import paths

SOURCES = Path(__file__).resolve().parent.parent / "data" / "codec_sources.json"
FILE_MAX = 16 * 1024 * 1024         # one file from the Internet, or one member of a zip
KINDS = ("zip", "file")
BUSY_PAUSE = 5                      # seconds before the one more try when a site is busy or does not answer
BUSY_CODES = (429, 502, 503, 504)   # too many requests, and the answers of a busy or overloaded server
# A source that goes down or moves must not need a new version of the program. The operator's own list
# is a plain text file in the data folder; the CPS makes it once, with notes only, and never writes
# over it.
USER_NOTES = (
    "# Sentinel6 CPS: where files are got from the Internet. Your sources are tried first, then the built-in ones.\n"
    "# One source on each line: codec <SHA-256 of the file> <https address> "
    "[member=<file in the zip>] [referer=<page address>]\n"
    "# A file is used only if its SHA-256 is correct, so a wrong address cannot put a wrong file on a radio.\n"
    # The World Magnetic Model's lines (core/wmm.py).
    "# For the World Magnetic Model: wmm <https address of a web page, a zip or a .COF file>\n")


def user_file():
    """The operator's own list of sources: <data folder>/sources.txt."""
    return paths.home() / "sources.txt"


def user_sources(donor, file=None):
    """The operator's own sources of this codec file, from their text file, in order. A line
    that is not a source is passed over. The file is made, with notes only, if it is not there."""
    path = Path(file) if file is not None else user_file()
    try:
        if not path.exists():
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(USER_NOTES, encoding="utf-8")
        lines = path.read_text(encoding="utf-8").splitlines()
    except OSError:
        return []
    out = []
    for line in lines:
        words = line.split()
        if len(words) < 3 or words[0] != "codec" or words[1].lower() != donor or not words[2].startswith("https://"):
            continue
        more = dict(w.split("=", 1) for w in words[3:] if "=" in w)
        entry = {"donor": donor, "site": words[2][8:].split("/")[0], "url": words[2],
                 "kind": "zip" if more.get("member") else "file"}
        entry.update({k: more[k] for k in ("member", "referer") if more.get(k)})
        entry["name"] = entry.get("member") or words[2].rstrip("/").rsplit("/", 1)[-1]
        if "referer" in entry and not entry["referer"].startswith("https://"):
            continue
        out.append(entry)
    return out


class CodecError(Exception):
    pass


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def folder():
    return paths.home() / "codec"


def sources(donor, file=SOURCES, user=None):
    """The sources that give this codec file, in the order to try them: the operator's own
    (sources.txt; `user` False: none), then those that come with the software."""
    try:
        entries = json.loads(Path(file).read_text(encoding="utf-8"))["sources"]
    except (OSError, ValueError, KeyError, TypeError):
        entries = []
    built_in = [e for e in entries if isinstance(e, dict) and e.get("donor") == donor
                and e.get("kind") in KINDS and str(e.get("url") or "").startswith("https://")]
    own = [] if user is False else user_sources(donor, user)
    return own + [e for e in built_in if e["url"] not in {o["url"] for o in own}]


def kept(donor, where=None):
    """The copy that was kept before, or None. A copy that changed is not used."""
    path = Path(where or folder()) / (donor + ".bin")
    try:
        data = path.read_bytes()
    except OSError:
        return None
    return data if sha256(data) == donor else None


def keep(data, donor, where=None):
    """Keep a copy in the data folder. The message gives no folder and no system
    text: a folder name holds the name of the user account."""
    try:
        where = paths.make_private_dir(where or folder())
        path = Path(where) / (donor + ".bin")
        if kept(donor, where) is None:
            path.unlink(missing_ok=True)
            paths.write_private(path, data)
    except OSError:
        raise CodecError("Unable to keep a copy of the voice codec file in the data folder. "
                         "Make sure that the data folder is not full and that you can write to it.")
    return data


def _members(data):
    """The files in a zip that are small enough to be a codec file."""
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            for info in z.infolist():
                if not info.is_dir() and 0 < info.file_size <= FILE_MAX:
                    with z.open(info) as f:
                        got = f.read(FILE_MAX + 1)
                    if len(got) <= FILE_MAX:
                        yield info.filename, got
    except (zipfile.BadZipFile, zlib.error, OSError, ValueError, RuntimeError, NotImplementedError):
        return


def accept(data, donor, member=None):
    """The codec file in these bytes, or None: the bytes themselves, or one
    file in a zip. `member` names the file in the zip to look at first."""
    if sha256(data) == donor:
        return data
    found = list(_members(data)) if data[:2] == b"PK" else []
    for name, got in sorted(found, key=lambda m: m[0] != member):
        if sha256(got) == donor:
            return got
    return None


def fetch(url, most, opener=urllib.request.urlopen, sleep=time.sleep, referer=None):
    """The bytes at this address (https only). A site that is busy (HTTP 429, 502,
    503, 504), does not answer in time or drops the connection is asked one more
    time after a pause. `referer`: the page that the site wants the download to
    come from (a site that refuses a download from anywhere else)."""
    if not url.startswith("https://"):
        raise CodecError("The address %s is not an https address." % url)
    headers = {"User-Agent": "Sentinel6-CPS"}
    if referer:
        headers["Referer"] = referer
    request = urllib.request.Request(url, headers=headers)
    for attempt in (1, 2):
        try:
            with opener(request, timeout=30) as reply:
                data = reply.read(most + 1)
            break
        except urllib.error.HTTPError as e:
            if e.code in BUSY_CODES and attempt == 1:
                sleep(BUSY_PAUSE)
                continue
            raise CodecError("No answer: HTTP %s %s" % (e.code, e.reason))
        except (urllib.error.URLError, OSError) as e:
            if attempt == 1:                # no answer in time, or the connection was dropped
                sleep(BUSY_PAUSE)
                continue
            raise CodecError("No answer: %s" % getattr(e, "reason", e))
        except ValueError as e:
            raise CodecError("No answer: %s" % e)
    if len(data) > most:
        raise CodecError("The file is too large.")
    return data


def from_internet(donor, get=fetch, where=None, file=SOURCES, report=None, user=None):
    """Try each source in order and keep the first file that is correct.
    `report(site, reason)` is called for each source that did not give it."""
    tried = []
    for entry in sources(donor, file, user):
        site = entry.get("site") or entry["url"]
        try:
            more = {"referer": entry["referer"]} if entry.get("referer") else {}
            data = get(entry["url"], min(FILE_MAX, int(entry.get("bytes") or FILE_MAX)), **more)
            if entry.get("sha256") and sha256(data) != entry["sha256"]:
                raise CodecError("The file is not the file that is expected: the SHA-256 is different.")
            found = accept(data, donor, entry.get("member"))
            if found is None:
                raise CodecError("The file does not hold the voice codec file.")
            return keep(found, donor, where)
        except (CodecError, ValueError, TypeError) as e:
            tried.append("%s: %s" % (site, e))
            if report:
                report(site, str(e))
    # The same form for the World Magnetic Model.
    where_list = user if user else user_file()
    raise CodecError("Unable to get the voice codec file from the Internet. %sSelect the file on this "
                     "computer, or add a source in %s." % ("".join(t + " " for t in tried), where_list))


def from_file(path, donor, where=None):
    """A file that the operator selected: the codec file, or a zip that holds it."""
    path = Path(path)
    try:
        if path.stat().st_size > FILE_MAX:
            raise CodecError("%s is not the correct voice codec file: it is too large." % path.name)
        data = path.read_bytes()
    except OSError as e:
        raise CodecError("%s cannot be opened: %s" % (path.name, e))
    found = accept(data, donor)
    if found is None:
        raise CodecError("%s is not the correct voice codec file: the SHA-256 is different. The file is not used."
                         % path.name)
    return keep(found, donor, where)
