#!/usr/bin/env python3
"""Census of how the engine's native door treats a binary's imports (read-only; needs otool).
For each arm64e Mach-O given: imports typed in sigdb (the typed door narrows bool/char/short returns by declared
type), imports in the 8-bit-return tables (narrow8.h generated + narrow8_extra.h by hand), and the rest: imports the
door cannot type and no scan classified, whose return width is UNKNOWN (a bool among them would hand junk upper bits
to guest code). Usage: untyped_import_census.py <binary>... [--list REGEX]"""
import json, pathlib, re, subprocess, sys
R = pathlib.Path(__file__).resolve().parents[2]
sig = json.load(open(R / "source/translator/sigdb.json"))
def rows(p):
    return set(re.findall(r'^\s*"([^"]+)",', p.read_text(), re.M)) if p.exists() else set()
n8 = rows(R / "source/interp/narrow8.h") | rows(R / "source/interp/narrow8_extra.h")
args = sys.argv[1:]; pat = None
if "--list" in args:
    i = args.index("--list"); pat = re.compile(args[i + 1]); del args[i:i + 2]
for b in args:
    out = subprocess.run(["otool", "-arch", "arm64e", "-Iv", b], capture_output=True, text=True).stdout
    names = sorted(set(re.findall(r"\s_([A-Za-z0-9_$]+)\s*$", out, re.M)))
    if not names: print(f"{b}: no imports read (UNKNOWN, not zero)"); continue
    typed = [n for n in names if n in sig]; listed = [n for n in names if n in n8]
    rest = [n for n in names if n not in sig and n not in n8]
    print(f"{pathlib.Path(b).name}: imports {len(names)} | typed {len(typed)} | in 8-bit tables {len(listed)} | untyped, width unknown {len(rest)}")
    if pat: print("   ", [n for n in rest if pat.search(n)])
