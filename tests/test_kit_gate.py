"""The release gate for Apple code in a kit, the list of components that may not be dropped, and the one kit entry that
nothing selects (NootedRed).

Each guard is checked in both directions: a folder with an Apple bundle must be refused, and a folder with only our own
code must pass. NULLMOTH_B7_KIT=<folder> adds the real Beta 7 kit as a positive control; without it that arm reports that
it did not run, it never counts as passed."""
import contextlib
import io
import json
import os
import plistlib
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
sys.path[0:0] = [os.path.join(HERE, "tools", g) for g in ("build", "check", "corpus")]
sys.path.insert(0, os.path.join(HERE, "tests"))
import v3_kit  # noqa: E402
from p1401 import engine, policy  # noqa: E402
import test_v3_macos27 as t27  # noqa: E402


def bundle(root, name, ident, version_plist=None, info_name="Info.plist"):
    path = os.path.join(root, name, "Contents")
    os.makedirs(path, exist_ok=True)
    with open(os.path.join(path, info_name), "wb") as fh:
        plistlib.dump({"CFBundleIdentifier": ident}, fh)
    if version_plist is not None:
        with open(os.path.join(path, "version.plist"), "wb") as fh:
            plistlib.dump(version_plist, fh)
    return os.path.join(root, name)


class AppleCodeScan(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="kitgate-")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_a_com_apple_identifier_is_a_hit(self):
        bundle(self.tmp, "AppleRTC.kext", "com.apple.driver.AppleRTC")
        hits = v3_kit.apple_code_scan(self.tmp)
        self.assertEqual([h["path"] for h in hits], ["AppleRTC.kext"])
        self.assertIn("Apple's", hits[0]["reason"])

    def test_apples_build_stamp_alone_is_a_hit(self):
        bundle(self.tmp, "Renamed.kext", "test.Renamed", {"BuildVersion": "3297", "ProjectName": "x"})
        hits = v3_kit.apple_code_scan(self.tmp)
        self.assertEqual(len(hits), 1)
        self.assertIn("BuildVersion", hits[0]["reason"])

    def test_our_own_code_and_third_party_code_pass(self):
        bundle(self.tmp, "NMXRTC.kext", "com.nullmoth.NMXRTC")
        bundle(self.tmp, "Lilu.kext", "as.vit9696.Lilu")
        bundle(self.tmp, "NullMothMCEOff.kext", "com.nullmoth.MCEReporterOff")
        self.assertEqual(v3_kit.apple_code_scan(self.tmp), [])

    def test_an_apple_bundle_nested_in_a_package_folder_is_found(self):
        deep = os.path.join(self.tmp, "driver", "payload", "Library", "Extensions")
        bundle(deep, "Inner.kext", "com.apple.iokit.IOSurface")
        self.assertEqual(len(v3_kit.apple_code_scan(self.tmp)), 1)

    def test_a_bundle_whose_plist_cannot_be_read_is_a_hit_not_clean(self):
        path = os.path.join(self.tmp, "Broken.kext", "Contents")
        os.makedirs(path)
        with open(os.path.join(path, "Info.plist"), "w") as fh:
            fh.write("not a plist")
        hits = v3_kit.apple_code_scan(self.tmp)
        self.assertEqual(len(hits), 1)
        self.assertIn("cannot be read", hits[0]["reason"])

    def test_a_scan_of_a_missing_folder_is_not_clean(self):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            bad = v3_kit.scan_main([os.path.join(self.tmp, "nothing-here")])
        self.assertEqual(bad, 1)
        self.assertIn("nothing was checked", out.getvalue())

    def test_the_gate_lists_the_hit_and_counts_it(self):
        bundle(self.tmp, "AppleRTC.kext", "com.apple.driver.AppleRTC")
        with contextlib.redirect_stdout(io.StringIO()) as out:
            bad = v3_kit.scan_main([self.tmp])
        self.assertEqual(bad, 1)
        self.assertIn("AppleRTC.kext", out.getvalue())

    def test_the_real_beta7_kit_is_refused_for_apple_rtc(self):
        kit = os.environ.get("NULLMOTH_B7_KIT")
        if not kit or not os.path.isdir(kit):
            self.skipTest("NULLMOTH_B7_KIT is not set: the real Beta 7 kit was not checked")
        hits = v3_kit.apple_code_scan(kit)
        paths = sorted(h["path"] for h in hits)
        self.assertIn("Kexts/AppleRTC.kext", paths)
        self.assertIn("Kexts/AppleRTC.kext/Contents/MacOS/AppleRTC", paths)
        self.assertIn("system/driverkit/dyld_shared_cache_x86_64", paths)
        self.assertIn("driver/payload/usr/libexec/auxkcload", paths)
        # Its six patch files are each in OWN_DELTAS, with what they hold, so none is a hit; without that list all
        # six are named. (This arm asked for six hits and had never run: it is skipped without the kit.)
        self.assertEqual([p for p in paths if p.endswith(".delta")], [])
        named = [h["path"] for h in v3_kit.apple_code_scan(kit, own_deltas={}) if h["path"].endswith(".delta")]
        self.assertEqual(len(named), 6, named)
        # our own machine tables name Apple's machines "Apple Inc.": that alone is not Apple's code
        self.assertFalse([p for p in paths if "NMXGPU" in p])
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertGreater(v3_kit.scan_main([kit]), 0)


