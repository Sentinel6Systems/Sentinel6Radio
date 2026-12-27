# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Where the files of a release are got from the Internet: the update packages of the firmware
(core/firmware.py) and Sentinel6 CPS itself (core/cps_update.py).

The list is a text file in the data folder, firmware-sources.txt, with one web address on each line. The
user can change it. The program makes it once, as a copy of data/firmware-sources.txt (the standard list:
GitHub only), and does not write over it. The sources are tried in order.

An address can be:
    https://github.com/<owner>/<repository>      its releases
    any other https address                      a folder with the files and their SHA256SUMS file

A source does not have to be trusted: each file is used only if Sentinel6 Systems signed it. So a source that
does not answer, has no files or gives a bad copy is passed over, and the next one is tried.
"""

import json
import re
import urllib.error
import urllib.request
from pathlib import Path
from urllib.parse import quote

from . import paths

STANDARD = Path(__file__).resolve().parent.parent / "data" / "firmware-sources.txt"
NAMES = {"github.com": "GitHub"}
SUMS = "SHA256SUMS"
LIST_MAX = 2 * 1024 * 1024
MOST = 10                           # sources that are used; more lines are passed over
SECONDS = 20

NO_ANSWER = "%s did not answer: %s"
NOT_A_LIST = "The answer from %s is not a list of releases."
TOO_LARGE = "The answer from %s is too large."
NOT_HTTPS = "The address %s is not an https address."
NO_FILES = "%s has no files."


class SourceError(Exception):
    pass


class NoFiles(SourceError):
    """This source answers, but it has no files."""


def user_file():
    return paths.home() / "firmware-sources.txt"


def sources(file=None):
    """The addresses in the list of the user, in order. The file is made if it is not there. A list with no
    address, or one that cannot be read, gives the standard list."""
    path = Path(file) if file is not None else user_file()
    try:
        if not path.exists():
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(STANDARD.read_text(encoding="utf-8"), encoding="utf-8")
        found = _addresses(path)
    except OSError:
        found = []
    return found or _addresses(STANDARD)


def _addresses(path):
    found = [line.strip().rstrip("/") for line in path.read_text(encoding="utf-8-sig", errors="replace").splitlines()]
    found = [a for a in found if re.fullmatch(r"https://[^\s/]+(/\S*)?", a)]
    return list(dict.fromkeys(found))[:MOST]


def host(url):
    """The name of a site for the user: "GitHub", or the first part of the address."""
    name = url.split("://", 1)[-1].split("/")[0].lower()
    name = {"api.github.com": "github.com"}.get(name, name)
    return NAMES.get(name, name)


def open_address(url):
    """The open answer of this address."""
    if not url.startswith("https://"):
        raise SourceError(NOT_HTTPS % url)
    request = urllib.request.Request(url, headers={
        "User-Agent": "Sentinel6-CPS",
        "Accept": "application/vnd.github+json, application/json, application/octet-stream, */*"})
    return urllib.request.urlopen(request, timeout=SECONDS)


def fetch(url, most):
    """The bytes at this address."""
    try:
        with open_address(url) as reply:
            data = reply.read(most + 1)
    except urllib.error.HTTPError as e:
        if e.code in (404, 410):
            raise NoFiles(NO_FILES % host(url))
        raise SourceError(NO_ANSWER % (host(url), "HTTP %s" % e.code))
    except Exception as e:                      # also the kinds of http.client and ssl
        if isinstance(e, SourceError):
            raise
        raise SourceError(NO_ANSWER % (host(url), getattr(e, "reason", None) or e))
    if len(data) > most:
        raise SourceError(TOO_LARGE % host(url))
    return data


def sums(text):
    """{file name: sha256} from the text of a SHA256SUMS file."""
    found = {}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 2 and re.fullmatch(r"[0-9a-fA-F]{64}", parts[0]):
            found[parts[1].lstrip("*")] = parts[0].lower()
    return found


def releases(source, get=fetch):
    """The releases of one source, as [[{"name", "url", "digest" (SHA-256 or None), "size" (or None)}]].
    Drafts are left out; "prerelease" is a mark of each file. Raises SourceError. NoFiles: no such page, or an empty folder."""
    repository = re.fullmatch(r"https://(?:www\.)?github\.com/([\w.-]+)/([\w.-]+?)(?:\.git)?(?:/releases)?",
                              source, re.I)
    if repository:
        return _repository("https://api.github.com/repos/%s/%s/releases?per_page=30" % repository.groups(), get)
    else:
        found = _folder(source, get)
    if not any(found):
        raise NoFiles(NO_FILES % host(source))
    return found                            # a repository with no releases is an answer: []


def _repository(address, get):
    try:
        entries = json.loads(get(address, LIST_MAX).decode("utf-8"))
        if not isinstance(entries, list):
            raise ValueError
    except ValueError:                          # a text that is not UTF-8 too
        raise SourceError(NOT_A_LIST % host(address))
    out = []
    for release in entries:
        if not isinstance(release, dict) or release.get("draft"):
            continue
        files = []
        for asset in release.get("assets") or []:
            if not isinstance(asset, dict) or not asset.get("name") or not asset.get("browser_download_url"):
                continue
            digest = str(asset.get("digest") or "")
            files.append({"name": str(asset["name"]), "url": str(asset["browser_download_url"]),
                          "digest": digest[7:].lower() if digest.startswith("sha256:") else None,
                          "size": asset.get("size") if type(asset.get("size")) is int else None,
                          "prerelease": bool(release.get("prerelease"))})
        out.append(files)
    return out


def _folder(address, get):
    text = get("%s/%s" % (address, SUMS), LIST_MAX).decode("utf-8", "replace")
    return [[{"name": name, "url": "%s/%s" % (address, quote(name)), "digest": sha, "size": None, "prerelease": False}
             for name, sha in sums(text).items() if "/" not in name and "\\" not in name]]


def problem(errors):
    """One text for all sources that gave nothing. The same reason is said one time."""
    texts = [str(e) for e in errors]
    reasons = {t.split(": ", 1)[1] for t in texts if " did not answer: " in t}
    if len(texts) > 1 and len(reasons) == 1 and all(" did not answer: " in t for t in texts):
        return "%s did not answer: %s" % (", ".join(t.split(" did not answer: ")[0] for t in texts), reasons.pop())
    return " ".join(t if t.endswith((".", "!", "?")) else t + "." for t in dict.fromkeys(texts)) if len(texts) > 1 \
        else "".join(texts)
