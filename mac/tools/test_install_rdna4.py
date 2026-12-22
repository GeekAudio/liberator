#!/usr/bin/env python3
"""install-rdna4.sh, the kit's package for a Radeon RX 9000 card: the card's kernel drivers go to the Apple-path
installer, and the Metal driver, its services and the login gate's marker are placed only when that ended well.
Runs the real script against throwaway volumes with a stand-in for the Apple-path installer; nothing outside a
temporary folder is touched."""
import hashlib
import os
import plistlib
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "..", "kit", "driver_rdna4", "install-rdna4.sh")
FAILS = []
JOBS = ("com.navi48.translate.plist", "com.rdna4.apps27.plist")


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


def manifest(pay):
    p = os.path.join(pay, "payload")
    lines = ["# RX 9000 package files: kind, mode, md5, path on the installed macOS"]
    for root, _, files in sorted(os.walk(p)):
        for f in sorted(files):
            full = os.path.join(root, f)
            lines.append("F %o %s /%s" % (os.stat(full).st_mode & 0o777, hashlib.md5(open(full, "rb").read()).hexdigest(),
                                         os.path.relpath(full, p)))
    touch(os.path.join(pay, "MANIFEST"), "\n".join(lines) + "\n")


def world(td, apple_rc=0):
    pay = os.path.join(td, "kit", "driver_rdna4")
    p = os.path.join(pay, "payload")
    for name, bid in (("RDNA4FB.kext", "com.hackintosh.RDNA4FB"), ("Navi48Accel.kext", "com.navi48.accelprobe")):
        os.makedirs(os.path.join(p, "Library", "Extensions", name, "Contents"))
        plistlib.dump({"CFBundleIdentifier": bid}, open(os.path.join(p, "Library", "Extensions", name, "Contents", "Info.plist"), "wb"))
    mb = os.path.join(p, "Library", "GPUBundles", "Navi48Metal.bundle")
    os.makedirs(os.path.join(mb, "Contents", "MacOS"))
    plistlib.dump({"CFBundleIdentifier": "com.navi48.metal", "CFBundleExecutable": "Navi48Metal", "CFBundlePackageType": "BNDL"},
                  open(os.path.join(mb, "Contents", "Info.plist"), "wb"))
    shutil.copy("/usr/bin/true", os.path.join(mb, "Contents", "MacOS", "Navi48Metal"))   # a real Mach-O, so the seal is a real one
    touch(os.path.join(mb, "Contents", "Resources", "libn48xlate.dylib"), "translator")
    subprocess.run(["/usr/bin/codesign", "--force", "--sign", "-", mb], check=True, capture_output=True)
    # the service's Python comes without its links, as the kit carries it; the installer makes them
    PY = ("bin/2to3-3.12", "bin/idle3.12", "bin/pydoc3.12", "bin/python3.12", "bin/python3.12-config", "lib/pkgconfig/python-3.12-embed.pc",
          "lib/pkgconfig/python-3.12.pc", "share/man/man1/python3.12.1")
    for f in ("pc-translate.py", "apps/n48apps27.sh", "apps/names27.txt") + tuple("python/" + x for x in PY):
        touch(os.path.join(p, "usr", "local", "navi48", f), f, 0o755)
    for j in JOBS:
        touch(os.path.join(p, "Library", "LaunchDaemons", j), "<plist/>")
    touch(os.path.join(p, "System", "Library", "Video", "Plug-Ins", "Navi48AV1Decoder.bundle", "Contents", "MacOS", "Navi48AV1Decoder"), "av1")
    manifest(pay)
    sysv, data = os.path.join(td, "sys"), os.path.join(td, "data")
    os.makedirs(os.path.join(sysv, "System", "Library"))
    os.makedirs(os.path.join(data, "Library", "Preferences"))
    plistlib.dump({"useIOP_onAMD": True, "kept": 1}, open(os.path.join(data, "Library", "Preferences", "com.apple.CoreDisplay.plist"), "wb"))
    for j in ("com.rdna4.fix27.plist", "com.rdna4.keep27.plist"):       # the community package's own helpers
        touch(os.path.join(data, "Library", "LaunchDaemons", j), "<plist/>")
    touch(os.path.join(data, "Library", "RDNA4", "k", "fix27.sh"), "#!/bin/sh\n")
    # the Apple-path installer's stand-in: it writes down what it was asked and ends as the test says
    apple = os.path.join(td, "apple.sh")
    touch(apple, '#!/bin/bash\necho "$*" >> "%s"\nexit %d\n' % (os.path.join(td, "apple.calls"), apple_rc), 0o755)
    return pay, sysv, data, apple


