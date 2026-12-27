# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Where this program keeps its own files: backups and the roster.

One folder, `Sentinel6CPS` in the user's home folder, unless the environment
variable S6CPS_HOME names another. The same rule on Linux and Windows.
"""

import json
import os
from pathlib import Path


def home():
    named = os.environ.get("S6CPS_HOME")
    return Path(named).expanduser() if named else Path.home() / "Sentinel6CPS"


def backups():
    return home() / "backups"


def roster_file():
    return home() / "roster.json"


def settings_file():
    """The settings of this program (see core.settings)."""
    return home() / "settings.json"


def make_private_dir(path):
    """Create a folder only its owner can open (no effect on Windows)."""
    path = Path(path)
    path.mkdir(parents=True, exist_ok=True)
    try:
        os.chmod(path, 0o700)
    except OSError:
        pass
    return path


DAMAGED = "The file is empty or damaged."


def read_json(path):
    """The record in a JSON file. ValueError(DAMAGED) if the file is empty or damaged: that text can be shown."""
    try:
        found = json.loads(Path(path).read_text(encoding="utf-8"))
    except (ValueError, RecursionError):
        found = None
    if not isinstance(found, dict):
        raise ValueError(DAMAGED)
    return found


def write_private(path, data):
    """Write a new file only its owner can read. Fails if the file exists."""
    flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, "O_BINARY", 0)
    fd = os.open(str(path), flags, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(data)
