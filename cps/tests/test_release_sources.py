# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The list of the sources for firmware and for Sentinel6 CPS, with made-up sites and the key of the tests.
No Internet."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import hashlib
import io
import json
import os
import tempfile
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

import signing
from s6cps.core import cps_update as cu
from s6cps.core import firmware, package, signature
from s6cps.core import release_sources as rs

STANDARD = [a for a in rs.STANDARD.read_text(encoding="utf-8").splitlines() if not a.startswith("#")]
GITHUB = STANDARD[0]
SECOND = "https://mirror.example.org/s6"                                 # not in the standard list
ARCHIVE = "https://files.example.net/s6"                                # a folder
THREE = [GITHUB, SECOND, ARCHIVE]
API = {GITHUB: "https://api.github.com/repos/Sentinel6Systems/Sentinel6Radio/releases?per_page=30"}
sha = lambda data: hashlib.sha256(data).hexdigest()
down = lambda url: rs.SourceError(rs.NO_ANSWER % (rs.host(url), "no network"))


class Net:
    """Made-up sites. `sites`: {source: {file name: bytes}, None (no such page) or "down"}."""

    def __init__(self, sites, wrong_sums=()):
        self.pages, self.dead, self.asked = {}, [], []
        for source, files in sites.items():
            start = API.get(source) or source + "/SHA256SUMS"
            base = source + "/"
            if files == "down":
                self.dead.append(start.split("/")[2])
            elif files is not None:
                sums = "".join("%s  %s\n" % ("0" * 64 if n in wrong_sums else sha(d), n) for n, d in files.items()).encode()
                self.pages.update({base + n: d for n, d in files.items()})
                self.pages[base + "SHA256SUMS"] = sums
                if source in API:
                    self.pages[start] = json.dumps([{"assets": [
                        {"name": n, "size": len(d), "browser_download_url": base + n}
                        for n, d in dict(files, SHA256SUMS=sums).items()]}]).encode()

    def get(self, url, most):
        self.asked.append(url)
        if url.split("/")[2] in self.dead:
            raise down(url)
        if url not in self.pages:
            raise rs.NoFiles(rs.NO_FILES % rs.host(url))
        return self.pages[url]

    def open(self, url):
        return io.BytesIO(self.get(url, None))


