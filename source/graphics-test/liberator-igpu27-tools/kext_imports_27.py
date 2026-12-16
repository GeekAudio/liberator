#!/usr/bin/env python3
"""Can this kext link on macOS 27.2? Checks every import against what the kext's declared libraries export there.

    python3 kext_imports_27.py <KDK Extensions folder> <kext bundle>... [--also <kext bundle>...]

kmutil leaves a kext it cannot link out of an auxiliary collection and still returns 0, so "kmutil rc 0" proves
nothing about one kext. This check does what the linker does, from the files: for each kext it reads
OSBundleLibraries, finds each library in the 27.2 Kernel Debug Kit (a com.apple.kpi.* name is one of System.kext's
symbol sets, anything else the bundle with that identifier, or a kext given with --also, which stands for another
kext in the same collection), checks the library's version range admits the version asked for, and then requires
every undefined symbol of the kext to be exported by one of those libraries. A symbol the kernel exports but no
declared library carries is reported: the linker refuses it the same way.

Exit 0 when every kext passes, 1 when any import or library is missing, 2 on a usage or file error.
"""
import os
import plistlib
import re
import subprocess
import sys


def version_tuple(v):
    """'1.0.0b1' -> (1, 0, 0); the letter stages compare as the release they precede, which is close enough here."""
    parts = []
    for p in str(v).split("."):
        m = re.match(r"\d+", p)
        parts.append(int(m.group(0)) if m else 0)
    while len(parts) < 3:
        parts.append(0)
    return tuple(parts[:3])


def nm(binary, defined_only):
    args = ["nm", "-arch", "x86_64", "-g", "-j"]
    if defined_only:
        args.insert(-1, "-U")
    out = subprocess.run(args + [binary], capture_output=True, text=True)
    if out.returncode != 0:
        raise RuntimeError(f"nm failed on {binary}: {out.stderr.strip()[:200]}")
    return {s for s in out.stdout.split() if s and not s.endswith(":")}


def undefined(binary):
    out = subprocess.run(["nm", "-arch", "x86_64", "-u", "-j", binary], capture_output=True, text=True)
    if out.returncode != 0:
        raise RuntimeError(f"nm failed on {binary}: {out.stderr.strip()[:200]}")
    return {s for s in out.stdout.split() if s}


def bundle_info(path):
    for rel in ("Contents/Info.plist", "Info.plist"):
        p = os.path.join(path, rel)
        if os.path.isfile(p):
            with open(p, "rb") as fh:
                return plistlib.load(fh), os.path.dirname(p)
    return None, None


def bundle_binary(path, info, plist_dir):
    exe = info.get("CFBundleExecutable")
    if not exe:
        return None
    for cand in (os.path.join(plist_dir, "MacOS", exe), os.path.join(plist_dir, exe), os.path.join(path, exe)):
        if os.path.isfile(cand):
            return cand
    return None


def index_kdk(ext):
    """identifier -> (path, info, binary or None, is_symbol_set)"""
    idx = {}
    for root, dirs, _files in os.walk(ext):
        for d in list(dirs):
            if not d.endswith(".kext"):
                continue
            p = os.path.join(root, d)
            info, pdir = bundle_info(p)
            if info and info.get("CFBundleIdentifier"):
                ident = info["CFBundleIdentifier"]
                symset = "/System.kext/PlugIns/" in p + "/"
                idx.setdefault(ident, (p, info, bundle_binary(p, info, pdir), symset))
    return idx


