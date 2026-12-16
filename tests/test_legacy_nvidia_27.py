"""The experimental Maxwell/Pascal driver on macOS 27: which machines get the Maxwell/Pascal kernel collection, and what the
driver package does with it.

Arms on the choice (kit/lib/common.sh block legacynv, run in bash): a Maxwell or Pascal card with the driver asked for
gets it; without the request, with an RTX-class card beside it, or with a Kepler or Volta card it does not; the range
edges; ids that are not four hex digits are ignored. Two mutants (the request check removed, the RTX check removed) must
fail the negative arms.

Arms on the package (kit/driver/install-driver.sh dry runs against a stand-in system and data volume, with stand-ins for
id, ioreg and the CPU check): the Maxwell/Pascal collection is checked against MANIFEST-legacy and would be placed with its
five extensions; without the request, or with an RTX card beside the Pascal one, nothing of it is placed; a package with no
Maxwell/Pascal collection installs the standard one instead; MANIFEST-legacy may name nothing else; the remembered choice is
used and --no-legacy-nvidia overrides it; the extensions an earlier Maxwell/Pascal install placed are named for removal
when the standard collection is chosen; --uninstall removes them.

Arms on Golden Gate (mac/Resources/nullmoth-golden-gate.sh and setup, read): the choice comes only from the option or
setup's variable, it reaches only the NVIDIA driver's installer (GG_LEGACY_NVIDIA in its environment, which the command
line overrides), and preflight takes a Maxwell/Pascal machine only with it and a kit that carries the collection."""
import hashlib
import os
import pathlib
import plistlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
LIB = (ROOT / "kit/lib/common.sh").read_text()
DRV = ROOT / "kit/driver/install-driver.sh"
GG = (ROOT / "mac/Resources/nullmoth-golden-gate.sh").read_text()
BUILD = "26B123"
KC = "/Library/KernelCollections/AuxiliaryKernelExtensions.kc"
LEG = ["NVDAStartupWeb", "NVDAResmanWeb", "NVDAGM100HalWeb", "NVDAGP100HalWeb", "NVRMLegacy"]


def block(name, text=LIB):
    return re.search(r"^# >>> common\.sh " + name + r"\n.*?^# <<< common\.sh " + name + r"\n", text, re.S | re.M).group(0)


def pick(opt, *ids, text=None):
    script = (text or block("legacynv")) + "\nlegacynv_pick " + " ".join([str(opt)] + list(ids)) + "\n"
    return subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, timeout=20).stdout.strip()


class Choice(unittest.TestCase):
    def check(self, text=None):
        p = lambda *a: pick(*a, text=text)
        self.assertEqual(p(1, "1B80"), "legacy")                       # GTX 1080, asked for
        self.assertEqual(p(1, "13C2"), "legacy")                       # GTX 970
        self.assertEqual(p(1, "1c82"), "legacy")                       # lower case reads the same
        self.assertTrue(p(0, "1B80").startswith("standard:"), "not asked for")
        self.assertTrue(p(1, "1B80", "2D05").startswith("standard:"), "an RTX card beside it")
        self.assertTrue(p(1, "2D05").startswith("standard:"), "an RTX card alone")
        self.assertTrue(p(1, "1180").startswith("standard:"), "Kepler")
        self.assertTrue(p(1, "1D81").startswith("standard:"), "Volta")
        self.assertTrue(p(1).startswith("standard:"), "no NVIDIA card")
        self.assertTrue(p(1, "133F").startswith("standard:"))
        self.assertEqual(p(1, "1340"), "legacy")
        self.assertEqual(p(1, "1D7F"), "legacy")
        self.assertTrue(p(1, "1D80").startswith("standard:"))
        self.assertEqual(p(1, "zz", "1B80x", "1B80"), "legacy")         # junk ids are skipped, not read as numbers

    def test_choice(self):
        self.check()

    def test_mutant_without_the_request_check_fails(self):
        b = block("legacynv")
        anchor = '  elif [ "$opt" != 1 ]; then'
        self.assertEqual(b.count(anchor), 1)
        with self.assertRaises(AssertionError):
            self.check(b.replace(anchor, '  elif false; then'))

    def test_mutant_without_the_rtx_check_fails(self):
        b = block("legacynv")
        anchor = '  elif [ -n "$std" ]; then'
        self.assertEqual(b.count(anchor), 1)
        with self.assertRaises(AssertionError):
            self.check(b.replace(anchor, '  elif false; then'))


