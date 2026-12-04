"""NullMothMCEOff.kext: our own Info.plist-only replacement for AppleMCEReporterDisabler, and the config rule for it."""
import os
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from p1401 import engine, own_mce, policy  # noqa: E402

TREE = os.path.join(HERE, "vendor", "nullmoth-mce-off", own_mce.NAME, "Contents", "Info.plist")


def build(kexts, cpu, boot_args="", product="MacBookPro16,2"):
    t = tempfile.mkdtemp()
    path = os.path.join(t, "config.plist")
    for k in kexts:
        os.makedirs(os.path.join(t, "Kexts", k, "Contents"), exist_ok=True)
    cfg = {"NVRAM": {"Add": {policy.BOOT: {"boot-args": boot_args}}, "Delete": {}},
           "Kernel": {"Add": [{"BundlePath": k, "Enabled": True} for k in kexts], "Patch": [], "Quirks": {}},
           "Booter": {"Quirks": {}, "MmioWhitelist": []}, "Misc": {}, "ACPI": {"Add": []},
           "UEFI": {"Drivers": [], "Quirks": {}}, "PlatformInfo": {"Generic": {"SystemProductName": product}}}
    with open(path, "wb") as fh:
        plistlib.dump(cfg, fh)
    res = engine.BuildResult(ok=True, out_dir=t, macos_version="24.6.0", hardware={
        "Motherboard": {"Name": "Desktop", "Chipset": ""}, "CPU": cpu, "GPU": {}})
    changes = policy.apply(path, res, engine.Policy())
    with open(path, "rb") as fh:
        added = {k["BundlePath"]: k for k in plistlib.load(fh)["Kernel"]["Add"]}
    return t, added, sorted(os.listdir(os.path.join(t, "Kexts"))), [c["rule"] for c in changes]


AMD = {"Manufacturer": "AMD", "Processor Name": "AMD Ryzen 7 5800H", "Codename": "Cezanne"}
INTEL = {"Manufacturer": "Intel", "Processor Name": "Intel Core i7-9750H", "Codename": "Coffee Lake"}


class TheKext(unittest.TestCase):
    def test_the_kext_has_an_info_plist_and_no_code(self):
        t = tempfile.mkdtemp()
        try:
            own_mce.write(t)
            root = os.path.join(t, own_mce.NAME)
            self.assertEqual(os.listdir(os.path.join(root, "Contents")), ["Info.plist"])
            with open(os.path.join(root, "Contents", "Info.plist"), "rb") as fh:
                info = plistlib.load(fh)
            self.assertEqual(info["CFBundleIdentifier"], "com.nullmoth.MCEReporterOff")
            self.assertNotIn("CFBundleExecutable", info)
            self.assertEqual(sorted(info["IOKitPersonalities"]), ["NullMothMCEInterruptControllerOff", "NullMothMCEReporterOff"])
            for p in info["IOKitPersonalities"].values():
                self.assertEqual(p["IOProbeScore"], 5000)
                self.assertEqual(p["CFBundleIdentifier"], "com.apple.driver.AppleIntelMCEReporter")
        finally:
            shutil.rmtree(t, ignore_errors=True)

    def test_the_copy_in_the_tree_is_what_the_code_writes(self):
        t = tempfile.mkdtemp()
        try:
            written = own_mce.write(t)
            with open(written, "rb") as a, open(TREE, "rb") as b:
                self.assertEqual(plistlib.load(a), plistlib.load(b))
        finally:
            shutil.rmtree(t, ignore_errors=True)

    @unittest.skipUnless(os.path.exists("/usr/bin/plutil"), "plutil is not here: the lint did not run")
    def test_plutil_accepts_it(self):
        out = subprocess.run(["/usr/bin/plutil", "-lint", TREE], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)

    def test_our_own_bundle_is_not_apple_code(self):
        sys.path[0:0] = [os.path.join(HERE, "tools", g) for g in ("build", "check", "corpus")]
        import v3_kit
        self.assertEqual(v3_kit.apple_code_scan(os.path.join(HERE, "vendor", "nullmoth-mce-off")), [])


class TheRule(unittest.TestCase):
    def test_an_amd_build_gets_the_kext_enabled_with_its_file(self):
        t, added, files, rules = build(["Lilu.kext"], AMD)
        self.assertTrue(added[own_mce.NAME]["Enabled"])
        self.assertEqual(added[own_mce.NAME]["MinKernel"], "19.0.0")
        self.assertIn(own_mce.NAME, files)
        self.assertIn("mce-reporter-off", rules)

    def test_an_ordinary_intel_build_gets_nothing(self):
        t, added, files, rules = build(["Lilu.kext"], INTEL)
        self.assertNotIn(own_mce.NAME, added)
        self.assertEqual(files, ["Lilu.kext"])
        self.assertNotIn("mce-reporter-off", rules)

    def test_ctrfixcnt_and_a_mac_pro_product_name_turn_it_on(self):
        self.assertIn(own_mce.NAME, build(["Lilu.kext"], INTEL, boot_args="-ctrfixcnt")[1])
        self.assertIn(own_mce.NAME, build(["Lilu.kext"], INTEL, product="MacPro7,1")[1])

    def test_the_upstream_kext_is_replaced_not_kept_beside_it(self):
        t, added, files, rules = build(["Lilu.kext", own_mce.UPSTREAM], INTEL)
        self.assertNotIn(own_mce.UPSTREAM, added)
        self.assertNotIn(own_mce.UPSTREAM, files)
        self.assertTrue(added[own_mce.NAME]["Enabled"])

    def test_a_disabled_upstream_entry_on_a_machine_that_needs_nothing_is_left_alone(self):
        t = tempfile.mkdtemp()
        cfg = {"Kernel": {"Add": [{"BundlePath": own_mce.UPSTREAM, "Enabled": False}]}, "PlatformInfo": {"Generic": {}}}
        os.makedirs(os.path.join(t, "Kexts", own_mce.UPSTREAM))
        self.assertFalse(own_mce.apply(cfg, t, INTEL, "", lambda *a: None))
        self.assertEqual(len(cfg["Kernel"]["Add"]), 1)
        self.assertTrue(os.path.isdir(os.path.join(t, "Kexts", own_mce.UPSTREAM)))

    def test_running_it_twice_adds_one_entry(self):
        t = tempfile.mkdtemp()
        cfg = {"Kernel": {"Add": []}, "PlatformInfo": {"Generic": {}}}
        self.assertTrue(own_mce.apply(cfg, t, AMD, "", lambda *a: None))
        self.assertFalse(own_mce.apply(cfg, t, AMD, "", lambda *a: None))
        self.assertEqual(len(cfg["Kernel"]["Add"]), 1)


if __name__ == "__main__":
    unittest.main()
