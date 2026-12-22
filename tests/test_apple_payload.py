"""p1401/apple_payload.py: the file list of a legacy component resolved against the user's own sealed older volume (plan only)."""
import os
import plistlib
import tempfile
import unittest

from p1401 import apple_payload as ap


def vol(root, name, version, files=()):
    v = os.path.join(root, name)
    os.makedirs(os.path.join(v, "System/Library/CoreServices"))
    with open(os.path.join(v, "System/Library/CoreServices/SystemVersion.plist"), "wb") as fh:
        plistlib.dump({"ProductVersion": version, "ProductBuildVersion": "X"}, fh)
    for f in files:
        os.makedirs(os.path.join(v, f), exist_ok=True)
    return v


class Resolve(unittest.TestCase):
    def test_a_sealed_macos_13_volume_lists_what_it_holds_and_what_is_missing(self):
        with tempfile.TemporaryDirectory() as d:
            files = ap.COMPONENTS["broadcom-wifi-legacy"]["files"]
            vol(d, "Ventura", "13.7.8", files[:2])
            r = ap.resolve("broadcom-wifi-legacy", (d,), lambda v: "sealed")
            self.assertEqual(r["present"], files[:2])
            self.assertEqual(r["missing"], files[2:])
            self.assertEqual((r["version"], os.path.basename(r["volume"])), ("13.7.8", "Ventura"))

    def test_no_copy_is_made_anywhere(self):
        with tempfile.TemporaryDirectory() as d:
            vol(d, "V", "11.7.10", ap.COMPONENTS["kepler-graphics"]["files"])
            before = sorted(os.listdir(d))
            ap.resolve("kepler-graphics", (d,), lambda v: "sealed")
            self.assertEqual(sorted(os.listdir(d)), before)

    def test_a_broken_unsealed_or_wrong_version_volume_is_refused_and_said(self):
        with tempfile.TemporaryDirectory() as d:
            vol(d, "Patched", "13.7.8")
            vol(d, "Loose", "13.7.8")
            vol(d, "Sonoma", "14.8.9")
            seals = {"Patched": "broken", "Loose": "unsealed"}
            r = ap.resolve("broadcom-wifi-legacy", (d,), lambda v: seals.get(os.path.basename(v), "sealed"))
            self.assertIsNone(r["volume"])
            text = "; ".join(r["looked"])
            self.assertIn("Apple seal is broken (modified system)", text)
            self.assertIn("seal unsealed", text)
            self.assertIn("macOS 14.8.9, not 13", text)

    def test_the_newest_sealed_volume_of_the_major_wins(self):
        with tempfile.TemporaryDirectory() as d:
            vol(d, "A", "11.6.1")
            vol(d, "B", "11.7.10")
            r = ap.resolve("ivy-bridge-graphics", (d,), lambda v: "sealed")
            self.assertEqual(r["version"], "11.7.10")

    def test_an_unknown_component_is_an_error_and_the_names_are_marked_unverified(self):
        with self.assertRaises(KeyError):
            ap.resolve("nope")
        self.assertIn("UNVERIFIED", open(ap.__file__).read())


if __name__ == "__main__":
    unittest.main()