def fake_signed_macho(ident, extra=b""):
    """A Mach-O header, an optional blob, and a code directory naming ident (version, flags, hash offset, ident offset)."""
    cd = b"\xfa\xde\x0c\x02" + (80).to_bytes(4, "big") + bytes(4) + bytes(4) + bytes(4) + (24).to_bytes(4, "big")
    return b"\xcf\xfa\xed\xfe" + bytes(60) + extra + cd + ident.encode() + b"\x00"


class NonBundleAppleMaterial(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="kitgate-files-")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def put(self, rel, data):
        path = os.path.join(self.tmp, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as fh:
            fh.write(data)
        return path

    def reasons(self):
        return {h["path"]: h["reason"] for h in v3_kit.apple_code_scan(self.tmp)}

    def test_a_dyld_shared_cache_is_found_by_name_and_by_magic(self):
        self.put("a/dyld_shared_cache_x86_64", b"anything at all")
        self.put("b/renamed.bin", b"dyld_v1  x86_64" + bytes(40))
        r = self.reasons()
        self.assertEqual(r["a/dyld_shared_cache_x86_64"], "Apple dyld shared cache")
        self.assertEqual(r["b/renamed.bin"], "Apple dyld shared cache")

    def test_a_macho_with_apples_build_stamp_is_found(self):
        self.put("tool", b"\xcf\xfa\xed\xfe" + bytes(20) + b"@(#)PROGRAM:auxkcload  PROJECT:kext_tools-1\x00")
        self.assertIn("build marker", self.reasons()["tool"])

    def test_a_macho_signed_with_an_apple_identifier_is_found(self):
        self.put("libexec/auxkcload", fake_signed_macho("com.apple.kernelmanagement.auxkcload"))
        self.assertIn("signed with Apple's identifier", self.reasons()["libexec/auxkcload"])

    def test_our_own_macho_passes_even_with_apples_machine_names_in_it(self):
        self.put("NMXGPU", b"\xcf\xfa\xed\xfe" + bytes(20) + b"Apple Inc.\x00MacBookPro6,2\x00Apple Inc.\x00")
        self.put("ours", fake_signed_macho("com.nullmoth.tool"))
        self.assertEqual(self.reasons(), {})

    def test_a_non_macho_file_that_mentions_apple_passes(self):
        self.put("README.md", b"Copyright 2026 Apple Inc. All rights reserved is quoted here\n")
        self.assertEqual(self.reasons(), {})

    def make_delta(self, rel, literal=b"LIT", changed=3):
        import bz2
        import struct
        ctrl = bz2.compress(struct.pack("<qqq", 10, 0, 0))
        diff = bz2.compress(bytes([1] * changed + [0] * (10 - changed)))
        extra = bz2.compress(literal)
        return self.put(rel, b"BSDIFF40" + struct.pack("<qqq", len(ctrl), len(diff), 10) + ctrl + diff + extra)

    def test_a_patch_file_is_listed_with_its_literal_bytes_and_a_clearance_removes_it(self):
        self.make_delta("kc/boot.delta", literal=b"12345", changed=4)
        hit = v3_kit.apple_code_scan(self.tmp)[0]
        self.assertEqual(hit["kind"], "delta")
        self.assertIn("5 literal bytes", hit["reason"])
        self.assertIn("4 of them changed", hit["reason"])
        self.assertEqual(v3_kit.apple_code_scan(self.tmp, own_deltas={"kc/boot.delta": "ours"}), [])

    def test_a_patch_file_does_not_stop_make_or_package_but_does_fail_the_gate(self):
        self.make_delta("kc/boot.delta")
        self.assertEqual(v3_kit.hard_hits(v3_kit.apple_code_scan(self.tmp)), [])
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(v3_kit.scan_main([self.tmp]), 1)

    def test_a_file_that_is_not_a_patch_but_is_named_delta_is_still_listed(self):
        self.put("x.delta", b"plain text")
        self.assertIn("not a bsdiff patch", self.reasons()["x.delta"])


class KitMakeRefusesAppleCode(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="kitgate-make-")
        self.f = t27.Fixture(self.tmp)

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def make_again(self):
        out = os.path.join(self.tmp, "kit2")
        with contextlib.redirect_stdout(io.StringIO()):
            v3_kit.make(self.f.ref_path, self.f.ref_kexts, out)
        return out

    def test_a_reference_with_apples_rtc_makes_a_kit_with_a_fetch_row_and_no_copy(self):
        info = os.path.join(self.f.ref_kexts, "AppleRTC.kext", "Contents", "Info.plist")
        t27.write(info, {"CFBundleIdentifier": "com.apple.driver.AppleRTC", "CFBundleExecutable": "AppleRTC"})
        out = self.make_again()
        self.assertFalse(os.path.exists(os.path.join(out, "Kexts", "AppleRTC.kext")))
        with open(os.path.join(out, "v3-kit.json")) as fh:
            m = json.load(fh)
        row = [r for r in m["apple_fetch"] if r["name"] == "AppleRTC.kext"][0]
        self.assertEqual(row["from"], "apple")
        self.assertIn("InstallAssistant", row["src"])
        self.assertIn("NMXRTC", row["fallback"])
        self.assertNotIn("AppleRTC.kext", [k["name"] for k in m["kexts"]])
        # The fixture kit holds only the kexts SPEC names, so other kept components are missing from it; what matters is
        # that AppleRTC is not among the dropped ones while its fetch row is there, and is once the row is gone.
        self.assertNotIn("AppleRTC.kext", v3_kit.check_kept(m))
        del m["apple_fetch"]
        # without its fetch row AppleRTC counts as dropped, unless the kept list records its replacement's proof
        with open(v3_kit.KEPT) as fh:
            kept = json.load(fh)
        unproved = dict(kept, replaced={k: v for k, v in kept["replaced"].items() if k != "AppleRTC.kext"})
        kp = os.path.join(self.tmp, "kept-unproved.json")
        with open(kp, "w") as fh:
            json.dump(unproved, fh)
        self.assertIn("AppleRTC.kext", v3_kit.check_kept(m, kp))
        self.assertNotIn("AppleRTC.kext", v3_kit.check_kept(m))
        self.assertEqual(v3_kit.apple_code_scan(out), [])

    def test_any_other_apple_kext_in_the_reference_still_makes_no_kit(self):
        info = os.path.join(self.f.ref_kexts, "Lilu.kext", "Contents", "Info.plist")
        t27.write(info, {"CFBundleIdentifier": "com.apple.driver.Planted", "CFBundleExecutable": "Lilu"})
        out = os.path.join(self.tmp, "kit2")
        with self.assertRaises(SystemExit) as caught:
            self.make_again()
        self.assertIn("Lilu.kext", str(caught.exception))
        self.assertIn("never shipped", str(caught.exception))
        self.assertFalse(os.path.exists(out))

    def test_a_kit_that_carries_a_copy_of_a_kext_it_lists_as_fetched_is_refused_on_load(self):
        out = self.make_again()
        with open(os.path.join(out, "v3-kit.json")) as fh:
            m = json.load(fh)
        m["apple_fetch"] = [{"name": "Lilu.kext", "from": "apple", "src": "x", "sha256": None}]
        with open(os.path.join(out, "v3-kit.json"), "w") as fh:
            json.dump(m, fh)
        with self.assertRaises(t27.v3_macos27.KitError):
            t27.v3_macos27.load_kit(out)

    def test_a_planted_apple_auxkcload_in_a_driver_package_is_refused_and_names_its_route(self):
        folder = os.path.join(self.tmp, "pkg")
        os.makedirs(os.path.join(folder, "payload", "usr", "libexec"))
        with open(os.path.join(folder, "install.sh"), "w") as fh:
            fh.write("#!/bin/sh\n")
        with open(os.path.join(folder, "payload", "usr", "libexec", "auxkcload"), "wb") as fh:
            fh.write(fake_signed_macho("com.apple.auxkcload"))
        out = self.make_again()
        with self.assertRaises(SystemExit) as caught:
            v3_kit.package(out, "driver", folder, "install.sh")
        self.assertIn("auxkcload", str(caught.exception))
        self.assertIn("fetch from", str(caught.exception))
        self.assertFalse(os.path.exists(os.path.join(out, "driver")))

    def test_the_route_table_names_every_apple_item_the_beta7_kit_carried(self):
        self.assertEqual(sorted(v3_kit.APPLE_ROUTES), ["*.delta", "AppleRTC.kext", "auxkcload", "dyld_shared_cache_x86_64"])
        for r in v3_kit.APPLE_ROUTES.values():
            self.assertTrue(r["src"] and r["path"] and r["proof"].startswith(("UNVERIFIED", "MEASURED")))

    def test_a_reference_with_our_own_rtc_makes_a_kit(self):
        out = self.make_again()
        self.assertTrue(os.path.isdir(os.path.join(out, "Kexts", "AppleRTC.kext")))
        self.assertEqual(v3_kit.apple_code_scan(out), [])

    def own_rtc_folder(self, ident="com.nullmoth.NMXRTC"):
        folder = os.path.join(self.tmp, "NMXRTC.kext")
        os.makedirs(os.path.join(folder, "Contents", "MacOS"))
        t27.write(os.path.join(folder, "Contents", "Info.plist"), {"CFBundleIdentifier": ident, "CFBundleExecutable": "NMXRTC"})
        with open(os.path.join(folder, "Contents", "MacOS", "NMXRTC"), "wb") as fh:
            fh.write(b"\0" * 64)
        return folder

    def make_with_flag(self, value):
        saved = os.environ.get("NMX_OWN_RTC")
        os.environ["NMX_OWN_RTC"] = value
        try:
            return self.make_again()
        finally:
            if saved is None:
                os.environ.pop("NMX_OWN_RTC", None)
            else:
                os.environ["NMX_OWN_RTC"] = saved

    def test_with_the_own_rtc_flag_the_kit_carries_nmxrtc_and_no_apple_rtc(self):
        info = os.path.join(self.f.ref_kexts, "AppleRTC.kext", "Contents", "Info.plist")
        t27.write(info, {"CFBundleIdentifier": "com.apple.driver.AppleRTC", "CFBundleExecutable": "AppleRTC"})   # the reference still has Apple's
        out = self.make_with_flag(self.own_rtc_folder())
        self.assertFalse(os.path.exists(os.path.join(out, "Kexts", "AppleRTC.kext")))
        self.assertTrue(os.path.isfile(os.path.join(out, "Kexts", "NMXRTC.kext", "Contents", "MacOS", "NMXRTC")))
        with open(os.path.join(out, "v3-kit.json")) as fh:
            names = [k["name"] for k in json.load(fh)["kexts"]]
        self.assertIn("NMXRTC.kext", names)
        self.assertNotIn("AppleRTC.kext", names)
        self.assertEqual(v3_kit.apple_code_scan(out), [])

    def with_default_dir(self, value):
        saved = os.environ.get("NMX_OWN_RTC_DEFAULT_DIR")
        os.environ["NMX_OWN_RTC_DEFAULT_DIR"] = value
        os.environ.pop("NMX_OWN_RTC", None)
        self.addCleanup(lambda: os.environ.__setitem__("NMX_OWN_RTC_DEFAULT_DIR", saved) if saved is not None
                        else os.environ.pop("NMX_OWN_RTC_DEFAULT_DIR", None))

    def test_a_built_nmxrtc_in_the_default_folder_is_carried_without_any_flag(self):
        info = os.path.join(self.f.ref_kexts, "AppleRTC.kext", "Contents", "Info.plist")
        t27.write(info, {"CFBundleIdentifier": "com.apple.driver.AppleRTC", "CFBundleExecutable": "AppleRTC"})
        self.with_default_dir(self.own_rtc_folder())
        out = self.make_again()
        self.assertTrue(os.path.isfile(os.path.join(out, "Kexts", "NMXRTC.kext", "Contents", "MacOS", "NMXRTC")))
        with open(os.path.join(out, "v3-kit.json")) as fh:
            m = json.load(fh)
        self.assertNotIn("AppleRTC.kext", [r["name"] for r in m.get("apple_fetch", [])])

    def test_a_kext_built_into_the_real_checkout_does_not_reach_a_pinned_test_kit(self):
        # control for the isolation: a valid kext planted where the real default folder is, the tests' pin in place
        info = os.path.join(self.f.ref_kexts, "AppleRTC.kext", "Contents", "Info.plist")
        t27.write(info, {"CFBundleIdentifier": "com.apple.driver.AppleRTC", "CFBundleExecutable": "AppleRTC"})
        planted = self.own_rtc_folder()
        saved = v3_kit.DEFAULT_OWN_RTC
        v3_kit.DEFAULT_OWN_RTC = planted
        self.addCleanup(lambda: setattr(v3_kit, "DEFAULT_OWN_RTC", saved))
        os.environ.pop("NMX_OWN_RTC", None)
        self.assertTrue(os.environ.get("NMX_OWN_RTC_DEFAULT_DIR"), "the module pin is missing")
        out = self.make_again()
        self.assertFalse(os.path.exists(os.path.join(out, "Kexts", "NMXRTC.kext")))
        # and with the pin removed the same planted folder IS picked (proves the plant is valid, so the absence above means something)
        saved_pin = os.environ.pop("NMX_OWN_RTC_DEFAULT_DIR")
        try:
            out2 = os.path.join(self.tmp, "kit-unpinned")
            with contextlib.redirect_stdout(io.StringIO()):
                v3_kit.make(self.f.ref_path, self.f.ref_kexts, out2)
        finally:
            os.environ["NMX_OWN_RTC_DEFAULT_DIR"] = saved_pin
        self.assertTrue(os.path.isdir(os.path.join(out2, "Kexts", "NMXRTC.kext")))

    def test_an_empty_default_folder_is_not_a_built_kext(self):
        self.with_default_dir(os.path.join(self.tmp, "empty-default"))
        os.makedirs(os.environ["NMX_OWN_RTC_DEFAULT_DIR"])
        self.assertIsNone(v3_kit.own_rtc_kext())

    def test_a_kit_made_with_no_nmxrtc_at_all_says_so_and_how_to_build_it(self):
        info = os.path.join(self.f.ref_kexts, "AppleRTC.kext", "Contents", "Info.plist")
        t27.write(info, {"CFBundleIdentifier": "com.apple.driver.AppleRTC", "CFBundleExecutable": "AppleRTC"})
        self.with_default_dir(os.path.join(self.tmp, "not-built"))
        out = os.path.join(self.tmp, "kit3")
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            v3_kit.make(self.f.ref_path, self.f.ref_kexts, out)
        self.assertIn("This kit has no RTC kext", buf.getvalue())
        self.assertIn("realmac27/kext/NMXRTC/build.sh", buf.getvalue())

    def test_without_the_flag_the_kit_is_as_before(self):
        out = self.make_again()
        self.assertTrue(os.path.isdir(os.path.join(out, "Kexts", "AppleRTC.kext")))
        self.assertFalse(os.path.exists(os.path.join(out, "Kexts", "NMXRTC.kext")))

    def test_the_flag_naming_something_that_is_not_a_built_kext_stops_the_make(self):
        with self.assertRaises(SystemExit) as caught:
            self.make_with_flag(os.path.join(self.tmp, "nothing"))
        self.assertIn("not a built NMXRTC.kext", str(caught.exception))
        self.assertFalse(os.path.exists(os.path.join(self.tmp, "kit2")))

    def test_the_flag_naming_a_kext_with_an_apple_identifier_stops_the_make(self):
        with self.assertRaises(SystemExit) as caught:
            self.make_with_flag(self.own_rtc_folder("com.apple.driver.AppleRTC"))
        self.assertIn("Apple code", str(caught.exception))

    def test_a_kext_fetched_from_apple_at_install_time_is_never_copied(self):
        saved = dict(v3_kit.FETCHED_FROM_APPLE)
        v3_kit.FETCHED_FROM_APPLE["AppleRTC.kext"] = "InstallAssistant"
        try:
            with self.assertRaises(SystemExit) as caught:
                self.make_again()
            self.assertIn("fetched from Apple", str(caught.exception))
        finally:
            v3_kit.FETCHED_FROM_APPLE.clear()
            v3_kit.FETCHED_FROM_APPLE.update(saved)

    def test_a_package_folder_with_apple_code_is_refused(self):
        folder = os.path.join(self.tmp, "pkg")
        os.makedirs(folder)
        open(os.path.join(folder, "install-system.sh"), "w").close()
        bundle(folder, "Extensions/Inner.kext", "com.apple.iokit.IOSurface")
        with self.assertRaises(SystemExit) as caught:
            v3_kit.package(self.f.kit_path, "system", folder, "install-system.sh")
        self.assertIn("Apple code", str(caught.exception))


class KeptComponents(unittest.TestCase):
    def manifest(self):
        with open(os.path.join(HERE, "kit", "v3-kit.json")) as fh:
            return json.load(fh)

    def test_the_kit_as_it_is_drops_nothing(self):
        self.assertEqual(v3_kit.check_kept(self.manifest()), [])

    def test_removing_a_kept_component_without_a_proof_line_fails(self):
        m = self.manifest()
        m["kexts"] = [k for k in m["kexts"] if k["name"] != "RealtekBluetoothFirmware.kext"]
        self.assertEqual(v3_kit.check_kept(m), ["RealtekBluetoothFirmware.kext"])

    def test_a_removed_component_with_a_proof_line_passes(self):
        m = self.manifest()
        m["may_27"] = [n for n in m["may_27"] if n != "AppleALC.kext"]
        m["caps"] = [c for c in m["caps"] if c["name"] != "AppleALC.kext"]
        self.assertEqual(v3_kit.check_kept(m), ["AppleALC.kext"])
        with tempfile.TemporaryDirectory() as t:
            path = os.path.join(t, "kept.json")
            with open(v3_kit.KEPT) as fh:
                kept = json.load(fh)
            kept["replaced"]["AppleALC.kext"] = "NMXAudio plays on the same machine (proof line)"
            with open(path, "w") as fh:
                json.dump(kept, fh)
            self.assertEqual(v3_kit.check_kept(m, path), [])

    def test_an_empty_proof_line_is_no_proof(self):
        m = self.manifest()
        m["known_27"] = [n for n in m["known_27"] if n != "AppleIGB.kext"]
        with tempfile.TemporaryDirectory() as t:
            path = os.path.join(t, "kept.json")
            with open(v3_kit.KEPT) as fh:
                kept = json.load(fh)
            kept["replaced"]["AppleIGB.kext"] = "  "
            with open(path, "w") as fh:
                json.dump(kept, fh)
            self.assertEqual(v3_kit.check_kept(m, path), ["AppleIGB.kext"])

    def test_every_component_of_the_old_kit_is_in_the_list(self):
        with open(v3_kit.KEPT) as fh:
            kept = json.load(fh)
        for name in ("AppleRTC.kext", "RealtekBluetoothFirmware.kext", "BlueToolFixup.kext", "VoodooPS2Controller.kext",
                     "AppleMCEReporterDisabler.kext", "AppleIGB.kext", "NootedRed.kext"):
            self.assertIn(name, kept["kept"])
        self.assertTrue(kept["replaced"]["NootedRed.kext"].strip())


class NootedRedIsNeverSelected(unittest.TestCase):
    """NootedRed is licence-excluded: policy strips it from every build, so a kit entry that keeps it on macOS 27
    selects nothing. The entry was removed from the kit's gfx_27 list."""

    def test_the_kit_graphics_list_names_no_excluded_kext(self):
        with open(os.path.join(HERE, "kit", "v3-kit.json")) as fh:
            m = json.load(fh)
        self.assertEqual(sorted(set(m["gfx_27"]) & set(policy.EXCLUDED_KEXTS)), [])
        self.assertEqual(m["gfx_27"], ["WhateverGreen.kext", "WhateverXe.kext"])

    def test_no_other_list_of_the_kit_names_an_excluded_kext(self):
        with open(os.path.join(HERE, "kit", "v3-kit.json")) as fh:
            names = v3_kit.manifest_names(json.load(fh))
        self.assertEqual(sorted(names & set(policy.EXCLUDED_KEXTS)), [])

    def test_a_build_that_selects_it_loses_it_before_any_kit_is_applied(self):
        t = tempfile.mkdtemp()
        try:
            path = os.path.join(t, "config.plist")
            os.makedirs(os.path.join(t, "Kexts", "NootedRed.kext", "Contents"))
            cfg = {"NVRAM": {"Add": {}, "Delete": {}},
                   "Kernel": {"Add": [{"BundlePath": "NootedRed.kext", "Enabled": True}], "Patch": [], "Quirks": {}},
                   "Booter": {"Quirks": {}, "MmioWhitelist": []}, "Misc": {}, "ACPI": {"Add": []},
                   "UEFI": {"Drivers": [], "Quirks": {}}, "PlatformInfo": {"Generic": {}}}
            t27.write(path, cfg)
            res = engine.BuildResult(ok=True, out_dir=t, macos_version="24.6.0", hardware={
                "Motherboard": {"Name": "Laptop", "Chipset": ""},
                "CPU": {"Manufacturer": "AMD", "Processor Name": "AMD Ryzen 7 5800H", "Codename": "Cezanne"}, "GPU": {}})
            policy.apply(path, res, engine.Policy())
            self.assertEqual([k["BundlePath"] for k in t27.read(path)["Kernel"]["Add"] if k["BundlePath"] == "NootedRed.kext"], [])
            self.assertFalse(os.path.exists(os.path.join(t, "Kexts", "NootedRed.kext")))
        finally:
            shutil.rmtree(t, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()


class ReleasePathsCallTheGate(unittest.TestCase):
    def test_the_windows_package_step_refuses_a_candidate_with_apple_code(self):
        sys.path[0:0] = [os.path.join(HERE, "tools", g) for g in ("build", "check", "corpus")]
        import windows_release
        t = tempfile.mkdtemp(prefix="kitgate-win-")
        try:
            root = os.path.join(t, "1401")
            os.makedirs(root)
            windows_release.refuse_apple_code(root)   # clean: no error
            bundle(root, "Inner.kext", "com.apple.iokit.IOSurface")
            with self.assertRaises(RuntimeError) as caught:
                windows_release.refuse_apple_code(root)
            self.assertIn("Apple code", str(caught.exception))
        finally:
            shutil.rmtree(t, ignore_errors=True)

    def test_package_calls_the_gate_before_anything_else(self):
        with open(os.path.join(HERE, "tools", "build", "windows_release.py")) as fh:
            body = fh.read().split("def package(args):", 1)[1]
        self.assertLess(body.index("refuse_apple_code(root)"), body.index("evidence = "))

    def test_the_mac_app_build_runs_the_gate_before_it_reports_done(self):
        with open(os.path.join(HERE, "mac", "build.sh")) as fh:
            text = fh.read()
        self.assertLess(text.index("v3_kit.py scan"), text.index('echo "built $APP'))


class DeltaLiterals(NonBundleAppleMaterial):
    def test_literals_holding_an_apple_macho_make_the_patch_a_hard_hit(self):
        self.make_delta("kc/x.delta", literal=b"\xcf\xfa\xed\xfe\x07\x00\x00\x01" + bytes(40))
        hit = v3_kit.apple_code_scan(self.tmp)[0]
        self.assertEqual(hit["kind"], "apple")
        self.assertIn("Mach-O header", hit["reason"])
        self.assertTrue(v3_kit.hard_hits([hit]))

    def test_literals_with_apples_build_stamp_or_signature_are_hard_hits(self):
        self.make_delta("a.delta", literal=b"xx@(#)PROGRAM:kextcache")
        self.make_delta("b.delta", literal=fake_signed_macho("com.apple.driver.X"))
        self.assertEqual(sorted(h["kind"] for h in v3_kit.apple_code_scan(self.tmp)), ["apple", "apple"])

    def test_link_data_that_only_lists_apple_identifiers_stays_a_soft_hit(self):
        self.make_delta("kc/p.delta", literal=b"<key>CFBundleIdentifier</key><string>com.apple.driver.AppleRTC</string>")
        self.assertEqual(v3_kit.apple_code_scan(self.tmp)[0]["kind"], "delta")
