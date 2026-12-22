#!/usr/bin/env python3
"""setup --itlwm on|off: ForbiddenItlwm in place of AirportItlwm, gated on the live macOS version, undone byte for byte.
Runs the real stage text from nullmoth-setup.sh against fake config.plist files with stubbed sw_vers and curl."""
import hashlib, os, pathlib, plistlib, shutil, subprocess, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from p1401 import forbidden_itlwm as py_gate  # noqa: E402

TEXT = (ROOT / "mac/Resources/nullmoth-setup.sh").read_text()
a = TEXT.index('if [ -n "${ITLWM:-}" ]; then')
STAGE = TEXT[a:TEXT.index("# end itlwm stage", a)]
GETHAS = "\n".join(l for l in TEXT.split("\n") if l.startswith("has() {") or l.startswith("get() {"))
B = "7C436110-AB2A-4BBB-A880-FE41995C9F82"
FWZ, BTZ = {}, {}


def make_zip(path, kext):
    d = pathlib.Path(tempfile.mkdtemp()) / kext
    (d / "Contents").mkdir(parents=True)
    (d / "Contents/Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier": "x." + kext}))
    subprocess.run(["/usr/bin/ditto", "-c", "-k", "--keepParent", str(d), str(path)], check=True)


def sha(p):
    return hashlib.sha256(pathlib.Path(p).read_bytes()).hexdigest()


class Rig:
    def __init__(self, add=None, args="-v", version="26.7.2", build="25G332", bad_zip=False):
        self.t = pathlib.Path(tempfile.mkdtemp())
        self.efi = self.t / "EFI/OC"
        (self.efi / "Kexts/Lilu.kext").mkdir(parents=True)
        self.C = self.efi / "config.plist"
        add = add if add is not None else [{"BundlePath": "Lilu.kext", "Enabled": True}, {"BundlePath": "AirportItlwm.kext", "Enabled": True},
                                           {"BundlePath": "Other.kext", "Enabled": True}]
        self.C.write_bytes(plistlib.dumps({"Kernel": {"Add": add}, "NVRAM": {"Add": {B: {"boot-args": args}}}}))
        self.orig = self.C.read_bytes()
        self.srv = self.t / "srv"; self.srv.mkdir()
        make_zip(self.srv / "fw.zip", "ForbiddenItlwm.kext"); make_zip(self.srv / "bt.zip", "BTLEAdvFixup.kext")
        self.fsha, self.bsha = sha(self.srv / "fw.zip"), ("0" * 64 if bad_zip else sha(self.srv / "bt.zip"))
        self.st = self.t / "state"; self.st.mkdir()
        self.bin = self.t / "bin"; self.bin.mkdir()
        (self.bin / "sw_vers").write_text(f'#!/bin/bash\n[ "$1" = -buildVersion ] && echo {build} || echo {version}\n')
        (self.bin / "curl").write_text('#!/bin/bash\nwhile [ $# -gt 0 ]; do case "$1" in -o) o=$2; shift;; http*) u=$1;; esac; shift; done\n'
                                       f'case "$u" in *Tahoe.zip|*Sequoia.zip) case "$u" in *BTLE*) cp {self.srv}/bt.zip "$o";; *) cp {self.srv}/fw.zip "$o";; esac;; *) exit 22;; esac\n')
        for f in self.bin.iterdir():
            f.chmod(0o755)

    def run(self, mode):
        stage = STAGE
        for fam in ("Tahoe", "Sequoia"):   # pin the fake zips' hashes in place of the real ones
            pin = {"Tahoe": py_gate.PINS[26], "Sequoia": py_gate.PINS[15]}[fam]
            stage = stage.replace(pin[2], self.fsha).replace(pin[5], self.bsha)
        script = (f'PATH={self.bin}:$PATH; B={B}; C={self.C}; ST={self.st}; ITLWM={mode}\n'
                  'ok() { echo "OK $*"; }; step() { echo "STEP $*"; }; note() { echo "NOTE $*"; }; stop() { echo "STOP $*"; exit 1; }\n'
                  'cleanup() { [ -n "${KT:-}" ] && rm -rf "$KT"; }; ro_why() { :; }\n' + GETHAS + "\n" + stage)
        p = subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, timeout=60)
        return p.returncode, p.stdout

    def cfg(self):
        return plistlib.loads(self.C.read_bytes())

    def kexts(self):
        return sorted(f.name for f in (self.efi / "Kexts").iterdir())


