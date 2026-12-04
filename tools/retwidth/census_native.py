#!/usr/bin/env python3
"""Imported-and-native census. Joins by ADDRESS, never by name alone (the dumps hold many same-named local
functions; a name lookup picks the wrong body). Inputs: the fdump files (dyldinfo_to_fdump.py, whole bodies), the
dyld_info dump folders (the .exports.txt and .starts.txt next to each dump), and the arm64e binaries whose imports
count (otool -Iv). For every imported name that a dumped image EXPORTS and sigdb does not type, prints its verdict;
then every N8/N16/THUNK/AH name LISTED/MISSING against the 8-bit tables, and the reason behind each UNK.
Usage: census_native.py --fdump F... --dumps DIR... -- BINARY...   (read-only)"""
import collections, glob, importlib.util, json, pathlib, re, subprocess, sys
R = pathlib.Path(__file__).resolve().parents[2]
a = sys.argv[1:]
i, j = a.index("--fdump"), a.index("--dumps"); k = a.index("--")
fdumps, dumps, bins = a[i + 1:j], a[j + 1:k], a[k + 1:]
spec = importlib.util.spec_from_file_location("rw", R / "tools/retwidth/retwidth2.py")
rw = importlib.util.module_from_spec(spec); spec.loader.exec_module(rw)
sig = json.load(open(R / "source/translator/sigdb.json"))
rows = lambda p: set(re.findall(r'^\s*"([^"]+)",', pathlib.Path(p).read_text(), re.M))
n8 = rows(R / "source/interp/narrow8.h") | rows(R / "source/interp/narrow8_extra.h")
imp = set()
for b in bins:
    o = subprocess.run(["otool", "-arch", "arm64e", "-Iv", b], capture_output=True, text=True).stdout
    got = set(re.findall(r"\s_([A-Za-z0-9_$]+)\s*$", o, re.M))
    if not got: sys.exit(f"{b}: no imports read (UNKNOWN)")
    imp |= got
exp, va = set(), {}
for d in dumps:
    for f in glob.glob(d + "/*.exports.txt"):
        exp |= set(re.findall(r"^\s+0x[0-9A-Fa-f]+\s+_(\S+)", open(f).read(), re.M))
    for f in glob.glob(d + "/*.starts.txt"):
        for ad, nm in re.findall(r"^\s+0x([0-9A-Fa-f]+)\s+_(\S+)", open(f).read(), re.M):
            va.setdefault(nm, set()).add(int(ad, 16))
rw.WHOLE = True   # these inputs are whole bodies; a body ending in a call has a noreturn tail
# Stubs: a call into another image goes through a `jmp [slot]` stub. stubmap.py names each stub from the PC's lookup;
# the callee's width then comes from its DECLARED type (sigdb cret through the translator's NARROW_RET, or the 8-bit
# tables). A name nothing declares stays OUTCALL and is listed: that is the image whose body is still needed.
narrow = {k: int(b) for k, b, _s in re.findall(r"'([^']+)':\s*\((\d+),\s*(\d+)\)",
          re.search(r"^NARROW_RET = \{(.*?)\}$", (R / "source/translator/arm2x86.py").read_text(), re.S | re.M).group(1))}
spec2 = importlib.util.spec_from_file_location("sm", R / "tools/retwidth/stubmap.py")
sm = importlib.util.module_from_spec(spec2); spec2.loader.exec_module(sm)
unnamed, undeclared, not_dumped, where = 0, collections.Counter(), collections.Counter(), {}
for d in dumps:
    cl = d + "/closure"
    if not pathlib.Path(cl).is_dir(): continue
    cs = pathlib.Path(d + "/cache_segments.txt")
    for sf in glob.glob(d + "/*.stubs.txt"):
        stubs_text = open(sf, errors="replace").read()
        names, why, image = sm.resolve(stubs_text, cl, cs.read_text(errors="replace") if cs.exists() else "", d + "/gotregion")
        unnamed += len(why)
        for r in why.values(): not_dumped[r] += 1
        for ad, nm in names.items():
            e = sig.get(nm)
            if nm in n8: v = "N8"
            elif e is not None:
                bits = narrow.get((e.get("cret") or "").replace("const ", "").strip()) if e.get("ret") == "i32" else None
                v = "ENTRY" if e.get("ret") == "void" else ("N8" if bits == 8 else "N16" if bits == 16 else "FULL")
            else:
                undeclared[nm] += 1; where[nm] = image.get(ad, "?"); continue
            rw.EXTERN[ad] = v
print(f"stubs: {len(rw.EXTERN)} resolved to a declared width, {unnamed} unnamed, {len(undeclared)} named but undeclared")
if not_dumped: print("  stubs not named, by reason:", dict(not_dumped.most_common(10)))
if undeclared: print("  images holding undeclared callees:", dict(collections.Counter(where.values()).most_common(30)))
if undeclared: print("  undeclared (image body needed):", sorted(undeclared)[:80])
funcs = rw.load(fdumps)
res = rw.run(funcs)
verdict = {(f[0], f[1]): res[n] for n, f in enumerate(funcs)}
cand = sorted(n for n in imp if n in exp and n not in sig)
def vd(n):
    vs = {verdict.get((n, ad), ("NOSCAN", ""))[0] for ad in va.get(n, ())}
    return vs.pop() if len(vs) == 1 else ("AMBIGUOUS" if vs else "NOSCAN")
out = {n: vd(n) for n in cand}
print("imports", len(imp), "| exported by the dumps, untyped:", len(cand), dict(collections.Counter(out.values())))
for v in ("N8", "N16", "THUNK", "AH"):
    print(v, [(n, "LISTED" if n in n8 else "MISSING") for n in cand if out[n] == v])
why = collections.defaultdict(list)
for n in cand:
    if out[n] == "UNK":
        ds = {verdict[(n, ad)][1] for ad in va.get(n, ()) if (n, ad) in verdict}
        why[";".join(sorted(ds))].append(n)
print("UNK by resolved atoms (UNK = unproven; CALL-resolved atoms already folded in):")
for k, v in sorted(why.items(), key=lambda kv: -len(kv[1])): print(f"  {len(v):3d} {k or '(none)'}: {sorted(v)[:6]}")
