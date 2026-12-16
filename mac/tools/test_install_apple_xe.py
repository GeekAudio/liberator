#!/usr/bin/env python3
"""install-apple.sh on a PC whose macOS 26 runs b00t0x's WhateverXe + WhateverXe Graphics (Tiger Lake, Alder Lake and
Raptor Lake Xe graphics). The package puts three kexts in /Library/Extensions (AppleIntelTGLGraphics and
AppleIntelTGLGraphicsFramebuffer under Apple's identifiers, AppleIntelTGLCompat under org.b00t0x.*) and its Metal, OpenGL,
video, OpenCL and shader-compiler-adapter bundles in /Library/GPUBundles. Their code is in the bundles; they are signed by
the package's own CA (codesign -v passes on the seal).

Wanted: all three kexts (Compat included: the accelerator and framebuffer name it as a dependency, and it is not a
com.apple.* identifier) are linked into macOS 27's auxiliary collection; the five bundles go to macOS 27's
/Library/GPUBundles and into the receipt (so --uninstall removes them); Tahoe's own AppleIntel*.bundle (Kaby Lake and
newer, in /System) is NOT copied for them. A library that fails codesign -v, or a missing Metal / OpenGL / adapter bundle,
stops the run before anything is changed; a missing video or OpenCL bundle only says so. A root patch's copies of the
accelerator in /System/Library/Extensions keep the old path.

Runs the real script against throwaway volumes, a stand-in kmutil (from test_install_apple_pc.py) and a stand-in codesign
that fails for the names in BADSIGN. Nothing outside a temporary folder is touched. GG_APPLE_SCRIPT runs another copy of
the script (the unpatched one, to show the arms fail without the change)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_install_apple_pc as base  # noqa: E402

SCRIPT = os.environ.get("GG_APPLE_SCRIPT", base.SCRIPT)
FAILS = base.FAILS
ACCEL = "com.apple.driver.AppleIntelTGLGraphics"
FB = "com.apple.driver.AppleIntelTGLGraphicsFramebuffer"
COMPAT = "org.b00t0x.AppleIntelTGLCompat"
KEXTS = [(ACCEL, "AppleIntelTGLGraphics.kext"), (FB, "AppleIntelTGLGraphicsFramebuffer.kext"), (COMPAT, "AppleIntelTGLCompat.kext")]
GB_DIRS = ["AppleIntelTGLGraphicsMTLDriver.bundle", "AppleIntelTGLGraphicsGLDriver.bundle",
           "AppleIntelTGLGraphicsVADriver.bundle", "XeCompilerAdapter.bundle", "XeOpenCL"]
KBL = "AppleIntelKBLGraphicsMTLDriver.bundle"   # Tahoe's own Kaby Lake bundle, which base.world puts beside the kexts


def go(td, gb_have=GB_DIRS, mode="--apply", badsign="", rootpatch=False, ids=None):
    pay, sysv, data, ext, km = base.world(td)
    ids = ids or [k for k, _ in KEXTS]
    dirs = ext
    for bid, name in KEXTS:
        if rootpatch:
            rp = os.path.join(td, "rp", "System", "Library", "Extensions")
            base.kext(rp, name, bid)
            dirs = rp + " " + ext
        else:
            base.kext(ext, name, bid)
    gb = os.path.join(td, "tahoe-gpubundles")
    os.makedirs(gb, exist_ok=True)
    for b in gb_have:
        if b == "XeOpenCL":
            base.touch(os.path.join(gb, b, "libCLVMIGCPlugin.dylib"))
        elif b == "XeCompilerAdapter.bundle":   # no Info.plist: a folder of libraries, as the package installs it
            base.touch(os.path.join(gb, b, "Contents", "MacOS", "adapter.dylib"))
            base.touch(os.path.join(gb, b, "Contents", "MacOS", "libigc-tgl.dylib"))
        else:
            base.touch(os.path.join(gb, b, "Contents", "MacOS", b[:-len(".bundle")]))
    cs = os.path.join(td, "codesign")
    # a bundle FOLDER without an Info.plist is "bundle format unrecognized" to the real codesign: the stand-in says so too
    base.touch(cs, '#!/bin/sh\n[ "$1" = -v ] || exit 2\n'
                   'case "$2" in */XeCompilerAdapter.bundle|*/XeOpenCL) exit 1;; esac\n'
                   'case " $BADSIGN " in *" ${2##*/} "*) exit 1;; esac\nexit 0\n')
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



def loaded_filters():
    """The awk programs the script runs over `kmutil showloaded --list-only` (the PATH of the script is fixed, so a
    stand-in kmutil cannot be put in front of it): one reads what macOS 26 has loaded, one writes the record kept for a
    later run on macOS 27. Each is run here over a sample listing."""
    import re
    text = open(SCRIPT).read()
    progs = []
    for line in text.splitlines():
        if "showloaded --list-only" in line:
            m = re.search(r"awk '([^']*)'", line)
            if m:
                progs.append(m.group(1))
    sample = "".join(f"  {100 + i}    0 0xffffff7f8000 0x1000     0x1000     {b} (16.0.0) 11111111-2222-3333-4444-000000000000 <5>\n"
                     for i, b in enumerate([ACCEL, FB, COMPAT, "com.apple.kpi.bsd", "org.other.Thing", "as.vit9696.Lilu"]))
    outs = [set(subprocess.run(["/usr/bin/awk", pg], input=sample, capture_output=True, text=True).stdout.split()) for pg in progs]
    return progs, outs


def main():
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, a, env = go(td)
        base.arm("WhateverXe: the accelerator, the framebuffer and AppleIntelTGLCompat are all linked into macOS 27's collection",
                 base.finished(rc, out) and all(k in linked(data) for k, _ in KEXTS), f"rc {rc}, linked {linked(data)}\n{out[-800:]}")
        base.arm("WhateverXe: all five bundles are placed in macOS 27's /Library/GPUBundles",
                 all(b in placed(data) for b in GB_DIRS), f"placed {placed(data)}\n{out[-600:]}")
        g = os.path.join(data, "Library", "GPUBundles")
        base.arm("WhateverXe: the adapter's libraries and the OpenCL plug-in came across with their folders",
                 os.path.isfile(os.path.join(g, "XeCompilerAdapter.bundle", "Contents", "MacOS", "libigc-tgl.dylib"))
                 and os.path.isfile(os.path.join(g, "XeOpenCL", "libCLVMIGCPlugin.dylib")), f"placed {placed(data)}")
        base.arm("WhateverXe: Tahoe's own Kaby Lake bundle is not copied onto macOS 27's system volume",
                 not os.path.exists(os.path.join(sysv, "System", "Library", "Extensions", KBL)), out[-600:])
        base.arm("WhateverXe: the run says what was carried",
                 "carried with 5 of its bundles" in out, out[-600:])
        added = os.path.join(data, "Library", "NullMoth", "golden-gate", "apple", "added.list")
        rec = open(added).read().split("\n") if os.path.isfile(added) else []
        base.arm("WhateverXe: every placed bundle is in the receipt",
                 all(f"D:/Library/GPUBundles/{b}" in rec for b in GB_DIRS), "\n".join(rec))
        u = subprocess.run([x if x != "--apply" else "--uninstall" for x in a], capture_output=True, text=True, env=env, timeout=300)
        base.arm("WhateverXe: --uninstall takes the placed bundles away again",
                 u.returncode == 0 and not any(x in placed(data) for x in GB_DIRS),
                 f"rc {u.returncode}, left {placed(data)}\n{(u.stdout + u.stderr)[-600:]}")
    with tempfile.TemporaryDirectory() as td:
        progs, outs = loaded_filters()
        base.arm("macOS 26's loaded list is read and recorded with AppleIntelTGLCompat (an org.b00t0x id) kept, other org.* left out",
                 len(progs) == 2 and all({ACCEL, FB, COMPAT} <= o and "org.other.Thing" not in o and "as.vit9696.Lilu" not in o for o in outs),
                 f"{len(progs)} programs: {outs}")
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, _, _ = go(td, mode="--dry-run")
        base.arm("dry run: says the set is carried and places nothing",
                 rc == 0 and "carried with 5 of its bundles" in out and placed(data) == [], f"rc {rc}, placed {placed(data)}\n{out[-600:]}")
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, _, _ = go(td, gb_have=GB_DIRS[:2] + ["XeCompilerAdapter.bundle"])
        base.arm("without the video and OpenCL bundles the rest is carried and the run says so",
                 base.finished(rc, out) and "were not found" in out.replace("was not found", "were not found")
                 and "AppleIntelTGLGraphicsMTLDriver.bundle" in placed(data) and "AppleIntelTGLGraphicsVADriver.bundle" not in placed(data),
                 f"rc {rc}, placed {placed(data)}\n{out[-600:]}")
    for bad, why in (("AppleIntelTGLGraphicsMTLDriver.bundle", "a Metal bundle"), ("libigc-tgl.dylib", "an adapter library"),
                     ("libCLVMIGCPlugin.dylib", "the OpenCL library")):
        with tempfile.TemporaryDirectory() as td:
            rc, out, sysv, data, _, _ = go(td, badsign=bad)
            base.arm(f"NEG: {why} that fails codesign stops the run and nothing is changed",
                     rc == 1 and "fails its code-signature check" in out and "Nothing was changed" in out
                     and placed(data) == [] and linked(data) == [], f"rc {rc}, placed {placed(data)}\n{out[-600:]}")
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, _, _ = go(td, gb_have=[b for b in GB_DIRS if "MTLDriver" not in b])
        base.arm("NEG: the kexts without the Metal bundle stop the run (a desktop with no Metal is the case to refuse) and nothing is changed",
                 rc == 1 and "Install WhateverXe Graphics again in macOS 26.7" in out and placed(data) == [] and linked(data) == [],
                 f"rc {rc}, placed {placed(data)}\n{out[-600:]}")
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, _, _ = go(td, rootpatch=True)
        base.arm("control: a root patch's copies in /System/Library/Extensions keep the old path (nothing in /Library/GPUBundles)",
                 base.finished(rc, out) and placed(data) == [], f"rc {rc}, placed {placed(data)}\n{out[-600:]}")
    # control: the Intel HD 4000 - Broadwell set still carries its own six bundles and none of WhateverXe's
    with tempfile.TemporaryDirectory() as td:
        bdw = ["com.apple.driver.AppleIntelBDWGraphics", "com.apple.driver.AppleIntelBDWGraphicsFramebuffer"]
        pay, sysv, data, ext, km = base.world(td)
        for bid in bdw:
            base.kext(ext, bid.split(".")[-1] + ".kext", bid)
        gb = os.path.join(td, "gb"); b = "AppleIntelBDWGraphicsMTLDriver.bundle"
        base.touch(os.path.join(gb, b, "Contents", "MacOS", b[:-7]))
        cs = os.path.join(td, "cs"); base.touch(cs, "#!/bin/sh\nexit 0\n"); os.chmod(cs, 0o755)
        env = dict(os.environ, TAHOE_GB=gb, GG_EFIKIND="pc", GG_DSCDIRS=td)
        r = subprocess.run(["/bin/bash", SCRIPT, "--payload", pay, "--system", sysv, "--data", data, "--dry-run", "--kmutil", km,
                            "--tahoe-ext", ext, "--gfx-ids", " ".join(bdw), "--codesign", cs], capture_output=True, text=True, env=env)
        o = r.stdout + r.stderr
        base.arm("control: Broadwell's set is still carried as before and says nothing of WhateverXe",
                 r.returncode == 0 and "Intel HD 4000 - Broadwell set" in o and "WhateverXe" not in o, o[-500:])
    print("all passed" if not FAILS else f"{len(FAILS)} FAILED: {FAILS}")
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
