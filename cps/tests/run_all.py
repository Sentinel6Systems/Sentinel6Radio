#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Runs all tests, some files at the same time. Run it in the folder of the CPS:

    python3 tests/run_all.py [-j N] [--lines FILE]

-j N          this many files at the same time (6 if it is not given, at most the number of processors)
--lines FILE  also writes each line of the program that ran, as "file:line". Compare two of these files before you
              remove a test: each line that a test ran before must still be in the file after it."""

import argparse
import os
import subprocess
import sys
import tempfile
import time
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROGRAM = str(HERE.parent / "s6cps") + os.sep
PARTS = {"test_cable_commands": 4, "test_dm32_restore": 3, "test_any_firmware": 2}      # the long files, in parts
LIMIT = 300                                                                             # seconds for one part


def tests_of(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from tests_of(test)
        else:
            yield test


def watch_lines():
    """The set that gets each (file, line) of the program that runs."""
    seen, tool = set(), sys.monitoring.COVERAGE_ID

    def line(code, number):
        if code.co_filename.startswith(PROGRAM):
            seen.add((code.co_filename[len(PROGRAM):], number))
        return sys.monitoring.DISABLE
    sys.monitoring.use_tool_id(tool, "lines")
    sys.monitoring.register_callback(tool, sys.monitoring.events.LINE, line)
    sys.monitoring.set_events(tool, sys.monitoring.events.LINE)
    return seen


def one_part(name, part, parts, lines):
    """In its own process: each `parts`-th test of one file, from test `part`."""
    seen = watch_lines() if lines else None
    tests = list(tests_of(unittest.defaultTestLoader.loadTestsFromName(name)))[part::parts]
    good = unittest.TextTestRunner().run(unittest.TestSuite(tests)).wasSuccessful()
    if lines:
        Path(lines).write_text("".join("%s:%d\n" % at for at in sorted(seen)), encoding="utf-8")
    sys.stderr.flush()
    os._exit(0 if good else 1)          # no Qt clean-up at the end


def main():
    ask = argparse.ArgumentParser(description="Runs all tests of the CPS.")
    ask.add_argument("-j", type=int, default=min(6, os.cpu_count() or 1), metavar="N")
    ask.add_argument("--lines", metavar="FILE")
    ask.add_argument("--part", nargs=3, help=argparse.SUPPRESS)
    args = ask.parse_args()
    if args.part:
        one_part(args.part[0], int(args.part[1]), int(args.part[2]), args.lines)
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", PYTHONPATH=os.pathsep.join([str(HERE.parent), str(HERE)]))
    names = sorted((p.stem for p in HERE.glob("test_*.py")), key=lambda n: (n not in PARTS, n))
    jobs = [(n, k, PARTS.get(n, 1)) for n in names for k in range(PARTS.get(n, 1))]
    start = time.monotonic()
    with tempfile.TemporaryDirectory() as folder:
        def run(job):
            out = Path(folder) / ("%s-%d" % job[:2])
            command = [sys.executable, str(Path(__file__).resolve()), "--part", *map(str, job)]
            if args.lines:
                command += ["--lines", str(out)]
            try:
                done = subprocess.run(command, cwd=HERE.parent, env=env, capture_output=True, text=True, timeout=LIMIT)
                return job, done.returncode, done.stderr
            except subprocess.TimeoutExpired:
                return job, 1, "stopped after %d seconds" % LIMIT
        count, bad = 0, 0
        with ThreadPoolExecutor(args.j) as pool:
            for job, code, text in pool.map(run, jobs):
                count += sum(int(row.split()[1]) for row in text.splitlines() if row.startswith("Ran "))
                if code:
                    bad += 1
                    print("NOT OK: %s, part %d of %d\n%s" % (job[0], job[1] + 1, job[2], text))
        if args.lines:
            found = sorted({row for p in Path(folder).iterdir() for row in p.read_text(encoding="utf-8").splitlines()})
            Path(args.lines).write_text("\n".join(found) + "\n", encoding="utf-8")
            print("%d lines of the program ran." % len(found))
    print("%d tests in %d parts, %d seconds, parts not OK: %d" % (count, len(jobs), time.monotonic() - start, bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
