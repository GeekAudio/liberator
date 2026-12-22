"""How a build uses the kit's apple_fetch rows (p1401/v3_macos27.apply): the copy fetched from Apple is checked again and
put in the EFI, the fallback kext stands in when there is none, and a row with neither stops the build.

Fixtures only: the signature check is replaced, the Mach-O bytes are built here.
"""
import json
import os
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path[0:0] = [os.path.join(os.path.dirname(HERE), "tools", g) for g in ("build", "check", "corpus")]
import test_v3_macos27 as t27  # noqa: E402
import test_apple_fetch as taf  # noqa: E402
import v3_kit  # noqa: E402
from p1401 import v3_macos27  # noqa: E402
from p1401 import apple_fetch as af  # noqa: E402

ROW = {"name": "AppleRTC.kext", "from": "apple", "src": "the macOS 26 installer", "fallback": "NMXRTC", "sha256": None,
       "fallback_kext": "NMXRTC.kext", "executable": "Contents/MacOS/AppleRTC", "min_kernel": "27.0.0", "max_kernel": "",
       "when": "always", "position": "end"}


def signed(ok=True):
    return lambda path: (ok, "" if ok else "not signed by Apple")


class ApplyAppleFetch(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="applyfetch-")
        self.f = t27.Fixture(self.tmp)
        self.kp = self.f.kit_path
        self.mpath = os.path.join(self.kp, "v3-kit.json")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def kit_with_row(self, fallback_in_kit=True, row=None):
        """The fixture kit with its AppleRTC replaced by an apple_fetch row (and NMXRTC as the fallback kext)."""
        with open(self.mpath) as fh:
            m = json.load(fh)
        m["kexts"] = [k for k in m["kexts"] if k["name"] != "AppleRTC.kext"]
        shutil.rmtree(os.path.join(self.kp, "Kexts", "AppleRTC.kext"))
        if fallback_in_kit:
            t27.kext(os.path.join(self.kp, "Kexts"), "NMXRTC.kext")
            m["kexts"].append({"name": "NMXRTC.kext", "when": "always", "position": "end", "executable": "Contents/MacOS/NMXRTC",
                               "min_kernel": "27.0.0", "max_kernel": ""})
        m["apple_fetch"] = [row or ROW]
        with open(self.mpath, "w") as fh:
            json.dump(m, fh)
        kit = v3_macos27.load_kit(self.kp)
        kit["_path"] = self.kp
        return kit

    def fetched(self, body=taf.THIN_X86):
        d = os.path.join(self.tmp, "fetched")
        taf.make_kext(d, body)
        return os.path.join(d, "System", "Library", "Extensions")

    def names_in_efi(self):
        cfg = t27.read(os.path.join(self.f.efi, "EFI", "OC", "config.plist"))
        return [e["BundlePath"] for e in cfg["Kernel"]["Add"] if e.get("Enabled")]

    def test_a_copy_fetched_from_apple_goes_in_the_efi_and_the_fallback_is_left_out(self):
        kit = self.kit_with_row()
        changes = v3_macos27.apply(self.f.efi, kit, [], self.f.report, apple_dir=self.fetched(), apple_verify=signed())
        self.assertIn({"v3": "from apple", "kext": "AppleRTC.kext"}, changes)
        self.assertIn({"v3": "fallback left out", "kext": "NMXRTC.kext"}, changes)
        names = self.names_in_efi()
        self.assertIn("AppleRTC.kext", names)
        self.assertNotIn("NMXRTC.kext", names)
        self.assertTrue(os.path.isfile(os.path.join(self.f.efi_kexts, "AppleRTC.kext", "Contents", "MacOS", "AppleRTC")))
        self.assertFalse(os.path.exists(os.path.join(self.f.efi_kexts, "NMXRTC.kext")))

    def test_with_no_fetched_copy_the_fallback_kext_stands_in_and_the_build_says_so(self):
        kit = self.kit_with_row()
        changes = v3_macos27.apply(self.f.efi, kit, [], self.f.report, apple_dir=os.path.join(self.tmp, "nothing"))
        self.assertTrue(any(c.get("v3") == "apple fetch missing, fallback used" and c["fallback"] == "NMXRTC.kext" for c in changes))
        names = self.names_in_efi()
        self.assertIn("NMXRTC.kext", names)
        self.assertNotIn("AppleRTC.kext", names)

    def test_with_neither_a_copy_nor_a_fallback_the_build_stops_and_names_the_fetch_command(self):
        row = dict(ROW, fallback_kext=None)
        kit = self.kit_with_row(fallback_in_kit=False, row=row)
        with self.assertRaises(v3_macos27.KitError) as caught:
            v3_macos27.apply(self.f.efi, kit, [], self.f.report, apple_dir=os.path.join(self.tmp, "nothing"))
        self.assertIn("p1401.apple_fetch", str(caught.exception))
        self.assertIn("NMX_APPLE_FETCHED", str(caught.exception))

    def test_a_fetched_copy_with_no_x86_64_code_is_refused_and_not_replaced_by_the_fallback(self):
        kit = self.kit_with_row()
        with self.assertRaises(v3_macos27.KitError) as caught:
            v3_macos27.apply(self.f.efi, kit, [], self.f.report, apple_dir=self.fetched(taf.THIN_ARM), apple_verify=signed())
        self.assertIn("arch", str(caught.exception))

    def test_a_fetched_copy_not_signed_by_apple_is_refused(self):
        kit = self.kit_with_row()
        with self.assertRaises(v3_macos27.KitError) as caught:
            v3_macos27.apply(self.f.efi, kit, [], self.f.report, apple_dir=self.fetched(), apple_verify=signed(False))
        self.assertIn("signature", str(caught.exception))

    def test_a_kit_without_apple_fetch_rows_builds_as_before(self):
        changes = v3_macos27.apply(self.f.efi, self.f.kit, [], self.f.report)
        self.assertFalse([c for c in changes if c.get("v3") in ("from apple", "fallback left out")])

    def test_a_kit_made_with_our_own_rtc_carries_nmxrtc_and_no_fetch_row_for_apples_copy(self):
        own = os.path.join(self.tmp, "own", "NMXRTC.kext")
        t27.kext(os.path.dirname(own), "NMXRTC.kext")
        os.makedirs(os.path.join(own, "Contents", "MacOS"), exist_ok=True)
        out = os.path.join(self.tmp, "kit-own")
        saved = os.environ.get("NMX_OWN_RTC")
        os.environ["NMX_OWN_RTC"] = own
        try:
            import contextlib
            import io
            with contextlib.redirect_stdout(io.StringIO()):
                v3_kit.make(self.f.ref_path, self.f.ref_kexts, out)
        finally:
            os.environ.pop("NMX_OWN_RTC", None) if saved is None else os.environ.update(NMX_OWN_RTC=saved)
        with open(os.path.join(out, "v3-kit.json")) as fh:
            m = json.load(fh)
        self.assertIn("NMXRTC.kext", [k["name"] for k in m["kexts"]])
        # Apple's AppleRTC cannot be fetched or relinked on Intel macOS 26 (measured), so the kit holds no row for it
        self.assertNotIn("AppleRTC.kext", [r["name"] for r in m.get("apple_fetch", [])])
        self.assertFalse(os.path.exists(os.path.join(out, "Kexts", "AppleRTC.kext")))


