#!/usr/bin/env python3
"""install-arcxe.sh, the kit's package for an Intel Arc A-series card (DG2): the card's kernel drivers go to the
Apple-path installer, and the Metal driver, the firmware, the driver's settings and the marker are placed only when that
ended well. Runs the real script against throwaway volumes with a stand-in for the Apple-path installer; nothing outside
a temporary folder is touched.

ARCXE_SCRIPT names another copy of the script (this file is run from a staging folder before it is in the repo).
ARCXE_FW names a real dg2_guc_70.bin: one arm then checks that the installer's firmware check accepts it."""
import hashlib
import os
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.environ.get("ARCXE_SCRIPT") or os.path.join(HERE, "..", "..", "kit", "driver_arcxe", "install-arcxe.sh")
REAL_FW = os.environ.get("ARCXE_FW", "")
FAILS = []


def arm(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name)
    if not ok:
        FAILS.append(name)
        print("     " + str(detail).replace("\n", "\n     ")[:3000])


def touch(path, text="x", mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as fh:
        fh.write(text)
    os.chmod(path, mode)


def css_firmware(major=70, minor=53, patch=0, truncate=0):
    """A stand-in with a valid CSS header, as fw_fetch.sh of the ArcXe release checks it (little-endian dwords:
    [1] header size, [6] total size, [7] key, [8] modulus, [9] exponent, [16] version)."""
    d = [0] * 128
    d[1], d[6], d[7], d[8], d[9] = 64, 96, 16, 16, 0           # (64 - 16 - 16 - 0) * 4 = 128
    d[16] = (major << 16) | (minor << 8) | patch
    raw = struct.pack("<128I", *d)
    return raw[:len(raw) - truncate] if truncate else raw


def manifest(pay):
    p = os.path.join(pay, "payload")
    lines = ["# Arc package files for install-arcxe.sh: kind, mode, md5, path on the installed macOS"]
    for root, _, files in sorted(os.walk(p)):
        for f in sorted(files):
            full = os.path.join(root, f)
            lines.append("F %o %s /%s" % (os.stat(full).st_mode & 0o777, hashlib.md5(open(full, "rb").read()).hexdigest(),
                                         os.path.relpath(full, p)))
    touch(os.path.join(pay, "MANIFEST"), "\n".join(lines) + "\n")


def seal(mb):
    subprocess.run(["/usr/bin/codesign", "--force", "--sign", "-", mb], check=True, capture_output=True)


def world(td, apple_rc=0, fw=None):
    pay = os.path.join(td, "kit", "driver_arcxe")
    p = os.path.join(pay, "payload")
    for name in ("ArcXe", "ArcXeFB"):
        k = os.path.join(p, "Library", "Extensions", name + ".kext", "Contents")
        os.makedirs(os.path.join(k, "MacOS"))
        plistlib.dump({"CFBundleIdentifier": "com.arcxe.driver." + name}, open(os.path.join(k, "Info.plist"), "wb"))
        touch(os.path.join(k, "MacOS", name), "kext " + name)
    mb = os.path.join(p, "Library", "GPUBundles", "ArcXeMTLDriver.bundle")
    os.makedirs(os.path.join(mb, "Contents", "MacOS"))
    plistlib.dump({"CFBundleIdentifier": "com.arcxe.driver.ArcXeMTLDriver", "CFBundleExecutable": "ArcXeMTLDriver",
                   "CFBundlePackageType": "BNDL"}, open(os.path.join(mb, "Contents", "Info.plist"), "wb"))
    shutil.copy("/usr/bin/true", os.path.join(mb, "Contents", "MacOS", "ArcXeMTLDriver"))   # a real Mach-O, so the seal is a real one
    for lib in ("libarcxe_metal.dylib", "libvulkan_intel.dylib", "libnvmtl_translate.dylib"):
        touch(os.path.join(mb, "Contents", "Resources", lib), lib)
    seal(mb)
    fwp = os.path.join(p, "Library", "ArcXe", "firmware", "i915", "dg2_guc_70.bin")
    os.makedirs(os.path.dirname(fwp))
    with open(fwp, "wb") as fh:
        fh.write(fw if fw is not None else css_firmware())
    manifest(pay)
    sysv, data = os.path.join(td, "sys"), os.path.join(td, "data")
    os.makedirs(os.path.join(sysv, "System", "Library"))
    os.makedirs(os.path.join(data, "Library"))
    apple = os.path.join(td, "apple.sh")                 # the Apple-path installer's stand-in: writes down what it was asked
    touch(apple, '#!/bin/bash\necho "$*" >> "%s"\nexit %d\n' % (os.path.join(td, "apple.calls"), apple_rc), 0o755)
    return pay, sysv, data, apple


def run(td, mode, pay, sysv, data, apple, env=None, extra=()):
    e = dict(os.environ)
    e.pop("GG_ARCXE_APPS", None)
    e.update(env or {})
    r = subprocess.run(["/bin/bash", SCRIPT, "--payload", pay, "--system", sysv, "--data", data, "--esp", "/nonexistent",
                        "--apple-installer", apple, "--memsize", str(32 * 1024 ** 3), *extra, mode],
                       capture_output=True, text=True, env=e)
    calls = os.path.join(td, "apple.calls")
    return r.returncode, r.stdout + r.stderr, open(calls).read() if os.path.exists(calls) else ""


def placed(data):
    return [n for n, p in (
        ("metal", os.path.join(data, "Library/GPUBundles/ArcXeMTLDriver.bundle")),
        ("firmware", os.path.join(data, "Library/ArcXe/firmware/i915/dg2_guc_70.bin")),
        ("config", os.path.join(data, "Library/ArcXe/config")),
        ("marker", os.path.join(data, "Library/NullMoth/arcxe"))) if os.path.exists(p)]


def read(path):
    return open(path).read()


def main():
    with tempfile.TemporaryDirectory() as top:
        td = os.path.join(top, "a"); w = world(td)
        rc, out, calls = run(td, "--dry-run", *w)
        arm("a dry run hands the card's two kernel drivers to the Apple-path installer as a dry run, and places nothing",
            rc == 0 and "--kit-kexts " + os.path.join(w[0], "payload", "Library", "Extensions") in calls
            and calls.strip().endswith("--dry-run") and placed(w[2]) == [], out + calls + str(placed(w[2])))

        # Golden Gate's local step on macOS 27 itself names both volumes "/"; a dry run there writes nothing.
        td = os.path.join(top, "root"); w = world(td)
        rc, out, calls = run(td, "--dry-run", w[0], "/", "/", w[3])
        arm("on macOS 27 itself (both volumes \"/\") the Apple-path installer is given \"/\", not an empty volume",
            rc == 0 and "--system / --data / " in calls, out + calls)

        td = os.path.join(top, "b"); w = world(td)
        rc, out, calls = run(td, "--apply", *w)
        pay, sysv, data, _ = w
        arm("an install places the Metal driver, the firmware, the settings and the marker",
            rc == 0 and placed(data) == ["metal", "firmware", "config", "marker"], out + str(placed(data)))
        arm("the Apple-path installer was asked for the real install", calls.strip().endswith("--apply"), calls)
        seal_rc = subprocess.run(["/usr/bin/codesign", "--verify", "--strict",
                                  os.path.join(data, "Library/GPUBundles/ArcXeMTLDriver.bundle")], capture_output=True).returncode
        arm("the placed Metal driver's seal holds", seal_rc == 0, out)
        cfg = read(os.path.join(data, "Library/ArcXe/config"))
        arm("by default the desktop alone is on the card: the four settings of the community installer, no program list, "
            "no client-any-user", cfg == "level=8\nauto=1\ndesktop=1\nboot-settle-ms=2000\n"
            and not os.path.exists(os.path.join(data, "Library/GPUBundles/ArcXeMTLDriver.allow")), cfg)
        fwp = os.path.join(data, "Library/ArcXe/firmware/i915/dg2_guc_70.bin")
        arm("the firmware is the package's, and no one but root's group could write it",
            open(fwp, "rb").read() == css_firmware() and not os.stat(fwp).st_mode & 0o022
            and not os.stat(os.path.dirname(fwp)).st_mode & 0o022, oct(os.stat(fwp).st_mode))
        arm("the bundle's video part is switched off for the machine, and no half-made copy of the bundle is left beside it",
            sorted(n for n in os.listdir(os.path.join(data, "Library/GPUBundles"))) == ["ArcXeMTLDriver.bundle", "ArcXeVideo.off"],
            str(os.listdir(os.path.join(data, "Library/GPUBundles"))))

        # programs on the card
        td = os.path.join(top, "c1"); w = world(td)
        rc, out, _ = run(td, "--apply", *w, env={"GG_ARCXE_APPS": "chrome"})
        cfg, lst = read(os.path.join(w[2], "Library/ArcXe/config")), read(os.path.join(w[2], "Library/GPUBundles/ArcXeMTLDriver.allow"))
        arm("with Chrome's helpers on the card: client-any-user is on and the list names them only",
            rc == 0 and "client-any-user=1\n" in cfg and "client-sysmem-mb" not in cfg
            and [l for l in lst.splitlines() if not l.startswith("#")] == ["Google Chrome Helper*"], cfg + lst)
        td = os.path.join(top, "c2"); w = world(td)
        rc, out, _ = run(td, "--apply", *w, env={"GG_ARCXE_APPS": "all"})
        cfg, lst = read(os.path.join(w[2], "Library/ArcXe/config")), read(os.path.join(w[2], "Library/GPUBundles/ArcXeMTLDriver.allow"))
        arm("with every program on the card: a quarter of 32 GiB is 8192 MiB, the star is on the list and the login window and "
            "SecurityAgent are taken off it", rc == 0 and "client-sysmem-mb=8192\n" in cfg and "client-any-user=1\n" in cfg
            and [l for l in lst.splitlines() if not l.startswith("#")] == ["Google Chrome Helper*", "*", "!loginwindow", "!SecurityAgent"],
            cfg + lst)
        rc, out, _ = run(td, "--apply", *w)                       # the same Mac set up again, with the default
        arm("setting up again with the default takes the list away and the program settings out of the config",
            rc == 0 and not os.path.exists(os.path.join(w[2], "Library/GPUBundles/ArcXeMTLDriver.allow"))
            and "client-any-user" not in read(os.path.join(w[2], "Library/ArcXe/config")), out)
        td = os.path.join(top, "c3"); w = world(td)
        rc, out, calls = run(td, "--apply", *w, env={"GG_ARCXE_APPS": "everything"})
        arm("a name that is not none, chrome or all stops it before anything is done",
            rc == 1 and "GG_ARCXE_APPS" in out and calls == "" and placed(w[2]) == [], out)

        # a stop after the kernel drivers are linked says so (here: a file where a folder must go)
        td = os.path.join(top, "half"); w = world(td)
        touch(os.path.join(w[2], "Library", "NullMoth"), "a file, not a folder")
        rc, out, calls = run(td, "--apply", *w)
        arm("a stop after the kernel drivers were linked says they are linked and what to do",
            rc == 1 and calls.strip().endswith("--apply") and "kernel drivers are already linked for macOS 27" in out, out)

        td = os.path.join(top, "d"); w = world(td, apple_rc=1)
        rc, out, calls = run(td, "--apply", *w)
        arm("when the kernel drivers are not set up, nothing else of the driver is placed",
            rc == 1 and placed(w[2]) == [] and "the kernel drivers were not set up" in out, out + str(placed(w[2])))

        td = os.path.join(top, "e"); w = world(td)
        touch(os.path.join(w[0], "payload/Library/GPUBundles/ArcXeMTLDriver.bundle/Contents/Resources/libarcxe_metal.dylib"), "changed after the MANIFEST")
        rc, out, calls = run(td, "--apply", *w)
        arm("a package file that does not match the MANIFEST stops it before the Apple-path installer is run",
            rc == 1 and "does not match the package's MANIFEST" in out and calls == "" and placed(w[2]) == [], out + calls)

        td = os.path.join(top, "f"); w = world(td)
        touch(os.path.join(w[0], "payload/Library/GPUBundles/ArcXeMTLDriver.bundle/Contents/Resources/libarcxe_metal.dylib"), "swapped after sealing")
        manifest(w[0])                                            # the MANIFEST agrees; only the seal can tell
        rc, out, calls = run(td, "--apply", *w)
        arm("a Metal driver whose seal does not hold is refused, with the MANIFEST in order",
            rc == 1 and "seal does not hold" in out and calls == "" and placed(w[2]) == [], out + calls)

        td = os.path.join(top, "g"); w = world(td)
        plistlib.dump({"CFBundleIdentifier": "com.example.other"}, open(os.path.join(w[0], "payload/Library/Extensions/ArcXeFB.kext/Contents/Info.plist"), "wb"))
        manifest(w[0])
        rc, out, calls = run(td, "--apply", *w)
        arm("a kernel driver that does not carry the bundle identifier the Metal driver expects is refused",
            rc == 1 and "com.arcxe.driver.ArcXeFB" in out and calls == "" and placed(w[2]) == [], out + calls)

        for label, fw in (("older than the interface the driver speaks", css_firmware(70, 28, 9)),
                          ("of another major version", css_firmware(69, 53, 0)),
                          ("cut short", css_firmware(truncate=300)),
                          ("not a firmware image at all", b"not firmware" * 20)):
            td = os.path.join(top, "h" + str(abs(hash(label)) % 1000)); w = world(td, fw=fw)
            rc, out, calls = run(td, "--apply", *w)
            arm("a firmware file %s is refused before anything is placed" % label,
                rc == 1 and "firmware" in out and calls == "" and placed(w[2]) == [], out + calls)

        if REAL_FW and os.path.isfile(REAL_FW):
            td = os.path.join(top, "i"); w = world(td, fw=open(REAL_FW, "rb").read())
            rc, out, calls = run(td, "--dry-run", *w)
            arm("the real dg2_guc_70.bin of linux-firmware passes the installer's firmware check",
                rc == 0 and "GuC firmware 70." in out, out)
        else:
            print("skip the real-firmware arm (ARCXE_FW not set)")

        # a link where the driver's folder should be is not followed
        td = os.path.join(top, "j"); w = world(td)
        victim = os.path.join(td, "victim"); os.makedirs(victim)
        os.symlink(victim, os.path.join(w[2], "Library", "ArcXe"))
        rc, out, calls = run(td, "--apply", *w)
        arm("a link in place of /Library/ArcXe is refused and nothing is written through it",
            rc == 1 and os.listdir(victim) == [] and calls == "", out + str(os.listdir(victim)))
        td = os.path.join(top, "k"); w = world(td)
        victim = os.path.join(td, "victim-bundle"); os.makedirs(os.path.join(victim, "keep"))
        os.makedirs(os.path.join(w[2], "Library", "GPUBundles"))
        os.symlink(victim, os.path.join(w[2], "Library", "GPUBundles", "ArcXeMTLDriver.bundle"))   # an earlier install's link
        rc, out, calls = run(td, "--apply", *w)
        gb = os.path.join(w[2], "Library", "GPUBundles", "ArcXeMTLDriver.bundle")
        arm("a link left at the bundle's name is taken away as a link, never entered, and the real bundle takes its place",
            rc == 0 and os.path.isdir(gb) and not os.path.islink(gb) and os.listdir(victim) == ["keep"], out + str(os.listdir(victim)))

        # an install over an install: the old bundle is swapped, not written into; the guard files are reset
        td = os.path.join(top, "l"); w = world(td)
        run(td, "--apply", *w)
        st = os.path.join(w[2], "Library", "ArcXe")
        touch(os.path.join(st, "desktop-guard"), "2"); touch(os.path.join(st, "trace.log"), "== start\nstage 3\n")
        touch(os.path.join(w[2], "Library/GPUBundles/ArcXeMTLDriver.bundle/Contents/Resources/stale"), "left from before")
        rc, out, calls = run(td, "--apply", *w)
        arm("setting up over an earlier install replaces the bundle whole, closes the trace's open attempt and clears the guard",
            rc == 0 and not os.path.exists(os.path.join(w[2], "Library/GPUBundles/ArcXeMTLDriver.bundle/Contents/Resources/stale"))
            and not os.path.exists(os.path.join(st, "desktop-guard"))
            and read(os.path.join(st, "trace.log")).splitlines()[-1].startswith("== end (reset by install"), out)

        td = os.path.join(top, "m"); w = world(td)
        run(td, "--apply", *w)
        rc, out, calls = run(td, "--uninstall", *w)
        arm("removal takes away what was placed and passes the removal on to the Apple-path installer",
            rc == 0 and placed(w[2]) == [] and calls.strip().splitlines()[-1].endswith("--uninstall")
            and os.listdir(os.path.join(w[2], "Library/GPUBundles")) == [], out + calls + str(placed(w[2])))
    print("all passed" if not FAILS else f"{len(FAILS)} failed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