class TheList(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.file = Path(folder.name) / "data" / "firmware-sources.txt"

    def test_it_is_made_from_the_standard_list(self):
        self.assertEqual(rs.sources(self.file), STANDARD)
        self.assertEqual(self.file.read_text(), rs.STANDARD.read_text())
        self.assertEqual(STANDARD, ["https://github.com/Sentinel6Systems/Sentinel6Radio"])
        self.assertEqual([rs.host(a) for a in THREE], ["GitHub", "mirror.example.org", "files.example.net"])

    def test_a_second_standard_source_is_one_line(self):
        more = self.file.parent.parent / "standard.txt"
        more.write_text(rs.STANDARD.read_text() + SECOND + "\n")
        with mock.patch.object(rs, "STANDARD", more):
            self.assertEqual(rs.sources(self.file), [GITHUB, SECOND])

    def test_an_edited_list(self):
        rs.sources(self.file)
        mine = "\ufeff# mine\r\n https://files.example.org/s6/ \r\n\r\nhttp://not.safe/x\nno address\n%s\n%s\n" % (SECOND, SECOND)
        self.file.write_text(mine, encoding="utf-8", newline="")
        self.assertEqual(rs.sources(self.file), ["https://files.example.org/s6", SECOND])
        with open(self.file, encoding="utf-8", newline="") as f:
            self.assertEqual(f.read(), mine)                                # it is never written over

    def test_an_empty_or_unreadable_list_gives_the_built_in_one(self):
        self.file.parent.mkdir()
        for text in (b"", b"# only notes\n", b"\xff\xfe\x00"):
            self.file.write_bytes(text)
            self.assertEqual(rs.sources(self.file), STANDARD)
        self.assertEqual(rs.sources(self.file.parent), STANDARD)   # a folder

    def test_the_answers_of_a_site(self):
        for error, kind, text in ((urllib.error.HTTPError("u", 404, "x", {}, None), rs.NoFiles, "GitHub has no files."),
                                  (urllib.error.HTTPError("u", 503, "x", {}, None), rs.SourceError, "GitHub did not answer: HTTP 503"),
                                  (urllib.error.URLError("no network"), rs.SourceError, "GitHub did not answer: no network"),
                                  (TimeoutError("timed out"), rs.SourceError, "GitHub did not answer: timed out")):
            with mock.patch("urllib.request.urlopen", side_effect=error), self.assertRaises(kind) as e:
                rs.releases(GITHUB)
            self.assertEqual(str(e.exception), text)

    def test_a_folder_gives_only_its_own_files(self):
        text = b"%s  good.s6fw\n%s  ../bad.s6fw\nnot a line\n" % (b"a" * 64, b"b" * 64)
        found = rs.releases("https://files.example.org/s6", lambda url, most: text)
        self.assertEqual([(f["name"], f["url"]) for f in found[0]], [("good.s6fw", "https://files.example.org/s6/good.s6fw")])


class Firmware(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.added = Path(folder.name) / "added"
        self.name = "Sentinel6-UV390-1.6.0-5w.s6fw"
        self.good = self.package(Path(folder.name), "1.6.0")
        self.old = self.package(Path(folder.name), "1.4.0")
        self.unsigned = self.package(Path(folder.name), "1.6.0", sign=lambda manifest: bytes(64))

    @staticmethod
    def package(folder, version, sign=signing.sign):
        path = folder / "made.s6fw"
        package.make(path, b"\1" * 0x2000, version, "5w", "S6-" + version, "20270110120000", sign=sign)
        return path.read_bytes()

    def check(self, net, sources=THREE):
        return firmware.available([], net.get, sources)

    def both(self, net, sources=THREE):
        """Check for New Firmware, then Get Firmware."""
        return firmware.get(self.check(net, sources)[0], self.added, net.get, sources)

    def test_the_first_source_is_enough(self):
        net = Net({GITHUB: {self.name: self.good}, SECOND: "down", ARCHIVE: None})
        self.assertEqual(self.both(net).package.version, "1.6.0")
        self.assertEqual({u.split("/")[2] for u in net.asked}, {"api.github.com", "github.com"})

    def test_a_source_that_does_not_answer(self):
        for sites in ({GITHUB: "down", SECOND: {self.name: self.good}, ARCHIVE: None},
                      {GITHUB: "down", SECOND: None, ARCHIVE: {self.name: self.good}},
                      {GITHUB: {}, SECOND: {"notes.txt": b"x"}, ARCHIVE: {self.name: self.good}}):
            self.assertEqual(self.both(Net(sites)).package.version, "1.6.0")

    def test_a_bad_copy(self):
        """Damaged, not signed, or an old firmware with a new name: the next source gives the good file."""
        for bad in (self.good[:-9], self.unsigned, self.old):
            net = Net({GITHUB: {self.name: bad}, SECOND: {self.name: bad}, ARCHIVE: {self.name: self.good}})
            self.assertEqual(self.both(net).sha256, sha(self.good))
            self.assertEqual([p.read_bytes() for p in self.added.iterdir()], [self.good])
            next(self.added.iterdir()).unlink()
        net = Net({GITHUB: {self.name: self.good}, SECOND: {self.name: self.good}}, wrong_sums=[self.name])
        with self.assertRaises(firmware.FirmwareError) as e:
            self.both(net)
        self.assertIn("The file is not used.", str(e.exception))
        self.assertEqual(list(self.added.iterdir()) if self.added.exists() else [], [])

    def test_only_bad_copies(self):
        for bad in (self.unsigned, self.old):
            with self.assertRaises(firmware.FirmwareError):
                self.both(Net({a: {self.name: bad} for a in THREE}))
            self.assertEqual(list(self.added.iterdir()), [])

    def test_the_file_goes_away_after_the_check(self):
        net = Net({GITHUB: {self.name: self.good}, ARCHIVE: {self.name: self.good}})
        entry = self.check(net)[0]
        net.dead.append("github.com")
        self.assertEqual(firmware.get(entry, self.added, net.get, THREE).package.version, "1.6.0")

    def test_an_edited_list_is_used(self):
        mine = "https://files.example.org/s6"
        with tempfile.TemporaryDirectory() as home, mock.patch.dict(os.environ, {"S6CPS_HOME": home}):
            self.assertEqual(rs.sources(), STANDARD)
            rs.user_file().write_text(mine + "\n")
            net = Net({mine: {self.name: self.good}, GITHUB: {self.name: self.good}})
            found = firmware.available([], net.get)
            self.assertEqual(firmware.get(found[0], self.added, net.get).package.version, "1.6.0")
        self.assertEqual({u.split("/")[2] for u in net.asked}, {"files.example.org"})

    def test_nothing_new_is_not_an_error(self):
        have = [mock.Mock(sha256=sha(self.good))]
        for sites in ({GITHUB: {self.name: self.good}, SECOND: "down"}, {GITHUB: {"notes.txt": b"x"}}):
            self.assertEqual(firmware.available(have, Net(sites).get, THREE), [])

    def test_no_source_gives_an_answer(self):
        for sites, text in (
                ({a: "down" for a in THREE}, "GitHub, mirror.example.org, files.example.net did not answer: no network"),
                ({GITHUB: "down"}, "GitHub did not answer: no network. mirror.example.org has no files. files.example.net has no files.")):
            with self.assertRaises(firmware.FirmwareError) as e:
                self.check(Net(sites))
            self.assertEqual(str(e.exception), text)


class Program(unittest.TestCase):
    NAME = "Sentinel6-CPS-1.6.0-x86_64.AppImage"
    DATA = b"the new program" * 50000

    def setUp(self):
        for one in (mock.patch.object(cu, "__version__", "1.5.1"), mock.patch.object(cu, "system", lambda: "linux-x86_64")):
            one.start()
            self.addCleanup(one.stop)
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.target = Path(folder.name) / "cps"
        self.target.write_bytes(b"old")
        self.good = {self.NAME: self.DATA, self.NAME + ".sig": self.sig(self.DATA)}

    @staticmethod
    def sig(data, version="1.6.0"):
        said = cu.statement(version, "linux-x86_64", len(data), sha(data))
        return said + b"\n" + signing.ed25519(signing.SEED, signature.PROGRAM + said).hex().encode() + b"\n"

    def bring(self, net):
        offer = cu.check(net.get, THREE)
        return cu.bring(offer, self.target, open_=net.open, get=net.get, sources=THREE).read_bytes()

    def test_the_next_source_is_tried(self):
        damaged = dict(self.good, **{self.NAME: self.DATA[:-1] + b"X"})
        no_signature = {self.NAME: self.DATA}
        for first in ("down", None, {}, {"notes.txt": b"x"}, damaged, no_signature):
            self.assertEqual(self.bring(Net({GITHUB: first, SECOND: None, ARCHIVE: self.good})), self.DATA)

    def test_a_different_file_with_a_good_signature_is_not_mixed(self):
        """The second source has another build of this version: it is not the file of the offer."""
        other = b"different" * 1000
        net = Net({GITHUB: dict(self.good, **{self.NAME: b"bad"}), SECOND: {self.NAME: other, self.NAME + ".sig": self.sig(other)}})
        with self.assertRaises(cu.UpdateError):
            self.bring(net)
        self.assertEqual([p.name for p in self.target.parent.iterdir()], ["cps"])

    def test_no_source(self):
        with self.assertRaises(cu.UpdateError) as e:
            cu.check(Net({a: "down" for a in THREE}).get, THREE)
        self.assertEqual(str(e.exception), "GitHub, mirror.example.org, files.example.net did not answer: no network")

    def test_a_test_version_gets_its_release(self):
        net = Net({GITHUB: {"Sentinel6-CPS-1.5.1-x86_64.AppImage": self.DATA,
                            "Sentinel6-CPS-1.5.1-x86_64.AppImage.sig": self.sig(self.DATA, "1.5.1")}})
        self.assertIsNone(cu.check(net.get, THREE))
        with mock.patch.object(cu, "__version__", "1.5.1-TEST1"):
            self.assertEqual(cu.check(net.get, THREE).version, "1.5.1")


if __name__ == "__main__":
    unittest.main()