class UnavailableRtc(unittest.TestCase):
    def test_apple_rtc_is_not_fetched_by_default_and_no_catalog_or_download_is_touched(self):
        def never(*a, **k):
            raise AssertionError("the catalog or the download was used")
        r = af.fetch_item("AppleRTC.kext", "/w", "/d", latest=never, download=never)
        self.assertEqual((r["ok"], r["step"]), (False, "unavailable"))
        self.assertIn("kc_fileset", r["why"])
        self.assertIn("NMXRTC", r["fallback"])

    def test_with_the_default_fetch_and_no_stand_in_the_build_says_to_build_nmxrtc_not_to_fetch(self):
        row = dict(ROW, fallback_kext=None)
        kit = {"kexts": [], "apple_fetch": [row]}
        with self.assertRaises(v3_macos27.KitError) as caught:
            v3_macos27.fetch_missing(kit, "/Volumes/Scratch/a", "/Volumes/Scratch/w", [])
        self.assertIn("NMXRTC.kext", str(caught.exception))
        self.assertIn("NMX_OWN_RTC", str(caught.exception))
        self.assertNotIn("--live AppleRTC.kext", str(caught.exception))

    def test_an_explicit_major_still_runs_for_research(self):
        called = []
        af.fetch_item("AppleRTC.kext", "/w", "/d", majors=(26,), latest=lambda m: called.append(m) or (_ for _ in ()).throw(af.fullinstaller.FullInstallerError("x")))
        self.assertEqual(called, [26])


