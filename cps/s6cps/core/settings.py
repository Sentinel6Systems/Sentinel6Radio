# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The settings of this program that stay between two runs. One small file
in the folder of the program's data. A missing or damaged file gives the
defaults; a value of the wrong kind gives its default."""

import json

from . import paths

SET_CLOCK = "set_clock_at_write"
DEFAULTS = {SET_CLOCK: True}


def load(path=None):
    """All settings, each with its default if the file does not have it."""
    values = dict(DEFAULTS)
    try:
        saved = json.loads((path or paths.settings_file()).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return values
    if isinstance(saved, dict):
        for name, default in DEFAULTS.items():
            if type(saved.get(name)) is type(default):
                values[name] = saved[name]
    return values


def get(name, path=None):
    return load(path)[name]


def put(name, value, path=None):
    """Save one setting. Returns False if the file cannot be written; the
    setting then lasts until the program closes."""
    if name not in DEFAULTS or type(value) is not type(DEFAULTS[name]):
        raise ValueError("not a known setting: %r" % name)
    path = path or paths.settings_file()
    values = load(path)
    values[name] = value
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(values, indent=1) + "\n", encoding="utf-8")
    except OSError:
        return False
    return True