def run(td, mode, pay, sysv, data, apple):
    r = subprocess.run(["/bin/bash", SCRIPT, "--payload", pay, "--system", sysv, "--data", data, "--esp", "/nonexistent",
                        "--apple-installer", apple, mode], capture_output=True, text=True)
    calls = os.path.join(td, "apple.calls")
    return r.returncode, r.stdout + r.stderr, open(calls).read() if os.path.exists(calls) else ""


def placed(data, sysv):
    return [n for n, p in (
        ("metal", os.path.join(data, "Library/GPUBundles/Navi48Metal.bundle")),
        ("service", os.path.join(data, "usr/local/navi48")),
        ("job", os.path.join(data, "Library/LaunchDaemons", JOBS[0])),
        ("video", os.path.join(sysv, "System/Library/Video/Plug-Ins/Navi48AV1Decoder.bundle")),
        ("marker", os.path.join(data, "Library/NullMoth/rdna4"))) if os.path.exists(p)]


def main():
    with tempfile.TemporaryDirectory() as top:
        td = os.path.join(top, "a"); w = world(td)
        rc, out, calls = run(td, "--dry-run", *w)
        arm("a dry run hands the card's two kernel drivers to the Apple-path installer as a dry run, and places nothing",
            rc == 0 and "--kit-kexts " + os.path.join(w[0], "payload", "Library", "Extensions") in calls
            and calls.strip().endswith("--dry-run") and placed(w[2], w[1]) == [], out + calls + str(placed(w[2], w[1])))

        # Golden Gate's local step on macOS 27 itself names both volumes "/"; a dry run there writes nothing.
        td = os.path.join(top, "root"); w = world(td)
        rc, out, calls = run(td, "--dry-run", w[0], "/", "/", w[3])
        arm("on macOS 27 itself (both volumes \"/\") the Apple-path installer is given \"/\", not an empty volume",
            rc == 0 and "--system / --data / " in calls, out + calls)

        td = os.path.join(top, "b"); w = world(td)
        rc, out, calls = run(td, "--apply", *w)
        pay, sysv, data, _ = w
        arm("an install places the Metal driver, the translate service, both jobs, the video plug-in and the login gate's marker",
            rc == 0 and placed(data, sysv) == ["metal", "service", "job", "video", "marker"]
            and os.path.exists(os.path.join(data, "Library/LaunchDaemons", JOBS[1])), out)
        seal = subprocess.run(["/usr/bin/codesign", "--verify", "--strict", os.path.join(data, "Library/GPUBundles/Navi48Metal.bundle")])
        arm("the placed Metal driver's seal holds", seal.returncode == 0, out)
        arm("the service gets the translator of the Metal driver that was placed",
            open(os.path.join(data, "usr/local/navi48/libn48xlate.dylib")).read() == "translator", out)
        py = os.path.join(data, "usr/local/navi48/python")
        arm("the service's Python gets the ten names its programs are started by, each a link to the file beside it",
            os.readlink(os.path.join(py, "bin/python3")) == "python3.12" and open(os.path.join(py, "bin/python3")).read() == "python/bin/python3.12"
            and sum(os.path.islink(os.path.join(r, f)) for r, _, fs in os.walk(py) for f in fs) == 10, out)
        cd = plistlib.load(open(os.path.join(data, "Library/Preferences/com.apple.CoreDisplay.plist"), "rb"))
        arm("CoreDisplay's useIOP_onAMD is removed and its other settings are kept", cd == {"kept": 1}, str(cd))
        arm("the community package's re-link helper and keeper are removed, since this package replaces them",
            not os.path.exists(os.path.join(data, "Library/LaunchDaemons/com.rdna4.fix27.plist"))
            and not os.path.exists(os.path.join(data, "Library/LaunchDaemons/com.rdna4.keep27.plist"))
            and not os.path.exists(os.path.join(data, "Library/RDNA4")), out)
        arm("the Apple-path installer was asked for the real install", calls.strip().endswith("--apply"), calls)

        # /private/var/tmp is writable by every user: links left there under the driver's fixed names must not be followed
        td = os.path.join(top, "g"); w = world(td)
        vt = os.path.join(w[2], "private", "var", "tmp")
        victim, vdir = os.path.join(td, "victim.txt"), os.path.join(td, "victim-dir")
        touch(victim, "must stay"); os.makedirs(vdir); os.makedirs(vt)
        os.symlink(victim, os.path.join(vt, "n48m-noshadow")); os.symlink(vdir, os.path.join(vt, "n48m-spv"))
        rc, out, calls = run(td, "--apply", *w)
        arm("links planted under the driver's names in /private/var/tmp are replaced, never followed",
            rc == 0 and open(victim).read() == "must stay" and os.listdir(vdir) == []
            and not os.path.islink(os.path.join(vt, "n48m-noshadow")) and os.path.isfile(os.path.join(vt, "n48m-noshadow"))
            and not os.path.islink(os.path.join(vt, "n48m-spv")) and os.path.isdir(os.path.join(vt, "n48m-spv")), out)

        # a root job runs the service from /usr/local/navi48: a /usr/local others can write is refused before anything
        td = os.path.join(top, "u"); w = world(td)
        ul = os.path.join(w[2], "usr", "local"); os.makedirs(ul); os.chmod(ul, 0o777)
        rc, out, calls = run(td, "--apply", *w)
        arm("a /usr/local that others can write is refused before the kernel drivers, and nothing is placed",
            rc == 1 and "can be written by a user" in out and calls == "" and placed(w[2], w[1]) == [], out + calls)
        os.chmod(ul, 0o755)
        rc, out, calls = run(td, "--apply", *w)
        arm("control: the same /usr/local, writable by its owner alone, is used", rc == 0 and "service" in placed(w[2], w[1]), out)

        td = os.path.join(top, "c"); w = world(td, apple_rc=1)
        rc, out, calls = run(td, "--apply", *w)
        arm("when the kernel drivers are not set up, nothing else of the driver is placed",
            rc == 1 and placed(w[2], w[1]) == [] and "the kernel drivers were not set up" in out, out + str(placed(w[2], w[1])))

        # a stop after the kernel drivers are linked says so (here: a file where a folder must go)
        td = os.path.join(top, "half"); w = world(td)
        touch(os.path.join(w[2], "Library", "NullMoth"), "a file, not a folder")
        rc, out, calls = run(td, "--apply", *w)
        arm("a stop after the kernel drivers were linked says they are linked and what to do",
            rc == 1 and calls.strip().endswith("--apply") and "kernel drivers are already linked for macOS 27" in out, out)

        td = os.path.join(top, "d"); w = world(td)
        touch(os.path.join(w[0], "payload/usr/local/navi48/pc-translate.py"), "changed after the MANIFEST was written", 0o755)
        rc, out, calls = run(td, "--apply", *w)
        arm("a package file that does not match the MANIFEST stops it before the Apple-path installer is run",
            rc == 1 and "does not match the package's MANIFEST" in out and calls == "" and placed(w[2], w[1]) == [], out + calls)

        td = os.path.join(top, "e"); w = world(td)
        with open(os.path.join(w[0], "payload/Library/GPUBundles/Navi48Metal.bundle/Contents/Resources/libn48xlate.dylib"), "w") as fh:
            fh.write("swapped after sealing")
        manifest(w[0])                                                   # the MANIFEST agrees; only the seal can tell
        rc, out, calls = run(td, "--apply", *w)
        arm("a Metal driver whose seal does not hold is refused, with the MANIFEST in order",
            rc == 1 and "seal does not hold" in out and calls == "" and placed(w[2], w[1]) == [], out + calls)

        td = os.path.join(top, "h"); w = world(td)
        os.remove(os.path.join(w[0], "payload/usr/local/navi48/python/lib/pkgconfig/python-3.12.pc")); manifest(w[0])
        rc, out, calls = run(td, "--apply", *w)
        arm("a Python that lacks a file one of the names stands for stops it before the kernel drivers, and nothing is placed",
            rc == 1 and "the service's Python lacks lib/pkgconfig/python-3.12.pc" in out and calls == ""
            and not os.path.exists(os.path.join(w[2], "usr/local/navi48")) and not os.path.exists(os.path.join(w[2], "Library/NullMoth/rdna4")), out)

        td = os.path.join(top, "f"); w = world(td)
        run(td, "--apply", *w)
        rc, out, calls = run(td, "--uninstall", *w)
        arm("removal takes away what was placed and passes the removal on to the Apple-path installer",
            rc == 0 and placed(w[2], w[1]) == [] and calls.strip().splitlines()[-1].endswith("--uninstall"), out + calls + str(placed(w[2], w[1])))
    print("all passed" if not FAILS else f"{len(FAILS)} failed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
