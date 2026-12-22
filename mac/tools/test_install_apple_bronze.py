#!/usr/bin/env python3
"""install-apple.sh on a Mac with the older AMD cards (Metal driver AMDMTLBronzeDriver): the two drawing helpers are
placed, the Metal driver gets the load command for amd_onequeue, the CPU-renderer line for the widget host is no longer
written, and the icon caches are cleared. A driver of another build is copied unchanged and gets no helpers.

Runs the real script against throwaway volumes and a stand-in kmutil (from test_install_apple_pc.py). The Metal driver
arm needs a real Tahoe AMDMTLBronzeDriver (4,092,848 bytes) given as BRONZE=<path>; without it those arms are skipped
and say so. Nothing outside a temporary folder is touched."""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_install_apple_pc as base  # noqa: E402

KIT_GGMACHO = os.environ.get("GGMACHO", "")
BRONZE = os.environ.get("BRONZE", "")
AMD = "com.apple.kext.AMD7000Controller com.apple.kext.AMDRadeonX4000 com.apple.kext.AMDSupport"
ONEQ = "/Library/NullMoth/lib/amd_onequeue.dylib"   # root-only (it loads into the window server)
FAILS = base.FAILS


def setup(td, bronze_bytes):
    pay, sysv, data, ext, km = base.world(td)
    p = os.path.join(pay, "payload")
    # a payload made before the move keeps the helpers at the old place: the installer must still find them
    for f in ("usr/local/lib/nullmoth/amdil_rtfix.dylib", "usr/local/lib/nullmoth/amd_onequeue.dylib",
              "usr/local/lib/nullmoth/rbdest.dylib"):
        base.touch(os.path.join(p, f))
    # addlc: the shader compiler stand-in is copied; the Metal driver goes through the kit's real ggmacho
    gg = os.path.join(pay, "ggmacho")
    base.touch(gg, '#!/bin/sh\ncase "$1" in addlc) case "$2" in *libAMDIL902*) cp "$2" "$3";; *) exec "%s" "$@";; esac;; esac\n' % KIT_GGMACHO)
    il = os.path.join(ext, "AMDShared.bundle", "Contents", "PlugIns", "libAMDIL902.dylib")
    os.makedirs(os.path.dirname(il), exist_ok=True)
    with open(il, "wb") as f:
        f.truncate(18187216)
    bx = os.path.join(ext, "AMDMTLBronzeDriver.bundle", "Contents", "MacOS", "AMDMTLBronzeDriver")
    os.makedirs(os.path.dirname(bx), exist_ok=True)
    open(bx, "wb").write(bronze_bytes)
    base.kext(ext, "AMDRadeonX4000.kext", "com.apple.kext.AMDRadeonX4000")
    os.makedirs(os.path.join(data, "Library", "Caches", "com.apple.iconservices.store"), exist_ok=True)
    uc = os.path.join(data, "private", "var", "folders", "ab", "cdef", "C", "com.apple.iconservices")
    os.makedirs(uc, exist_ok=True)
    base.touch(os.path.join(data, "Library", "NullMoth", "a2x", "env"), "NotificationCenter RB_DISABLE_GPU=1\nDock RB_DISABLE_GPU=0\n")
    a = ["/bin/bash", base.SCRIPT, "--payload", pay, "--system", sysv, "--data", data, "--apply",
         "--kmutil", km, "--tahoe-ext", ext, "--gfx-ids", AMD, "--model", "MacPro6,1"]
    env = dict(os.environ, GG_EFIKIND="mac")
    r = subprocess.run(a, capture_output=True, text=True, env=env)
    return r.returncode, r.stdout + r.stderr, sysv, data, uc


def main():
    arm = base.arm
    if not (BRONZE and os.path.getsize(BRONZE) == 4092848 and KIT_GGMACHO and os.access(KIT_GGMACHO, os.X_OK)):
        print("SKIPPED: give BRONZE=<Tahoe AMDMTLBronzeDriver, 4,092,848 bytes> and GGMACHO=<kit ggmacho>")
        return 2
    real = open(BRONZE, "rb").read()
    with tempfile.TemporaryDirectory() as td:
        rc, out, sysv, data, uc = setup(os.path.join(td, "a"), real)
        bx = os.path.join(sysv, "System/Library/Extensions/AMDMTLBronzeDriver.bundle/Contents/MacOS/AMDMTLBronzeDriver")
        placed = open(bx, "rb").read() if os.path.exists(bx) else b""
        lc = subprocess.run(["otool", "-L", bx], capture_output=True, text=True).stdout if placed else ""
        arm("the measured Metal driver is placed with amd_onequeue as a load command", base.finished(rc, out) and ONEQ in lc, out[-1500:] + lc)
        arm("both helpers are placed", all(os.path.exists(os.path.join(data, f.lstrip("/"))) for f in
            (ONEQ, "/Library/NullMoth/lib/rbdest.dylib")), out[-800:])
        arm("nothing is installed under /usr/local/lib/nullmoth", not os.path.exists(os.path.join(data, "usr/local/lib/nullmoth/rbdest.dylib")))
        env = open(os.path.join(data, "Library/NullMoth/a2x/env")).read()
        arm("the widget host's CPU-renderer line is removed and other lines are kept",
            "NotificationCenter" not in env and "Dock RB_DISABLE_GPU=0" in env, env)
        arm("the three icon caches are cleared",
            not os.path.exists(os.path.join(data, "Library/Caches/com.apple.iconservices.store")) and not os.path.exists(uc), out[-500:])
        rc, out, sysv, data, uc = setup(os.path.join(td, "b"), real + b"\0")
        bx = os.path.join(sysv, "System/Library/Extensions/AMDMTLBronzeDriver.bundle/Contents/MacOS/AMDMTLBronzeDriver")
        same = os.path.exists(bx) and open(bx, "rb").read() == real + b"\0"
        arm("control: a Metal driver of another build is copied unchanged and no helper is placed",
            base.finished(rc, out) and same and not os.path.exists(os.path.join(data, ONEQ.lstrip("/")))
            and "is another build" in out, out[-1500:])
        env = open(os.path.join(data, "Library/NullMoth/a2x/env")).read()
        arm("control: without the helpers the widget host keeps the CPU renderer", "NotificationCenter RB_DISABLE_GPU=1" in env, env)
    print("all passed" if not FAILS else f"{len(FAILS)} failed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