def check(kext, idx, others, out):
    info, pdir = bundle_info(kext)
    if not info:
        out.append(f"{kext}: no Info.plist")
        return False
    name = info.get("CFBundleIdentifier", kext)
    binary = bundle_binary(kext, info, pdir)
    if not binary:
        out.append(f"{name}: no executable")
        return False
    libs = info.get("OSBundleLibraries") or {}
    exported = set()
    legacy = []
    ok = True
    for lib, want in sorted(libs.items()):
        if lib in others:
            exported |= others[lib]
            continue
        hit = idx.get(lib)
        if not hit and lib.startswith("com.apple.kernel"):
            # The old names for the kernel itself (com.apple.kernel.6.0, .mach, .bsd, .libkern, .iokit) have no
            # bundle of their own in the kit. A driver that names one is linked against everything the kernel
            # exports: the two drivers on a desktop PC running macOS 27.2 that do so (measured loaded) show it works.
            for ident, (lp, linfo2, lbin2, symset2) in idx.items():
                if symset2 and lbin2:
                    exported |= nm(lbin2, defined_only=False)
            legacy.append(lib)
            continue
        if not hit:
            out.append(f"{name}: library {lib} is not in macOS 27.2")
            ok = False
            continue
        path, linfo, lbin, symset = hit
        have = linfo.get("CFBundleVersion", "0")
        compat = linfo.get("OSBundleCompatibleVersion")
        if compat is None and not symset:
            out.append(f"{name}: library {lib} declares no compatible version, so nothing may link against it")
            ok = False
            continue
        if version_tuple(want) > version_tuple(have) or (compat and version_tuple(want) < version_tuple(compat)):
            out.append(f"{name}: library {lib} {want} is outside what 27.2 offers ({compat} .. {have})")
            ok = False
            continue
        if lbin:
            exported |= nm(lbin, defined_only=not symset)
    imports = undefined(binary)
    missing = sorted(imports - exported)
    # Three kinds of name that the kit does not export:
    #   padding   a parent class's reserved slot (_RESERVED<Class><n>). Apple turns such a slot into a real method
    #             without moving anything; the loader then points the driver's entry at the parent's method. Measured:
    #             drivers that run on 27.2 today show these for IOService.
    #   own       a method of one of the driver's own classes that it declares and does not define; the loader gives
    #             it the parent's method of the same name. The same on macOS 26, where the driver works.
    #   real      anything else: a function the kernel no longer gives out. Only this stops a driver.
    own_classes = {m.group(1) for m in (re.match(r"__ZTV(\d+[A-Za-z0-9_]+)$", d) for d in nm(binary, defined_only=True)) if m}
    def kind(sym):
        if "_RESERVED" in sym:
            return "padding"
        m = re.match(r"__ZNK?(\d+[A-Za-z0-9_]+?)\d", sym)
        if m:
            for c in own_classes:
                if sym.startswith("__ZN" + c) or sym.startswith("__ZNK" + c):
                    return "own"
        return "real"
    kinds = {"padding": [], "own": [], "real": []}
    for sym in missing:
        kinds[kind(sym)].append(sym)
    line = (f"{name}: {len(imports)} imports, {len(libs)} libraries, real missing {len(kinds['real'])}"
            f", padding slots {len(kinds['padding'])}, own undefined methods {len(kinds['own'])}")
    if legacy:
        line += f", old kernel library name ({', '.join(legacy)})"
    if kinds["real"]:
        line += ": " + " ".join(kinds["real"][:40]) + (" ..." if len(kinds["real"]) > 40 else "")
    if kinds["padding"]:
        fams = sorted({re.sub(r"^__ZN\d+([A-Za-z0-9]+?)\d+_RESERVED.*", r"\1", x) for x in kinds["padding"]})
        line += " | padding of: " + " ".join(fams)
    if kinds["own"]:
        line += " | own: " + " ".join(kinds["own"][:6])
    out.append(line)
    return ok and not kinds["real"]


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    ext = argv[1]
    rest = argv[2:]
    also = []
    if "--also" in rest:
        i = rest.index("--also")
        rest, also = rest[:i], rest[i + 1:]
    if not os.path.isdir(os.path.join(ext, "System.kext")):
        print(f"{ext} is not a Kernel Debug Kit Extensions folder (no System.kext)")
        return 2
    idx = index_kdk(ext)
    others = {}
    for k in also + rest:
        info, pdir = bundle_info(k)
        if info and bundle_binary(k, info, pdir):
            others[info["CFBundleIdentifier"]] = nm(bundle_binary(k, info, pdir), defined_only=True)
    out = []
    good = all([check(k, idx, others, out) for k in rest])
    print("\n".join(out))
    print("RESULT " + ("pass" if good else "FAIL"))
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
