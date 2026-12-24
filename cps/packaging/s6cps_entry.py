# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The start file of the packaged program (PyInstaller). The same as `python3 -m s6cps`."""
import sys

from s6cps.__main__ import main

if __name__ == "__main__":
    sys.exit(main())
