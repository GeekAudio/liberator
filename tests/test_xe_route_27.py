"""Intel Xe processor graphics (Tiger Lake, Alder Lake, Raptor Lake) on macOS 27 through b00t0x's WhateverXe: Golden Gate's
routing and the sentence the user is shown.

A PC whose macOS 26 runs WhateverXe + WhateverXe Graphics has its accelerator class running (IntelAccelerator) and the
package's kexts in /Library/Extensions, so it stages on the apple path (the chips' ids are in the kext's IOPCIPrimaryMatch).
A PC without them stages on the test path, and the hint then says the one thing to do in macOS 26. Rocket Lake is not
supported by WhateverXe and says so. Golden Gate's own functions are cut out of the script and run in bash with DRVROOT and
the device list standing for the machine. GG_SCRIPT runs another copy of the script (the unpatched one, to show the arms
fail without the change). Nothing outside a temporary folder is read or written."""
import os
import pathlib
import plistlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SCRIPT = pathlib.Path(os.environ.get("GG_SCRIPT", ROOT / "mac/Resources/nullmoth-golden-gate.sh"))
TEXT = SCRIPT.read_text()
FUNCS = ("upper", "intel_nometal", "apple_graphics_ids", "accelerated_ids", "apple_runs", "stage_path", "intel_hint")
TGL, ADL_S, RKL = "9A49", "4690", "4C8A"


def cut(name):
    a = TEXT.index(f"\n{name}() ") + 1
    first = TEXT[a:].split("\n", 1)[0]
    end = TEXT.index("\n", a) + 1 if first.rstrip().endswith("}") and first.count("{") == first.count("}") else TEXT.index("\n}\n", a) + 3
    return TEXT[a:end]


def var(name):
    """The script's own assignment of NAME="...", as written (multi-line lists included); empty when it has none."""
    a = TEXT.find(f"\n{name}=\"")
    return "" if a < 0 else f'{name}="' + TEXT[a + len(name) + 3:].split('"', 1)[0] + '"\n'


def bash(body, drvroot="/nonexistent", env=""):
    prog = ("set -u\nnote() { echo \"NOTE: $*\"; }\nlegacy_wanted() { return 1; }\nrdna4_here() { return 1; }\nnometal_only() { return 1; }\n"
            "keplernv_pick() { echo none; }\ncard_supported() { return 1; }\nnvidia_ids() { :; }\ndisplay_ids() { :; }\n"
            + var("INTEL_SET_IDS") + var("XE_IDS") + var("ROCKET_LAKE_IDS") + "".join(cut(f) for f in FUNCS)
            + f'DRVROOT="{drvroot}"; LINKFALLBACK=0; GPUS_GIVEN=1; DISPLAYS_GIVEN=1; APPLEIDS_GIVEN=1; GG_APPLE_RECORD=/nonexistent/added.list\n'
              'GPUS=""; DISPLAYS=""; APPLEIDS=""; GFX=""; HYBRID=0;\n' + env + "\n" + body + "\n")
    return subprocess.run(["/bin/bash", "-c", prog], capture_output=True, text=True, timeout=60)


def xe_kexts(root, ids):
    """WhateverXe Graphics' accelerator as the package installs it: /Library/Extensions, Apple's identifier."""
    c = pathlib.Path(root, "Library/Extensions/AppleIntelTGLGraphics.kext/Contents")
    c.mkdir(parents=True)
    match = " ".join(f"0x{i.lower()}8086" for i in ids)
    with open(c / "Info.plist", "wb") as f:
        plistlib.dump({"CFBundleIdentifier": "com.apple.driver.AppleIntelTGLGraphics",
                       "IOKitPersonalities": {"A": {"IOPCIClassMatch": "0x03000000&0xff000000", "IOPCIPrimaryMatch": match}}}, f)


def tree(dev):
    """ioreg of a running machine: the iGPU at 00:02.0 with IntelAccelerator attached and active."""
    v, d = "86800000", dev[2:] + dev[:2]
    d = (d[2:4] + d[0:2]).lower()
    d = f"{dev[2:4]}{dev[0:2]}0000".lower()
    return (f"  +-o IGPU@2  <class IOPCIDevice, id 0x1, registered, matched, active, busy 0, retain 9>\n    | {{\n"
            f'    |   "vendor-id" = <{v}>\n    |   "device-id" = <{d}>\n    |   "class-code" = <00000300>\n    | }}\n'
            "    +-o IntelAccelerator  <class IntelAccelerator, id 0x2, registered, matched, active, busy 0, retain 5>\n")


