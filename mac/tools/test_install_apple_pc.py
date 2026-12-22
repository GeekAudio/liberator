#!/usr/bin/env python3
"""install-apple.sh on a PC whose Tahoe runs its built-in graphics on Apple's driver: only the graphics drivers are
carried, the Mac-only helpers stay off, and a real Mac still gets the whole Mac. Runs the real script against
throwaway volumes and a stand-in kmutil; nothing outside a temporary folder is touched."""
import os
import plistlib
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "..", "kit", "driver_apple", "install-apple.sh")
CFL = "com.apple.driver.AppleIntelCFLGraphicsFramebuffer"
CPUPM = "com.apple.driver.AppleIntelCPUPowerManagement"
FAILS = []


def arm(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name)
    if not ok:
        FAILS.append(name)
        print("     " + detail.replace("\n", "\n     ")[:3000])


def kext(folder, name, bid):
    os.makedirs(os.path.join(folder, name, "Contents"), exist_ok=True)
    plistlib.dump({"CFBundleIdentifier": bid}, open(os.path.join(folder, name, "Contents", "Info.plist"), "wb"))


def touch(path, text="x"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "w").write(text)
    if os.path.basename(path) == "ggmacho":
        os.chmod(path, 0o755)


def world(td):
    pay = os.path.join(td, "pkg")
    p = os.path.join(pay, "payload")
    kext(os.path.join(p, "Library", "Extensions"), "NMXAudio.kext", "com.nullmoth.NMXAudio")
    for f in ("usr/local/libexec/nullmoth/audsel", "usr/local/libexec/nullmoth/netup.sh",
              "Library/LaunchDaemons/com.nullmoth.netup.plist", "Library/LaunchDaemons/com.nullmoth.rbcpu.daemon.plist",
              "Library/LaunchAgents/com.nullmoth.audsel.plist", "Library/LaunchAgents/com.nullmoth.rbcpu.agent.plist"):
        touch(os.path.join(p, f))
    touch(os.path.join(pay, "MANIFEST"), "# no checked files in this stand-in\n")
    # ggmacho stand-in: addlc copies the file, rebuild runs the test's dscx/rebuild.py stand-in
    touch(os.path.join(pay, "ggmacho"), '#!/bin/sh\ncase "$1" in addlc) cp "$2" "$3";; rebuild) exec python3 "$(dirname "$0")/dscx/rebuild.py" "$2" "$3" "$4";; esac\n')
    # the NVIDIA package beside this one: an install takes the collection's loader from it and stops without it
    os.makedirs(os.path.join(td, "driver"), exist_ok=True)
    shutil.copy(os.path.join(HERE, "..", "..", "kit", "driver", "auxkcload-job.sh"), os.path.join(td, "driver", "auxkcload-job.sh"))
    touch(os.path.join(td, "driver", "payload", "Library", "NullMoth", "bringup", "auxkcload"), "loader")
    sysv, data = os.path.join(td, "sys"), os.path.join(td, "data")
    for f in ("System/Library/KernelCollections/BootKernelExtensions.kc", "System/Library/KernelCollections/SystemKernelExtensions.kc",
              "System/Library/Kernels/kernel"):
        touch(os.path.join(sysv, f))
    os.makedirs(data, exist_ok=True)
    ext = os.path.join(td, "tahoe-ext")
    kext(ext, "AppleIntelCFLGraphicsFramebuffer.kext", CFL)
    kext(ext, "AppleIntelCPUPowerManagement.kext", CPUPM)
    os.makedirs(os.path.join(ext, "AppleIntelKBLGraphicsMTLDriver.bundle", "Contents"), exist_ok=True)
    km = os.path.join(td, "kmutil")
    # create: the collection holds the IDs it was asked for; inspect -A: prints them back
    # KM_REFUSE names a driver kmutil cannot use; KM_OMIT one it leaves out of the collection without an error
    touch(km, '#!/bin/bash\nif [ "$1" = create ]; then out=""; ids=""; while [ $# -gt 0 ]; do case "$1" in -A) out=$2; shift;; -b) ids="$ids $2"; shift;; esac; shift; done\n'
              '  for i in $ids; do [ "$i" = "${KM_REFUSE:-}" ] && { echo "Could not use \'$i\'"; exit 1; }; done\n'
              '  printf "%s\\n" $ids | grep -vxF -- "${KM_OMIT:--}" > "$out"; exit 0; fi\n'
              'if [ "$1" = inspect ]; then while [ $# -gt 0 ]; do [ "$1" = -A ] && cat "$2"; shift; done; exit 0; fi\nexit 0\n')
    os.chmod(km, 0o755)
    return pay, sysv, data, ext, km


