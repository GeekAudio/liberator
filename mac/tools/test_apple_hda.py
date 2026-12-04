#!/usr/bin/env python3
"""nullmoth-apple-hda.sh on|off|status against fake volumes, a fake diskutil/kmutil/csrutil and a throwaway data root:
the sealed source is used and recorded, nothing found changes nothing, a broken or unsealed seal is refused, a kmutil refusal
rolls everything back and leaves its words for the support log, and off removes exactly what on placed."""
import os
import plistlib
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "Resources", "nullmoth-apple-hda.sh")
SETUP = os.path.join(HERE, "..", "Resources", "nullmoth-setup.sh")
FAILS = []
HOME_FAKE = "/" + "Users" + "/" + "someone"


def arm(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name)
    if not ok:
        FAILS.append(name)
        print("     " + str(detail).replace("\n", "\n     ")[:2500])


def put(path, text, mode=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "w").write(text)
    if mode:
        os.chmod(path, mode)


def volume(vols, name, version="15.7.3", build="24G419", seal="Yes", kext=True):
    v = os.path.join(vols, name)
    os.makedirs(os.path.join(v, "System/Library/CoreServices"))
    with open(os.path.join(v, "System/Library/CoreServices/SystemVersion.plist"), "wb") as fh:
        plistlib.dump({"ProductVersion": version, "ProductBuildVersion": build}, fh)
    if kext:
        put(os.path.join(v, "System/Library/Extensions/AppleHDA.kext/Contents/Info.plist"), "<plist/>")
        put(os.path.join(v, "System/Library/Extensions/AppleHDA.kext/Contents/MacOS/AppleHDA"), "code")
    put(os.path.join(v, ".seal"), seal)
    return v


def world(td):
    vols, data, bins = (os.path.join(td, x) for x in ("vols", "data", "bin"))
    os.makedirs(vols); os.makedirs(data); os.makedirs(bins)
    # the real diskutil's plist shape: "Sealed" is a string; a volume that was modified reads "Broken"
    put(os.path.join(bins, "diskutil"), '#!/bin/bash\nseal=$(cat "$3/.seal")\ncat <<EOF\n<?xml version="1.0"?><plist version="1.0"><dict>'
        '<key>APFSSnapshot</key><true/><key>FilesystemType</key><string>apfs</string><key>Sealed</key><string>$seal</string>'
        '</dict></plist>\nEOF\n', 0o755)
    put(os.path.join(bins, "kmutil"), '#!/bin/bash\necho "$@" >> "' + os.path.join(td, "kmutil.calls") + '"\n'
        '[ -f "' + os.path.join(td, "kmutil.fail") + '" ] && { echo "Unable to resolve dependencies: com.apple.driver.DspFuncLib at ' + HOME_FAKE + '/x"; exit 71; }\nexit 0\n', 0o755)
    put(os.path.join(bins, "ioreg"), '#!/bin/bash\n[ -f "' + os.path.join(td, "nmx.on") + '" ] && echo "+-o NMXAudioDevice  <class NMXAudioDevice>"\nexit 0\n', 0o755)
    put(os.path.join(bins, "csrutil"), '#!/bin/bash\n[ -f "' + os.path.join(td, "sip.on") + '" ] && echo "System Integrity Protection status: enabled." || echo "System Integrity Protection status: disabled."\n', 0o755)
    return vols, data, bins


