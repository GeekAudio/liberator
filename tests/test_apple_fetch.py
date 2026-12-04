"""The fetch step for Apple's own files (p1401/apple_fetch.py), run with fixtures and no network.

Each guard is checked in both directions: an x86_64 file signed by Apple is accepted, and an arm64-only one, an unsigned
one, a missing one and a failed download are each refused at their own step with the fallback named and nothing left in
the destination.
"""
import contextlib
import io
import os
import plistlib
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from p1401 import apple_fetch as af  # noqa: E402
from p1401 import fullinstaller  # noqa: E402

THIN_X86 = b"\xcf\xfa\xed\xfe" + (0x01000007).to_bytes(4, "little") + bytes(64)
THIN_ARM = b"\xcf\xfa\xed\xfe" + (0x0100000C).to_bytes(4, "little") + bytes(64)


def fat(*cpus):
    out = b"\xca\xfe\xba\xbe" + len(cpus).to_bytes(4, "big")
    for c in cpus:
        out += c.to_bytes(4, "big") + bytes(16)
    return out + bytes(64)


def make_kext(root, body, name="AppleRTC.kext"):
    k = os.path.join(root, "System", "Library", "Extensions", name)
    os.makedirs(os.path.join(k, "Contents", "MacOS"))
    with open(os.path.join(k, "Contents", "Info.plist"), "wb") as fh:
        plistlib.dump({"CFBundleIdentifier": "com.apple.driver.AppleRTC", "CFBundleExecutable": name[:-5]}, fh)
    with open(os.path.join(k, "Contents", "MacOS", name[:-5]), "wb") as fh:
        fh.write(body)
    return k


def signed(ok=True, why="not signed by Apple"):
    return lambda path: (ok, "" if ok else why)


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="applefetch-")
        self.work = os.path.join(self.tmp, "work")
        self.dest = os.path.join(self.tmp, "dest")
        self.tree = os.path.join(self.tmp, "installer-tree")
        os.makedirs(self.tree)
        self.calls = []

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def latest(self, major):
        self.calls.append(("latest", major))
        return {"product": "p", "version": f"{major}.9", "build": "b"}

    def download(self, product, folder):
        self.calls.append(("download", product["version"]))
        return os.path.join(folder, "InstallAssistant.pkg")

    def run_fetch(self, item="AppleRTC.kext", **kw):
        args = dict(latest=self.latest, download=self.download, extract=lambda pkg, name: af.find_in_tree(self.tree, name),
                    verify=signed(), majors=(26,))
        args.update(kw)
        return af.fetch_item(item, self.work, self.dest, **args)


class Kext(Base):
    def test_an_x86_64_kext_signed_by_apple_is_accepted_and_copied(self):
        make_kext(self.tree, THIN_X86)
        r = self.run_fetch()
        self.assertTrue(r["ok"], r)
        self.assertTrue(os.path.isfile(os.path.join(self.dest, "AppleRTC.kext", "Contents", "MacOS", "AppleRTC")))
        self.assertEqual(len(r["sha256"]), 64)
        self.assertEqual(r["major"], 26)
        self.assertIn("OK AppleRTC.kext", af.say(r, "AppleRTC.kext"))

    def test_a_universal_kext_with_an_x86_64_slice_is_accepted(self):
        make_kext(self.tree, fat(0x0100000C, 0x01000007))
        self.assertTrue(self.run_fetch()["ok"])

    def test_an_arm64_only_kext_is_refused_at_arch_and_falls_back_to_nmxrtc(self):
        make_kext(self.tree, THIN_ARM)
        r = self.run_fetch()
        self.assertFalse(r["ok"])
        self.assertEqual(r["step"], "arch")
        self.assertIn("no x86_64", r["why"])
        self.assertIn("NMXRTC", r["fallback"])
        self.assertIn("step arch failed", af.say(r, "AppleRTC.kext"))
        self.assertFalse(os.path.exists(os.path.join(self.dest, "AppleRTC.kext")))

    def test_a_kext_not_signed_by_apple_is_refused_at_signature(self):
        make_kext(self.tree, THIN_X86)
        r = self.run_fetch(verify=signed(False, "code object is not signed at all"))
        self.assertEqual((r["ok"], r["step"]), (False, "signature"))
        self.assertIn("not signed at all", r["why"])
        self.assertFalse(os.path.exists(self.dest))

    def test_a_file_that_is_not_in_the_payload_is_refused_at_extract(self):
        r = self.run_fetch()
        self.assertEqual((r["ok"], r["step"]), (False, "extract"))
        self.assertIn("NMXRTC", r["fallback"])

    def test_a_catalog_failure_and_a_download_failure_name_their_own_step(self):
        def no_catalog(major):
            raise fullinstaller.FullInstallerError("Apple's catalog lists no full installer for macOS 26")

        def no_download(product, folder):
            raise OSError("connection reset")
        self.assertEqual(self.run_fetch(latest=no_catalog)["step"], "catalog")
        self.assertEqual(self.run_fetch(download=no_download)["step"], "download")
        self.assertFalse(os.path.exists(self.dest))

    def test_the_next_major_is_tried_when_the_first_has_no_good_copy(self):
        make_kext(self.tree, THIN_X86)
        seen = []

        def extract(pkg, name):
            seen.append(pkg)
            return af.find_in_tree(self.tree, name) if len(seen) == 2 else None
        r = self.run_fetch(extract=extract, majors=(27, 26))
        self.assertTrue(r["ok"])
        self.assertEqual(r["major"], 26)
        self.assertEqual([c for c in self.calls if c[0] == "latest"], [("latest", 27), ("latest", 26)])

    def test_every_major_failing_reports_each_one(self):
        r = self.run_fetch(majors=(27, 26))
        self.assertEqual([t["major"] for t in r["tried"]], [27, 26])

    def test_a_failed_check_leaves_an_earlier_good_copy_alone(self):
        make_kext(self.tree, THIN_X86)
        self.assertTrue(self.run_fetch()["ok"])
        before = os.path.join(self.dest, "AppleRTC.kext", "Contents", "MacOS", "AppleRTC")
        with open(before, "rb") as fh:
            keep = fh.read()
        shutil.rmtree(self.tree)
        os.makedirs(self.tree)
        make_kext(self.tree, THIN_ARM)
        self.assertFalse(self.run_fetch()["ok"])
        with open(before, "rb") as fh:
            self.assertEqual(fh.read(), keep)

    def test_an_item_that_is_not_known_is_refused_before_any_download(self):
        r = self.run_fetch(item="../etc/passwd")
        self.assertEqual(r["step"], "item")
        self.assertEqual(self.calls, [])


