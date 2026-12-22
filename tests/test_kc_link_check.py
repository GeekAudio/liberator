"""realmac27/tools/kc-link-check.sh: the link-only check for a PC booted in macOS 27. It runs here against a fake system root with
a stand-in kmutil, so the arms prove what the script reads, what it runs, where it writes, and what it says. A static scan
(with planted controls that must be caught) proves the script has no install, boot, nvram or outside-write command. The real
kmutil link is the PC's step."""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRIPT = os.path.join(HERE, "realmac27", "tools", "kc-link-check.sh")
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

STUB = r'''#!/bin/bash
# stand-in kmutil: logs every call; `create` writes the -b ids it was given to the -A file; `inspect` prints the -A file
echo "$@" >> "$STUB_LOG"
verb=$1; shift
A=; ids=(); arch=
while [ $# -gt 0 ]; do case "$1" in -A) A=$2; shift 2;; -b) ids+=("$2"); shift 2;; -a) arch=$2; shift 2;; *) shift;; esac; done
# the real kmutil on a Liberator 27 believes the host is arm64e: a call without -a x86_64 fails with rc 71
[ "$arch" = x86_64 ] || { echo "kmutil: error: Binary is for x86_64, but needed arch arm64e" >&2; exit 71; }
case "$verb" in
  create) [ "${STUB_RC:-0}" = 0 ] || { echo "${STUB_ERR:-kmutil: error: could not link}" >&2; exit "${STUB_RC}"; }
          mkdir -p "$(dirname "$A")"; : > "$A"
          for i in "${ids[@]}"; do [ "$i" = "${STUB_DROP:-}" ] || echo "$i" >> "$A"; done;;
  inspect) if [ -n "${STUB_THREE:-}" ]; then
             printf 'Boot Kernel Collection:\n  /x/BootKernelExtensions.kc\n    com.apple.driver.AppleAHCIPort\n    com.apple.driver.AppleUSBHost\n'
             printf 'System Kernel Collection:\n  /x/SystemKernelExtensions.kc\n    com.apple.driver.AppleAPFS\n'
             printf 'Auxiliary Kernel Collection:\n  /x/AuxiliaryKernelExtensions.kc\n'
             sed 's/^/    /' "$A"
           else cat "$A"; fi;;
  *) echo "unexpected kmutil verb $verb" >&2; exit 9;;
esac
'''

FORBIDDEN = [r"\bnvram\b", r"\bbless\b", r"\bkextcache\b", r"\bkmutil\s+(install|load|unload|trigger-panic-medic|clear-staging|configure-boot)\b",
             r"\bcsrutil\b", r"\bdiskutil\s+(mount|unmount|apfs|eject)\b", r"(^|[\s;&|])mount\s", r"\blaunchctl\b", r"\b(reboot|shutdown)\b",
             r"\bsudo\b.*\bcp\b", r"\bkmutil\s+create\b.*\s-(?:-volume-root|-boot-path)\b"]
WRITE_VERBS = re.compile(r"(^|[\s;&|(])(/bin/)?(/usr/bin/)?(/usr/sbin/)?(cp|mv|rm|mkdir|chown|chmod|ln|tee|dd|touch|install|rsync|ditto)\s")
REDIRECT = re.compile(r"(?<![0-9&<])>>?\s*([^\s&|;)]+)")


def violations(text):
    """Lines of a shell script that run a forbidden command or write somewhere that is not under $W."""
    bad = []
    for n, line in enumerate(text.split("\n"), 1):
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        for pat in FORBIDDEN:
            if re.search(pat, s):
                bad.append((n, f"forbidden command /{pat}/", s))
        if WRITE_VERBS.search(s) and '"$W' not in s and "$W/" not in s:
            bad.append((n, "writes outside $W", s))
        for m in REDIRECT.finditer(s):
            target = m.group(1).strip("\"'")
            if target not in ("/dev/null", "&1", "&2") and not target.startswith("$W"):
                bad.append((n, f"redirects to {target}", s))
    return bad


