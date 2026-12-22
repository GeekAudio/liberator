#!/usr/bin/env python3
"""Will these x86_64 libraries load on macOS 27.2? Checks every import against the 27.2 SDK's x86_64 exports.

    python3 dylib_imports_27.py <MacOSX27.2.sdk> <dylib or bundle binary>...

For each Mach-O given: every library it links must be either one of the files given (they are installed together)
or a library the 27.2 SDK describes for x86_64-macos; every symbol it imports from a system library must be exported
there for x86_64-macos (re-exported libraries followed); its minimum macOS must not be above 27.2. A weak import that
is missing is reported but does not fail (dyld binds it to zero). Imports from the other files given are checked
against those files' exports.

The SDK's .tbd stubs are the list Apple links against; a symbol missing there is missing from the system for an
x86_64 program. Exit 0 pass, 1 fail, 2 usage or file error.
"""
import os
import re
import subprocess
import sys

TARGET = "x86_64-macos"
SYMKEYS = ("symbols", "weak-symbols", "thread-local-symbols", "objc-classes", "objc-eh-types", "objc-ivars")


def parse_tbd(path):
    """-> (install name, exported symbols for TARGET, re-exported library install names for TARGET)"""
    text = open(path, encoding="utf-8", errors="replace").read()
    # tbd v4 holds several documents for umbrella frameworks; each one is parsed the same way
    docs = re.split(r"^--- ", text, flags=re.M)
    out = {}
    for doc in docs:
        m = re.search(r"^install-name:\s*'?([^'\n]+)'?", doc, re.M)
        if not m:
            continue
        name = m.group(1).strip()
        syms, reexp = set(), set()
        for sect in ("exports", "reexports"):
            sm = re.search(r"^%s:\s*\n(.*?)(?=^\S|\Z)" % sect, doc, re.M | re.S)
            if not sm:
                continue
            for item in re.split(r"^\s*- ", sm.group(1), flags=re.M):
                tm = re.search(r"targets:\s*\[(.*?)\]", item, re.S)
                if not tm or TARGET not in tm.group(1):
                    continue
                for key, body in re.findall(r"([\w-]+):\s*\[(.*?)\]", item, re.S):
                    if key not in SYMKEYS:
                        continue
                    for tok in body.split(","):
                        tok = tok.strip().strip("'").strip('"')
                        if not tok:
                            continue
                        if key == "objc-classes":
                            syms.update({"_OBJC_CLASS_$_" + tok, "_OBJC_METACLASS_$_" + tok})
                        elif key == "objc-eh-types":
                            syms.add("_OBJC_EHTYPE_$_" + tok)
                        elif key == "objc-ivars":
                            syms.add("_OBJC_IVAR_$_" + tok)
                        else:
                            syms.add(tok)
        rm = re.search(r"^reexported-libraries:\s*\n(.*?)(?=^\S|\Z)", doc, re.M | re.S)
        if rm:
            for item in re.split(r"^\s*- ", rm.group(1), flags=re.M):
                tm = re.search(r"targets:\s*\[(.*?)\]", item, re.S)
                lm = re.search(r"libraries:\s*\[(.*?)\]", item, re.S)
                if tm and lm and TARGET in tm.group(1):
                    reexp.update(t.strip().strip("'") for t in lm.group(1).split(",") if t.strip())
        targets = re.search(r"^targets:\s*\[(.*?)\]", doc, re.M | re.S)
        out[name] = (targets is not None and TARGET in targets.group(1), syms, reexp)
    return out


class SDK:
    def __init__(self, root):
        self.root = root
        self.cache = {}

    def tbd_for(self, install_name):
        base = os.path.splitext(install_name)[0] if install_name.endswith(".dylib") else install_name
        for cand in (self.root + base + ".tbd", self.root + install_name + ".tbd"):
            if os.path.isfile(cand):
                return cand
        return None

    def library(self, install_name, seen=None):
        """-> (present for TARGET, exports incl. re-exports) or (False, set()) when the SDK has no such library"""
        if install_name in self.cache:
            return self.cache[install_name]
        seen = seen or set()
        if install_name in seen:
            return True, set()
        seen.add(install_name)
        tbd = self.tbd_for(install_name)
        if not tbd:
            self.cache[install_name] = (False, set())
            return self.cache[install_name]
        docs = parse_tbd(tbd)
        present, syms = False, set()
        doc = docs.get(install_name)
        if doc is None and docs:
            doc = next(iter(docs.values()))
        if doc:
            present, syms, reexp = doc[0], set(doc[1]), doc[2]
            for r in reexp:
                if r in docs:   # an inlined document of the same file
                    syms |= docs[r][1]
                    for rr in docs[r][2]:
                        syms |= self.library(rr, seen)[1]
                else:
                    syms |= self.library(r, seen)[1]
        self.cache[install_name] = (present, syms)
        return self.cache[install_name]


