"""NVIDIA Kepler cards (GTX 600/700, GT 710-730) on macOS 27: Apple's own macOS 11 Kepler drivers, which 1401's older-card
kit rebuilds in macOS 26 from Apple's installer, are carried into macOS 27 on the apple graphics path.

Arms on the id rule (kit/lib/common.sh block keplernv, run in bash): Kepler cards are taken, older and newer ones are not,
the range edges, a newer card beside a Kepler one keeps its own route, and the ranges agree with the PCI ID Repository list
the repository carries and with 1401's own notice. A mutant with the range check removed must fail.

Arms on Golden Gate (its functions run in bash from the script's text): Apple's Kepler HAL is read from its Info.plist as
10DE:GK100 (and a web driver's copy is not), a Kepler-only machine with it stages on the apple path, a pre-Kepler or a
Maxwell card does not, an RTX card or an asked-for Maxwell/Pascal card beside the Kepler one keeps the NVIDIA path, and
NVRM.kext is left out on the apple path.

Arms on the package (kit/driver_apple/install-apple.sh, run for real against throwaway volumes and a stand-in kmutil, the
harness of mac/tools/test_install_apple_pc.py): the set is carried and linked with the other packages' extensions even when
macOS 26 has not loaded it, its bundles go to macOS 27's /Library/GPUBundles, NullMoth's own test graphics driver is
still left behind; a set that differs from its build record, or
has none, stops before anything is written; a link that fails leaves the collection in place byte-equal. Nothing outside a
temporary folder is read or written; nothing is downloaded."""
import hashlib
import os
import pathlib
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "mac/tools"))
from tests import test_legacy_nvidia_27 as lg  # noqa: E402  (block and gg_func read the scripts' own text)
import test_install_apple_pc as base  # noqa: E402  (install-apple.sh's throwaway volumes and stand-in kmutil)

PCI_IDS = ROOT / "upstream/Hardware-Sniffer/Scripts/datasets/pci.ids"
KEPLER_IDS = ["com.apple.nvidia.NVDAStartup", "com.apple.nvidia.driver.NVDAResman", "com.apple.nvidia.driver.NVDAGK100Hal",
              "com.apple.GeForce"]
KEXTS = {"NVDAStartup": KEPLER_IDS[0], "NVDAResman": KEPLER_IDS[1], "NVDAGK100Hal": KEPLER_IDS[2], "GeForce": KEPLER_IDS[3],
         "NVDAGF100Hal": "com.apple.nvidia.driver.NVDAGF100Hal"}
BUNDLES = ["GeForceMTLDriver", "GeForceGLDriver", "GeForceAIRPlugin", "GeForceVADriver"]


def pick(*ids, text=None):
    script = (text or lg.block("keplernv")) + "\nkeplernv_pick " + " ".join(ids) + "\n"
    return subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, timeout=20).stdout.strip()