def md5(p):
    return hashlib.md5(p.read_bytes()).hexdigest()


def put(path, data=b"x"):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


IOREG = """#!/bin/bash
for id in $NM_TEST_IDS; do
  lo=${id:2:2}; hi=${id:0:2}
  printf '+-o display@0  <class IOPCIDevice>\\n    "vendor-id" = <de100000>\\n    "device-id" = <%s%s0000>\\n' "$lo" "$hi" | tr 'A-F' 'a-f'
done
"""


class Package(unittest.TestCase):
    """install-driver.sh, dry runs (and one uninstall) against stand-in volumes."""

    def setUp(self):
        self.t = pathlib.Path(tempfile.mkdtemp(prefix="legnv-"))
        self.sys = self.t / "sys"; self.data = self.t / "data"; self.pkg = self.t / "pkg"
        put(self.sys / "System/Library/CoreServices/SystemVersion.plist", plistlib.dumps({"ProductBuildVersion": BUILD}))
        (self.data / "Library").mkdir(parents=True)
        self.bin = self.t / "bin"; self.bin.mkdir()
        for name, body in (("id", "echo 0"), ("ioreg", IOREG[12:])):
            (self.bin / name).write_text("#!/bin/bash\n" + body + "\n"); (self.bin / name).chmod(0o755)
        self.make_package(legacy=True)

    def tearDown(self):
        shutil.rmtree(self.t, ignore_errors=True)

    def kext(self, root, name, ident):
        k = root / "Library/Extensions" / f"{name}.kext"
        put(k / "Contents/Info.plist", plistlib.dumps({"CFBundleIdentifier": ident, "CFBundleExecutable": name}))
        put(k / "Contents/MacOS" / name, name.encode())
        return [f"/Library/Extensions/{name}.kext/Contents/Info.plist", f"/Library/Extensions/{name}.kext/Contents/MacOS/{name}"]

    def manifest(self, root, paths, out):
        out.write_text("".join(f"F 644 {md5(root / p.lstrip('/'))} {p}\n" for p in paths))

    def make_package(self, legacy=True, extra_legacy=None):
        shutil.rmtree(self.pkg, ignore_errors=True)
        pay = self.pkg / "payload"
        paths = []
        paths += self.kext(pay, "NVRMFB", "com.nullmoth.NVRMFB")
        for n in ("gsp_ga10x.bin", "gsp_tu10x.bin", "ucodes_ga10x.bin", "ucodes_tu10x.bin"):
            put(pay / "Library/NullMoth/nvfw/nvidia/615" / n, n.encode()); paths.append(f"/Library/NullMoth/nvfw/nvidia/615/{n}")
        put(pay / KC.lstrip("/"), b"standard collection"); paths.append(KC)
        put(pay / "Library/NullMoth/bringup/auxkcload", b"loader"); paths.append("/Library/NullMoth/bringup/auxkcload")
        self.manifest(pay, paths, self.pkg / "MANIFEST")
        (self.pkg / "BUILT-ON.txt").write_text(f"BuildVersion: {BUILD}\n")
        if legacy:
            lp = self.pkg / "payload-legacy"; lpaths = []
            for n in LEG:
                lpaths += self.kext(lp, n, "com.nullmoth." + n if n == "NVRMLegacy" else "com.nvidia.web." + n)
            put(lp / KC.lstrip("/"), b"maxwell/pascal collection"); lpaths.append(KC)
            if extra_legacy:
                put(lp / extra_legacy.lstrip("/"), b"stray"); lpaths.append(extra_legacy)
            self.manifest(lp, lpaths, self.pkg / "MANIFEST-legacy")
        for f in ("install-driver.sh", "auxkcload-job.sh"):
            shutil.copy(ROOT / "kit/driver" / f, self.pkg / f)
        text = (self.pkg / "install-driver.sh").read_text()
        anchor = '[ "$(/usr/sbin/sysctl -n hw.cputype 2>/dev/null)" = 7 ]'
        self.assertEqual(text.count(anchor), 1)
        (self.pkg / "install-driver.sh").write_text(text.replace(anchor, "true"))

    def run_drv(self, *args, ids=("1B80",)):
        env = dict(os.environ, PATH=f"{self.bin}:/usr/bin:/bin:/usr/sbin:/sbin", NM_TEST_IDS=" ".join(ids),
                   KC_NM="/usr/bin/true")
        r = subprocess.run(["/bin/bash", str(self.pkg / "install-driver.sh"), "--payload", str(self.pkg),
                            "--system", str(self.sys), "--data", str(self.data)] + list(args),
                           capture_output=True, text=True, env=env, timeout=120)
        return r.returncode, r.stdout + r.stderr

    def would(self, out, path):
        return f"would place: {self.data}{path}" in out

    def test_asked_for_on_a_pascal_card_the_collection_and_its_five_extensions_would_be_placed(self):
        rc, out = self.run_drv("--legacy-nvidia", "--dry-run")
        self.assertEqual(rc, 0, out)
        self.assertIn("experimental Maxwell/Pascal collection", out)
        self.assertTrue(self.would(out, KC), out)
        for n in LEG:
            self.assertTrue(self.would(out, f"/Library/Extensions/{n}.kext/Contents/MacOS/{n}"), n)
        self.assertTrue(self.would(out, "/Library/Extensions/NVRMFB.kext/Contents/MacOS/NVRMFB"))   # the standard extensions stay

    def test_the_collection_placed_is_the_maxwell_pascal_one_checked_against_its_own_list(self):
        # a Maxwell/Pascal collection that differs from MANIFEST-legacy stops the run: the check reads payload-legacy
        put(self.pkg / "payload-legacy" / KC.lstrip("/"), b"changed")
        rc, out = self.run_drv("--legacy-nvidia", "--dry-run")
        self.assertNotEqual(rc, 0)
        self.assertIn(f"changed {KC}", out)

    def test_golden_gates_environment_asks_for_it_and_the_command_line_overrides_it(self):
        os.environ["GG_LEGACY_NVIDIA"] = "1"
        try:
            rc, out = self.run_drv("--dry-run")
            self.assertEqual(rc, 0, out)
            self.assertIn("experimental Maxwell/Pascal collection", out)
            rc, out = self.run_drv("--no-legacy-nvidia", "--dry-run")
            self.assertIn("the standard collection", out)
        finally:
            del os.environ["GG_LEGACY_NVIDIA"]

    def test_not_asked_for_nothing_of_it_is_placed(self):
        rc, out = self.run_drv("--dry-run")
        self.assertEqual(rc, 0, out)
        self.assertIn("the standard collection", out)
        self.assertNotIn("payload-legacy", out)
        for n in LEG:
            self.assertNotIn(f"{n}.kext", out)

    def test_an_rtx_card_beside_the_pascal_card_gets_the_standard_collection(self):
        rc, out = self.run_drv("--legacy-nvidia", "--dry-run", ids=("1B80", "2D05"))
        self.assertEqual(rc, 0, out)
        self.assertIn("the standard collection", out)
        for n in LEG:
            self.assertNotIn(f"{n}.kext", out)

    def test_an_rtx_card_alone_gets_the_standard_collection_even_when_asked(self):
        rc, out = self.run_drv("--legacy-nvidia", "--dry-run", ids=("2D05",))
        self.assertEqual(rc, 0, out)
        self.assertIn("the standard collection", out)
        self.assertNotIn("NVRMLegacy.kext", out)

    def test_a_package_without_the_collection_installs_the_standard_one_instead(self):
        # never a machine without a display driver: asked for, but no collection in the package, is the standard one
        self.make_package(legacy=False)
        rc, out = self.run_drv("--legacy-nvidia", "--dry-run")
        self.assertEqual(rc, 0, out)
        self.assertIn("STANDARD INSTEAD", out)
        self.assertIn("the standard collection", out)
        self.assertTrue(self.would(out, KC), out)
        self.assertNotIn("NVRMLegacy.kext", out)

    def test_manifest_legacy_may_name_nothing_else(self):
        self.make_package(extra_legacy="/Library/NullMoth/kexts/Other.kext/Contents/Info.plist")
        rc, out = self.run_drv("--legacy-nvidia", "--dry-run")
        self.assertNotEqual(rc, 0)
        self.assertIn("MANIFEST-legacy names a file outside", out)

    def state(self):
        return self.data / "Library/NullMoth/golden-gate/driver"

    def test_the_remembered_choice_is_used_and_no_legacy_nvidia_overrides_it(self):
        self.state().mkdir(parents=True)
        (self.state() / "legacy-nvidia").write_text("")
        rc, out = self.run_drv("--dry-run")
        self.assertEqual(rc, 0, out)
        self.assertIn("experimental Maxwell/Pascal collection", out)
        rc, out = self.run_drv("--no-legacy-nvidia", "--dry-run")
        self.assertEqual(rc, 0, out)
        self.assertIn("the standard collection", out)

    def test_the_standard_collection_names_an_earlier_installs_extensions_for_removal(self):
        self.state().mkdir(parents=True)
        f = "/Library/Extensions/NVRMLegacy.kext/Contents/MacOS/NVRMLegacy"
        (self.state() / "added.list").write_text(f + "\n")
        put(self.data / f.lstrip("/"))
        rc, out = self.run_drv("--no-legacy-nvidia", "--dry-run")
        self.assertEqual(rc, 0, out)
        self.assertIn("would remove /Library/Extensions/NVRMLegacy.kext", out)
        self.assertTrue((self.data / f.lstrip("/")).exists(), "a dry run removes nothing")

    def test_uninstall_removes_the_extensions_the_maxwell_pascal_install_added(self):
        self.state().mkdir(parents=True)
        added = [f"/Library/Extensions/{n}.kext/Contents/MacOS/{n}" for n in LEG] + [KC]
        (self.state() / "added.list").write_text("".join(a + "\n" for a in added))
        for a in added:
            put(self.data / a.lstrip("/"))
        rc, out = self.run_drv("--uninstall")
        self.assertEqual(rc, 0, out)
        for a in added:
            self.assertFalse((self.data / a.lstrip("/")).exists(), a + " was left behind")


