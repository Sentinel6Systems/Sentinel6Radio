# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""How long each step with a radio on a cable takes: the file logs/step-times.log in the data folder.
It holds names of steps and seconds, no data of the radio."""

import time

from . import paths

MOST = 256 * 1024                   # bytes: the file starts again when it is larger


def note(what, seconds):
    try:
        path = paths.make_private_dir(paths.home() / "logs") / "step-times.log"
        again = path.exists() and path.stat().st_size > MOST
        with open(path, "w" if again else "a", encoding="utf-8") as f:
            f.write("%s  %7.1f s  %s\n" % (time.strftime("%Y-%m-%d %H:%M:%S"), seconds, what))
    except OSError:
        pass                        # the log is a help: the command does not depend on it
