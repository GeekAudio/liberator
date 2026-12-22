"""Kexts excluded by dependency licence restrictions (NootedRed, NootRX, SMCRadeonSensors, ForgedInvariant) never reach a
1401 EFI: the policy pass removes their config entries and their files, and leaves every other kext alone."""
import os
import plistlib
import tempfile
import unittest

from p1401 import engine, own_mce, policy


def build(paths):
    t = tempfile.mkdtemp()
    path = os.path.join(t, "config.plist")
    os.makedirs(os.path.join(t, "Kexts"))
    for p in paths:
        os.makedirs(os.path.join(t, "Kexts", p.split("/")[0], "Contents"), exist_ok=True)
    cfg = {"NVRAM": {"Add": {}, "Delete": {}},
           "Kernel": {"Add": [{"BundlePath": p, "Enabled": True} for p in paths], "Patch": [], "Quirks": {}},
           "Booter": {"Quirks": {}, "MmioWhitelist": []}, "Misc": {}, "ACPI": {"Add": []},
           "UEFI": {"Drivers": [], "Quirks": {}}, "PlatformInfo": {"Generic": {}}}
    with open(path, "wb") as f:
        plistlib.dump(cfg, f)
    res = engine.BuildResult(ok=True, out_dir=t, macos_version="24.6.0", hardware={
        "Motherboard": {"Name": "Laptop", "Chipset": ""},
        "CPU": {"Manufacturer": "AMD", "Processor Name": "AMD Ryzen 7 5800H", "Codename": "Cezanne"}, "GPU": {}})
    changes = policy.apply(path, res, engine.Policy())
    # The build is for a Ryzen, which always gets NullMoth's own machine-check kext (tests/test_own_mce.py covers it);
    # these tests are about the excluded kexts and the ones around them.
    kept = [k["BundlePath"] for k in plistlib.load(open(path, "rb"))["Kernel"]["Add"] if k["BundlePath"] != own_mce.NAME]
    return kept, sorted(f for f in os.listdir(os.path.join(t, "Kexts")) if f != own_mce.NAME), changes


class ExcludedKexts(unittest.TestCase):
    def test_every_excluded_kext_leaves_the_config_and_the_disk(self):
        kept, files, changes = build(["Lilu.kext", "NootedRed.kext", "NootRX.kext", "SMCRadeonSensors.kext",
                                      "ForgedInvariant.kext", "VirtualSMC.kext"])
        for name in policy.EXCLUDED_KEXTS:
            self.assertNotIn(name, kept)
            self.assertNotIn(name, files)
        self.assertIn("excluded-kexts", [c["rule"] for c in changes])

    def test_simplebcm_is_refused_for_its_licence_and_the_register_says_why(self):
        from p1401 import licenses
        kept, files, changes = build(["Lilu.kext", "SimpleBCM.kext", "AirportBrcmFixup.kext"])
        self.assertEqual(kept, ["Lilu.kext", "AirportBrcmFixup.kext"])
        self.assertNotIn("SimpleBCM.kext", files)
        entry = licenses.table()["projects"]["laobamac/SimpleBCM"]
        self.assertTrue(entry["refused"] and entry["class"] not in licenses.ADMITTED)
        self.assertFalse(licenses.hostable("https://github.com/laobamac/SimpleBCM/releases/download/v1.2.0/SimpleBCM-v1.2.0-RELEASE.zip")[0])

    def test_other_kexts_are_untouched(self):
        kept, files, changes = build(["Lilu.kext", "WhateverGreen.kext", "AppleALC.kext"])
        self.assertEqual(kept[:3], ["Lilu.kext", "WhateverGreen.kext", "AppleALC.kext"])
        self.assertEqual(files, ["AppleALC.kext", "Lilu.kext", "WhateverGreen.kext"])
        self.assertNotIn("excluded-kexts", [c["rule"] for c in changes])

    def test_a_plugin_path_inside_an_excluded_kext_goes_too(self):
        kept, _, _ = build(["Lilu.kext", "NootedRed.kext/Contents/PlugIns/Example.kext"])
        self.assertEqual(kept[0], "Lilu.kext")
        self.assertFalse([k for k in kept if k.startswith("NootedRed.kext")])


def _strings(node):
    if isinstance(node, str):
        yield node
    elif isinstance(node, dict):
        for k, v in node.items():
            yield k
            yield from _strings(v)
    elif isinstance(node, list):
        for v in node:
            yield from _strings(v)


class KitJsonNamesNoExcludedKext(unittest.TestCase):
    """A kit json that names an excluded kext is dead config at best and a shipped licence problem at worst.
    kit/kept-components.json may list one only with a proof line under "replaced" (the kit gate's own rule)."""

    ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

    def offenders(self, rel, data):
        bare = {k[:-5] for k in policy.EXCLUDED_KEXTS}
        return sorted({s for s in _strings(data) if s in policy.EXCLUDED_KEXTS or s in bare})

    def test_no_kit_selection_names_one(self):
        import json
        for rel in ("kit/v3-kit.json", "p1401/legacy_kits.json"):
            with open(os.path.join(self.ROOT, rel)) as fh:
                self.assertEqual(self.offenders(rel, json.load(fh)), [], rel)

    def test_the_kept_list_names_one_only_with_a_proof_line(self):
        import json
        with open(os.path.join(self.ROOT, "kit/kept-components.json")) as fh:
            kept = json.load(fh)
        for name in kept["kept"]:
            if name in policy.EXCLUDED_KEXTS:
                self.assertTrue(str(kept.get("replaced", {}).get(name, "")).strip(), name)

    def test_the_detector_finds_a_planted_name(self):
        self.assertEqual(self.offenders("x", {"gfx_27": ["Lilu.kext", "NootedRed.kext"]}), ["NootedRed.kext"])
        self.assertEqual(self.offenders("x", {"NootRX": 1}), ["NootRX"])
        self.assertEqual(self.offenders("x", {"gfx_27": ["Lilu.kext"]}), [])

if __name__ == "__main__":
    unittest.main()