def run(td, mode, kind=None, model=None, ids=None, extra=None, env_add=None):
    pay, sysv, data, ext, km = world(td)
    for bid in (ids or "").split():
        kext(ext, bid.split(".")[-1] + ".kext", bid)
    env = dict(os.environ)
    env.pop("GG_EFIKIND", None)
    for k in ("KM_REFUSE", "KM_OMIT"):
        env.pop(k, None)
    env.update(env_add or {})
    if kind:
        env["GG_EFIKIND"] = kind
    a = ["/bin/bash", SCRIPT, "--payload", pay, "--system", sysv, "--data", data, mode,
         "--kmutil", km, "--tahoe-ext", ext, "--gfx-ids", ids or f"{CFL} {CPUPM}"]
    if model:
        a += ["--model", model]
    a += extra or []
    r = subprocess.run(a, capture_output=True, text=True, env=env)
    return r.returncode, r.stdout + r.stderr, sysv, data


# What Tahoe has loaded on PCs with other graphics, beside drivers that are not graphics (each must be left behind).
NAVI = ("com.apple.kext.AMDRadeonX6000 com.apple.kext.AMDRadeonX6000Framebuffer com.apple.kext.AMDRadeonX6000HWServices "
        "com.apple.kext.AMDSupport com.apple.driver.AppleMCCSControl")
POLARIS = ("com.apple.kext.AMDRadeonX4000 com.apple.kext.AMD9500Controller com.apple.kext.AMDFramebuffer "
           "com.apple.kext.AMDRadeonX4000HWServices com.apple.kext.AMDSupport")
ICL = "com.apple.driver.AppleIntelICLGraphics com.apple.driver.AppleIntelICLLPGraphicsFramebuffer"
NOTGFX = "com.apple.driver.AppleIntelCPUPowerManagement com.apple.driver.AppleHDAController com.apple.iokit.IOHDAFamily"


def finished(rc, out):
    """An install that got past the collection: as root it ends 0; as a user (the suite) it stops at the loader, the one
    step that must make a file root's, after the collection and the bundles are in place."""
    if os.geteuid() == 0:
        return rc == 0
    return rc == 1 and [x for x in out.splitlines() if x.startswith("STOP ")] == ["STOP could not place the loader program"]


def carried(out):
    for line in out.splitlines():
        if "drivers that macOS 27 lacks" in line:
            return line
    return ""


