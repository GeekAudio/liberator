"""The Maxwell/Pascal collection made on the user's machine from macOS 26 (kit/driver/legacy-27.sh) and Golden Gate's use of
it (legacy_prepare in mac/Resources/nullmoth-golden-gate.sh).

The maker runs for real against stand-ins for curl, pkgutil, kmutil, codesign, chown and id (the real PlistBuddy, shasum,
stat and md5 are used); its pin lines are pointed at a stand-in package. Arms: a pinned package gives a package copy whose
MANIFEST-legacy lists the collection and the five extensions, with NVIDIA's OS lock set to the macOS 27 build, kmutil
called with that build, the macOS 27 kernel and collections and all eleven bundle ids, and the original package left
unchanged; that copy then passes install-driver.sh's dry run with the Maxwell/Pascal collection. A wrong SHA-256, a wrong
size, a failed download, a kmutil that fails or leaves one extension out, and a bridge with another bundle id each stop
the maker with one LEGACY_FAIL line, leave no output folder, and a wrong package never reaches pkgutil or kmutil.

Golden Gate's legacy_prepare runs from the script's own text with stand-ins for what it calls. Arms: without the request
nothing is downloaded; with an RTX card beside the Pascal card nothing is downloaded and the request is taken back; a maker
that fails, or a made package the driver installer refuses, leaves the kit's own package and the request taken back (the
standard driver is installed); a maker that succeeds hands the copy to the installer; a kit that carries the collection
ready made is used as it is."""
import hashlib
import os
import pathlib
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tests import test_legacy_nvidia_27 as base  # noqa: E402  (the stand-in volumes and install-driver.sh dry runs)

MAKER = ROOT / "kit/driver/legacy-27.sh"
GG = (ROOT / "mac/Resources/nullmoth-golden-gate.sh").read_text()
LIB = (ROOT / "kit/lib/common.sh").read_text()
BUILD = "26B123"
KC = "/Library/KernelCollections/AuxiliaryKernelExtensions.kc"
NM = {"NVRMFB": "com.nullmoth.NVRMFB", "NVAccel": "com.nullmoth.NVAccel", "NVRMAGDC": "com.nullmoth.NVRMAGDC",
      "NMXAudio": "com.nullmoth.NMXAudio", "RTW89Bridge": "com.nullmoth.RTW89Bridge", "RTW89Wifi": "com.nullmoth.RTW89Wifi"}
NV = {"NVDAStartupWeb": "com.nvidia.NVDAStartupWeb", "NVDAResmanWeb": "com.nvidia.web.NVDAResmanWeb",
      "NVDAGM100HalWeb": "com.nvidia.web.NVDAGM100HalWeb", "NVDAGP100HalWeb": "com.nvidia.web.NVDAGP100HalWeb"}
ALL_IDS = list(NM.values()) + list(NV.values()) + ["com.nullmoth.NVRMLegacy"]

STUBS = {
    "id": 'echo 0',
    "chown": 'exit 0',
    "codesign": 'echo "codesign $*" >> "$CALLS"; exit 0',
    # curl ... -o DEST URL: copies the stand-in package, or fails
    "curl": '''echo "curl $*" >> "$CALLS"; [ "${FAKE_CURL_FAIL:-0}" = 1 ] && exit 22
o=""; while [ $# -gt 0 ]; do [ "$1" = -o ] && { o=$2; shift; }; shift; done; cp "$FAKE_PKG" "$o"''',
    "pkgutil": '''echo "pkgutil $*" >> "$CALLS"; [ "$1" = --expand-full ] || exit 1
mkdir -p "$3/NVWebDrivers.pkg/Payload/Library" && cp -R "$FAKE_EXT" "$3/NVWebDrivers.pkg/Payload/Library/Extensions"''',
    # kmutil create ... -A OUT: writes the bundle ids it was given; inspect -A F: prints them back
    "kmutil": '''echo "kmutil $*" >> "$CALLS"
if [ "$1" = create ]; then [ "${FAKE_KMUTIL_FAIL:-0}" = 1 ] && { echo "Error: link failed" >&2; exit 1; }
  o=""; ids=""; while [ $# -gt 0 ]; do case "$1" in -A) o=$2; shift;; -b) ids="$ids $2"; shift;; esac; shift; done
  for i in $ids; do [ "$i" = "${FAKE_KMUTIL_DROP:-}" ] || echo "$i"; done > "$o"; exit 0; fi
if [ "$1" = inspect ]; then while [ $# -gt 0 ]; do [ "$1" = -A ] && { cat "$2"; exit 0; }; shift; done; fi
exit 1''',
}