class GoldenGate(unittest.TestCase):
    def test_the_choice_comes_only_from_the_option_or_setup_never_from_detection(self):
        self.assertIn("--legacy-nvidia) LEGNV=1;;", GG)
        self.assertIn('LEGNV=0; [ "${GG_LEGACY_NVIDIA:-}" = 1 ] && LEGNV=1', GG)
        self.assertEqual(len(re.findall(r"\bLEGNV=1\b", GG)), 2, "only the option and setup's variable set it")
        setup = (ROOT / "mac/Resources/nullmoth-setup.sh").read_text()
        self.assertIn("--gg-legacy-nvidia) export GG_LEGACY_NVIDIA=1;;", setup)

    def test_only_the_nvidia_driver_installer_gets_it(self):
        self.assertIn('if [ "$LEGNV" = 1 ] && [ "$dkey" = driver ]; then export GG_LEGACY_NVIDIA=1; else unset GG_LEGACY_NVIDIA; fi', GG)
        drv = DRV.read_text()
        self.assertIn('[ "${GG_LEGACY_NVIDIA:-}" = 1 ] && LOPT=1', drv)
        # the command line wins over the environment
        self.assertLess(drv.index('[ "${GG_LEGACY_NVIDIA:-}" = 1 ] && LOPT=1'), drv.index('case "$LEGREQ" in 1) LOPT=1;; 0) LOPT=0;; esac'))

    def test_preflight_takes_a_maxwell_pascal_machine_only_with_the_option_and_the_kit(self):
        pre = GG[GG.index("preflight)\n  step"):]
        pre = pre[:pre.index("\n  else\n")]
        self.assertIn("elif legacy_wanted; then", pre)
        self.assertLess(pre.index("if legacy_in_kit; then"), pre.index("GFX=nvidia\n    else check 1"))
        self.assertIn('legacy_wanted() { [ "$LEGNV" = 1 ] && [ "$(legacynv_pick 1 $GPUS)" = legacy ]; }', GG)


