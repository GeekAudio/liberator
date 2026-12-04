"""p1401/apple_volume.py: AppleHDA.kext from the user's own Apple-installed volume. Fake volume trees; the signature check is
a stand-in that reads a marker file, so nothing needs codesign or a real Mac."""
import json
import os
import plistlib
import tempfile
import unittest

from p1401 import apple_volume as av
from p1401 import fetch_apple as fa


def volume(root, name, version=None, build="24H241", kext=True, signed=True):
    v = os.path.join(root, name)
    os.makedirs(os.path.join(v, "System/Library/CoreServices"))
    if version:
        with open(os.path.join(v, av.SYSTEM_VERSION), "wb") as fh:
            plistlib.dump({"ProductVersion": version, "ProductBuildVersion": build}, fh)
    if kext:
        k = os.path.join(v, av.EXTENSIONS, av.KEXT, "Contents/MacOS")
        os.makedirs(k)
        open(os.path.join(k, "AppleHDA"), "wb").write(b"\xcf\xfa" * 50)
        open(os.path.join(v, av.EXTENSIONS, av.KEXT, "Contents/Info.plist"), "w").write("<plist/>")
        open(os.path.join(v, av.EXTENSIONS, av.KEXT, "signed.marker" if signed else "unsigned.marker"), "w").write("x")
    return v


def fake_signature(path):
    return "ok" if os.path.exists(os.path.join(path, "signed.marker")) else "failed"


def sealed(vol):
    return "sealed"


def seals(**by_name):
    return lambda vol: by_name.get(os.path.basename(vol), "unsealed")


class Scan(unittest.TestCase):
    def test_a_sealed_sequoia_volume_is_found_and_copied_not_moved(self):
        with tempfile.TemporaryDirectory() as d, tempfile.TemporaryDirectory() as out:
            volume(d, "Macintosh HD", "15.7.3", "24G419", signed=False)     # system kexts are not signed one by one
            row, rows = av.find_source((d,), fake_signature, sealed)
            self.assertEqual(row["state"], "usable")
            target = av.copy_kext(row, out, fake_signature)
            self.assertTrue(os.path.exists(os.path.join(target, "Contents/MacOS/AppleHDA")))
            self.assertTrue(os.path.exists(os.path.join(row["kext"], "Contents/MacOS/AppleHDA")), "the source stays")
            rec = json.load(open(os.path.join(out, av.RECORD)))
            self.assertEqual((rec["product_version"], rec["build"], rec["seal"]), ("15.7.3", "24G419", "sealed"))
            self.assertTrue(rec["source_volume"].endswith("Macintosh HD"))
            with self.assertRaises(OSError):
                av.copy_kext(row, out, fake_signature)       # never overwrites

    def test_a_sealed_volume_is_accepted_whether_or_not_the_file_is_signed(self):
        with tempfile.TemporaryDirectory() as d:
            volume(d, "S", "15.7.3", signed=True)
            volume(d, "U", "15.7.3", signed=False)
            _, rows = av.find_source((d,), fake_signature, sealed)
            self.assertEqual([r["state"] for r in rows], ["usable", "usable"])
            self.assertEqual(sorted(r["signature"] for r in rows), ["failed", "ok"])

    def test_an_unsealed_volume_is_refused_even_with_a_signed_kext(self):
        with tempfile.TemporaryDirectory() as d:
            volume(d, "Loose", "15.7.3", signed=True)
            row, rows = av.find_source((d,), fake_signature, seals(Loose="unsealed"))
            self.assertIsNone(row)
            self.assertEqual(rows[0]["state"], "unsealed")

    def test_a_broken_or_unknown_seal_is_refused(self):
        with tempfile.TemporaryDirectory() as d:
            volume(d, "B", "15.7.3")
            volume(d, "Q", "15.7.3")
            row, rows = av.find_source((d,), fake_signature, seals(B="broken", Q="unknown"))
            self.assertIsNone(row)
            self.assertEqual(sorted(r["state"] for r in rows), ["broken seal", "seal unknown"])

    def test_a_wrong_version_is_refused(self):
        with tempfile.TemporaryDirectory() as d:
            volume(d, "Old", "14.8.9")
            volume(d, "Beta", "27.2")
            row, rows = av.find_source((d,), fake_signature, sealed)
            self.assertIsNone(row)
            self.assertEqual(sorted(r["state"] for r in rows), ["wrong version", "wrong version"])

    def test_a_volume_without_a_version_or_without_the_kext_is_skipped(self):
        with tempfile.TemporaryDirectory() as d:
            volume(d, "NoVer", None)
            volume(d, "NoKext", "26.7.1", kext=False)
            row, rows = av.find_source((d,), fake_signature, sealed)
            self.assertIsNone(row)
            self.assertEqual(sorted(r["state"] for r in rows), ["no kext", "no version"])

    def test_the_newest_macos_wins(self):
        with tempfile.TemporaryDirectory() as d:
            volume(d, "A", "15.7.3")
            volume(d, "B", "26.7.1")
            row, _ = av.find_source((d,), fake_signature, sealed)
            self.assertEqual(row["version"], "26.7.1")

    def test_the_seal_state_is_read_from_diskutil_output(self):
        for value, want in (("Yes", "sealed"), ("No", "unsealed"), ("Broken", "broken"), (True, "sealed"), (False, "unsealed"), ("???", "unknown")):
            self.assertEqual(av.parse_seal({"Sealed": value}), want)
        self.assertEqual(av.parse_seal({}), "unknown")        # a missing key is unknown, never sealed

        class R:
            returncode = 0
            stdout = plistlib.dumps({"Sealed": "Yes"})
        self.assertEqual(av.seal_state("/x", run=lambda *a, **k: R()), "sealed")

        class Bad:
            returncode = 1
            stdout = b""
        self.assertEqual(av.seal_state("/x", run=lambda *a, **k: Bad()), "unknown")