class IdRule(unittest.TestCase):
    def check(self, text=None):
        p = lambda *a: pick(*a, text=text)
        for k in ("1288", "0FE9", "1184", "1004", "11C0", "128b", "0FC0", "103F", "1180", "11FF", "1280", "12BF"):
            self.assertEqual(p(k), "kepler", k)
        for old in ("1080", "0DE1", "1040", "1140", "06C0", "0FBF", "117F", "1200", "12C0"):   # Fermi and before, edges
            self.assertTrue(p(old).startswith("no:"), old)
        for new in ("1340", "13C2", "1B80", "2D05"):                                          # Maxwell, Pascal, RTX
            self.assertTrue(p(new).startswith("no:"), new)
        self.assertTrue(p().startswith("no:"), "no NVIDIA card")
        self.assertTrue(p("1288", "2D05").startswith("no: the newer NVIDIA card 2D05"), "an RTX card beside it")
        self.assertTrue(p("1288", "1B80").startswith("no: the newer NVIDIA card 1B80"), "a Pascal card beside it")
        self.assertEqual(p("1288", "0E0F"), "kepler", "the card's own HDMI audio function")
        self.assertEqual(p("1288", "1080"), "kepler", "a Fermi card beside it counts neither way")
        self.assertEqual(p("zz", "1288x", "1288"), "kepler", "junk ids are skipped")

    def test_it_routes_kepler_cards_and_not_older_or_newer_ones(self):
        self.check()

    def test_mutant_without_the_range_check_fails(self):
        b = lg.block("keplernv")
        anchor = '    if { [ "$n" -ge $((16#0fc0)) ] && [ "$n" -le $((16#103f)) ]; } || { [ "$n" -ge $((16#1180)) ] && [ "$n" -le $((16#11ff)) ]; } \\\n'
        self.assertEqual(b.count(anchor), 1)
        mutant = b.replace(anchor, "    if [ \"$n\" -ge 0 ] || \\\n")
        with self.assertRaises(AssertionError):
            self.check(mutant)

    def test_the_ranges_hold_every_kepler_display_id_in_the_pci_id_list_and_nothing_else(self):
        rows, on = [], False
        for line in PCI_IDS.read_text(errors="replace").splitlines():
            if line.startswith("10de "):
                on = True
                continue
            if on and line[:1] not in ("\t", "#", ""):
                break
            if on and line.startswith("\t") and not line.startswith("\t\t"):
                i, name = line.strip().split(None, 1)
                rows.append((i.upper(), name))
        self.assertGreater(len(rows), 1000, "the NVIDIA section was read")        # positive control
        inside = [(i, n) for i, n in rows if pick(i) == "kepler"]
        self.assertTrue(inside and all(n.startswith("GK") for _, n in inside), [x for x in inside if not x[1].startswith("GK")])
        outside = sorted(i for i, n in rows if n.startswith("GK") and pick(i) != "kepler" and "Audio" not in n)
        self.assertEqual(outside, ["0FA0", "0FA5", "0FA7", "130B"], "GK ids outside the ranges are engineering parts only")
        self.assertIn(("1288", "GK208B [GeForce GT 720]"), inside)

    def test_the_ranges_are_the_ones_1401s_older_card_notice_uses(self):
        from p1401 import nvidia_legacy  # noqa: PLC0415
        spans = []
        for lo, hi, fam in sorted(nvidia_legacy._RANGES):
            if fam != nvidia_legacy.KEPLER:
                continue
            if spans and spans[-1][1] + 1 == lo:
                spans[-1] = (spans[-1][0], hi)
            else:
                spans.append((lo, hi))
        self.assertEqual(spans, [(0x0FC0, 0x103F), (0x1180, 0x11FF), (0x1280, 0x12BF)])
        for lo, hi in spans:
            self.assertEqual(pick(f"{lo:04X}"), "kepler")
            self.assertEqual(pick(f"{hi:04X}"), "kepler")
            self.assertNotEqual(pick(f"{lo - 1:04X}"), "kepler")
            self.assertNotEqual(pick(f"{hi + 1:04X}"), "kepler")


GG_FUNCS = ("upper", "pex", "card_supported", "legacy_wanted", "apple_graphics_ids", "apple_runs", "amd_plugin_kind", "rdna4_here",
            "intel_arc_id", "arc_here", "stage_path")
# khas stands in for the kit manifest: a test names the keys its kit has in KHAS
KHAS_STUB = 'khas() { case " ${KHAS:-} " in *" $1 "*) return 0;; esac; return 1; }\n'


def gg(body, drvroot="", env=""):
    script = ("set -u\n" + KHAS_STUB + lg.block("legacynv", lg.GG) + lg.block("keplernv", lg.GG) + "".join(lg.gg_func(n) for n in GG_FUNCS)
              + f'HERE="{ROOT / "mac/Resources"}"; DRVROOT="{drvroot}"; LINKFALLBACK=0; GPUS_GIVEN=1; DISPLAYS_GIVEN=1; '
              'APPLEIDS_GIVEN=1; GG_APPLE_RECORD=/nonexistent/added.list; LEGNV=0; GPUS=""; DISPLAYS=""; APPLEIDS=""\n'
              + env + "\n" + body + "\n")
    return subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, timeout=60).stdout


def info(folder, name, bid, extra=None):
    os.makedirs(os.path.join(folder, name, "Contents"), exist_ok=True)
    pathlib.Path(folder, name, "Contents", "Info.plist").write_bytes(plistlib.dumps(dict({"CFBundleIdentifier": bid}, **(extra or {}))))