def leaf(install_name):
    b = os.path.basename(install_name)
    if ".framework/" in install_name:
        return b
    b = re.sub(r"\.dylib$", "", b)
    return re.sub(r"(\.[0-9A-Z]+)+$", "", b)


def run(args):
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"{' '.join(args[:2])} failed: {r.stderr.strip()[:200]}")
    return r.stdout


def linked(binary):
    libs = []
    for line in run(["otool", "-arch", "x86_64", "-L", binary]).splitlines()[1:]:
        line = line.strip()
        if line:
            libs.append(line.split(" (")[0])
    own = run(["otool", "-arch", "x86_64", "-D", binary]).splitlines()[1:]
    own = own[0].strip() if own else None
    return [l for l in libs if l != own], own


def minos(binary):
    out = run(["otool", "-arch", "x86_64", "-l", binary])
    m = re.search(r"cmd LC_BUILD_VERSION.*?minos ([0-9.]+)", out, re.S)
    return m.group(1) if m else None


def imports(binary):
    out = run(["dyld_info", "-arch", "x86_64", "-imports", binary])
    res = []
    for line in out.splitlines():
        # chained-fixup binaries print an index before the name, opcode-bound ones do not
        m = re.match(r"\s+(?:0x[0-9a-fA-F]+\s+)?(\S+)\s+(?:\[weak-import\]\s+)?\(from ([^)]+)\)(.*)", line)
        if m:
            res.append((m.group(1), m.group(2), "weak" in line))
    return res


def exports_of(binary):
    out = run(["nm", "-arch", "x86_64", "-g", "-U", "-j", binary])
    return set(out.split())


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    sdk = SDK(argv[1].rstrip("/"))
    files = argv[2:]
    group = {}
    for f in files:
        _libs, own = linked(f)
        if own:
            group[own] = f
    ok_all = True
    for f in files:
        libs, _own = linked(f)
        bad = []
        mo = minos(f)
        if mo and tuple(int(x) for x in mo.split(".")) > (27, 2):
            bad.append(f"minimum macOS {mo} is above 27.2")
        by_leaf = {}
        for l in libs:
            if l in group:
                by_leaf[leaf(l)] = ("own", exports_of(group[l]), l)
            else:
                present, syms = sdk.library(l)
                if not present:
                    bad.append(f"links {l}, which macOS 27.2 has no x86_64 library for")
                by_leaf[leaf(l)] = ("sys", syms, l)
        imps = imports(f)
        # a library with undefined symbols whose import list read empty was not read: that is unknown, never a pass
        undef = run(["nm", "-arch", "x86_64", "-u", "-j", f]).split()
        if undef and not imps:
            bad.append(f"UNKNOWN: nm lists {len(undef)} undefined symbols but no import could be read")
        missing, weak_missing = [], []
        flat = set().union(*(v[1] for v in by_leaf.values())) if by_leaf else set()
        for sym, frm, weak in imps:
            src = by_leaf.get(frm)
            if frm == "<flat-namespace>":
                # looked up in every loaded image; only the linked libraries are known to be loaded
                if sym not in flat:
                    (weak_missing if weak else missing).append(f"{sym} (flat namespace)")
            elif src is None:
                (weak_missing if weak else missing).append(f"{sym} (from {frm}: not a linked library)")
            elif sym not in src[1]:
                (weak_missing if weak else missing).append(f"{sym} (from {frm})")
        print(f"{os.path.basename(f)}: minos {mo}, {len(libs)} libraries, {len(imps)} imports, "
              f"missing {len(missing)}, weak missing {len(weak_missing)}")
        for b in bad + missing[:30]:
            print("   " + b)
        if weak_missing:
            print("   weak: " + " ".join(weak_missing[:10]))
        ok_all = ok_all and not bad and not missing
    print("RESULT " + ("pass" if ok_all else "FAIL"))
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