class FetchBeforeBuild(ApplyAppleFetch):
    """v3_macos27.fetch_missing: every apple_fetch row is fetched before the build runs."""

    def test_a_missing_row_is_fetched_into_the_folder_and_the_build_then_uses_it(self):
        kit = self.kit_with_row()
        dest = os.path.join(self.tmp, "apple")
        asked = []

        def fetch(item, work, d):
            asked.append((item, work, d))
            taf.make_kext(os.path.join(self.tmp, "src"), taf.THIN_X86)
            shutil.copytree(os.path.join(self.tmp, "src", "System", "Library", "Extensions", item), os.path.join(d, item))
            return {"ok": True, "major": 26, "sha256": "0" * 64}
        notes = []
        got = v3_macos27.fetch_missing(kit, dest, "/Volumes/Scratch/w", notes, fetch=fetch)
        self.assertEqual(asked, [("AppleRTC.kext", "/Volumes/Scratch/w", dest)])
        self.assertEqual(got, dest)
        self.assertTrue(any(n.startswith("OK AppleRTC.kext") for n in notes), notes)
        changes = v3_macos27.apply(self.f.efi, kit, [], self.f.report, apple_dir=got, apple_verify=signed())
        self.assertIn({"v3": "from apple", "kext": "AppleRTC.kext"}, changes)

    def test_a_row_already_fetched_is_not_fetched_again(self):
        kit = self.kit_with_row()
        d = self.fetched()
        called = []
        v3_macos27.fetch_missing(kit, d, "/Volumes/Scratch/w", [], fetch=lambda *a: called.append(a))
        self.assertEqual(called, [])

    def test_a_failed_fetch_with_the_fallback_in_the_kit_goes_on_and_says_so(self):
        kit = self.kit_with_row()
        notes = []
        bad = lambda item, w, d: {"ok": False, "step": "arch", "why": "arm64 only", "fallback": "NMXRTC.kext"}  # noqa: E731
        v3_macos27.fetch_missing(kit, os.path.join(self.tmp, "a"), "/Volumes/Scratch/w", notes, fetch=bad)
        self.assertTrue(any("NMXRTC.kext is used instead" in n and "arm64 only" in n for n in notes), notes)

    def test_a_failed_fetch_with_no_fallback_stops_the_build_with_the_fetch_command(self):
        kit = self.kit_with_row(fallback_in_kit=False, row=dict(ROW, fallback_kext=None))
        bad = lambda item, w, d: {"ok": False, "step": "download", "why": "offline", "fallback": None}  # noqa: E731
        with self.assertRaises(v3_macos27.KitError) as caught:
            v3_macos27.fetch_missing(kit, os.path.join(self.tmp, "a"), "/Volumes/Scratch/w", [], fetch=bad)
        self.assertIn("python3 -m p1401.apple_fetch --live AppleRTC.kext", str(caught.exception))
        self.assertIn("offline", str(caught.exception))

    def test_no_folder_set_and_no_fallback_stops_naming_the_two_settings(self):
        kit = self.kit_with_row(fallback_in_kit=False, row=dict(ROW, fallback_kext=None))
        saved = {k: os.environ.pop(k, None) for k in ("NMX_APPLE_FETCHED", "NMX_APPLE_WORK")}
        try:
            with self.assertRaises(v3_macos27.KitError) as caught:
                v3_macos27.fetch_missing(kit, "", "", [], fetch=lambda *a: self.fail("must not fetch"))
        finally:
            for k, v in saved.items():
                if v is not None:
                    os.environ[k] = v
        self.assertIn("NMX_APPLE_FETCHED", str(caught.exception))
        self.assertIn("NMX_APPLE_WORK", str(caught.exception))

    def test_a_kit_without_rows_fetches_nothing(self):
        self.assertEqual(v3_macos27.fetch_missing(dict(self.f.kit, apple_fetch=[]), "x", "y", [], fetch=lambda *a: self.fail("fetched")), "x")


if __name__ == "__main__":
    unittest.main()