def kext(parent, name, ident, extra=None):
    k = pathlib.Path(parent) / f"{name}.kext"
    (k / "Contents/MacOS").mkdir(parents=True)
    info = {"CFBundleIdentifier": ident, "CFBundleExecutable": name}
    info.update(extra or {})
    (k / "Contents/Info.plist").write_bytes(plistlib.dumps(info))
    (k / "Contents/MacOS" / name).write_bytes(name.encode())
    (k / "Contents/MacOS" / name).chmod(0o755)
    return k


class Maker(unittest.TestCase):
    def setUp(self):
        self.t = pathlib.Path(tempfile.mkdtemp(prefix="leg27-"))
        self.bin = self.t / "bin"; self.bin.mkdir()
        for n, body in STUBS.items():
            (self.bin / n).write_text("#!/bin/bash\n" + body + "\n"); (self.bin / n).chmod(0o755)
        self.calls = self.t / "calls"
        # NVIDIA's package as pkgutil would expand it
        self.ext = self.t / "nvidia-ext"; self.ext.mkdir()
        for n, i in NV.items():
            extra = {"IOKitPersonalities": {"NVDAStartup": {"NVDARequiredOS": "17G14042"}}} if n == "NVDAStartupWeb" else None
            kext(self.ext, n, i, extra)
        self.pkgfile = self.t / "WebDriver.pkg"; self.pkgfile.write_bytes(b"stand-in for NVIDIA's package " * 100)
        # the macOS 27 system volume
        self.sys = self.t / "sys"
        for f in ("System/Library/Kernels/kernel", "System/Library/KernelCollections/BootKernelExtensions.kc",
                  "System/Library/KernelCollections/SystemKernelExtensions.kc"):
            (self.sys / f).parent.mkdir(parents=True, exist_ok=True); (self.sys / f).write_bytes(f.encode())
        (self.sys / "System/Library/CoreServices").mkdir(parents=True)
        (self.sys / "System/Library/CoreServices/SystemVersion.plist").write_bytes(plistlib.dumps({"ProductBuildVersion": BUILD}))
        # the driver package
        self.pkg = self.t / "driver"
        (self.pkg / "payload/Library/Extensions").mkdir(parents=True)
        for n, i in NM.items():
            kext(self.pkg / "payload/Library/Extensions", n, i)
        (self.pkg / "MANIFEST").write_text("")
        (self.pkg / "legacy").mkdir()
        kext(self.pkg / "legacy", "NVRMLegacy", "com.nullmoth.NVRMLegacy")
        self.out = self.t / "work/out"; self.out.parent.mkdir()

    def tearDown(self):
        shutil.rmtree(self.t, ignore_errors=True)

    def script(self, sha=None, size=None):
        text = MAKER.read_text()
        data = self.pkgfile.read_bytes()
        for key, val in (("LEGACYRM_PKG_SHA", sha or hashlib.sha256(data).hexdigest()), ("LEGACYRM_PKG_SIZE", str(size or len(data)))):
            text, n = re.subn(rf"^{key}=.*$", f"{key}={val}", text, flags=re.M)
            self.assertEqual(n, 1)
        anchor = "PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH"
        self.assertEqual(text.count(anchor), 1)
        text = text.replace(anchor, f"PATH={self.bin}:/usr/bin:/bin:/usr/sbin:/sbin; export PATH")
        s = self.t / "legacy-27.sh"; s.write_text(text)
        return s

    def run_maker(self, sha=None, size=None, **env):
        e = dict(os.environ, CALLS=str(self.calls), FAKE_PKG=str(self.pkgfile), FAKE_EXT=str(self.ext), **env)
        r = subprocess.run(["/bin/bash", str(self.script(sha, size)), "--payload", str(self.pkg), "--system", str(self.sys),
                            "--out", str(self.out)], capture_output=True, text=True, env=e, timeout=120)
        calls = self.calls.read_text() if self.calls.exists() else ""
        return r.returncode, r.stdout + r.stderr, calls

    def test_a_pinned_package_gives_the_collection_and_its_five_extensions(self):
        rc, out, calls = self.run_maker()
        self.assertEqual(rc, 0, out)
        self.assertIn(f"LEGACY_OK {self.out}", out)
        man = (self.out / "MANIFEST-legacy").read_text().splitlines()
        paths = {ln.split(" ", 3)[3] for ln in man}
        self.assertIn(KC, paths)
        for n in list(NV) + ["NVRMLegacy"]:
            self.assertIn(f"/Library/Extensions/{n}.kext/Contents/MacOS/{n}", paths)
        for n in NM:
            self.assertFalse(any(f"/{n}.kext/" in p for p in paths), n + " belongs to MANIFEST, not MANIFEST-legacy")
        for ln in man:   # every line checks against the file it names
            _, mode, md5, p = ln.split(" ", 3)
            self.assertEqual(hashlib.md5((self.out / "payload-legacy" / p.lstrip("/")).read_bytes()).hexdigest(), md5, p)
        info = plistlib.loads((self.out / "payload-legacy/Library/Extensions/NVDAStartupWeb.kext/Contents/Info.plist").read_bytes())
        self.assertEqual(info["IOKitPersonalities"]["NVDAStartup"]["NVDARequiredOS"], BUILD)
        create = [c for c in calls.splitlines() if c.startswith("kmutil create")][0]
        for want in ("-n aux", "-a x86_64", "--allow-missing-kdk", f"--build {BUILD}", "-z", "--no-authentication",
                     f"--kernel {self.sys}/System/Library/Kernels/kernel",
                     f"-B {self.sys}/System/Library/KernelCollections/BootKernelExtensions.kc",
                     f"-S {self.sys}/System/Library/KernelCollections/SystemKernelExtensions.kc", " -x "):
            self.assertIn(want, create)
        self.assertEqual(sorted(re.findall(r"-b (\S+)", create)), sorted(ALL_IDS))
        self.assertIn("codesign -f -s -", calls)
        self.assertFalse((self.pkg / "payload-legacy").exists() or (self.pkg / "MANIFEST-legacy").exists(), "the package itself is never changed")

    def test_wrong_sha_is_refused_before_anything_is_read_from_it(self):
        rc, out, calls = self.run_maker(sha="0" * 64)
        self.assertEqual(rc, 1)
        self.assertIn("LEGACY_FAIL NVIDIA's package does not match the pinned SHA-256", out)
        self.assertNotIn("pkgutil", calls); self.assertNotIn("kmutil", calls)
        self.assertFalse(self.out.exists())

    def test_wrong_size_is_refused(self):
        rc, out, calls = self.run_maker(size=12345)
        self.assertEqual(rc, 1)
        self.assertIn("not the pinned size", out)
        self.assertNotIn("pkgutil", calls)

    def test_a_failed_download_is_one_line(self):
        rc, out, calls = self.run_maker(FAKE_CURL_FAIL="1")
        self.assertEqual(rc, 1)
        self.assertIn("LEGACY_FAIL the download from NVIDIA did not complete", out)
        self.assertFalse(self.out.exists())

    def test_kmutil_failure_stops_and_leaves_nothing(self):
        rc, out, _ = self.run_maker(FAKE_KMUTIL_FAIL="1")
        self.assertEqual(rc, 1)
        self.assertIn("LEGACY_FAIL kmutil could not link the collection", out)
        self.assertFalse(self.out.exists())

    def test_a_collection_without_one_extension_is_refused(self):
        rc, out, _ = self.run_maker(FAKE_KMUTIL_DROP="com.nullmoth.NVRMLegacy")
        self.assertEqual(rc, 1)
        self.assertIn("the collection does not list com.nullmoth.NVRMLegacy", out)
        self.assertFalse(self.out.exists())

    def test_a_bridge_with_another_identifier_is_refused(self):
        shutil.rmtree(self.pkg / "legacy/NVRMLegacy.kext")
        kext(self.pkg / "legacy", "NVRMLegacy", "com.example.Other")
        rc, out, calls = self.run_maker()
        self.assertEqual(rc, 1)
        self.assertIn("NVRMLegacy.kext is com.example.Other", out)
        self.assertNotIn("kmutil", calls)

    def test_a_package_without_the_bridge_is_refused_before_any_download(self):
        shutil.rmtree(self.pkg / "legacy")
        rc, out, calls = self.run_maker()
        self.assertEqual(rc, 1)
        self.assertIn("carries no Maxwell/Pascal bridge", out)
        self.assertNotIn("curl", calls)