class GoldenGateRoute(unittest.TestCase):
    def stage(self, gpus, displays, appleids="10DE:GK100", legnv=0):
        out = gg('stage_path; echo "GFX=$GFX"', env=f'GPUS="{gpus}"; DISPLAYS="{displays}"; APPLEIDS="{appleids}"; LEGNV={legnv}')
        return out.strip().splitlines()[-1]

    def test_apples_kepler_hal_is_read_from_its_own_info_plist(self):
        with tempfile.TemporaryDirectory() as d:
            le = os.path.join(d, "Library", "Extensions")
            info(le, "NVDAStartup.kext", KEPLER_IDS[0], {"IOKitPersonalities": {"NVDAStartup": {"IOPCIMatch": "0x000010de&0x0000ffff"}}})
            self.assertNotIn("10DE:GK100", gg("apple_graphics_ids", d), "control: NVDAStartup alone names no chip family")
            info(le, "NVDAGK100Hal.kext", "com.nvidia.web.NVDAGK100HalWeb")
            self.assertNotIn("10DE:GK100", gg("apple_graphics_ids", d), "a web driver's HAL under that name is not Apple's")
            info(le, "NVDAGK100Hal.kext", KEPLER_IDS[2],
                 {"IOKitPersonalities": {"NVidiaRM": {"IOPropertyMatch": {"NVArch": "GK100"}}}})
            ids = gg("apple_graphics_ids", d).split()
            self.assertIn("10DE:GK100", ids)
            self.assertIn("10DE:0000", ids, "NVDAStartup's every-NVIDIA match reads as no real chip")

    def test_a_kepler_only_machine_with_apples_kepler_drivers_stages_on_the_apple_path(self):
        self.assertEqual(self.stage("1288 0E0F", "10DE:1288"), "GFX=apple")
        self.assertEqual(self.stage("1288 0E0F", "8086:0412 10DE:1288"), "GFX=apple", "beside Haswell graphics with no driver")

    def test_without_apples_kepler_drivers_the_card_has_no_apple_path(self):
        self.assertEqual(self.stage("1288", "10DE:1288", appleids="10DE:0000"), "GFX=")

    def test_it_does_not_route_a_pre_kepler_or_a_maxwell_card_to_kepler(self):
        self.assertEqual(self.stage("1080", "10DE:1080"), "GFX=", "Fermi")
        self.assertEqual(self.stage("13C2", "10DE:13C2"), "GFX=", "Maxwell")
        self.assertEqual(self.stage("1B80", "10DE:1B80"), "GFX=", "Pascal")

    def test_a_mixed_machine_keeps_the_newer_cards_route(self):
        self.assertEqual(self.stage("1288 2D05", "10DE:1288 10DE:2D05"), "GFX=nvidia", "an RTX card beside it")
        self.assertEqual(self.stage("1288 1B80", "10DE:1288 10DE:1B80", legnv=1), "GFX=nvidia", "a Pascal card, its driver asked for")
        self.assertEqual(self.stage("1288 1B80", "10DE:1288 10DE:1B80"), "GFX=", "a Pascal card, not asked for: never Apple's Kepler driver")

    def test_mutant_apple_runs_without_the_kepler_check_routes_a_maxwell_card(self):
        anchor = '  [ "$(keplernv_pick "${1#10DE:}")" = kepler ] && [ "$(keplernv_pick "${1#10DE:}" $GPUS)" = kepler ]\n'
        self.assertEqual(lg.GG.count(anchor), 1)
        saved = lg.GG
        try:
            lg.GG = lg.GG.replace(anchor, "  return 0\n")
            self.assertEqual(self.stage("13C2", "10DE:13C2"), "GFX=apple")
        finally:
            lg.GG = saved

    def test_nvrm_is_left_out_on_the_apple_path(self):
        with tempfile.TemporaryDirectory() as d:
            shutil.copy(ROOT / "kit/v3-kit.json", os.path.join(d, "v3-kit.json"))
            script = ("".join(lg.gg_func(n) for n in ("pex", "kv", "in_kit_list", "not_for_this"))
                      + f'KIT="{d}"; MANIFEST=v3-kit.json; HYBRID=0; EFIKIND=pc; is_macpro6() {{ return 1; }}\n'
                      'for GFX in apple nvidia; do not_for_this NVRM.kext && echo "$GFX out" || echo "$GFX in"; done\n')
            out = subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, timeout=30).stdout.split("\n")
            self.assertEqual(out[:2], ["apple out", "nvidia in"])