class OtherItems(Base):
    def test_a_program_needs_apple_signature_and_x86_64(self):
        with open(os.path.join(self.tree, "auxkcload"), "wb") as fh:
            fh.write(THIN_X86)
        self.assertTrue(self.run_fetch("auxkcload")["ok"])
        self.assertEqual(self.run_fetch("auxkcload", verify=signed(False))["step"], "signature")

    def test_a_dyld_cache_is_checked_by_its_header(self):
        name = "dyld_shared_cache_x86_64"
        with open(os.path.join(self.tree, name), "wb") as fh:
            fh.write(b"dyld_v1  x86_64\0" + bytes(64))
        self.assertTrue(self.run_fetch(name)["ok"])
        with open(os.path.join(self.tree, name), "wb") as fh:
            fh.write(b"dyld_v1   arm64e\0" + bytes(64))
        r = self.run_fetch(name)
        self.assertEqual(r["step"], "arch")
        self.assertIn("no stand-in exists", af.say(r, name))


class Parts(unittest.TestCase):
    def test_macho_archs_reads_thin_universal_and_non_macho(self):
        d = tempfile.mkdtemp(prefix="applefetch-")
        try:
            for name, data, want in (("a", THIN_X86, {"x86_64"}), ("b", THIN_ARM, {"arm64"}),
                                     ("c", fat(0x0100000C, 0x01000007), {"arm64", "x86_64"}), ("d", b"#!/bin/sh\n", set())):
                with open(os.path.join(d, name), "wb") as fh:
                    fh.write(data)
                self.assertEqual(af.macho_archs(os.path.join(d, name)), want, name)
        finally:
            shutil.rmtree(d)

    def test_the_default_verifier_asks_codesign_for_apples_anchor_and_a_missing_codesign_is_a_refusal(self):
        got = []

        class R:
            returncode = 3
            stderr = "a.kext: code object is not signed at all\n"

        def run(cmd, **kw):
            got.append(cmd)
            return R()
        ok, why = af.apple_signed("/x/a.kext", run=run)
        self.assertFalse(ok)
        self.assertIn("not signed at all", why)
        self.assertIn("-R=anchor apple", got[0])

        def missing(cmd, **kw):
            raise FileNotFoundError(cmd[0])
        ok, why = af.apple_signed("/x/a.kext", run=missing)
        self.assertFalse(ok)
        self.assertIn("could not run", why)

    def test_without_live_the_command_line_does_nothing(self):
        err = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err):
            self.assertEqual(af.main(["AppleRTC.kext", "/w", "/d"]), 2)
        self.assertIn("--live", err.getvalue())

    def test_every_item_in_the_kit_route_table_has_a_fetch_entry(self):
        sys.path[0:0] = [os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tools", g) for g in ("build", "check", "corpus")]
        import v3_kit  # noqa: PLC0415
        names = {k for k in v3_kit.APPLE_ROUTES if k != "*.delta"}
        # every kit route is fetchable; the other items are not kit files: the macOS 15 audio option's AppleHDA and the kernel
        # collections the kext binaries are read from (p1401/kc_fileset.py)
        self.assertEqual(names, set(af.ITEMS) - {"AppleHDA.kext", "BootKernelExtensions.kc", "SystemKernelExtensions.kc"})


if __name__ == "__main__":
    unittest.main()
