#!/usr/bin/env python3
"""Ryzen processor graphics on the apple path: the caveat sentence and the user's own Lilu plug-in.

Runs the REAL nullmoth-golden-gate.sh (the one named by GG_SCRIPT, default the repository's) against throwaway startup
partitions, using the harness helpers of mac/tools/test_golden_gate.py (everything above its first arm). Nothing outside
temporary folders is touched. Run it against the repository script (the arms about the new behaviour must FAIL:
calibration) and against the patched copy (all must pass):
    python3 -I test_apu_route.py
    GG_SCRIPT=<folder>/work/b/mac/Resources/nullmoth-golden-gate.sh python3 -I test_apu_route.py
"""
import json, os, pathlib, plistlib, subprocess, sys, tempfile

REPO = pathlib.Path(os.environ.get("GG_REPO", pathlib.Path(__file__).resolve().parents[2]))
HELP = REPO / "mac/tools/test_golden_gate.py"
src = HELP.read_text()
head = src[:src.index('arm("the script parses"')]
if os.environ.get("GG_SCRIPT"):
    old = 'SCRIPT = str(ROOT / "Resources/nullmoth-golden-gate.sh")'
    assert head.count(old) == 1
    head = head.replace(old, "SCRIPT = %r" % os.environ["GG_SCRIPT"])
g = {"__file__": str(HELP), "__name__": "gg_helpers"}
exec(compile(head, str(HELP), "exec"), g)
arm, run, fresh, v3_macos27, gg = g["arm"], g["run"], g["fresh"], g["v3_macos27"], g["gg"]
SCRIPT = g["SCRIPT"]


def caveat(display, apple_ids, gfx="apple"):
    """graphics_path_caveat and the functions it uses, cut out of the script and run with the given state."""
    s = open(SCRIPT).read()
    def fn(name):
        a = s.index("\n" + name + "() {") + 1
        return s[a:s.index("\n}\n", a) + 3]
    body = "".join(fn(n) for n in ("amd_apple_native", "amd_plugin_kind", "apple_runs", "rdna4_here", "graphics_path_caveat"))
    sh = ('kv() { return 0; }; khas() { return 1; }; DRVROOT=/nonexistent\n' + body +
          'DISPLAYS="%s"; APPLEIDS="%s"; GFX=%s; LINKFALLBACK=0\ngraphics_path_caveat\n' % (display, apple_ids, gfx))
    r = subprocess.run(["/bin/bash", "-c", sh], capture_output=True, text=True)
    return r.stdout + r.stderr


def apu_pc(td, name):
    """a PC's own startup files holding two kexts of the user's own: a Lilu plug-in and a plain driver"""
    f = fresh(td, name)
    cp = os.path.join(f.efi, "EFI", "OC", "config.plist"); c = plistlib.load(open(cp, "rb"))
    base = dict(next(k for k in c["Kernel"]["Add"] if k.get("ExecutablePath")))
    for nm, libs in (("UserGfxPlug.kext", {"as.vit9696.Lilu": "1.0.0"}), ("PlainDriver.kext", {"com.apple.iokit.IOPCIFamily": "1.0"})):
        e = dict(base); e.update({"BundlePath": nm, "ExecutablePath": "Contents/MacOS/" + nm[:-5], "MaxKernel": "", "MinKernel": "",
                                  "Enabled": True, "Comment": nm, "PlistPath": "Contents/Info.plist"})
        c["Kernel"]["Add"].append(e)
        d = os.path.join(f.efi, "EFI", "OC", "Kexts", nm, "Contents"); os.makedirs(d, exist_ok=True)
        plistlib.dump({"CFBundleIdentifier": "com.test." + nm[:-5], "OSBundleLibraries": libs}, open(os.path.join(d, "Info.plist"), "wb"))
    plistlib.dump(c, open(cp, "wb"))
    mp = os.path.join(f.kit_path, v3_macos27.MANIFEST); m = json.load(open(mp))
    m["graphics"] = ["nvidia", "apple", "test"]; json.dump(m, open(mp, "w"))
    return f


