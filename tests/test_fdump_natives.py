"""tools/corpus/fdump_natives.sh is read-only: no kill/launchctl/shutdown/reboot/install/rm of system paths, every redirect
lands under $OUT or /dev/null, and a zero-image run exits non-zero (UNKNOWN, not clean). NEG: a planted bad script fails."""
import re, pathlib, subprocess, sys
R = pathlib.Path(__file__).resolve().parents[1]
def audit(src):
    bad = []
    for l in src.splitlines():
        c = l.split('#')[0]
        if re.search(r'\b(kill|killall|launchctl|shutdown|reboot|bless|kmutil|nvram|csrutil|rm\s+-rf|sudo|cp|mv)\b', c) and 'rm -f "$OUT' not in c:
            bad.append(l)
        for t in re.findall(r'>>?\s*("?[^\s&|)]+)', c):
            if not (t.startswith('"$OUT') or t.startswith('"$CL') or t.startswith('/dev/null') or t.startswith('&')): bad.append(l)
    return bad
ok = True
def check(n, v):
    global ok; print(("ok   " if v else "FAIL ") + n); ok &= bool(v)
src = (R / "tools/corpus/fdump_natives.sh").read_text()
check("read-only: no restart/kill/install/system write", audit(src) == [])
check("NEG: audit catches a planted reboot and a /etc write", len(audit("sudo shutdown -r now\necho x > /etc/hosts")) >= 2)
check("the $CL scratch folder is under $OUT", 'CL="$OUT/closure"' in src)
# run the tool against a fake dyld_info in a temp folder: the closure is bounded and the files land where stubmap reads them
import os, tempfile
out = pathlib.Path(tempfile.mkdtemp()); env = dict(os.environ, FDUMP_OUT=str(out), DYLD_INFO=str(R / "tests/fake_dyld_info.py"))
rc = subprocess.run(["bash", str(R / "tools/corpus/fdump_natives.sh"), "/lib/A"], env=env, capture_output=True, text=True).returncode
seen = (out / "closure/seen.txt").read_text().split() if (out / "closure/seen.txt").exists() else []
check("tool exits 0 when an image dumped", rc == 0)
check("closure = the image, its direct dependencies and libSystem's re-exports, and no deeper (C is excluded)",
      sorted(seen) == ["/lib/A", "/lib/B", "/usr/lib/libSystem.B.dylib", "/usr/lib/system/libD.dylib"])
check("closure data and function starts are written under the output folder",
      any((out / "closure/starts").glob("*.txt")) and any((out / "closure/data").glob("*.txt")))
check("stubmap names the stub from the closure files the tool wrote",
      subprocess.run([sys.executable, str(R / "tools/retwidth/stubmap.py"), str(out / "A.x86_64h.stubs.txt"), str(out / "closure"), str(out / "cache_segments.txt")],
                     capture_output=True, text=True).stdout.count("CFEqual") == 1)
check("NEG: no dyld_info at all exits non-zero with UNKNOWN",
      subprocess.run(["bash", str(R / "tools/corpus/fdump_natives.sh"), "/lib/A"], env=dict(env, DYLD_INFO="/nonexistent"), capture_output=True, text=True).returncode != 0)
# cache_region.sh on a synthetic cache folder: header mapping table, a main file and a .dylddata sub-cache
import struct
cd = pathlib.Path(tempfile.mkdtemp())
def cachefile(name, maps, payload_at, payload):
    b = bytearray(0x100000 + len(payload)); b[:16] = b"dyld_v1  x86_64h\0"
    struct.pack_into("<II", b, 16, 0x40, len(maps))
    for k, (ad, sz, fo) in enumerate(maps): struct.pack_into("<QQQII", b, 0x40 + 32 * k, ad, sz, fo, 5, 5)
    b[payload_at:payload_at + len(payload)] = payload
    (cd / name).write_bytes(bytes(b))
pat = bytes((i * 7 + 3) & 0xFF for i in range(0x2000))
cachefile("dyld_shared_cache_x86_64h", [(0x1000, 0x100, 0x200)], 0x200, b"\xAA" * 0x100)
cachefile("dyld_shared_cache_x86_64h.01.dylddata", [(0x7ffa40000000, 0xE0000, 0x1000)], 0x1000, pat)
o = cd / "out.bin"
r1 = subprocess.run(["bash", str(R / "tools/corpus/cache_region.sh"), "0x7ffa40000010", "16", str(o), str(cd)], capture_output=True, text=True)
check("cache_region copies the exact bytes from the .dylddata mapping", r1.returncode == 0 and o.read_bytes() == pat[0x10:0x20])
o2 = cd / "out2.bin"
r2 = subprocess.run(["bash", str(R / "tools/corpus/cache_region.sh"), "0x7ffa400e0000", "16", str(o2), str(cd)], capture_output=True, text=True)
check("NEG: a range past the end of every mapping is not found, no output file", r2.returncode != 0 and not o2.exists())
# an arm64e-only folder (what Preboot/Cryptexes holds on the PC) must be refused: only x86_64 caches count
ad = pathlib.Path(tempfile.mkdtemp()); (ad / "dyld_shared_cache_arm64e").write_bytes((cd / "dyld_shared_cache_x86_64h").read_bytes())
r3 = subprocess.run(["bash", str(R / "tools/corpus/cache_region.sh"), "0x1000", "16", str(ad / "o.bin"), str(ad)], capture_output=True, text=True)
check("NEG: an arm64e-only cache folder is refused, no output file", r3.returncode != 0 and not (ad / "o.bin").exists())
env2 = dict(env, FDUMP_OUT=str(pathlib.Path(tempfile.mkdtemp())), FDUMP_CACHE_DIR=str(cd))
subprocess.run(["bash", str(R / "tools/corpus/fdump_natives.sh"), "/lib/A"], env=env2, capture_output=True, text=True)
g = pathlib.Path(env2["FDUMP_OUT"]) / "gotregion/7ffa40000000.bin"
check("the dump tool copies the first GOT region piece from the cache folder", g.exists() and g.read_bytes()[:0x2000] == pat)
check("bash -n", subprocess.run(["bash", "-n", str(R / "tools/corpus/fdump_natives.sh")]).returncode == 0)
check("fails loud when nothing dumped", "[ $n -gt 0 ]" in src and "UNKNOWN" in src)
import unittest
class Arms(unittest.TestCase):
    """The arms run (and print) at import; discovery loads this module like any other, so nothing may sys.exit here."""
    def test_every_arm_holds(self):
        self.assertTrue(ok, "an arm printed FAIL above")
if __name__ == "__main__":
    sys.exit(0 if ok else 1)