def kepler_world(td, loaded="", km=None):
    """install-apple.sh's volumes with 1401's Kepler set installed in macOS 26 and its build record; returns the run."""
    pay, sysv, data, ext, km0 = base.world(td)
    gb, kset = os.path.join(td, "tahoe-gpubundles"), os.path.join(td, "kepler-set")
    for n, bid in KEXTS.items():
        info(ext, n + ".kext", bid, {"CFBundleExecutable": n})
        base.touch(os.path.join(ext, n + ".kext", "Contents", "MacOS", n), "code " + n)
    for b in BUNDLES:
        base.touch(os.path.join(gb, b + ".bundle", "Contents", "MacOS", b), "code " + b)
    base.touch(os.path.join(gb, "GeForceKepler", "libLLVM.dylib"), "llvm")
    lines = []
    for top, src in (("GPUBundles", gb), ("Extensions", ext)):
        for dp, _, fs in os.walk(src):
            for f in fs:
                rel = os.path.relpath(os.path.join(dp, f), src)
                if top == "Extensions" and rel.split(os.sep)[0][:-5] not in KEXTS:
                    continue
                lines.append(f"{hashlib.sha256(pathlib.Path(dp, f).read_bytes()).hexdigest()}  {top}/{rel}")
    os.makedirs(kset)
    pathlib.Path(kset, "SHA256SUMS").write_text("\n".join(sorted(lines)) + "\n")
    # an extension the NVIDIA driver package placed earlier: the union keeps it in the one shared collection
    info(os.path.join(data, "Library", "Extensions"), "RTW89Wifi.kext", "com.nullmoth.RTW89Wifi")
    os.makedirs(os.path.join(data, "Library/NullMoth/golden-gate/driver"))
    pathlib.Path(data, "Library/NullMoth/golden-gate/driver/added.list").write_text("/Library/Extensions/RTW89Wifi.kext/Contents/Info.plist\n")
    return pay, sysv, data, ext, km or km0, gb, kset


def run_apple(w, mode="--apply", gfx_ids=base.CFL, kset=None):
    pay, sysv, data, ext, km, gb, ks = w
    env = dict(os.environ, TAHOE_GB=gb, KEPLER_SET=kset if kset is not None else ks, GG_EFIKIND="pc")
    a = ["/bin/bash", base.SCRIPT, "--payload", pay, "--system", sysv, "--data", data, mode, "--kmutil", km, "--tahoe-ext", ext,
         "--gfx-ids", gfx_ids]
    r = subprocess.run(a, capture_output=True, text=True, env=env, timeout=300)
    return r.returncode, r.stdout + r.stderr


def snapshot(folder):
    """Every file and its SHA-256, except the two support logs a run writes on purpose (its hardware facts, and kmutil's
    own words when a link fails)."""
    out = {}
    for dp, _, fs in os.walk(folder):
        for f in fs:
            p = os.path.join(dp, f)
            if f in ("apple-hardware-facts.log", "apple-kmutil-failure.log"):
                continue
            out[os.path.relpath(p, folder)] = hashlib.sha256(pathlib.Path(p).read_bytes()).hexdigest()
    return out


AUX = "Library/KernelCollections/AuxiliaryKernelExtensions.kc"


def placed(test, rc, out):
    """An install that got past the collection: as root it finishes; as a user (the suite) it stops at the loader, the
    one step that must make a file root's, after the collection and the bundles are in place."""
    if os.geteuid() == 0:
        test.assertEqual(rc, 0, out[-1500:])
    else:
        stops = [x for x in out.splitlines() if x.startswith("STOP ")]
        test.assertEqual((rc, stops), (1, ["STOP could not place the loader program"]), out[-1500:])