class Static(unittest.TestCase):
    def setUp(self):
        with open(SCRIPT, encoding="utf-8") as fh:
            self.text = fh.read()

    def test_the_script_is_valid_shell_and_has_no_forbidden_command_or_outside_write(self):
        subprocess.run(["bash", "-n", SCRIPT], check=True)
        self.assertEqual(violations(self.text), [])

    def test_planted_installs_and_outside_writes_are_each_caught(self):
        # positive controls: an empty result above means nothing until the scan has found these
        plants = ["nvram -d boot-args", "bless --mount / --setBoot", "cp x /Library/KernelCollections/AuxiliaryKernelExtensions.kc",
                  "echo x > /etc/hosts", "kmutil install --update-all", "diskutil mount disk1s7", "mount -t apfs /dev/disk1s7 /mnt",
                  "kextcache -i /", "/bin/rm -rf /Library/Extensions/NMXAudio.kext", "chown -R root:wheel /Library/Extensions",
                  "kmutil create --volume-root / -A out"]
        for plant in plants:
            self.assertTrue(violations(self.text + "\n" + plant + "\n"), plant)

    def test_every_write_in_the_script_names_the_work_folder_and_the_folder_is_the_fixed_temp_one(self):
        self.assertIn("W=/var/tmp/nmx-kclink\n", self.text)
        self.assertEqual(len(re.findall(r"^W=", self.text, re.M)), 1)
        # the only other assignment to W is the test hook, behind NMX_KCLINK_TEST
        self.assertEqual(len(re.findall(r"W=\$NMX_KCLINK_TEST", self.text)), 1)

    def test_a_work_folder_outside_the_temp_areas_is_refused(self):
        self.assertIn("refusing a work folder outside the temp areas", self.text)


def tree_hash(root):
    h = hashlib.sha256()
    for here, dirs, files in os.walk(root):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(here, f)
            h.update(os.path.relpath(p, root).encode())
            if os.path.isfile(p) and not os.path.islink(p):
                h.update(open(p, "rb").read())
    return h.hexdigest()


def kext(folder, name, ident, exe=True):
    k = os.path.join(folder, name)
    os.makedirs(os.path.join(k, "Contents", "MacOS"))
    import plistlib
    with open(os.path.join(k, "Contents", "Info.plist"), "wb") as fh:
        plistlib.dump({"CFBundleIdentifier": ident, "CFBundleExecutable": name[:-5]}, fh)
    if exe:
        open(os.path.join(k, "Contents", "MacOS", name[:-5]), "wb").write(b"\0" * 16)
    return k