class MadeCopyInstalls(base.Package):
    """The copy the maker writes is what install-driver.sh takes with --legacy-nvidia."""

    def test_the_made_copy_passes_the_driver_installers_dry_run(self):
        m = Maker("test_a_pinned_package_gives_the_collection_and_its_five_extensions"); m.setUp()
        try:
            self.make_package(legacy=False)
            # the maker's package is this test's package: its six extensions in payload, the bridge in legacy/
            for n, i in NM.items():
                if not (self.pkg / f"payload/Library/Extensions/{n}.kext").exists():
                    kext(self.pkg / "payload/Library/Extensions", n, i)
            lines = []
            for f in sorted((self.pkg / "payload").rglob("*")):
                if f.is_file():
                    p = "/" + str(f.relative_to(self.pkg / "payload"))
                    lines.append(f"F 644 {hashlib.md5(f.read_bytes()).hexdigest()} {p}\n")
            (self.pkg / "MANIFEST").write_text("".join(lines))
            (self.pkg / "legacy").mkdir()
            kext(self.pkg / "legacy", "NVRMLegacy", "com.nullmoth.NVRMLegacy")
            m.pkg = self.pkg
            rc, out, _ = m.run_maker()
            self.assertEqual(rc, 0, out)
            self.pkg = m.out
            rc, out = self.run_drv("--legacy-nvidia", "--dry-run")
            self.assertEqual(rc, 0, out)
            self.assertIn("experimental Maxwell/Pascal collection", out)
            self.assertTrue(self.would(out, KC), out)
            self.assertTrue(self.would(out, "/Library/Extensions/NVDAStartupWeb.kext/Contents/MacOS/NVDAStartupWeb"), out)
        finally:
            m.tearDown()


