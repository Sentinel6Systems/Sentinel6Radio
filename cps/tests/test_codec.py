# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The voice codec file and the update package with no codec in it. All bytes
here are made up: no file of a radio manufacturer is in the tests."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import hashlib
import io
import json
import os
import random
import tempfile
import unittest
import zipfile
from pathlib import Path

from unittest import mock

import signing
from s6cps import actions
from s6cps.core import codec, package, update
from s6cps.ui import words

DONOR = random.Random(5).randbytes(4096)        # the same on each run: a test that changes a byte really changes it
SHA = hashlib.sha256(DONOR).hexdigest()
NAME = "Maker-V1.bin"


def zipped(members):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as z:
        for name, data in members.items():
            z.writestr(name, data)
    return out.getvalue()


class Sources(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.where = Path(self.tmp.name) / "codec"
        self.archive = zipped({"Other.bin": b"x" * 4096, NAME: DONOR})
        self.file = Path(self.tmp.name) / "sources.json"
        home = mock.patch.dict(os.environ, {"S6CPS_HOME": str(Path(self.tmp.name) / "home")})
        home.start()                                    # the operator's sources.txt is not touched
        self.addCleanup(home.stop)

    def write(self, *entries):
        self.file.write_text(json.dumps({"sources": list(entries)}))

    def entry(self, url, data, **more):
        return dict({"donor": SHA, "site": url[8:], "url": url, "kind": "zip", "member": NAME,
                     "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}, **more)

    def test_the_first_correct_source_is_used_and_kept(self):
        changed = zipped({NAME: b"y" * 4096})
        self.write(self.entry("https://gone.example/a", self.archive),
                   self.entry("https://changed.example/b", self.archive),
                   self.entry("https://good.example/c", self.archive))
        asked, said = [], []

        def get(url, most):
            asked.append(url)
            if "gone" in url:
                raise codec.CodecError("No answer: 404")
            return changed if "changed" in url else self.archive

        got = codec.from_internet(SHA, get, self.where, self.file, lambda site, why: said.append(site))
        self.assertEqual(got, DONOR)
        self.assertEqual(len(asked), 3)
        self.assertEqual(said, ["gone.example/a", "changed.example/b"])
        self.assertEqual(codec.kept(SHA, self.where), DONOR)

    def test_a_correct_name_with_other_bytes_is_refused(self):
        wrong = zipped({NAME: b"z" * 4096})
        self.write(self.entry("https://a.example/a", wrong))
        with self.assertRaises(codec.CodecError) as e:
            codec.from_internet(SHA, lambda url, most: wrong, self.where, self.file)
        self.assertIn("Select the file on this computer, or add a source in %s." % codec.user_file(),
                      str(e.exception))
        self.assertIsNone(codec.kept(SHA, self.where))

    def test_no_source_and_sources_that_are_not_https(self):
        self.write(self.entry("http://a.example/a", self.archive), {"donor": "0" * 64})
        self.assertEqual(codec.sources(SHA, self.file), [])
        with self.assertRaises(codec.CodecError):
            codec.from_internet(SHA, lambda url, most: self.archive, self.where, self.file)

    def test_a_selected_file_or_zip(self):
        for name, data in (("codec.bin", DONOR), ("codec.zip", self.archive)):
            where = self.where / name
            path = Path(self.tmp.name) / name
            path.write_bytes(data)
            self.assertEqual(codec.from_file(path, SHA, where), DONOR)
            self.assertEqual(codec.kept(SHA, where), DONOR)
        path.write_bytes(b"not it")
        with self.assertRaises(codec.CodecError):
            codec.from_file(path, SHA, self.where)

    def test_a_kept_copy_that_changed_is_not_used(self):
        codec.keep(DONOR, SHA, self.where)
        (self.where / (SHA + ".bin")).chmod(0o600)
        (self.where / (SHA + ".bin")).write_bytes(DONOR[:-1] + b"?")
        self.assertIsNone(codec.kept(SHA, self.where))
        codec.keep(DONOR, SHA, self.where)
        self.assertEqual(codec.kept(SHA, self.where), DONOR)

    def test_a_busy_site_is_asked_one_more_time(self):
        import urllib.error
        calls, pauses = [], []

        class Reply(io.BytesIO):
            pass

        def opener(request, timeout):
            calls.append(request.full_url)
            if len(calls) == 1:
                raise urllib.error.HTTPError(request.full_url, 429, "Too Many Requests", None, None)
            return Reply(b"data")

        self.assertEqual(codec.fetch("https://a.example/a", 100, opener, pauses.append), b"data")
        self.assertEqual((len(calls), pauses), (2, [codec.BUSY_PAUSE]))

        def busy(request, timeout):
            calls.append(request.full_url)
            raise urllib.error.HTTPError(request.full_url, 429, "Too Many Requests", None, None)

        with self.assertRaises(codec.CodecError):
            codec.fetch("https://a.example/a", 100, busy, pauses.append)
        self.assertEqual(len(calls), 4)

    def test_his_own_sources_come_first(self):
        """A dead or moved address is fixed in sources.txt, with no new CPS."""
        self.write(self.entry("https://built.example/a", self.archive))
        mine = codec.user_file()
        self.assertEqual(codec.sources(SHA, self.file)[0]["url"], "https://built.example/a")
        self.assertEqual(mine.read_text(), codec.USER_NOTES)                 # made once, notes only
        mine.write_text(codec.USER_NOTES + "codec %s https://mine.example/x.zip member=%s referer=https://mine.example/\n"
                        "codec %s http://plain.example/x.bin\nnot a source line\n"
                        "codec %s https://mine.example/raw.bin\n" % (SHA, NAME, SHA, SHA.upper()))
        got = codec.sources(SHA, self.file)
        self.assertEqual([e["url"] for e in got], ["https://mine.example/x.zip", "https://mine.example/raw.bin",
                                                   "https://built.example/a"])
        self.assertEqual((got[0]["kind"], got[0]["member"], got[0]["referer"], got[0]["name"]),
                         ("zip", NAME, "https://mine.example/", NAME))
        self.assertEqual((got[1]["kind"], got[1]["name"]), ("file", "raw.bin"))
        codec.sources(SHA, self.file)
        self.assertIn("mine.example", mine.read_text())                      # never written over
        asked = []

        def get(url, most, referer=None):
            asked.append((url, referer))
            if "mine.example/x.zip" in url:
                return self.archive
            raise codec.CodecError("No answer: 404")

        self.assertEqual(codec.from_internet(SHA, get, self.where, self.file), DONOR)
        self.assertEqual(asked, [("https://mine.example/x.zip", "https://mine.example/")])

    def test_a_dropped_or_overloaded_site_is_asked_one_more_time(self):
        import urllib.error
        for problem in (urllib.error.HTTPError("https://a.example/a", 503, "Service Unavailable", None, None),
                        urllib.error.URLError("timed out"), ConnectionResetError("reset"), TimeoutError("slow")):
            calls, pauses = [], []

            def opener(request, timeout, problem=problem):
                calls.append(request.get_header("Referer"))
                if len(calls) == 1:
                    raise problem
                return io.BytesIO(b"data")

            self.assertEqual(codec.fetch("https://a.example/a", 100, opener, pauses.append,
                                         referer="https://a.example/"), b"data")
            self.assertEqual((calls, pauses), (["https://a.example/"] * 2, [codec.BUSY_PAUSE]), problem)
        missing = urllib.error.HTTPError("https://a.example/a", 404, "Not Found", None, None)
        calls = []

        def gone(request, timeout):
            calls.append(1)
            raise missing

        with self.assertRaises(codec.CodecError):
            codec.fetch("https://a.example/a", 100, gone, lambda s: None)
        self.assertEqual(len(calls), 1)                                     # a missing file is not asked again

    def test_the_sources_that_come_with_the_software(self):
        entries = json.loads(codec.SOURCES.read_text())["sources"]
        self.assertTrue(entries)
        for e in entries:
            self.assertEqual(codec.sources(e["donor"], user=False).count(e), 1)
            self.assertTrue(e.get("referer", "https://").startswith("https://"))
            self.assertEqual((len(e["donor"]), len(e["sha256"])), (64, 64))
        self.assertGreaterEqual(len({e["url"].split("/")[2] for e in entries}), 3)   # 3 hosts at least


class PackageWithoutCodec(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path = Path(self.tmp.name) / "Sentinel6-UV390-9.9.9-5w.s6fw"
        self.mask = random.Random(6).randbytes(package.MASK)
        self.where = {"offset": 0x1800, "bytes": 0x700, "donor_sha256": SHA, "donor_offset": 0x300}
        plain = bytearray(random.Random(7).randbytes(0x3000))
        for j in range(0x700):
            plain[0x1800 + j] = DONOR[0x300 + j] ^ self.mask[(0x1800 + j) % package.MASK]
        self.complete = bytes(plain)
        package.make_without_codec(self.path, self.complete, self.mask, self.where, "9.9.9", "5w", 1,
                                   "20261213120000", sign=signing.sign)

    def test_the_file_holds_no_codec_and_the_result_is_exact(self):
        with zipfile.ZipFile(self.path) as z:
            stored = z.read("firmware.bin")
        self.assertEqual(stored[0x1800:0x1F00], bytes(0x700))
        p = package.load(self.path)
        self.assertFalse(p.complete)
        self.assertEqual(p.codec["donor_sha256"], SHA)
        done = p.with_codec(DONOR)
        self.assertTrue(done.complete)
        self.assertEqual(done.data, self.complete)

    def test_another_file_is_refused(self):
        p = package.load(self.path)
        with self.assertRaises(package.PackageError):
            p.with_codec(DONOR[:-1] + b"?")

    def test_a_wrong_mask_does_not_pass_the_checksum(self):
        p = package.load(self.path)
        p.mask = bytes(package.MASK)
        with self.assertRaises(package.PackageError):
            p.with_codec(DONOR)

    def test_firmware_with_no_codec_is_never_sent(self):
        ticket = update.Ticket(package.load(self.path), None, "1-1", None, None)

        def opened(port):
            raise AssertionError("the radio was opened")

        with self.assertRaises(update.UpdateError) as e:
            update.send(ticket, open_update_link=opened)
        self.assertIn(update.NOT_WRITTEN, str(e.exception))

    def test_the_actions_use_the_kept_copy_then_a_file(self):
        home = Path(self.tmp.name) / "home"
        with mock.patch.dict(os.environ, {"S6CPS_HOME": str(home)}):
            p = package.load(self.path)
            self.assertIsNone(actions.codec_kept(p))                 # no copy yet: the operator is asked
            wrong = Path(self.tmp.name) / "wrong.bin"
            wrong.write_bytes(b"other")
            with self.assertRaises(actions.ActionError):
                actions.codec_file(p, wrong)
            self.assertIsNone(actions.codec_kept(p))
            right = Path(self.tmp.name) / "right.zip"
            right.write_bytes(zipped({NAME: DONOR}))
            self.assertEqual(actions.codec_file(p, right).data, self.complete)
            kept = actions.codec_kept(p)                             # the next update does not ask
            self.assertTrue(kept.complete)
            self.assertEqual(kept.data, self.complete)

    def test_the_question_names_the_file_and_each_site(self):
        sources = [{"name": NAME, "site": "one.example", "bytes": 7096817}, {"name": NAME, "site": "two.example"}]
        text = words.codec_question(sources)
        self.assertIn("Get the file from one.example (7 MB)?", text)
        self.assertIn(NAME, text)
        self.assertIn("the next source is two.example.", text)
        self.assertIn("Select the file on this computer.", words.codec_question([]))
        self.assertNotIn("--get-codec", " ".join(words.codec_commands([])))
        self.assertIn("--get-codec", " ".join(words.codec_commands(sources)))

    def test_a_member_that_is_too_large_is_not_read(self):
        path = Path(self.tmp.name) / "large.s6fw"
        with zipfile.ZipFile(self.path) as source, zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
            for name in source.namelist():
                if name != "codec-mask.bin":
                    z.writestr(name, source.read(name))
            z.writestr("codec-mask.bin", bytes(package.MASK + 1))
        with self.assertRaises(package.PackageError):
            package.load(path)
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("manifest.json", " " * (package.MANIFEST_MAX + 1))
            z.writestr("firmware.bin", bytes(16))
        with self.assertRaises(package.PackageError):
            package.load(path)

    def test_a_manifest_of_the_wrong_shape_is_refused_with_a_plain_reason(self):
        with zipfile.ZipFile(self.path) as source:
            good = json.loads(source.read("manifest.json"))
            members = {n: source.read(n) for n in source.namelist()}
        bad = [[], 7, "text", dict(good, bytes="0x3000"), dict(good, base=True), dict(good, sha256="x" * 64)]
        for manifest in bad:
            path = Path(self.tmp.name) / "bad.s6fw"
            with zipfile.ZipFile(path, "w") as z:
                for name, data in members.items():
                    text = json.dumps(manifest).encode()
                    z.writestr(name, {"manifest.json": text, "manifest.sig": signing.sign(text)}.get(name, data))
            with self.assertRaises(package.PackageError, msg=repr(manifest)[:40]) as e:
                package.load(path)
            self.assertNotIn(self.tmp.name, str(e.exception))

    def test_the_message_names_no_folder(self):
        blocked = Path(self.tmp.name) / "blocked"
        blocked.write_text("a file, not a folder")
        with self.assertRaises(codec.CodecError) as e:
            codec.keep(DONOR, SHA, blocked / "codec")
        self.assertNotIn(self.tmp.name, str(e.exception))
        self.assertNotIn("Errno", str(e.exception))

    def test_a_package_of_format_1_is_complete(self):
        path = Path(self.tmp.name) / "Sentinel6-UV390-9.9.8-5w.s6fw"
        package.make(path, self.complete, "9.9.8", "5w", 1, "20261213120000", sign=signing.sign)
        p = package.load(path)
        self.assertTrue(p.complete)
        self.assertIsNone(p.codec)
        self.assertIs(p.with_codec(b""), p)


if __name__ == "__main__":
    unittest.main()