@unittest.skipUnless(os.path.exists("/usr/libexec/PlistBuddy"), "SKIP: PlistBuddy is missing (macOS only)")
class Run(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="kclink-")
        self.root = os.path.join(self.tmp, "root")
        self.work = os.path.join(self.tmp, "work")
        self.log = os.path.join(self.tmp, "stub.log")
        stub = os.path.join(self.tmp, "kmutil")
        open(stub, "w").write(STUB)
        os.chmod(stub, 0o755)
        self.stub = stub
        self.lipo = os.path.join(self.tmp, "lipo")
        open(self.lipo, "w").write("#!/bin/bash\necho \"${LIPO_ARCHS:-x86_64}\"\n")
        os.chmod(self.lipo, 0o755)
        grp = "F8DFF26F-0000-0000-0000-000000000000"
        self.grp = grp
        sysdir = os.path.join(self.root, "System", "Library", "KernelCollections")
        pre = os.path.join(self.root, "System", "Volumes", "Preboot", grp, "boot", "System", "Library", "KernelCollections")
        for d, body in ((sysdir, b"system-copy"), (pre, b"preboot-copy")):
            os.makedirs(d)
            for k in ("BootKernelExtensions.kc", "SystemKernelExtensions.kc"):
                open(os.path.join(d, k), "wb").write(body + k.encode())
        os.makedirs(os.path.join(self.root, "System", "Library", "Kernels"))
        open(os.path.join(self.root, "System", "Library", "Kernels", "kernel"), "wb").write(b"kernel")
        os.makedirs(os.path.join(self.root, "Library", "KernelCollections"))
        open(os.path.join(self.root, "Library", "KernelCollections", "AuxiliaryKernelExtensions.kc"), "w").write(
            "com.apple.kext.AMDSupport\ncom.nullmoth.NMXAudio\n")
        exts = os.path.join(self.root, "Library", "Extensions")
        os.makedirs(exts)
        kext(exts, "NMXAudio.kext", "com.nullmoth.NMXAudio")
        kext(exts, "Unrelated.kext", "com.example.Unrelated")
        kext(exts, "NMXRTC.kext", "com.nullmoth.NMXRTC")                    # an old copy: the one given on the command line wins
        self.rtc = kext(os.path.join(self.tmp, "built"), "NMXRTC.kext", "com.nullmoth.NMXRTC")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def run_script(self, *args, env=None):
        e = dict(os.environ, NMX_KCLINK_TEST=self.work, NMX_KCLINK_ROOT=self.root, NMX_KCLINK_KMUTIL=self.stub,
                 NMX_KCLINK_LIPO=self.lipo, NMX_KCLINK_GROUP=self.grp, STUB_LOG=self.log)
        e.update(env or {})
        return subprocess.run(["bash", SCRIPT, *args], capture_output=True, text=True, env=e)

    def test_a_good_link_passes_reads_prebootcopies_into_the_work_folder_and_changes_nothing_else(self):
        before = tree_hash(self.root)
        r = self.run_script("--rtc", self.rtc)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        for line in ("kmutil rc 0", "com.nullmoth.NMXRTC inside: yes", "KC LINK CHECK: PASS", "wrote only under",
                     "collections read from the Preboot boot folder", "DIFFERS from the system volume's copy"):
            self.assertIn(line, r.stdout)
        self.assertIn(self.work, r.stdout)                                           # the log path
        self.assertEqual(open(os.path.join(self.work, "kc", "BootKernelExtensions.kc"), "rb").read(), b"preboot-copyBootKernelExtensions.kc")
        repo = sorted(os.listdir(os.path.join(self.work, "repo")))
        self.assertEqual(repo, ["NMXAudio.kext", "NMXRTC.kext"])                      # the unrelated kext is not linked
        self.assertEqual(before, tree_hash(self.root))                               # the fake system root is byte for byte unchanged

    def test_every_kmutil_call_is_create_or_inspect_and_the_output_is_inside_the_work_folder(self):
        self.run_script("--rtc", self.rtc)
        calls = open(self.log).read().strip().split("\n")
        self.assertTrue(calls)
        for c in calls:
            self.assertRegex(c, r"^(create|inspect) ")
        create = [c for c in calls if c.startswith("create ")][0]
        self.assertIn(f"-A {self.work}/out/aux.kc", create)
        self.assertIn("-b com.nullmoth.NMXRTC", create)
        self.assertIn("-b com.apple.kext.AMDSupport", create)
        self.assertIn("-a x86_64", create)

    def test_a_link_that_leaves_nmxrtc_out_fails_even_though_kmutil_returned_zero(self):
        r = self.run_script("--rtc", self.rtc, env={"STUB_DROP": "com.nullmoth.NMXRTC"})
        self.assertEqual(r.returncode, 1)
        self.assertIn("kmutil rc 0", r.stdout)
        self.assertIn("com.nullmoth.NMXRTC inside: NO", r.stdout)
        self.assertIn("KC LINK CHECK: FAIL", r.stdout)

    def test_a_kmutil_failure_is_reported_with_its_return_code_and_tail(self):
        r = self.run_script("--rtc", self.rtc, env={"STUB_RC": "70"})
        self.assertEqual(r.returncode, 1)
        self.assertIn("kmutil rc 70", r.stdout)
        self.assertIn("could not link", r.stdout)

    def test_the_host_name_is_not_consulted_only_the_kernels_architecture(self):
        # a Liberator 27 reports uname -m "Mac15,14" and an Apple CPU: a fake uname first in PATH must change nothing
        fake = os.path.join(self.tmp, "bin")
        os.makedirs(fake)
        open(os.path.join(fake, "uname"), "w").write("#!/bin/bash\necho Mac15,14\n")
        os.chmod(os.path.join(fake, "uname"), 0o755)
        r = self.run_script("--rtc", self.rtc, env={"PATH": fake + ":" + os.environ["PATH"]})
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_an_arm_kernel_stops_the_run_and_names_what_lipo_said(self):
        r = self.run_script("--rtc", self.rtc, env={"LIPO_ARCHS": "arm64e"})
        self.assertEqual(r.returncode, 2)
        self.assertIn("not an x86_64 kernel (arm64e)", r.stdout)
        self.assertFalse(os.path.exists(self.work))

    def test_every_kmutil_call_names_the_architecture(self):
        self.run_script("--rtc", self.rtc)
        for c in open(self.log).read().strip().split("\n"):
            self.assertIn("-a x86_64", c)

    def test_only_the_aux_section_of_an_inspect_that_prints_three_collections_is_linked(self):
        r = self.run_script("--rtc", self.rtc, env={"STUB_THREE": "1"})
        self.assertEqual(r.returncode, 0, r.stdout)
        create = [c for c in open(self.log).read().split("\n") if c.startswith("create ")][0]
        self.assertNotIn("AppleAHCIPort", create)
        self.assertNotIn("AppleAPFS", create)
        self.assertIn("-b com.apple.kext.AMDSupport", create)
        self.assertIn("-b com.nullmoth.NMXAudio", create)
        self.assertIn("3 of 3 ids inside", r.stdout)           # NMXAudio, AMDSupport and NMXRTC, nothing from the boot or system sections

    def test_an_id_list_too_large_for_an_aux_collection_stops_instead_of_linking_boot_and_system(self):
        r = self.run_script("--rtc", self.rtc, env={"NMX_KCLINK_MAXIDS": "1"})
        self.assertEqual(r.returncode, 2)
        self.assertIn("more than an aux collection holds", r.stdout)
        self.assertNotIn("create ", open(self.log).read())

    def test_kmutil_refusing_x86_64_on_this_host_is_UNKNOWN_with_exit_2_never_FAIL(self):
        r = self.run_script("--rtc", self.rtc, env={"STUB_RC": "31", "STUB_ERR": "kmutil: error: unsupported arch: x86_64 / Unsupported collection kind"})
        self.assertEqual(r.returncode, 2)
        self.assertIn("KC LINK CHECK: UNKNOWN", r.stdout)
        self.assertIn("--from-tahoe", r.stdout)
        self.assertIn("kmutil rc 31", r.stdout)
        self.assertNotIn("KC LINK CHECK: FAIL", r.stdout)
        self.assertNotIn("NMXRTC inside", r.stdout)            # nothing is claimed about the content

    def tahoe_layout(self):
        """A host (Tahoe) root with only Preboot, and 27's system and data volumes mounted elsewhere."""
        host = os.path.join(self.tmp, "host")
        pre = os.path.join(host, "System", "Volumes", "Preboot", self.grp, "boot", "System", "Library", "KernelCollections")
        os.makedirs(pre)
        for k in ("BootKernelExtensions.kc", "SystemKernelExtensions.kc"):
            open(os.path.join(pre, k), "wb").write(b"27-preboot" + k.encode())
        v27 = os.path.join(self.tmp, "v27")
        os.makedirs(os.path.join(v27, "System", "Library", "Kernels"))
        os.makedirs(os.path.join(v27, "System", "Library", "CoreServices"))
        open(os.path.join(v27, "System", "Library", "Kernels", "kernel"), "wb").write(b"kernel27")
        import plistlib
        with open(os.path.join(v27, "System", "Library", "CoreServices", "SystemVersion.plist"), "wb") as fh:
            plistlib.dump({"ProductBuildVersion": "27A5001a", "ProductVersion": "27.0"}, fh)
        d27 = os.path.join(self.tmp, "d27")
        shutil.copytree(os.path.join(self.root, "Library"), os.path.join(d27, "Library"))
        return host, v27, d27

    def test_from_tahoe_reads_27s_volumes_read_only_links_in_the_work_folder_and_names_27s_build(self):
        host, v27, d27 = self.tahoe_layout()
        before = (tree_hash(host), tree_hash(v27), tree_hash(d27))
        r = self.run_script("--rtc", self.rtc, "--from-tahoe", "--v27", v27, "--d27", d27, env={"NMX_KCLINK_ROOT": host})
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("collections read from the Preboot boot folder", r.stdout)
        self.assertIn("27's build: 27A5001a", r.stdout)
        self.assertIn("KC LINK CHECK: PASS", r.stdout)
        self.assertEqual(open(os.path.join(self.work, "kc", "kernel"), "rb").read(), b"kernel27")
        self.assertEqual(sorted(os.listdir(os.path.join(self.work, "repo"))), ["NMXAudio.kext", "NMXRTC.kext"])
        create = [c for c in open(self.log).read().split("\n") if c.startswith("create ")][0]
        self.assertIn("--build 27A5001a", create)
        self.assertIn("-a x86_64", create)
        self.assertEqual(before, (tree_hash(host), tree_hash(v27), tree_hash(d27)))       # nothing on 27 or the host changed

    def test_from_tahoe_finds_the_27_volume_by_its_system_version_and_its_data_volume_by_name(self):
        host, v27, d27 = self.tahoe_layout()
        vols = os.path.join(host, "Volumes")
        os.makedirs(vols)
        os.symlink(v27, os.path.join(vols, "m27"))
        os.symlink(d27, os.path.join(vols, "m27 - Data"))
        other = os.path.join(vols, "Mac OS")                          # Tahoe itself: SystemVersion 26, must not be picked
        os.makedirs(os.path.join(other, "System", "Library", "CoreServices"))
        import plistlib
        with open(os.path.join(other, "System", "Library", "CoreServices", "SystemVersion.plist"), "wb") as fh:
            plistlib.dump({"ProductVersion": "26.7.1", "ProductBuildVersion": "25G241"}, fh)
        r = self.run_script("--rtc", self.rtc, "--from-tahoe", env={"NMX_KCLINK_ROOT": host})
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("27's build: 27A5001a", r.stdout)
        self.assertEqual(sorted(os.listdir(os.path.join(self.work, "repo"))), ["NMXAudio.kext", "NMXRTC.kext"])

    def test_from_tahoe_with_no_27_volume_mounted_says_so(self):
        host, v27, d27 = self.tahoe_layout()
        os.makedirs(os.path.join(host, "Volumes"))
        r = self.run_script("--rtc", self.rtc, "--from-tahoe", env={"NMX_KCLINK_ROOT": host})
        self.assertEqual(r.returncode, 2)
        self.assertIn("no mounted volume under /Volumes holds macOS 27", r.stdout)

    def test_from_tahoe_with_the_27_volume_not_mounted_stops_and_mounts_nothing(self):
        host, v27, d27 = self.tahoe_layout()
        r = self.run_script("--rtc", self.rtc, "--from-tahoe", "--v27", os.path.join(self.tmp, "not-mounted"), "--d27", d27, env={"NMX_KCLINK_ROOT": host})
        self.assertEqual(r.returncode, 2)
        self.assertIn("is not mounted", r.stdout)
        self.assertIn("mounts nothing", r.stdout)

    def test_the_tahoe_mode_still_passes_the_static_scan(self):
        with open(SCRIPT, encoding="utf-8") as fh:
            self.assertEqual(violations(fh.read()), [])

    def test_plan_reads_and_reports_but_copies_nothing_and_never_links(self):
        r = self.run_script("--rtc", self.rtc, "--plan")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("plan only", r.stdout)
        self.assertFalse(os.path.exists(self.work))
        with open(self.log) as fh:
            self.assertNotIn("create ", fh.read())

    def test_without_a_preboot_folder_the_system_volume_copy_is_used_and_it_says_so(self):
        shutil.rmtree(os.path.join(self.root, "System", "Volumes"))
        r = self.run_script("--rtc", self.rtc)
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("system volume (Preboot's boot folder was not found)", r.stdout)

    def test_missing_inputs_stop_with_exit_2_and_a_reason(self):
        for what, args in (("--rtc", ["--rtc", os.path.join(self.tmp, "nothing.kext")]),):
            r = self.run_script(*args)
            self.assertEqual((what, r.returncode), (what, 2))
            self.assertIn("STOP:", r.stdout)
        os.remove(os.path.join(self.root, "System", "Library", "Kernels", "kernel"))
        r = self.run_script("--rtc", self.rtc)
        self.assertEqual(r.returncode, 2)
        self.assertIn("no kernel", r.stdout)

    def test_a_kext_that_is_not_nmxrtc_is_refused(self):
        other = kext(os.path.join(self.tmp, "other"), "NMXRTC.kext", "com.apple.driver.AppleRTC")
        r = self.run_script("--rtc", other)
        self.assertEqual(r.returncode, 2)
        self.assertIn("not com.nullmoth.NMXRTC", r.stdout)

    def test_the_real_script_refuses_to_run_off_an_intel_27_pc_without_the_test_hook(self):
        r = subprocess.run(["bash", SCRIPT, "--rtc", self.rtc], capture_output=True, text=True)
        self.assertEqual(r.returncode, 2)
        self.assertIn("STOP:", r.stdout)


if __name__ == "__main__":
    unittest.main()