class Package(unittest.TestCase):
    def test_a_built_set_macos_26_has_not_loaded_is_carried_linked_with_the_union_and_its_bundles_placed(self):
        with tempfile.TemporaryDirectory() as td:
            w = kepler_world(td)
            rc, out = run_apple(w)
            data = w[2]
            linked = pathlib.Path(data, AUX).read_text().split() if os.path.isfile(os.path.join(data, AUX)) else []
            placed(self, rc, out)
            self.assertIn("1401's Kepler set matches what its kit built", out)
            for bid in KEPLER_IDS + [base.CFL, "com.nullmoth.NMXAudio", "com.nullmoth.RTW89Wifi"]:
                self.assertIn(bid, linked, bid)
            self.assertNotIn(KEXTS["NVDAGF100Hal"], linked, "the Fermi HAL is not carried: Fermi cards are not on this route")
            g = os.path.join(data, "Library", "GPUBundles")
            for b in BUNDLES:
                self.assertTrue(os.path.isfile(os.path.join(g, b + ".bundle", "Contents", "MacOS", b)), b)
            self.assertTrue(os.path.isfile(os.path.join(g, "GeForceKepler", "libLLVM.dylib")))

    def test_nullmoths_own_test_graphics_driver_is_still_left_behind(self):
        with tempfile.TemporaryDirectory() as td:
            w = kepler_world(td)
            info(w[3], "NMXGPU.kext", "com.nullmoth.NMXGPU")
            rc, out = run_apple(w, gfx_ids=f"{base.CFL} com.nullmoth.NMXGPU")
            placed(self, rc, out)
            self.assertNotIn("com.nullmoth.NMXGPU", pathlib.Path(w[2], AUX).read_text().split())
            self.assertIn("com.nullmoth.NMXGPU", out.split("left to the kit's own start-up drivers")[1].split("\n")[0])

    def test_a_set_that_differs_from_its_build_record_writes_nothing(self):
        with tempfile.TemporaryDirectory() as td:
            w = kepler_world(td)
            with open(os.path.join(w[5], "GeForceMTLDriver.bundle", "Contents", "MacOS", "GeForceMTLDriver"), "a") as fh:
                fh.write("changed")
            before = snapshot(w[2])
            rc, out = run_apple(w)
            self.assertEqual(rc, 1)
            self.assertIn("differ from what 1401 built from Apple's installer (GPUBundles/GeForceMTLDriver.bundle/Contents/MacOS/GeForceMTLDriver)", out)
            self.assertIn("Nothing was changed", out)
            self.assertEqual(snapshot(w[2]), before)

    def test_a_set_with_no_build_record_writes_nothing(self):
        with tempfile.TemporaryDirectory() as td:
            w = kepler_world(td)
            before = snapshot(w[2])
            rc, out = run_apple(w, kset=os.path.join(td, "no-such-set"))
            self.assertEqual(rc, 1)
            self.assertIn("have no record of what 1401 built", out)
            self.assertEqual(snapshot(w[2]), before)

    def test_a_failed_link_leaves_the_collection_in_place_byte_equal(self):
        with tempfile.TemporaryDirectory() as td:
            km = os.path.join(td, "kmutil-fails")
            base.touch(km, '#!/bin/bash\n[ "$1" = create ] && { echo "Error: unresolved symbol" >&2; exit 1; }\nexit 0\n')
            os.chmod(km, 0o755)
            w = kepler_world(td, km=km)
            aux = os.path.join(w[2], AUX)
            base.touch(aux, "the collection from before")
            before = snapshot(w[2])
            rc, out = run_apple(w)
            self.assertEqual(rc, 1, out[-800:])
            self.assertIn("did not link against the macOS 27.2 collections. Nothing was changed", out)
            self.assertEqual(snapshot(w[2]), before)
            self.assertEqual(pathlib.Path(aux).read_text(), "the collection from before")

    def test_control_without_the_set_nothing_of_it_is_carried(self):
        with tempfile.TemporaryDirectory() as td:
            w = kepler_world(td)
            os.remove(os.path.join(w[5], "GeForceKepler", "libLLVM.dylib"))
            rc, out = run_apple(w)
            linked = pathlib.Path(w[2], AUX).read_text().split()
            placed(self, rc, out)
            self.assertIn(base.CFL, linked)
            self.assertNotIn("com.apple.GeForce", linked)
            self.assertNotIn("Kepler set", out)


if __name__ == "__main__":
    unittest.main()