def staged_max(f, folder=gg.STAGED):
    return {k["BundlePath"]: k.get("MaxKernel", "") for k in plistlib.load(open(os.path.join(f.efi, "EFI", folder, "config.plist"), "rb"))["Kernel"]["Add"]
            if k.get("Enabled")}


APU = ["--macos-major", "26", "--cpu-vendor", "GenuineIntel", "--laptop", "no", "--apple-id", "1002:164C", "--display", "1002:164C"]
INTEL = ["--macos-major", "26", "--cpu-vendor", "GenuineIntel", "--laptop", "no", "--apple-id", "8086:3E92", "--display", "8086:3E92"]

out = caveat("1002:164C", "1002:164C")
arm("an APU that Tahoe runs right now is told about the plug-in it runs with, not that there is no route",
    "plug-in you installed yourself" in out and "cannot carry" not in out, out)
out = caveat("1002:164C", "")
arm("control: an APU Tahoe does not run keeps the old sentence", "NullMoth cannot carry" in out, out)
out = caveat("1002:7550", "1002:7550")
arm("control: an RX 9000 card says nothing of the APU plug-in", "plug-in you installed yourself" not in out, out)

with tempfile.TemporaryDirectory() as td:
    f = apu_pc(td, "apu")
    rc, out = run("stage", f.efi, f.kit_path, *APU)
    mx = staged_max(f) if rc == 0 else {}
    arm("staging on an APU machine still stops the user's own plug-in at macOS 26 (nothing is on by default)",
        rc == 0 and mx.get("UserGfxPlug.kext") == "26.99.99" and mx.get("PlainDriver.kext") == "26.99.99", out + repr(mx))
    rc, out = run("drivers", f.efi, f.kit_path, "--display", "1002:164C", "--on", "UserGfxPlug.kext", "--confirm")
    arm("the user can turn their own Lilu plug-in on for macOS 27 on an APU machine",
        rc == 0 and staged_max(f).get("UserGfxPlug.kext") == "", out + repr(staged_max(f)))
    ch = os.path.join(f.efi, "EFI", "golden-gate-drivers.txt")
    arm("the choice is recorded", os.path.exists(ch) and "on\tUserGfxPlug.kext" in open(ch).read(), "")
    rc, out = run("drivers", f.efi, f.kit_path, "--display", "1002:164C", "--on", "PlainDriver.kext", "--confirm")
    arm("control: a kext that is not a Lilu plug-in cannot be turned on",
        rc == 1 and "not a driver that may be turned on" in out and staged_max(f).get("PlainDriver.kext") == "26.99.99", out)
    run("cancel", f.efi, "", "--confirm")
    rc, out = run("stage", f.efi, f.kit_path, *APU)
    arm("staging again keeps the choice", rc == 0 and staged_max(f).get("UserGfxPlug.kext") == "", out + repr(staged_max(f)))
    rc, out = run("drivers", f.efi, f.kit_path, "--display", "1002:164C", "--off", "UserGfxPlug.kext", "--confirm")
    arm("it can be turned off again", rc == 0 and staged_max(f).get("UserGfxPlug.kext") == "26.99.99", out)

    h = apu_pc(td, "intel")
    run("stage", h.efi, h.kit_path, *INTEL)
    rc, out = run("drivers", h.efi, h.kit_path, "--display", "8086:3E92", "--on", "UserGfxPlug.kext", "--confirm")
    arm("control: on an Intel machine the same Lilu plug-in cannot be turned on",
        rc == 1 and "not a driver that may be turned on" in out and staged_max(h).get("UserGfxPlug.kext") == "26.99.99", out)

print("FAILED" if g["fails"] else "all passed")
sys.exit(1 if g["fails"] else 0)