def gg_func(name):
    start = GG.index("\n" + name + "() {") + 1
    first = GG[start:GG.index("\n", start) + 1]
    if first.rstrip().endswith("}"):                       # a one-line function
        return first
    return GG[start:GG.index("\n}\n", start) + 3]


class OpenRmLeftOutForOlderCards(unittest.TestCase):
    """NM-K0QGS1J8 (GTX 1050 Ti, 10DE:1C82, Beta 11): the boot loader still injected NVRM.kext on the Maxwell/Pascal
    route, NVRM claimed the card and answered go(2) with 0xe00002c7, and NVAccel and the userland driver look for
    NVRMLegacy only when NVRM is absent. Arms run the Golden Gate functions in bash on a real property list."""

    HELPERS = ("pex", "upper", "cget", "bundle_at", "index_of", "note", "bad", "card_supported",
               "identity_row_of_model", "carry_user_startup", "open_rm_off_without_its_card")

    def config(self, path, nvrm_enabled=True):
        add = [{"BundlePath": "Lilu.kext", "Enabled": True, "ExecutablePath": "Contents/MacOS/Lilu"},
               {"BundlePath": "NVRM.kext", "Enabled": nvrm_enabled, "ExecutablePath": "Contents/MacOS/NVRM"}]
        with open(path, "wb") as f:
            plistlib.dump({"Kernel": {"Add": add}}, f)

    def run_gg(self, gfx, gpus, extra=""):
        with tempfile.TemporaryDirectory() as d:
            oc = os.path.join(d, "OC")
            os.makedirs(os.path.join(oc, "Kexts"))
            ac = os.path.join(oc, "config.plist")
            self.config(ac)
            script = "set -u\n" + "".join(gg_func(n) for n in self.HELPERS) + (
                'HERE="%s"; IDENTITY_TABLE=""; AC="%s"; GFX="%s"; GPUS="%s"\n'
                'open_rm_off_without_its_card; echo "rc=$?"\n%s'
                % (ROOT / "mac/Resources", ac, gfx, gpus, extra.replace("@D", d)))
            r = subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, timeout=60)
            with open(ac, "rb") as f:
                add = plistlib.load(f)["Kernel"]["Add"]
            return r.stdout + r.stderr, [(e["BundlePath"], e["Enabled"]) for e in add]

    def test_a_pascal_card_alone_turns_nvrm_off_and_says_why(self):
        out, add = self.run_gg("nvidia", "1C82")
        self.assertIn("rc=0", out)
        self.assertEqual(add, [("Lilu.kext", True), ("NVRM.kext", False)])
        self.assertIn("NOTE no NVIDIA card here is one NullMoth's resource manager (NVRM) drives (1C82)", out)

    def test_a_maxwell_card_alone_turns_nvrm_off_too(self):
        _, add = self.run_gg("nvidia", "13c2")
        self.assertEqual(add[1], ("NVRM.kext", False))

    def test_a_card_older_than_kepler_alone_turns_nvrm_off(self):
        # Tesla/Fermi cards have no Metal driver; whichever path such a machine reaches, NVRM is not left on for it
        for gpus in ("06C0", "1080", "0A65"):
            out, add = self.run_gg("nvidia", gpus)
            self.assertEqual(add[1], ("NVRM.kext", False), gpus)
            self.assertIn("NOTE no NVIDIA card here is one NullMoth's resource manager (NVRM) drives (%s)" % gpus, out)

    def test_the_test_path_a_fermi_only_machine_gets_never_stages_nvrm(self):
        # the shipping kit lists NVRM.kext under only.nvidia, and not_for_this leaves that set out on the test path
        script = "set -u\n" + "".join(gg_func(n) for n in ("pex", "kv", "in_kit_list", "not_for_this")) + (
            'KIT="%s"; MANIFEST=v3-kit.json; EFIKIND=pc; HYBRID=0\n'
            'for GFX in test nvidia; do not_for_this NVRM.kext && echo "$GFX out" || echo "$GFX kept"; done\n' % (ROOT / "kit"))
        out = subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, timeout=60).stdout.split("\n")
        self.assertEqual(out[:2], ["test out", "nvidia kept"])

    def test_control_a_fermi_card_beside_an_rtx_card_keeps_nvrm_on(self):
        self.assertEqual(self.run_gg("nvidia", "06C0 2D05")[1][1], ("NVRM.kext", True))

    def test_control_an_rtx_card_keeps_nvrm_on(self):
        out, add = self.run_gg("nvidia", "2D05")
        self.assertEqual(add[1], ("NVRM.kext", True))
        self.assertNotIn("NOTE", out)

    def test_control_an_rtx_card_beside_a_pascal_one_keeps_nvrm_on(self):
        _, add = self.run_gg("nvidia", "1C82 2D05")
        self.assertEqual(add[1], ("NVRM.kext", True))

    def test_control_no_card_read_or_another_graphics_path_changes_nothing(self):
        self.assertEqual(self.run_gg("nvidia", "")[1][1], ("NVRM.kext", True))
        self.assertEqual(self.run_gg("apple", "1C82")[1][1], ("NVRM.kext", True))

    def test_a_renewal_does_not_carry_the_old_enabled_nvrm_back(self):
        # the config in use (an earlier kit's) has NVRM on; the renewed set keeps its own entry, off, and gains no second one
        carry = ('mkdir -p "@D/old/Kexts/NVRM.kext"; python3 -c "import plistlib; plistlib.dump({\'Kernel\': {\'Add\': '
                 '[{\'BundlePath\': \'NVRM.kext\', \'Enabled\': True}]}}, open(\'@D/old/config.plist\', \'wb\'))"\n'
                 'carry_user_startup "@D/old/config.plist" "@D/OC"; echo "carry=$?"\n')
        out, add = self.run_gg("nvidia", "1C82", carry)
        self.assertIn("carry=0", out)
        self.assertEqual(add, [("Lilu.kext", True), ("NVRM.kext", False)])
        self.assertNotIn("kept the user's own kext: NVRM.kext", out)

    def test_apply_kit_makes_the_choice_before_the_config_is_checked(self):
        ak = gg_func("apply_kit")
        self.assertLess(ak.index("legacy_wifi \"$kd\" || return 1"), ak.index("open_rm_off_without_its_card || return 1"))
        self.assertLess(ak.index("open_rm_off_without_its_card || return 1"), ak.index('plutil -lint "$AC"'))

    def test_mutant_without_the_card_check_fails_the_rtx_control(self):
        global GG
        anchor = '  for g in $GPUS; do card_supported "$g" && return 0; done\n'
        self.assertEqual(GG.count(anchor), 1)
        saved = GG
        try:
            GG = GG.replace(anchor, "")
            self.assertEqual(self.run_gg("nvidia", "2D05")[1][1], ("NVRM.kext", False))
        finally:
            GG = saved


if __name__ == "__main__":
    unittest.main()