class Itlwm(unittest.TestCase):
    def test_apply_then_undo_returns_the_config_byte_for_byte(self):
        r = Rig()
        rc, out = r.run("on")
        self.assertEqual(rc, 0, out)
        cfg = r.cfg(); add = cfg["Kernel"]["Add"]
        paths = [k["BundlePath"] for k in add]
        self.assertEqual(paths[:3], ["Lilu.kext", "BTLEAdvFixup.kext", "ForbiddenItlwm.kext"], paths)
        self.assertFalse(next(k for k in add if k["BundlePath"] == "AirportItlwm.kext")["Enabled"])
        self.assertIn("-btleadv", cfg["NVRAM"]["Add"][B]["boot-args"].split())
        self.assertEqual(r.kexts(), ["BTLEAdvFixup.kext", "ForbiddenItlwm.kext", "Lilu.kext"])
        self.assertTrue((r.st / "itlwm-state").exists())
        self.assertEqual([f.name for f in r.efi.iterdir() if "new" in f.name], [])      # no working copy left behind
        rc, out = r.run("off")
        self.assertEqual(rc, 0, out)
        self.assertEqual(r.C.read_bytes(), r.orig)
        self.assertEqual(r.kexts(), ["Lilu.kext"])
        self.assertFalse((r.st / "itlwm-state").exists())

    def test_a_second_on_changes_nothing(self):
        r = Rig(); r.run("on"); first = r.C.read_bytes()
        rc, out = r.run("on")
        self.assertEqual((rc, r.C.read_bytes()), (0, first), out)

    def test_a_version_the_author_does_not_list_is_refused_and_nothing_changes(self):
        for v, b in (("26.8", "25H1"), ("27.0", "26A1"), ("15.9", "24H1"), ("26.7.4", "25G999")):
            r = Rig(version=v, build=b)
            rc, out = r.run("on")
            self.assertEqual(rc, 1, (v, out))
            self.assertIn("STOP", out)
            self.assertEqual((r.C.read_bytes(), r.kexts(), (r.st / "itlwm-state").exists()), (r.orig, ["Lilu.kext"], False), v)

    def test_a_beta_build_the_author_lists_is_accepted(self):
        rc, out = Rig(version="26.7.4", build="25G422").run("on")
        self.assertEqual(rc, 0, out)

    def test_a_config_with_no_airportitlwm_is_refused_untouched(self):
        r = Rig(add=[{"BundlePath": "Lilu.kext", "Enabled": True}, {"BundlePath": "Other.kext", "Enabled": True}])
        rc, out = r.run("on")
        self.assertEqual(rc, 1, out)
        self.assertIn("no AirportItlwm", out)
        self.assertEqual((r.C.read_bytes(), r.kexts()), (r.orig, ["Lilu.kext"]))

    def test_a_download_that_fails_its_checksum_changes_nothing(self):
        r = Rig(bad_zip=True)
        rc, out = r.run("on")
        self.assertEqual(rc, 1, out)
        self.assertIn("SHA-256", out)
        self.assertEqual((r.C.read_bytes(), r.kexts()), (r.orig, ["Lilu.kext"]))

    def test_off_without_on_is_refused(self):
        r = Rig()
        rc, out = r.run("off")
        self.assertEqual((rc, r.C.read_bytes()), (1, r.orig), out)

    def test_undo_after_the_config_was_edited_removes_only_what_was_recorded(self):
        r = Rig(); r.run("on")
        cfg = r.cfg(); cfg["Kernel"]["Add"].append({"BundlePath": "UserAdded.kext", "Enabled": True})
        cfg["NVRAM"]["Add"][B]["boot-args"] += " keepme=1"
        r.C.write_bytes(plistlib.dumps(cfg))
        rc, out = r.run("off")
        self.assertEqual(rc, 0, out)
        cfg = r.cfg(); add = {k["BundlePath"]: k["Enabled"] for k in cfg["Kernel"]["Add"]}
        self.assertEqual(add, {"Lilu.kext": True, "AirportItlwm.kext": True, "Other.kext": True, "UserAdded.kext": True})
        self.assertEqual(cfg["NVRAM"]["Add"][B]["boot-args"].split(), ["-v", "keepme=1"])
        self.assertEqual(r.kexts(), ["Lilu.kext"])

    def test_an_airportitlwm_that_was_already_off_stays_off_after_undo(self):
        r = Rig(add=[{"BundlePath": "Lilu.kext", "Enabled": True}, {"BundlePath": "AirportItlwm.kext", "Enabled": False}]); r.run("on")
        cfg = r.cfg(); cfg["NVRAM"]["Add"][B]["boot-args"] += " x=1"; r.C.write_bytes(plistlib.dumps(cfg))
        rc, out = r.run("off")
        self.assertEqual(rc, 0, out)
        self.assertFalse(next(k for k in r.cfg()["Kernel"]["Add"] if k["BundlePath"] == "AirportItlwm.kext")["Enabled"])


class Parity(unittest.TestCase):
    """The shell's pins and version table are the Python module's: p1401/forbidden_itlwm.py is the one that is reviewed."""
    def test_pins_in_the_script_equal_the_module(self):
        for row in py_gate.PINS.values():
            for field in (row[0], row[2], row[3], row[5]):
                self.assertIn(str(field), STAGE)

    def test_the_shell_gate_agrees_with_offer_on_every_listed_and_some_unlisted_versions(self):
        versions = [(v, "24Gxxx") for fam in py_gate.LISTED_VERSIONS.values() for v in fam]
        versions += [("26.7.4", "25G422"), ("26.7.4", "25G1"), ("26.8", "x"), ("15.9", "x"), ("14.8.9", "x"), ("27.0", "x"), ("15.7.5", "x"), ("26.6", "x")]
        fn = STAGE[STAGE.index("  itlwm_offer() {"):STAGE.index("  kix() {")]
        for v, b in versions:
            r = subprocess.run(["/bin/bash", "-c", fn + f'\nitlwm_offer {v} {b} && echo "$ITZ_FW"'], capture_output=True, text=True)
            want = py_gate.offer(v, b)
            self.assertEqual(r.stdout.strip(), want[0] if want else "", (v, b))


if __name__ == "__main__":
    unittest.main()
