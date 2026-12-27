# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Offline tests for the signature of an update package. The key of these tests is made up."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import json
import shutil
import subprocess
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

import signing
from s6cps.core import firmware, package, signature

# RFC 8032, section 7.1: public key, message, signature
KNOWN = (
    ("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
     "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24"
     "655141438e7a100b"),
    ("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
     "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aee"
     "b00d291612bb0c00"),
)


class Ed25519(unittest.TestCase):
    def test_the_values_of_the_standard(self):
        for key, message, good in KNOWN:
            key, message, good = map(bytes.fromhex, (key, message, good))
            self.assertTrue(signature.verify(key, message, good))
            self.assertFalse(signature.verify(key, message + b"x", good))
            for place in (0, 31, 32, 63):                                # one bit changed
                bad = bytearray(good)
                bad[place] ^= 1
                self.assertFalse(signature.verify(key, message, bytes(bad)))
            again = int.from_bytes(good[32:], "little") + signature.L    # the same value, written differently
            self.assertFalse(signature.verify(key, message, good[:32] + again.to_bytes(32, "little")))
            self.assertFalse(signature.verify(key, message, b""))

    @unittest.skipUnless(shutil.which("openssl"), "no openssl")
    def test_a_signature_that_openssl_made(self):
        with tempfile.TemporaryDirectory() as folder:
            run = lambda *args: subprocess.run(["openssl", *args], cwd=folder, capture_output=True)
            if run("genpkey", "-algorithm", "ed25519", "-out", "key.pem").returncode:
                self.skipTest("this openssl has no Ed25519")
            (Path(folder) / "text").write_bytes(b"made-up text")
            if run("pkeyutl", "-sign", "-inkey", "key.pem", "-rawin", "-in", "text", "-out", "sig").returncode:
                self.skipTest("this openssl cannot sign with Ed25519")
            public = run("pkey", "-in", "key.pem", "-pubout", "-outform", "DER").stdout[-32:]
            self.assertTrue(signature.verify(public, b"made-up text", (Path(folder) / "sig").read_bytes()))


class Packages(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.folder = Path(self.tmp.name)
        self.path = self.folder / "Sentinel6-UV390-9.9.9-5w.s6fw"

    def make(self, sign):
        package.make(self.path, bytes(0x2000), "9.9.9", "5w", "S6-9.9.9", "20261213083629", sign=sign)

    def refused(self):
        with self.assertRaises(package.PackageError) as e:
            package.load(self.path)
        self.assertEqual(str(e.exception), "Sentinel6-UV390-9.9.9-5w.s6fw is not signed by Sentinel6 Systems. "
                                           "The firmware is not used.")

    def test_a_signed_package_is_accepted(self):
        self.make(signing.sign)
        self.assertEqual(package.load(self.path).version, "9.9.9")

    def test_no_signature_or_the_signature_of_another_key(self):
        for sign in (None, lambda text: bytes(64), lambda text: signing.sign(text + b" "),
                     lambda text: signing.ed25519(bytes(32), signature.PURPOSE + text),
                     lambda text: signing.ed25519(signing.SEED, text)):          # not for an update package
            self.make(sign)
            self.refused()

    def test_a_changed_manifest(self):
        self.make(signing.sign)
        with zipfile.ZipFile(self.path) as z:
            members = {name: z.read(name) for name in z.namelist()}
        manifest = dict(json.loads(members["manifest.json"]), version="9.9.10")
        members["manifest.json"] = json.dumps(manifest).encode()
        with zipfile.ZipFile(self.path, "w") as z:
            for name, data in members.items():
                z.writestr(name, data)
        self.refused()

    def test_the_key_of_the_program_is_a_real_key_and_not_the_key_of_the_tests(self):
        self.assertIsNotNone(signature._point(bytes.fromhex(signing.RELEASE_KEY)))
        self.assertNotEqual(signing.RELEASE_KEY, signature.PUBLIC_KEY)
        self.make(signing.sign)
        with mock.patch.object(signature, "PUBLIC_KEY", signing.RELEASE_KEY):
            self.refused()

    def test_with_no_public_key_nothing_is_accepted(self):
        self.make(signing.sign)
        with mock.patch.object(signature, "PUBLIC_KEY", ""):
            self.refused()

    def test_import_firmware_and_the_list(self):
        self.make(None)
        added = self.folder / "added"
        with self.assertRaises(firmware.FirmwareError) as e:
            firmware.import_file(self.path, added)
        self.assertEqual(str(e.exception), "Sentinel6-UV390-9.9.9-5w.s6fw is not signed by Sentinel6 Systems. "
                                           "The firmware is not used.")
        self.assertEqual(list(added.iterdir()), [])
        self.assertEqual(firmware.items(included=self.folder, added=added), [])
        self.make(signing.sign)
        self.assertEqual(len(firmware.items(included=self.folder, added=added)), 1)


if __name__ == "__main__":
    unittest.main()
