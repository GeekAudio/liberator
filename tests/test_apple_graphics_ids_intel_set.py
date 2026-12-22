"""Golden Gate's apple_graphics_ids reads 1401's Intel HD 4000 / Haswell / Broadwell set in /Library/Extensions.

The set (driver repo package/inteligpu) installs Apple's macOS 12 accelerators under /Library/Extensions, not /System, so
a Tahoe that has the set but has not restarted since (accelerated_ids sees nothing yet) must still stage on the apple
path. Runs the real apple_graphics_ids out of mac/Resources/nullmoth-golden-gate.sh in bash with DRVROOT standing for /.
GG_SCRIPT runs another copy of the script (a mutant, to show the arms fail without the change).
"""
import os
import pathlib
import plistlib
import subprocess
import tempfile
import unittest

SCRIPT = pathlib.Path(os.environ.get("GG_SCRIPT", pathlib.Path(__file__).resolve().parents[1] / "mac/Resources/nullmoth-golden-gate.sh"))
TEXT = SCRIPT.read_text()


def cut(name):
    a = TEXT.index(f"\n{name}() ") + 1
    first = TEXT[a:].split("\n", 1)[0]
    end = TEXT.index("\n", a) + 1 if "; }" in first else TEXT.index("\n}\n", a) + 3
    return TEXT[a:end]


def kext(root, folder, name, match):
    c = pathlib.Path(root, folder, name, "Contents")
    c.mkdir(parents=True, exist_ok=True)
    pers = {"Accel": {"IOPCIClassMatch": "0x03000000&0xff000000", "IOPCIPrimaryMatch": match}} if match else {}
    with open(c / "Info.plist", "wb") as f:
        plistlib.dump({"CFBundleIdentifier": "com.apple.driver." + name[:-5], "IOKitPersonalities": pers}, f)


def ids(root):
    prog = f'set -u\nDRVROOT={root}\n' + cut("apple_graphics_ids") + "apple_graphics_ids\n"
    r = subprocess.run(["/bin/bash", "-c", prog], capture_output=True, text=True, timeout=30)
    return r.returncode, r.stdout.split(), r.stderr


class IntelSet(unittest.TestCase):
    def test_the_sets_broadwell_accelerator_in_library_extensions_is_read(self):
        with tempfile.TemporaryDirectory() as td:
            kext(td, "Library/Extensions", "AppleIntelBDWGraphics.kext", "0x16168086 0x16268086")
            rc, out, err = ids(td)
            self.assertEqual(rc, 0, err)
            self.assertEqual(out, ["8086:1616", "8086:1626"])

    def test_tahoes_own_system_drivers_are_still_read(self):
        with tempfile.TemporaryDirectory() as td:
            kext(td, "System/Library/Extensions", "AppleIntelKBLGraphics.kext", "0x59168086")
            rc, out, err = ids(td)
            self.assertEqual(out, ["8086:5916"], err)

    def test_NEG_without_the_set_nothing_intel_is_reported(self):
        with tempfile.TemporaryDirectory() as td:
            pathlib.Path(td, "Library/Extensions").mkdir(parents=True)
            rc, out, err = ids(td)
            self.assertEqual((rc, out), (0, []), err)

    def test_NEG_an_intel_kext_that_is_not_graphics_does_not_count(self):
        with tempfile.TemporaryDirectory() as td:
            kext(td, "Library/Extensions", "AppleIntelCPUPowerManagement.kext", "0x01048086")
            rc, out, err = ids(td)
            self.assertEqual(out, [], err)


class IntelSetIdsMatchTheApp(unittest.TestCase):
    def test_golden_gate_and_the_mac_app_name_the_same_intel_set_ids(self):
        import re  # noqa: PLC0415
        swift = (pathlib.Path(__file__).resolve().parents[1] / "mac/Sources/App+Scan.swift").read_text()
        app = sorted(re.findall(r'"([0-9A-F]{4})"', re.search(r"intelLegacyIds: Set<String> = \[([^\]]*)\]", swift).group(1)))
        gg = re.search(r'\nINTEL_SET_IDS="([^"]*)"', TEXT).group(1).split()
        self.assertEqual(len(app), 36)
        self.assertEqual(sorted(gg), app)


if __name__ == "__main__":
    unittest.main()
