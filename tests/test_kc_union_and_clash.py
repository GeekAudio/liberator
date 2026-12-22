"""The shared auxiliary kernel collection: every installer keeps the other packages' extensions in it, and refuses a set
in which two different bundles define the same OSMetaClass (kit/lib/common.sh block kcset).

The nm and PlistBuddy calls are real on macOS; nm is replaced by a script that prints configured symbols so the arms do
not need built kexts. The Beta 7 pair (NMXAudio from the driver package, NMXGPU from the iGPU package) is the positive
control and is read with the real nm from the kit named by NULLMOTH_B7_KIT; without it that arm is skipped with a reason.
"""
import os
import plistlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
COMMON = os.path.join(ROOT, "kit", "lib", "common.sh")
PB = "/usr/libexec/PlistBuddy"
FAKE_NM = '#!/bin/bash\nf="${!#}"; cat "$KC_SYMS/$(basename "$f")" 2>/dev/null\nexit 0\n'


def sym(name):
    return f"0000000000001000 S __ZN{len(name)}{name}10gMetaClassE"


def block_text():
    t = open(COMMON).read()
    return re.search(r"^# >>> common\.sh kcset\n.*?^# <<< common\.sh kcset\n", t, re.S | re.M).group(0)


@unittest.skipUnless(os.path.exists(PB), "SKIP: PlistBuddy is missing (not macOS)")
class KcSet(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="kcset-")
        self.syms = os.path.join(self.tmp, "syms")
        os.makedirs(self.syms)
        self.nm = os.path.join(self.tmp, "fakenm")
        with open(self.nm, "w") as fh:
            fh.write(FAKE_NM)
        os.chmod(self.nm, 0o755)
        self.lib = os.path.join(self.tmp, "kcset.sh")
        with open(self.lib, "w") as fh:
            fh.write(block_text())

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def kext(self, parent, name, ident, classes):
        k = os.path.join(parent, name)
        os.makedirs(os.path.join(k, "Contents", "MacOS"))
        exe = name[:-5]
        with open(os.path.join(k, "Contents", "Info.plist"), "wb") as fh:
            plistlib.dump({"CFBundleIdentifier": ident, "CFBundleExecutable": exe}, fh)
        with open(os.path.join(k, "Contents", "MacOS", exe), "wb") as fh:
            fh.write(b"\0")
        with open(os.path.join(self.syms, exe), "w") as fh:
            fh.write("\n".join(sym(c) for c in classes) + "\n")
        return k

    def sh(self, body, stdin=""):
        env = dict(os.environ, KC_NM=self.nm, KC_SYMS=self.syms)
        return subprocess.run(["/bin/bash", "-c", f". '{self.lib}'; {body}"], input=stdin, capture_output=True, text=True, env=env)

    def gate(self, *kexts):
        return self.sh("kc_clash_gate", "\n".join(kexts) + "\n")

    def test_two_bundles_defining_one_class_are_refused_and_both_are_named(self):
        a = self.kext(self.tmp, "NMXAudio.kext", "com.nullmoth.NMXAudio", ["NMXAudio", "NMXIrq"])
        g = self.kext(self.tmp, "NMXGPU.kext", "com.nullmoth.NMXGPU", ["NMXGPU", "NMXIrq"])
        r = self.gate(a, g)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn("NMXIrq", r.stdout)
        self.assertIn("NMXAudio.kext", r.stdout)
        self.assertIn("NMXGPU.kext", r.stdout)

    def test_the_fixed_pair_with_distinct_class_names_passes(self):
        a = self.kext(self.tmp, "NMXAudio.kext", "com.nullmoth.NMXAudio", ["NMXAudio", "NMXAudioIrq"])
        g = self.kext(self.tmp, "NMXGPU.kext", "com.nullmoth.NMXGPU", ["NMXGPU", "NMXIrq"])
        r = self.gate(a, g)
        self.assertEqual((r.returncode, r.stdout), (0, ""), r.stderr)

    def test_the_same_bundle_in_two_places_is_not_a_clash(self):
        a = self.kext(self.tmp, "NMXAudio.kext", "com.nullmoth.NMXAudio", ["NMXAudio", "NMXIrq"])
        other = os.path.join(self.tmp, "other")
        os.makedirs(other)
        b = self.kext(other, "NMXAudio.kext", "com.nullmoth.NMXAudio", ["NMXAudio", "NMXIrq"])
        self.assertEqual(self.gate(a, b).returncode, 0)

    def test_a_bundle_with_no_classes_and_a_missing_folder_do_not_stop_the_gate(self):
        a = self.kext(self.tmp, "Plain.kext", "com.nullmoth.Plain", [])
        r = self.gate(a, os.path.join(self.tmp, "not-there"))
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_a_class_name_that_ends_in_digits_is_read_whole(self):
        a = self.kext(self.tmp, "A.kext", "com.x.A", ["Foo10"])
        b = self.kext(self.tmp, "B.kext", "com.x.B", ["Foo"])
        self.assertEqual(self.gate(a, b).returncode, 0)      # Foo10 and Foo are different classes
        c = self.kext(self.tmp, "C.kext", "com.x.C", ["Foo10"])
        self.assertEqual(self.gate(a, c).returncode, 1)

    def test_the_beta7_pair_is_refused_with_the_real_nm(self):
        kit = os.environ.get("NULLMOTH_B7_KIT", "")
        audio = os.path.join(kit, "driver", "payload", "Library", "Extensions", "NMXAudio.kext")
        gpu = os.path.join(kit, "driver_test", "payload", "Library", "Extensions", "NMXGPU.kext")
        if not (os.path.isdir(audio) and os.path.isdir(gpu)):
            self.skipTest("SKIP: NULLMOTH_B7_KIT does not hold driver/ and driver_test/ payloads; the real pair was not checked")
        env = dict(os.environ)
        env.pop("KC_NM", None)
        r = subprocess.run(["/bin/bash", "-c", f". '{self.lib}'; kc_clash_gate"], input=f"{audio}\n{gpu}\n", capture_output=True,
                           text=True, env=env)
        self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
        self.assertIn("NMXIrq", r.stdout)

    def volume(self):
        data = os.path.join(self.tmp, "data")
        os.makedirs(os.path.join(data, "Library", "Extensions"))
        return data

    def record(self, data, package, lines):
        d = os.path.join(data, "Library", "NullMoth", "golden-gate", package)
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, "added.list"), "w") as fh:
            fh.write("\n".join(lines) + "\n")

    def test_another_packages_kexts_are_found_and_the_callers_own_are_not(self):
        data = self.volume()
        ext = os.path.join(data, "Library", "Extensions")
        self.kext(ext, "NMXGPU.kext", "com.nullmoth.NMXGPU", [])
        self.kext(ext, "NVRM.kext", "com.nullmoth.NVRM", [])
        self.kext(ext, "Gone.kext", "com.nullmoth.Gone", [])
        shutil.rmtree(os.path.join(ext, "Gone.kext"))
        self.record(data, "igpu", ["D:/Library/Extensions/NMXGPU.kext", "D:/Library/NullMoth/firmware"])
        self.record(data, "driver", ["/Library/Extensions/NVRM.kext/Contents/MacOS/NVRM", "/Library/Extensions/Gone.kext/Contents/Info.plist"])
        for me, want in (("apple", ["NMXGPU.kext", "NVRM.kext"]), ("igpu", ["NVRM.kext"]), ("driver", ["NMXGPU.kext"])):
            r = self.sh(f"kc_installed_kexts '{data}' {me}")
            self.assertEqual(sorted(os.path.basename(x) for x in r.stdout.split()), want, me)

    def test_a_volume_with_no_other_package_returns_nothing(self):
        data = self.volume()
        self.record(data, "igpu", ["D:/Library/Extensions/NMXGPU.kext"])
        self.assertEqual(self.sh(f"kc_installed_kexts '{data}' igpu").stdout, "")

    def read(self, rel):
        return open(os.path.join(ROOT, rel)).read()

    def test_every_installer_carries_the_block_and_runs_the_gate_before_it_writes(self):
        igpu = self.read("kit/driver_test/install-igpu.sh")
        apple = self.read("kit/driver_apple/install-apple.sh")
        drv = self.read("kit/driver/install-driver.sh")
        for name, t in (("igpu", igpu), ("apple", apple), ("driver", drv)):
            self.assertIn("# >>> common.sh kcset", t, name)
            self.assertIn("kc_clash_gate", t[t.index("# <<< common.sh kcset"):], name)
        # igpu: union and gate come before the dry-run exit and before kmutil; apple: before kmutil create; driver: before step 2
        self.assertLess(igpu.index('clash=$(printf'), igpu.index('if [ "$MODE" != "--apply" ]'))
        self.assertLess(igpu.index("kc_installed_kexts \"$DATA\" igpu)\"\nclash="), igpu.rindex('"$KMUTIL" create -n aux'))
        self.assertLess(apple.index('clash=$(printf'), apple.index('"$KMUTIL" create -n aux'))
        self.assertLess(drv.index("KCCLASH=$("), drv.index('echo "== 2. the driver'))
        self.assertLess(drv.index("kc_installed_kexts \"$DATA\" driver"), drv.index('echo "== 2. the driver'))

    def test_igpu_uninstall_relinks_for_the_other_packages_instead_of_restoring_an_old_collection(self):
        igpu = self.read("kit/driver_test/install-igpu.sh")
        un = igpu[igpu.index('if [ "$MODE" = "--uninstall" ]'):igpu.index('echo "STEP the payload"')]
        self.assertIn("kc_installed_kexts", un)
        self.assertIn('"$KMUTIL" create', un)
        self.assertIn("NOTE could not relink", un)


if __name__ == "__main__":
    unittest.main()
