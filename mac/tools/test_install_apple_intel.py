#!/usr/bin/env python3
"""install-apple.sh on a PC whose macOS 26 runs 1401's Intel HD 4000 / Haswell / Broadwell set (driver repo
package/inteligpu: Apple's macOS 12 kexts in /Library/Extensions under Apple's identifiers, their Metal, OpenGL and video
bundles plus AppleIntelGraphicsShared.bundle and IntelLegacyGPUCompiler/ in /Library/GPUBundles).

Wanted: the set's kexts are linked into macOS 27's auxiliary collection, the generation's bundles, the shared bundle and
the compiler folder go to macOS 27's /Library/GPUBundles and into the receipt (so --uninstall takes them away), and
Tahoe's own Kaby Lake and newer AppleIntel*.bundle is not copied for them. A bundle or compiler library that fails
codesign -v stops the run before anything is changed. A root patch's copies of the same kexts in
/System/Library/Extensions keep the old path (their bundles from there, nothing in /Library/GPUBundles).

Runs the real script against throwaway volumes, a stand-in kmutil (from test_install_apple_pc.py) and a stand-in
codesign that fails for the names in BADSIGN. Nothing outside a temporary folder is touched.
GG_APPLE_SCRIPT runs another copy of the script (a mutant, to show the arms fail without the change)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_install_apple_pc as base  # noqa: E402

SCRIPT = os.environ.get("GG_APPLE_SCRIPT", base.SCRIPT)
FAILS = base.FAILS
BDW = ["com.apple.driver.AppleIntelBDWGraphics", "com.apple.driver.AppleIntelBDWGraphicsFramebuffer"]
HSW = ["com.apple.driver.AppleIntelHD5000Graphics", "com.apple.driver.AppleIntelFramebufferAzul"]
BDW_GB = ["AppleIntelBDWGraphicsMTLDriver.bundle", "AppleIntelBDWGraphicsGLDriver.bundle",
          "AppleIntelBDWGraphicsVADriver.bundle", "AppleIntelBDWGraphicsVAME.bundle", "AppleIntelGraphicsShared.bundle"]
HSW_GB = ["AppleIntelHD5000GraphicsMTLDriver.bundle", "AppleIntelHD5000GraphicsGLDriver.bundle",
          "AppleIntelHD5000GraphicsVADriver.bundle", "AppleIntelHSWVA.bundle", "AppleIntelGraphicsShared.bundle"]
KBL = "AppleIntelKBLGraphicsMTLDriver.bundle"   # Tahoe's own Kaby Lake bundle, which base.world puts beside the kexts


def go(td, ids, bundles, mode="--apply", badsign="", rootpatch=False, compiler=True):
    pay, sysv, data, ext, km = base.world(td)
    dirs = ext
    if rootpatch:
        # the same kexts and an accelerator bundle in a root patch's /System/Library/Extensions
        rp = os.path.join(td, "rp", "System", "Library", "Extensions")
        for bid in ids:
            base.kext(rp, bid.split(".")[-1] + ".kext", bid)
        base.touch(os.path.join(rp, "AppleIntelBDWGraphicsMTLDriver.bundle", "Contents", "MacOS", "AppleIntelBDWGraphicsMTLDriver"))
        dirs = rp + " " + ext
    else:
        for bid in ids:
            base.kext(ext, bid.split(".")[-1] + ".kext", bid)
    gb = os.path.join(td, "tahoe-gpubundles")
    os.makedirs(gb, exist_ok=True)
    for b in bundles:
        n = b[:-len(".bundle")]
        base.touch(os.path.join(gb, b, "Contents", "MacOS", n))
    if bundles and compiler:
        base.touch(os.path.join(gb, "IntelLegacyGPUCompiler", "libigc.dylib"))
        base.touch(os.path.join(gb, "IntelLegacyGPUCompiler", "libGPUCompilerUtils.dylib"))
    cs = os.path.join(td, "codesign")
    base.touch(cs, '#!/bin/sh\n[ "$1" = -v ] || exit 2\ncase " $BADSIGN " in *" ${2##*/} "*) exit 1;; esac\nexit 0\n')
    os.chmod(cs, 0o755)
    dsc = os.path.join(td, "no-dsc")
    os.makedirs(dsc, exist_ok=True)
    env = dict(os.environ, TAHOE_GB=gb, GG_EFIKIND="pc", BADSIGN=badsign, GG_DSCDIRS=dsc)
    a = ["/bin/bash", SCRIPT, "--payload", pay, "--system", sysv, "--data", data, mode,
         "--kmutil", km, "--tahoe-ext", dirs, "--gfx-ids", " ".join(ids), "--codesign", cs]
    r = subprocess.run(a, capture_output=True, text=True, env=env, timeout=300)
    return r.returncode, r.stdout + r.stderr, sysv, data, a, env


def linked(data):
    kc = os.path.join(data, "Library", "KernelCollections", "AuxiliaryKernelExtensions.kc")
    return open(kc).read().split() if os.path.isfile(kc) else []


def placed(data):
    g = os.path.join(data, "Library", "GPUBundles")
    return sorted(os.listdir(g)) if os.path.isdir(g) else []


def main():
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, a, env = go(td, BDW, BDW_GB)
        g = os.path.join(data, "Library", "GPUBundles")
        base.arm("Broadwell: the set's two kexts are linked into macOS 27's collection",
                 base.finished(rc, out) and all(b in linked(data) for b in BDW), f"rc {rc}, linked {linked(data)}\n{out[-800:]}")
        for b in BDW_GB:
            n = b[:-len(".bundle")]
            base.arm(f"Broadwell: {b} placed in macOS 27's /Library/GPUBundles",
                     os.path.isfile(os.path.join(g, b, "Contents", "MacOS", n)), f"placed {placed(data)}")
        base.arm("Broadwell: IntelLegacyGPUCompiler/ (GPUCompiler 3802) placed in macOS 27's /Library/GPUBundles",
                 os.path.isfile(os.path.join(g, "IntelLegacyGPUCompiler", "libigc.dylib")), f"placed {placed(data)}")
        base.arm("Broadwell: no other generation's bundle is placed",
                 not any(x.startswith(("AppleIntelHD5000", "AppleIntelHD4000", "AppleIntelHSW", "AppleIntelIVB")) for x in placed(data)),
                 f"placed {placed(data)}")
        base.arm("Broadwell: Tahoe's own Kaby Lake bundle is not copied onto macOS 27's system volume",
                 not os.path.exists(os.path.join(sysv, "System", "Library", "Extensions", KBL)), out[-600:])
        added = os.path.join(data, "Library", "NullMoth", "golden-gate", "apple", "added.list")
        rec = open(added).read().split("\n") if os.path.isfile(added) else []
        base.arm("Broadwell: every placed bundle is in the receipt",
                 all(f"D:/Library/GPUBundles/{b}" in rec for b in BDW_GB + ["IntelLegacyGPUCompiler"]), "\n".join(rec))
        u = subprocess.run([x if x != "--apply" else "--uninstall" for x in a], capture_output=True, text=True, env=env, timeout=300)
        base.arm("Broadwell: --uninstall takes the placed bundles away again",
                 u.returncode == 0 and not any(x in placed(data) for x in BDW_GB + ["IntelLegacyGPUCompiler"]),
                 f"rc {u.returncode}, left {placed(data)}\n{(u.stdout + u.stderr)[-600:]}")
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, _, _ = go(td, HSW, HSW_GB)
        base.arm("Haswell: its bundles, the shared bundle and the compiler go to /Library/GPUBundles, not Broadwell's",
                 base.finished(rc, out) and all(b in placed(data) for b in HSW_GB + ["IntelLegacyGPUCompiler"])
                 and "AppleIntelBDWGraphicsVAME.bundle" not in placed(data), f"rc {rc}, placed {placed(data)}\n{out[-600:]}")
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, _, _ = go(td, BDW, BDW_GB, mode="--dry-run")
        base.arm("dry run: says the set is carried with its 6 bundles and places nothing",
                 rc == 0 and "carried with 6 of its bundles" in out and placed(data) == [], f"rc {rc}, placed {placed(data)}\n{out[-600:]}")
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, _, _ = go(td, BDW, BDW_GB, badsign="AppleIntelBDWGraphicsGLDriver.bundle")
        base.arm("NEG: a bundle that fails codesign stops the run and nothing is changed",
                 rc == 1 and "fails its code-signature check" in out and "Nothing was changed" in out
                 and placed(data) == [] and linked(data) == [], f"rc {rc}, placed {placed(data)}\n{out[-600:]}")
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, _, _ = go(td, BDW, BDW_GB, badsign="libigc.dylib")
        base.arm("NEG: a compiler library that fails codesign stops the run and nothing is changed",
                 rc == 1 and "IntelLegacyGPUCompiler/libigc.dylib fails" in out and placed(data) == [] and linked(data) == [],
                 f"rc {rc}, placed {placed(data)}\n{out[-600:]}")
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, _, _ = go(td, BDW, [])
        base.arm("NEG: without the set's bundles the kexts are still carried, nothing goes to /Library/GPUBundles, and the run says so",
                 base.finished(rc, out) and all(b in linked(data) for b in BDW) and placed(data) == [] and "were not found" in out,
                 f"rc {rc}, placed {placed(data)}\n{out[-600:]}")
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, _, _ = go(td, BDW, BDW_GB, rootpatch=True)
        base.arm("control: a root patch's copies in /System/Library/Extensions keep the old path (bundle to the system "
                 "volume, nothing to /Library/GPUBundles)",
                 base.finished(rc, out) and os.path.isdir(os.path.join(sysv, "System", "Library", "Extensions", "AppleIntelBDWGraphicsMTLDriver.bundle"))
                 and placed(data) == [], f"rc {rc}, placed {placed(data)}\n{out[-600:]}")
    print("all passed" if not FAILS else f"{len(FAILS)} FAILED: {FAILS}")
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