def main():
    with tempfile.TemporaryDirectory() as td:
        rc, out, _, _ = run(os.path.join(td, "a"), "--dry-run", kind="pc")
        arm("a PC is accepted and only its graphics driver is counted to carry (not its processor power driver)",
            rc == 0 and "a PC: only the graphics drivers" in out and "1 drivers that macOS 27 lacks" in out, out)
        rc, out, _, _ = run(os.path.join(td, "b"), "--dry-run", kind="mac", model="iMac19,1")
        arm("control: a real Mac still carries every driver its Tahoe has that macOS 27 lacks", rc == 0 and "2 drivers that macOS 27 lacks" in out, out)
        rc, out, _, _ = run(os.path.join(td, "c"), "--dry-run")
        for label, ids in (("a Radeon RX 6000 card", NAVI), ("a Radeon RX 400/500 card", POLARIS), ("Ice Lake built-in graphics", ICL)):
            with tempfile.TemporaryDirectory() as t2:
                rc2, out2, _, _ = run(t2, "--dry-run", kind="pc", ids=f"{ids} {NOTGFX}")
                n = len(ids.split())
                arm(f"a PC with {label}: all {n} of its graphics drivers are counted to carry and none of the 3 others",
                    rc2 == 0 and f" {n} drivers that macOS 27 lacks" in carried(out2), carried(out2) or out2[-300:])
        arm("with no machine kind from Golden Gate and no model given, nothing is changed", rc == 1 and "did not say which this is" in out, out)
        rc, out, sysv, data = run(os.path.join(td, "d"), "--apply", kind="pc")
        aux = os.path.join(data, "Library", "KernelCollections", "AuxiliaryKernelExtensions.kc")
        inside = open(aux).read() if os.path.exists(aux) else ""
        arm("on a PC the linked collection holds the graphics driver and the audio driver, not the processor driver",
            finished(rc, out) and CFL in inside and "com.nullmoth.NMXAudio" in inside and CPUPM not in inside, out + inside)
        arm("on a PC the Mac's speaker and wired-address helpers are not placed",
            not os.path.exists(os.path.join(data, "Library/NullMoth/libexec/audsel"))
            and not os.path.exists(os.path.join(data, "Library/LaunchDaemons/com.nullmoth.netup.plist"))
            and not os.path.exists(os.path.join(data, "Library/LaunchAgents/com.nullmoth.audsel.plist")), out)
        arm("on a PC the CPU-renderer helper and the graphics bundle are placed",
            os.path.exists(os.path.join(data, "Library/LaunchAgents/com.nullmoth.rbcpu.agent.plist"))
            and os.path.isdir(os.path.join(sysv, "System/Library/Extensions/AppleIntelKBLGraphicsMTLDriver.bundle")), out)
        rc, out, sysv, data = run(os.path.join(td, "e"), "--apply", kind="mac", model="iMac19,1")
        arm("control: on a real Mac the speaker helper is placed", finished(rc, out) and os.path.exists(os.path.join(data, "Library/NullMoth/libexec/audsel")), out)
        # A card no driver of Tahoe's runs (an RX 9000): the kit carries its framebuffer and accelerator itself.
        fb, acc = "com.hackintosh.RDNA4FB", "com.navi48.accelprobe"
        kitk = os.path.join(td, "kitk")
        kext(kitk, "RDNA4FB.kext", fb)
        kext(kitk, "Navi48Accel.kext", acc)
        rc, out, _, _ = run(os.path.join(td, "f"), "--dry-run", kind="pc", ids=NOTGFX)
        arm("control: a PC whose Tahoe has no graphics driver to carry, and no kit kexts, is refused",
            rc == 1 and "found no driver of this machine's Tahoe to carry over" in out, out)
        rc, out, _, data = run(os.path.join(td, "g"), "--apply", kind="pc", ids=NOTGFX, extra=["--kit-kexts", kitk])
        aux = os.path.join(data, "Library", "KernelCollections", "AuxiliaryKernelExtensions.kc")
        inside = open(aux).read().split() if os.path.exists(aux) else []
        arm("with the kit's own kexts for the card, the same PC links them beside the audio driver and nothing of Tahoe's",
            finished(rc, out) and sorted(inside) == sorted([fb, acc, "com.nullmoth.NMXAudio"])
            and out.count("carried from the kit: ") == 2, out + " ".join(inside))
        os.makedirs(os.path.join(td, "emptyk"))
        rc, out, _, _ = run(os.path.join(td, "h"), "--dry-run", kind="pc", ids=NOTGFX, extra=["--kit-kexts", os.path.join(td, "emptyk")])
        arm("a kit folder with no kext in it is refused, not read as nothing to do",
            rc == 1 and "names a folder with no kext in it" in out, out)
        rc, out, _, data = run(os.path.join(td, "i"), "--apply", kind="pc", ids=f"{POLARIS} {NOTGFX}", extra=["--kit-kexts", kitk])
        aux = os.path.join(data, "Library", "KernelCollections", "AuxiliaryKernelExtensions.kc")
        inside = open(aux).read().split() if os.path.exists(aux) else []
        arm("beside a card Tahoe does drive, the kit's kexts are added and Tahoe's five are still carried",
            finished(rc, out) and fb in inside and acc in inside and all(i in inside for i in POLARIS.split()), out + " ".join(inside))
        # The kit's kexts are the card's driver: one that kmutil cannot use, or leaves out, stops the install.
        rc, out, _, data = run(os.path.join(td, "j"), "--apply", kind="pc", ids=NOTGFX, extra=["--kit-kexts", kitk],
                               env_add={"KM_REFUSE": acc})
        arm("a kit kext kmutil cannot use stops the install; it is not left out and the rest linked",
            rc == 1 and f"the kit's own {acc} does not link" in out
            and not os.path.exists(os.path.join(data, "Library", "KernelCollections", "AuxiliaryKernelExtensions.kc")), out)
        rc, out, _, _ = run(os.path.join(td, "k"), "--dry-run", kind="pc", ids=NOTGFX, extra=["--kit-kexts", kitk],
                            env_add={"KM_REFUSE": acc})
        arm("in a dry run the same ends with code 3, the code for drivers that do not link", rc == 3, out)
        arck = os.path.join(td, "arck")
        kext(arck, "ArcXe.kext", "com.arcxe.driver.ArcXe")
        kext(arck, "ArcXeFB.kext", "com.arcxe.driver.ArcXeFB")
        rc, out, _, data = run(os.path.join(td, "l"), "--apply", kind="pc", ids=NOTGFX, extra=["--kit-kexts", arck],
                               env_add={"KM_OMIT": "com.arcxe.driver.ArcXe"})
        arm("a kit kext the linker left out is found missing even when its name begins another kit kext's (ArcXe, ArcXeFB)",
            rc == 1 and "the kit's own com.arcxe.driver.ArcXe is not in the collection" in out, out)
        rc, out, _, _ = run(os.path.join(td, "m"), "--dry-run", kind="pc", ids=f"{POLARIS} {NOTGFX}", extra=["--kit-kexts", kitk],
                            env_add={"KM_REFUSE": "com.apple.kext.AMD9500Controller"})
        arm("control: a driver of Tahoe's that does not link is still left out and the rest linked",
            rc == 0 and "left out (does not link on macOS 27): com.apple.kext.AMD9500Controller" in out, out)
        rc, out, _, data = run(os.path.join(td, "n"), "--apply", kind="mac", model="iMac19,1", ids=f"{fb} {CFL}",
                               extra=["--kit-kexts", kitk])
        aux = os.path.join(data, "Library", "KernelCollections", "AuxiliaryKernelExtensions.kc")
        inside = open(aux).read().split() if os.path.exists(aux) else []
        arm("a Mac whose Tahoe loaded the community copy of a kit kext links the kit's copy once and leaves Tahoe's behind",
            finished(rc, out) and inside.count(fb) == 1 and CFL in inside and f"Tahoe's own copy of {fb} stays behind" in out,
            out + " ".join(inside))
    print("all passed" if not FAILS else f"{len(FAILS)} failed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