# only the arm above runs here; the base class's own arms run in tests/test_legacy_nvidia_27.py
for _n in [n for n in dir(base.Package) if n.startswith("test_")]:
    setattr(MadeCopyInstalls, _n, None)


def gg_block(name):
    m = re.search(r"^" + name + r"\(\) \{.*?^\}\n", GG, re.S | re.M) or re.search(r"^" + name + r"\(\) \{[^\n]*\}\n", GG, re.M)
    return m.group(0)


class GoldenGatePrepare(unittest.TestCase):
    """legacy_prepare, cut from the script, with stand-ins for what it calls."""

    def setUp(self):
        self.t = pathlib.Path(tempfile.mkdtemp(prefix="ggleg-"))
        self.kitpay = self.t / "kit/driver"; self.kitpay.mkdir(parents=True)
        (self.kitpay / "legacy-27.sh").write_text("# stand-in\n")
        (self.kitpay / "legacy/NVRMLegacy.kext").mkdir(parents=True)
        (self.t / "priv").mkdir()

    def tearDown(self):
        shutil.rmtree(self.t, ignore_errors=True)

    def run_prepare(self, legnv, gpus, maker_rc=0, installer_rc=0):
        legacynv = re.search(r"^# >>> common\.sh legacynv\n.*?^# <<< common\.sh legacynv\n", LIB, re.S | re.M).group(0)
        wanted = re.search(r"^legacy_wanted\(\) \{[^\n]*\}\n", GG, re.M).group(0)
        off = re.search(r"^legacy_off\(\) \{[^\n]*\}\n", GG, re.M).group(0)
        prep = gg_block("legacy_prepare")
        script = f"""set -u
note() {{ echo "NOTE $*"; }}; ok() {{ echo "OK   $*"; }}; step() {{ echo "STEP $*"; }}
is_mac_efi() {{ return 1; }}; tree_trusted() {{ [ -d "$1" ]; }}; nvidia_ids() {{ :; }}
run_kit() {{ echo "MAKER $*" >> "{self.t}/calls"; RC={maker_rc}
  if [ {maker_rc} = 0 ]; then o=""; while [ $# -gt 0 ]; do [ "$1" = --out ] && o=$2; shift; done
    mkdir -p "$o" && : > "$o/MANIFEST-legacy" && printf 'echo "INSTALLER $*" >> "{self.t}/calls"; exit {installer_rc}\\n' > "$o/install-driver.sh"; fi; }}
{legacynv}{wanted}{off}{prep}
LEGNV={legnv}; dkey=driver; GPUS="{gpus}"; GPUS_GIVEN=1; PAY="{self.kitpay}"; PRIV="{self.t}/priv"; inst=install-driver.sh
SYS=/sys27; DATA=/data27; ROOT=/esp; export GG_LEGACY_NVIDIA=$LEGNV
[ "$LEGNV" = 1 ] || unset GG_LEGACY_NVIDIA
legacy_prepare
echo "PAY=$PAY"; echo "ENV=${{GG_LEGACY_NVIDIA:-unset}}"; echo "LEGNV=$LEGNV"
"""
        r = subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, timeout=30)
        calls = (self.t / "calls").read_text() if (self.t / "calls").exists() else ""
        return r.stdout + r.stderr, calls

    def test_not_asked_for_nothing_is_downloaded(self):
        out, calls = self.run_prepare(0, "1B80")
        self.assertEqual(calls, "")
        self.assertIn(f"PAY={self.kitpay}\n", out)

    def test_an_rtx_card_beside_the_pascal_card_downloads_nothing_and_takes_the_request_back(self):
        out, calls = self.run_prepare(1, "1B80 2D05")
        self.assertEqual(calls, "")
        self.assertIn("standard driver is installed instead", out)
        self.assertIn("ENV=unset", out); self.assertIn("LEGNV=0", out)
        self.assertIn(f"PAY={self.kitpay}\n", out)

    def test_a_maker_failure_installs_the_standard_driver(self):
        out, calls = self.run_prepare(1, "1B80", maker_rc=1)
        self.assertIn("MAKER", calls)
        self.assertIn("the collection could not be made. The standard driver is installed instead", out)
        self.assertIn("ENV=unset", out)
        self.assertIn(f"PAY={self.kitpay}\n", out)

    def test_a_made_package_the_installer_refuses_installs_the_standard_driver(self):
        out, calls = self.run_prepare(1, "1B80", installer_rc=1)
        self.assertIn("INSTALLER", calls)
        self.assertIn("refused the collection that was made", out)
        self.assertIn(f"PAY={self.kitpay}\n", out)
        self.assertIn("ENV=unset", out)

    def test_a_made_package_is_what_the_driver_installer_runs_from(self):
        out, calls = self.run_prepare(1, "1B80")
        self.assertIn(f"--payload {self.kitpay} --system /sys27 --out {self.t}/priv/legacy/driver", calls)
        self.assertIn("INSTALLER --payload", calls)
        self.assertIn("--dry-run", calls)
        self.assertIn(f"PAY={self.t}/priv/legacy/driver\n", out)
        self.assertIn("ENV=1", out)

    def test_a_kit_with_the_collection_ready_made_is_used_as_it_is(self):
        (self.kitpay / "MANIFEST-legacy").write_text("")
        (self.kitpay / "payload-legacy").mkdir()
        out, calls = self.run_prepare(1, "1B80")
        self.assertEqual(calls, "")
        self.assertIn(f"PAY={self.kitpay}\n", out)
        self.assertIn("ENV=1", out)

    def test_finish_calls_it_after_the_kernel_collections_and_before_the_driver_dry_run(self):
        fin = GG[GG.index("\nfinish)"):GG.index("\nlocal)")]
        self.assertLess(fin.index('kc_refresh || stop'), fin.index("legacy_prepare"))
        self.assertLess(fin.index("legacy_prepare"), fin.index('step "Checking the macOS 27 driver install (dry run)"'))


if __name__ == "__main__":
    unittest.main()
