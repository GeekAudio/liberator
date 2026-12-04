"""p1401/fetch_apple.py: one kext out of a (fake) Apple installer package by byte ranges. A synthetic catalog, a synthetic
xar whose catalog Digest pins its table of contents, a synthetic pbzx and cpio payload. Nothing is downloaded."""
import gzip
import hashlib
import io
import lzma
import os
import plistlib
import struct
import tempfile
import unittest

from p1401 import fetch_apple as fa
from p1401 import fullinstaller as fi
from p1401.engine import Policy
from tests.test_fullinstaller import make_xar

PKG_URL = "https://swcdn.apple.com/content/downloads/00/00/000-00000/abc/InstallAssistant.pkg"


def odc(entries):
    out = b""
    for name, mode, data in entries + [("TRAILER!!!", 0, b"")]:
        nm = name.encode() + b"\0"
        out += (b"070707" + b"000000" + b"000001" + (b"%06o" % mode) + b"000000" + b"000000" + b"000001" + b"000000"
                + b"%011o" % 0 + (b"%06o" % len(nm)) + (b"%011o" % len(data))) + nm + data
    return out


def newc(entries):
    out = b""
    for i, (name, mode, data) in enumerate(entries + [("TRAILER!!!", 0, b"")]):
        nm = name.encode() + b"\0"
        h = b"070701" + b"".join(b"%08X" % v for v in (i, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(nm), 0))
        out += h + nm + b"\0" * ((-(110 + len(nm))) % 4) + data + b"\0" * ((-len(data)) % 4)
    return out


def pbzx(cpio):
    mid = len(cpio) // 2
    parts = [cpio[:mid], cpio[mid:]]
    out = b"pbzx" + struct.pack(">Q", 1 << 24)
    for p in parts:
        z = lzma.compress(p, format=lzma.FORMAT_XZ)
        out += struct.pack(">QQ", len(p), len(z)) + z
    return out


KEXT = [("./System/Library/Extensions/AppleHDA.kext", 0o040755, b""),
        ("./System/Library/Extensions/AppleHDA.kext/Contents/Info.plist", 0o100644, b"<plist/>"),
        ("./System/Library/Extensions/AppleHDA.kext/Contents/MacOS/AppleHDA", 0o100755, b"\xcf\xfa" * 100),
        ("./System/Library/Extensions/Other.kext/Contents/Info.plist", 0o100644, b"no")]


def pkg_and_catalog(members):
    pkg = make_xar(members)
    ctoc_start = struct.unpack(">H", pkg[4:6])[0]
    clen = struct.unpack(">Q", pkg[8:16])[0]
    digest = hashlib.sha1(pkg[ctoc_start:ctoc_start + clen]).hexdigest()
    cat = {"Products": {"001": {"PostDate": "2026-01-01", "Distributions": {"English": "https://swcdn.apple.com/d.dist"},
           "Packages": [{"URL": PKG_URL, "Size": len(pkg), "Digest": digest}]}}}
    dist = "<key>VERSION</key><string>15.7.2</string><key>BUILD</key><string>24G1</string><title>macOS Sequoia</title>"
    return pkg, plistlib.dumps(cat), dist, digest


class Fake:
    def __init__(self, pkg, cat, dist):
        self.pkg, self.cat, self.dist, self.served = pkg, cat, dist, 0

    def get(self, url):
        return self.cat if "catalog" in url else self.dist.encode()

    def opener(self, url, start):
        self.served += len(self.pkg) - start
        return io.BytesIO(self.pkg[start:]), None


