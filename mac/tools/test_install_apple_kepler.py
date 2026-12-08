#!/usr/bin/env python3
"""install-apple.sh on a PC whose macOS 26 runs 1401's Kepler set (GeForce.kext with Apple's identifier; Metal, OpenGL, video
and compiler pieces in /Library/GPUBundles): GeForce*.bundle and GeForceKepler/ go to macOS 27's /Library/GPUBundles.
Original note follows for the shared harness: 1401's AMD GCN 1-3 set (Apple's macOS 12 drivers, kexts renamed
com.nullmoth.legacy.*, bundles in /Library/GPUBundles with the short links AGM / AGG the kexts name):
the renamed kexts are carried like Apple's own, the bundles and both links go to macOS 27's /Library/GPUBundles, and
NullMoth's own test graphics driver is still left behind. A negative arm without the GCN set places nothing there.

Runs the real script against throwaway volumes and a stand-in kmutil (from test_install_apple_pc.py). Nothing outside
a temporary folder is touched."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_install_apple_pc as base  # noqa: E402

FAILS = base.FAILS
GCN = ["com.apple.GeForce", "com.apple.nvidia.driver.NVDAResman", "com.apple.nvidia.driver.NVDAStartup"]
TEST_DRIVER = "com.nullmoth.NMXGPU"


def go(td, with_set):
    pay, sysv, data, ext, km = base.world(td)
    for bid in GCN + [TEST_DRIVER]:
        base.kext(ext, bid.split(".")[-1] + ".kext", bid)
    gb = os.path.join(td, "tahoe-gpubundles")
    if with_set:
        for b in ("GeForceMTLDriver", "GeForceGLDriver", "GeForceAIRPlugin"):
            base.touch(os.path.join(gb, b + ".bundle", "Contents", "MacOS", b))
        base.touch(os.path.join(gb, "GeForceKepler", "libLLVM.dylib"))
    else:
        os.makedirs(gb, exist_ok=True)
    env = dict(os.environ, TAHOE_GB=gb, GG_EFIKIND="pc")
    ids = " ".join(GCN + [TEST_DRIVER] + ([] if with_set else []))
    a = ["/bin/bash", base.SCRIPT, "--payload", pay, "--system", sysv, "--data", data, "--apply",
         "--kmutil", km, "--tahoe-ext", ext, "--gfx-ids", ids]
    r = subprocess.run(a, capture_output=True, text=True, env=env)
    return r.returncode, r.stdout + r.stderr, data


def main():
    with tempfile.TemporaryDirectory() as td:
        rc, out, data = go(td, True)
        g = os.path.join(data, "Library", "GPUBundles")
        kc = os.path.join(data, "Library", "KernelCollections", "AuxiliaryKernelExtensions.kc")
        linked = open(kc).read().split() if os.path.isfile(kc) else []
        base.arm("the Kepler set's kexts are linked into macOS 27's collection",
                 rc == 0 and all(b in linked for b in GCN), f"rc {rc}, linked {linked}")
        base.arm("the test graphics driver is not linked", TEST_DRIVER not in linked, f"linked {linked}")
        base.arm("NullMoth's own test graphics driver is still left behind", "left to the kit's own start-up drivers" in out
                 and TEST_DRIVER in out.split("left to the kit's own start-up drivers")[1].split("\n")[0], out[-600:])
        for b in ("GeForceMTLDriver", "GeForceGLDriver", "GeForceAIRPlugin"):
            base.arm(f"{b}.bundle placed in macOS 27's /Library/GPUBundles",
                     os.path.isfile(os.path.join(g, b + ".bundle", "Contents", "MacOS", b)))
        base.arm("GeForceKepler/libLLVM.dylib placed in macOS 27's /Library/GPUBundles",
                 os.path.isfile(os.path.join(g, "GeForceKepler", "libLLVM.dylib")))
    with tempfile.TemporaryDirectory() as td:
        rc, out, data = go(td, False)
        g = os.path.join(data, "Library", "GPUBundles")
        base.arm("without the set's bundles nothing goes to /Library/GPUBundles and the run says so",
                 not os.path.exists(os.path.join(g, "GeForceMTLDriver.bundle")) and "bundles were not found" in out, out[-600:])
    print("all passed" if not FAILS else f"{len(FAILS)} FAILED: {FAILS}")
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
