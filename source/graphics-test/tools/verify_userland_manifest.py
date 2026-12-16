#!/usr/bin/env python3
"""verify_userland_manifest.py <userland-dir>: the directory is the output of tools/release_userland.sh, unchanged: MANIFEST.json exists, lists
the pins, and every file (and symlink target) in the directory is listed with the sha-256 it has. Exit 0, or 1 with the first differences."""
import hashlib, json, os, sys

root = sys.argv[1]
mp = os.path.join(root, "MANIFEST.json")
if not os.path.exists(mp):
    print("no MANIFEST.json: this userland directory was not made by tools/release_userland.sh"); sys.exit(1)
m = json.load(open(mp))
bad = []
if not m.get("pins") or "NMXPIN_MESA" not in m["pins"]:
    bad.append("the manifest records no source pins")
seen = set()
for d, _, fs in os.walk(root):
    for f in fs:
        p = os.path.join(d, f)
        rel = os.path.relpath(p, root)
        if rel == "MANIFEST.json":
            continue
        seen.add(rel)
        want = m["files"].get(rel)
        if want is None:
            bad.append(f"{rel}: not in the manifest")
        elif os.path.islink(p):
            if want != "-> " + os.readlink(p):
                bad.append(f"{rel}: link changed")
        elif hashlib.sha256(open(p, "rb").read()).hexdigest() != want:
            bad.append(f"{rel}: contents differ from the manifest")
for rel in m["files"]:
    if rel not in seen:
        bad.append(f"{rel}: listed but missing")
import shutil, subprocess
if shutil.which("otool"):
    for rel in sorted(seen):
        p = os.path.join(root, rel)
        if rel.endswith(".dylib") and not os.path.islink(p):
            for l in subprocess.run(["otool", "-L", p], capture_output=True, text=True).stdout.splitlines()[1:]:
                dep = l.split()[0]
                if not dep.startswith(("/usr/lib/", "/System/Library/", "@rpath/", "@loader_path/")):
                    bad.append(f"{rel}: depends on {dep}, which no machine but the build Mac has")
            rp = subprocess.run(["otool", "-l", p], capture_output=True, text=True).stdout.splitlines()
            for i, l in enumerate(rp):
                if "cmd LC_RPATH" in l and rp[i + 2].split()[1] not in ("@loader_path", "@loader_path/..", "@loader_path/../.."):
                    bad.append(f"{rel}: rpath {rp[i + 2].split()[1]}")
            ident = subprocess.run(["otool", "-D", p], capture_output=True, text=True).stdout.splitlines()
            if len(ident) > 1 and not ident[1].startswith("@rpath/"):
                bad.append(f"{rel}: install name {ident[1]} is not @rpath")
for b in bad[:10]:
    print(b)
sys.exit(1 if bad else 0)