class Extract(unittest.TestCase):
    def run_it(self, members, tamper=None, signature=lambda p: "ok", cpio=odc):
        pkg, cat, dist, digest = pkg_and_catalog(members)
        if tamper:
            pkg = tamper(pkg)
        fk = Fake(pkg, cat, dist)
        with tempfile.TemporaryDirectory() as d:
            try:
                r = fa.extract("AppleHDA.kext", d, get=fk.get, opener=fk.opener, signature=signature)
            except fi.FullInstallerError as e:
                return None, str(e), fk, d
            return r, "", fk, d

    def test_the_kext_comes_out_of_a_pbzx_payload_and_only_it(self):
        big = b"x" * 400000
        members = {"Distribution": b"<d/>", "Big.pkg/Payload": pbzx(odc([("./other", 0o100644, big)])),
                   "Hda.pkg/Payload": pbzx(odc(KEXT))}
        pkg, cat, dist, _ = pkg_and_catalog(members)
        fk = Fake(pkg, cat, dist)
        with tempfile.TemporaryDirectory() as d:
            r = fa.extract("AppleHDA.kext", d, get=fk.get, opener=fk.opener, signature=lambda p: "ok")
            self.assertEqual(r["member"], "Hda.pkg/Payload")
            self.assertEqual(open(os.path.join(d, "AppleHDA.kext/Contents/Info.plist"), "rb").read(), b"<plist/>")
            self.assertEqual(os.stat(os.path.join(d, "AppleHDA.kext/Contents/MacOS/AppleHDA")).st_mode & 0o777, 0o755)
            self.assertFalse(os.path.exists(os.path.join(d, "Other.kext")))
            self.assertEqual(r["signature"], "ok")

    def test_newc_and_gzip_payloads_work_too(self):
        for payload in (newc(KEXT), gzip.compress(odc(KEXT))):
            r, err, _, d = self.run_it({"Hda.pkg/Payload": payload})
            self.assertIsNotNone(r, err)
            self.assertEqual(r["files"], 3)

    def test_a_table_of_contents_the_catalog_does_not_name_is_refused(self):
        pkg, cat, dist, digest = pkg_and_catalog({"Hda.pkg/Payload": pbzx(odc(KEXT))})
        other = make_xar({"Hda.pkg/Payload": pbzx(odc(KEXT)), "Extra": b"swapped"})
        fk = Fake(other, cat, dist)
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaisesRegex(fi.FullInstallerError, "not the one Apple's catalog names"):
                fa.extract("AppleHDA.kext", d, get=fk.get, opener=fk.opener)

    def test_a_member_that_fails_its_checksum_is_refused(self):
        def flip(pkg):
            b = bytearray(pkg)
            b[-5] ^= 0xFF          # inside the last member, past the pinned table of contents
            return bytes(b)
        r, err, _, _ = self.run_it({"Hda.pkg/Payload": pbzx(odc(KEXT))}, tamper=flip)
        self.assertIsNone(r)
        self.assertIn("fails its checksum", err)

    def test_a_kext_not_signed_by_apple_is_removed_and_unchecked_is_reported(self):
        r, err, _, d = self.run_it({"Hda.pkg/Payload": pbzx(odc(KEXT))}, signature=lambda p: "failed")
        self.assertIsNone(r)
        self.assertIn("not signed by Apple", err)
        r, err, _, _ = self.run_it({"Hda.pkg/Payload": pbzx(odc(KEXT))}, signature=lambda p: "unchecked")
        self.assertEqual(r["signature"], "unchecked")   # never reported as ok when it was not checked

    def test_no_matching_member_lists_what_the_package_holds(self):
        r, err, _, _ = self.run_it({"Distribution": b"<d/>", "SharedSupport.dmg": b"dmg"})
        self.assertIsNone(r)
        self.assertIn("SharedSupport.dmg", err)

    def test_a_payload_without_the_kext_is_not_a_hit(self):
        r, err, _, _ = self.run_it({"A.pkg/Payload": pbzx(odc([("./x", 0o100644, b"1")]))})
        self.assertIsNone(r)
        self.assertIn("was not in the members", err)

    def test_a_path_or_link_leaving_the_kext_is_refused(self):
        for entries in ([("./AppleHDA.kext/../../evil", 0o100644, b"x")],
                        [("./AppleHDA.kext/Contents/l", 0o120777, b"/etc/passwd")],
                        [("./AppleHDA.kext/Contents/l", 0o120777, b"../../x")]):
            r, err, _, d = self.run_it({"A.pkg/Payload": pbzx(odc(entries))})
            self.assertIsNone(r, entries)
            self.assertIn("refused", err)

    def test_only_the_table_and_the_chosen_members_are_fetched(self):
        # control: the transfer counts bytes served from each requested offset on; a ranged read stops early, so the
        # opener is asked for the table of contents and members, never one read of the whole package.
        asked = []
        pkg, cat, dist, _ = pkg_and_catalog({"Big": b"y" * 300000, "Hda.pkg/Payload": pbzx(odc(KEXT))})
        fk = Fake(pkg, cat, dist)

        def spy(url, start):
            asked.append(start)
            return fk.opener(url, start)
        with tempfile.TemporaryDirectory() as d:
            fa.extract("AppleHDA.kext", d, get=fk.get, opener=spy, signature=lambda p: "ok")
        self.assertEqual(asked[:2], [0, 0])
        self.assertEqual(len(asked), 3)       # header, table of contents, the one matching member
        self.assertGreater(asked[2], 0)

    def test_a_package_off_apples_servers_is_refused(self):
        pkg, cat, dist, _ = pkg_and_catalog({"A.pkg/Payload": b"x"})
        cat = cat.replace(b"swcdn.apple.com/content/downloads", b"example.net/content/downloads")
        fk = Fake(pkg, cat, dist)
        with self.assertRaisesRegex(fi.FullInstallerError, "Apple's servers"):
            fa.plan("AppleHDA.kext", get=fk.get)


class Plans(unittest.TestCase):
    def test_the_flag_off_keeps_the_current_path(self):
        self.assertFalse(Policy().apple_audio_from_apple)
        self.assertEqual(fa.audio_plan("applealc", Policy().apple_audio_from_apple), {"applehda": "current-path"})
        self.assertIsNone(fa.audio_plan("voodoohda", True)["applehda"])

    def test_simplehda_plan_has_no_apple_binary_from_a_non_apple_url(self):
        p = fa.simplehda_plan({"SimpleHDA.kext.zip": "https://github.com/x/y/releases/a.zip", "AppleHDA.kext": "https://github.com/x/y/AppleHDA.kext"})
        self.assertEqual(p["from_apple"], ["AppleHDA.kext"])
        self.assertNotIn("AppleHDA.kext", p["from_author"])
        with self.assertRaises(fi.FullInstallerError):   # an Apple-named file with no source at Apple is not passed through
            fa.simplehda_plan({"AppleHDA600.kext": "https://github.com/x/y/z"})


if __name__ == "__main__":
    unittest.main()