def run(td, vols, data, bins, mode, major="26", audio="applealc"):
    a = ["/bin/bash", SCRIPT, mode, "--not-root", "--volumes", vols, "--data", data, "--kmutil", os.path.join(bins, "kmutil"),
         "--diskutil", os.path.join(bins, "diskutil"), "--csrutil", os.path.join(bins, "csrutil"), "--macos-major", major,
         "--ioreg", os.path.join(bins, "ioreg")] + (["--audio-path", audio] if audio else [])
    r = subprocess.run(a, capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def tree(root):
    out = []
    for d, _, fs in os.walk(root):
        out += [os.path.relpath(os.path.join(d, f), root) for f in fs]
    return sorted(out)


def main():
    kext = "Library/Extensions/AppleHDA.kext/Contents/MacOS/AppleHDA"
    with tempfile.TemporaryDirectory() as td:
        vols, data, bins = world(td)
        volume(vols, "Sequoia", "15.7.3", "24G419")
        volume(vols, "Old", "14.8.9")
        before = tree(os.path.join(vols, "Sequoia"))
        rc, out = run(td, vols, data, bins, "on")
        arm("a sealed macOS 15 volume is used: copied, recorded, the collection rebuilt",
            rc == 0 and os.path.exists(os.path.join(data, kext)) and "FOUND Sequoia: macOS 15.7.3, sealed" in out
            and "SKIP Old: macOS 14.8.9 is not 15 or 26" in out and "install --update-all" in open(os.path.join(td, "kmutil.calls")).read(), out)
        rec = open(os.path.join(data, "Library/NullMoth/apple-hda/source.txt")).read()
        arm("the source volume, version, build and seal are recorded", "source_volume=Sequoia" in rec and "product_version=15.7.3" in rec
            and "build=24G419" in rec and "seal=sealed" in rec and "per_file_signature=" in rec, rec)
        arm("the source volume is not changed", tree(os.path.join(vols, "Sequoia")) == before)
        rc, out = run(td, vols, data, bins, "status")
        arm("status says on", rc == 0 and "AppleHDA: on" in out, out)
        rc, out = run(td, vols, data, bins, "on")
        arm("on again changes nothing and says it is already on", rc == 0 and "already on" in out, out)
        rc, out = run(td, vols, data, bins, "off")
        arm("off removes exactly what on placed and rebuilds the collection",
            rc == 0 and not os.path.exists(os.path.join(data, "Library/Extensions/AppleHDA.kext"))
            and not os.path.exists(os.path.join(data, "Library/NullMoth/apple-hda")) and tree(data) == [], out + str(tree(data)))
        rc, out = run(td, vols, data, bins, "off")
        arm("off with nothing placed says so and changes nothing", rc == 0 and "nothing to undo" in out, out)

    with tempfile.TemporaryDirectory() as td:
        vols, data, bins = world(td)
        rc, out = run(td, vols, data, bins, "on")
        arm("no volume at all: nothing changes, today's audio path is kept and said", rc == 0 and tree(data) == []
            and "using today's audio path (nothing was changed)" in out and "RESULT unchanged" in out, out)

    with tempfile.TemporaryDirectory() as td:
        vols, data, bins = world(td)
        volume(vols, "Patched", "15.7.3", seal="Broken")
        volume(vols, "Loose", "15.7.3", seal="No")
        rc, out = run(td, vols, data, bins, "on")
        arm("a broken seal is refused with the plain line, an unsealed volume too, and nothing changes",
            rc == 0 and tree(data) == [] and "this volume's Apple seal is broken (modified system), so its AppleHDA can't be proven "
            "to be Apple's" in out and "SKIP Loose: the volume is not sealed" in out and "RESULT unchanged" in out, out)

    with tempfile.TemporaryDirectory() as td:
        vols, data, bins = world(td)
        volume(vols, "Sequoia", "15.7.3")
        open(os.path.join(td, "kmutil.fail"), "w").write("x")
        rc, out = run(td, vols, data, bins, "on")
        log = os.path.join(data, "Library/NullMoth/golden-gate/apple-kmutil-failure.log")
        ev = open(log).read() if os.path.exists(log) else ""
        arm("a kmutil refusal rolls back everything and saves kmutil's words (home folder masked) for the support log",
            rc == 1 and not os.path.exists(os.path.join(data, kext))
            and not os.path.exists(os.path.join(data, "Library/NullMoth/apple-hda")) and "exit 71" in ev and "DspFuncLib" in ev
            and HOME_FAKE not in ev and "OCLP audio rollback route is unchanged" in out, out + ev)

    with tempfile.TemporaryDirectory() as td:
        vols, data, bins = world(td)
        volume(vols, "Sequoia", "15.7.3")
        open(os.path.join(td, "sip.on"), "w").write("x")
        rc, out = run(td, vols, data, bins, "on")
        arm("with System Integrity Protection on, nothing is changed", rc == 1 and "System Integrity Protection is on" in out and tree(data) == [], out)
        os.remove(os.path.join(td, "sip.on"))
        rc, out = run(td, vols, data, bins, "on", major="15")
        arm("on macOS 15 it is refused (only macOS 26 needs it)", rc == 1 and "is for macOS 26" in out and tree(data) == [], out)
        put(os.path.join(data, "Library/Extensions/AppleHDA.kext/Contents/Info.plist"), "theirs")
        rc, out = run(td, vols, data, bins, "on")
        arm("an AppleHDA.kext that was already there is never overwritten", rc == 1 and "left alone" in out
            and open(os.path.join(data, "Library/Extensions/AppleHDA.kext/Contents/Info.plist")).read() == "theirs", out)
        rc, out = run(td, vols, data, bins, "off")
        arm("off does not remove a kext this tool did not place", rc == 0 and "nothing to undo" in out
            and os.path.exists(os.path.join(data, "Library/Extensions/AppleHDA.kext")), out)

    with tempfile.TemporaryDirectory() as td:
        vols, data, bins = world(td)
        volume(vols, "Sequoia", "15.7.3")
        rc, out = run(td, vols, data, bins, "on", audio="")
        arm("with no audio choice given it is refused and nothing changes", rc == 1 and "only for the AppleALC audio choice" in out and tree(data) == [], out)
        rc, out = run(td, vols, data, bins, "on", audio="voodoohda")
        arm("with another audio choice (VoodooHDA) it is refused and nothing changes", rc == 1 and "'voodoohda'" in out and tree(data) == [], out)
        open(os.path.join(td, "nmx.on"), "w").write("x")
        rc, out = run(td, vols, data, bins, "on")
        arm("with NMXAudio loaded it is refused even for AppleALC, nothing changes", rc == 1 and "NMXAudio is loaded" in out and tree(data) == [], out)
        os.remove(os.path.join(td, "nmx.on"))
        rc, out = run(td, vols, data, bins, "on")
        arm("control: AppleALC chosen and no NMXAudio device: it proceeds", rc == 0 and os.path.exists(os.path.join(data, kext)), out)

    with tempfile.TemporaryDirectory() as td:
        vols, data, bins = world(td)
        fol = os.path.join(td, "fetched")
        put(os.path.join(fol, "AppleHDA.kext/Contents/Info.plist"), "<plist/>")
        put(os.path.join(fol, "AppleHDA.kext/Contents/MacOS/AppleHDA"), "fromapple")
        rc, out = run(td, vols, data, bins, "on", audio="applealc")
        arm("control: no sealed volume and no folder given changes nothing", rc == 0 and "RESULT unchanged" in out and tree(data) == [], out)
        a = ["/bin/bash", SCRIPT, "on", "--not-root", "--volumes", vols, "--data", data, "--kmutil", os.path.join(bins, "kmutil"),
             "--diskutil", os.path.join(bins, "diskutil"), "--csrutil", os.path.join(bins, "csrutil"), "--macos-major", "26",
             "--ioreg", os.path.join(bins, "ioreg"), "--audio-path", "applealc", "--from-folder", fol]
        r = subprocess.run(a, capture_output=True, text=True)
        rec = os.path.join(data, "Library/NullMoth/apple-hda/source.txt")
        arm("no sealed volume but a folder from Apple's installer: it is copied, recorded as the installer, the collection rebuilt",
            r.returncode == 0 and open(os.path.join(data, kext)).read() == "fromapple" and "source_volume=installer" in open(rec).read()
            and "seal=none" in open(rec).read() and "install --update-all" in open(os.path.join(td, "kmutil.calls")).read(), r.stdout + r.stderr)
        run(td, vols, data, bins, "off")
        put(os.path.join(td, "bad", "x"), "x")
        r = subprocess.run(a[:-1] + [os.path.join(td, "bad")], capture_output=True, text=True)
        arm("a folder with no AppleHDA.kext is refused (nothing new changes)", r.returncode == 1 and "holds no AppleHDA.kext" in r.stdout, r.stdout)

    with tempfile.TemporaryDirectory() as td:
        vols, data, bins = world(td)
        volume(vols, "Sequoia", "15.7.3")
        fol = os.path.join(td, "fetched")
        put(os.path.join(fol, "AppleHDA.kext/Contents/Info.plist"), "<plist/>")
        put(os.path.join(fol, "AppleHDA.kext/Contents/MacOS/AppleHDA"), "fromapple")
        a = ["/bin/bash", SCRIPT, "on", "--not-root", "--volumes", vols, "--data", data, "--kmutil", os.path.join(bins, "kmutil"),
             "--diskutil", os.path.join(bins, "diskutil"), "--csrutil", os.path.join(bins, "csrutil"), "--macos-major", "26",
             "--ioreg", os.path.join(bins, "ioreg"), "--audio-path", "applealc", "--from-folder", fol]
        r = subprocess.run(a, capture_output=True, text=True)
        arm("a sealed volume still wins over the folder", r.returncode == 0 and open(os.path.join(data, kext)).read() == "code"
            and "source_volume=Sequoia" in open(os.path.join(data, "Library/NullMoth/apple-hda/source.txt")).read(), r.stdout + r.stderr)

    src = open(SETUP).read()
    arm("the setup script hands --apple-hda to this script, and nothing in it is on by default",
        "--apple-hda) AHDA=$2" in src and "nullmoth-apple-hda.sh" in src and "AHDA=1" not in src and "AHDA=on" not in src)
    arm("the setup script passes --apple-hda-folder on as --from-folder", "--apple-hda-folder) AHDAF=$2" in src and '--from-folder "$AHDAF"' in src)
    print("all passed" if not FAILS else f"{len(FAILS)} failed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