class Plan(unittest.TestCase):
    def test_no_volume_falls_back_to_today_s_path_and_says_so(self):
        with tempfile.TemporaryDirectory() as d:
            volume(d, "Win", "14.8.9")
            p = av.plan("applealc", True, roots=(d,), signature=fake_signature, seal=sealed)
            self.assertEqual(p["applehda"], "current-path")
            self.assertIn("current audio path is used unchanged", p["log"])
            self.assertIn("wrong version", p["log"])
        p = av.plan("applealc", True, roots=("/nonexistent-volumes-root",), signature=fake_signature, seal=sealed)
        self.assertEqual(p["applehda"], "current-path")
        self.assertIn("unchanged", p["log"])

    def test_the_flag_off_and_other_audio_choices_change_nothing(self):
        with tempfile.TemporaryDirectory() as d:
            volume(d, "A", "15.7.3")
            self.assertEqual(av.plan("applealc", False, roots=(d,), signature=fake_signature, seal=sealed), {"applehda": "current-path"})
            self.assertEqual(av.plan("voodoohda", True, roots=(d,), signature=fake_signature, seal=sealed), {"applehda": None})

    def test_a_found_volume_is_planned_with_its_build(self):
        with tempfile.TemporaryDirectory() as d:
            volume(d, "A", "15.7.3", "24G419")
            p = fa.audio_plan("applealc", True, roots=(d,), signature=fake_signature, seal=sealed)
            self.assertEqual((p["applehda"], p["version"], p["build"]), ("own-volume", "15.7.3", "24G419"))


class Wired(unittest.TestCase):
    REAL = {"Sealed": "Broken", "APFSSnapshot": True, "APFSSnapshotName": "com.apple.os.update-0123456789ABCDEF",
            "FilesystemType": "apfs", "VolumeName": "Macintosh HD"}

    def test_the_real_diskutil_shape_with_a_broken_seal_is_refused_with_the_plain_line(self):
        class R:
            returncode = 0
            stdout = plistlib.dumps(Wired.REAL)
        self.assertEqual(av.seal_state("/", run=lambda *a, **k: R()), "broken")
        with tempfile.TemporaryDirectory() as d:
            volume(d, "Macintosh HD", "15.7.3")
            row, rows = av.find_source((d,), fake_signature, lambda v: av.seal_state(v, run=lambda *a, **k: R()))
            self.assertIsNone(row)
            note = av.no_source_note(rows)
            self.assertIn("this volume's Apple seal is broken (modified system), so its AppleHDA can't be proven to be Apple's; "
                          "using today's audio path", note)

    def test_flag_off_the_engine_adds_nothing_and_the_plan_is_identical(self):
        from p1401 import engine
        for audio in ("applealc", "voodoohda"):
            notes = ["kept"]
            self.assertIsNone(engine._apple_hda_source(engine.Policy(tahoe_audio=audio), notes))
            self.assertEqual(notes, ["kept"])
        self.assertFalse(engine.Policy().apple_audio_from_apple)
        notes = []
        self.assertIsNone(engine._apple_hda_source(engine.Policy(tahoe_audio="voodoohda", apple_audio_from_apple=True), notes))
        self.assertEqual(notes, [])
        src = open(engine.__file__).read()
        self.assertEqual(src.count("h.apple_hda = _apple_hda_source(h.policy, h.notices)"), 1)

    def test_flag_on_with_no_volume_says_so_and_keeps_the_current_path(self):
        from unittest import mock
        from p1401 import engine
        with mock.patch.object(av, "scan", return_value=[]):
            notes = []
            plan = engine._apple_hda_source(engine.Policy(tahoe_audio="applealc", apple_audio_from_apple=True), notes)
        self.assertEqual(plan["applehda"], "current-path")
        self.assertIn("unchanged", notes[0])


if __name__ == "__main__":
    unittest.main()