class XeRoute(unittest.TestCase):
    def appleids(self, ids):
        with tempfile.TemporaryDirectory() as td:
            xe_kexts(td, ids)
            r = bash("apple_graphics_ids", td)
            self.assertEqual(r.returncode, 0, r.stderr)
            return r.stdout.split()

    def test_the_packages_accelerator_in_library_extensions_names_every_chip_it_matches(self):
        got = self.appleids([TGL, ADL_S, "A7A0", "46A3"])
        self.assertEqual(sorted(got), sorted(f"8086:{x}" for x in (TGL, ADL_S, "A7A0", "46A3")))

    def test_a_running_xe_accelerator_reads_as_accelerated_even_before_the_kext_folder_is_read(self):
        with tempfile.TemporaryDirectory() as td:
            t = pathlib.Path(td, "tree.txt")
            t.write_text(tree(ADL_S))
            r = bash("accelerated_ids", env=f'ACCELTREE="{t}"')
            self.assertEqual(r.stdout.split(), [f"8086:{ADL_S}"], r.stderr)

    def stage(self, display, appleids):
        r = bash('stage_path; echo "GFX=$GFX"', env=f'DISPLAYS="{display}"; APPLEIDS="{appleids}"')
        return r.stdout.strip().splitlines()[-1]

    def test_a_pc_whose_macos_26_runs_whateverxe_stages_on_the_apple_path(self):
        for d in (TGL, ADL_S, "A7A0", "46A3"):
            self.assertEqual(self.stage(f"8086:{d}", f"8086:{d}"), "GFX=apple", d)

    def test_negative_the_same_chip_without_the_package_stages_on_the_test_path(self):
        self.assertEqual(self.stage(f"8086:{ADL_S}", ""), "GFX=test")

    def hint(self, display, appleids, gfx):
        r = bash("intel_hint", env=f'DISPLAYS="{display}"; APPLEIDS="{appleids}"; GFX={gfx}')
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout

    def test_on_the_apple_path_the_user_is_told_it_is_carried_with_whateverxe_and_that_macos_27_is_unproven(self):
        out = self.hint(f"8086:{ADL_S}", f"8086:{ADL_S}", "apple")
        self.assertIn("WhateverXe", out)
        self.assertIn("carries them over", out)
        self.assertIn("not yet macOS 27", out)

    def test_on_the_test_path_the_one_thing_to_do_in_macos_26_is_one_plain_sentence(self):
        out = self.hint(f"8086:{ADL_S}", "", "test")
        self.assertIn("update macOS 26 to 26.7 or later, turn on Intel Xe graphics in the 1401 Mac app, restart macOS 26, then run Golden Gate again", out)
        self.assertEqual(out.count("NOTE:"), 1, out)

    def test_every_one_of_the_60_ids_gets_that_sentence_on_the_test_path(self):
        ids = var("XE_IDS")[8:].split('"', 1)[0].split()
        self.assertEqual(len(ids), 60)
        for d in ids:
            self.assertIn("Intel Xe graphics in the 1401 Mac app", self.hint(f"8086:{d}", "", "test"), d)

    def test_rocket_lake_is_told_it_is_not_supported_and_is_not_sent_to_the_xe_switch(self):
        for d in ("4C80", "4C8A", "4C8B", "4C8C", "4C90", "4C9A"):
            out = self.hint(f"8086:{d}", "", "test")
            self.assertIn("Rocket Lake", out, d)
            self.assertNotIn("1401 Mac app", out, d)

    def test_negative_a_kaby_lake_chip_says_nothing_about_xe(self):
        self.assertNotIn("WhateverXe", self.hint("8086:5916", "8086:5916", "apple"))

    def test_negative_broadwell_keeps_its_own_hint(self):
        out = self.hint("8086:1616", "", "test")
        self.assertIn("Older graphics card drivers", out)
        self.assertNotIn("WhateverXe", out)

    def test_the_60_ids_equal_the_ones_1401_offers_in_macos_26(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("intel_gpu", ROOT / "p1401/intel_gpu.py")
        m = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(m)
        ids = var("XE_IDS")[8:].split('"', 1)[0].split()
        self.assertEqual(ids, list(m.WHATEVERXE_IDS))


if __name__ == "__main__":
    unittest.main()
