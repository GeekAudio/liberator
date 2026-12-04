#!/usr/bin/env python3
"""Stub address -> imported symbol name, for one dumped x86_64h image, from the PC dump of tools/corpus/fdump_natives.sh.
A cache stub is `ff 25 disp32` (jmp [rip+disp], 6 bytes). The slot it jumps through holds the callee's address (the
cache resolves and coalesces GOTs), so: slot = stub+6+disp; value = the 8 bytes at that slot, read from the closure's
__DATA_CONST/__AUTH_CONST dumps; name = the function start at that value in the closure's function starts.
Nothing is guessed from import-list order. A stub that cannot be named says why: SLOT-NOT-DUMPED (no image's dumped data
holds the slot), TARGET-NOT-A-START (value points into a dumped image but not at a function start), or the image the
value lies in when that image was not dumped (the list of images to dump next).
Usage: stubmap.py STUBS.txt CLOSURE_DIR [CACHE_SEGMENTS.txt [GOTREGION_DIR]] > map.json   (summary to stderr)"""
import bisect, glob, json, re, sys

def stub_addrs(text):
    return [a for a, _ in _stubs(text)]

def _stubs(text):
    base, buf = None, bytearray()
    for l in text.splitlines():
        m = re.match(r"^0x([0-9A-Fa-f]+):\s+((?:[0-9A-Fa-f]{2}\s*)+)$", l)
        if m:
            if base is None: base = int(m.group(1), 16)
            buf += bytes.fromhex(m.group(2).replace(" ", ""))
    if base is None:
        sys.exit("stubmap: no stub bytes read (UNKNOWN)")
    bad = [i for i in range(0, len(buf) - 5, 6) if buf[i:i + 2] != b"\xff\x25"]
    if bad:
        sys.exit(f"stubmap: {len(bad)} stub(s) are not `jmp [rip+disp]` (first at +{bad[0]:#x}): layout is not what this reads")
    out = []
    for i in range(0, len(buf) - 5, 6):
        disp = int.from_bytes(buf[i + 2:i + 6], "little", signed=True)
        out.append((base + i, base + i + 6 + disp))
    return out

def stub_slots(text):
    """[(stub address, slot address)]"""
    return _stubs(text)

class Mem:
    """Sparse byte memory from dyld_info -section_bytes rows (`0xADDR: hh hh ..`)."""
    def __init__(self, texts):
        rows = {}
        for t in texts:
            for l in t.splitlines():
                m = re.match(r"^0x([0-9A-Fa-f]+):\s+((?:[0-9A-Fa-f]{2}\s*)+)$", l)
                if m: rows[int(m.group(1), 16)] = bytes.fromhex(m.group(2).replace(" ", ""))
        self.rows = rows; self.starts = sorted(rows)
    def add_blob(self, base, data):
        self.rows[base] = data; self.starts = sorted(self.rows)
    def read(self, addr, n):
        out = bytearray()
        while len(out) < n:
            a = addr + len(out)
            i = bisect.bisect_right(self.starts, a) - 1
            if i < 0: return None
            s = self.starts[i]; r = self.rows[s]
            if a - s >= len(r): return None
            out += r[a - s:a - s + (n - len(out))]
        return bytes(out)

def parse_starts(text, into):
    for ad, nm in re.findall(r"^\s+0x([0-9A-Fa-f]+)\s+(\S+)\s*$", text, re.M):
        into.setdefault(int(ad, 16), nm[1:] if nm.startswith("_") else nm)

def parse_cache_segments(text):
    """[(lo, hi, image)] for __TEXT segments: rows are `image SEG 0xADDR NNNKB`."""
    out = []
    for l in text.splitlines():
        f = l.split()
        if len(f) == 4 and f[1] == "__TEXT":
            m = re.match(r"(\d+)KB", f[3])
            if m: out.append((int(f[2], 16), int(f[2], 16) + int(m.group(1)) * 1024 + 4096, f[0]))   # the size prints in whole KB: allow the rounded-off page
    return sorted(out)

def resolve(stubs_text, closure_dir, cache_segments_text="", got_dir=None):
    """-> (names {stub addr: name}, why {stub addr: reason}, image {stub addr: image holding the callee})"""
    mem = Mem([open(f, errors="replace").read() for f in glob.glob(closure_dir + "/data/*.txt")])
    starts = {}
    for f in glob.glob(closure_dir + "/starts/*.txt"):
        parse_starts(open(f, errors="replace").read(), starts)
    for f in glob.glob((got_dir or "/nonexistent") + "/*.bin"):      # slots copied out of the cache files: named by their start VA
        mem.add_blob(int(f.rsplit("/", 1)[1][:-4], 16), open(f, "rb").read())
    segs = parse_cache_segments(cache_segments_text)
    names, why, image = {}, {}, {}
    for st, slot in stub_slots(stubs_text):
        raw = mem.read(slot, 8)
        if raw is None:
            why[st] = "SLOT-NOT-DUMPED"; continue
        raw_val = int.from_bytes(raw, "little")
        # A pointer in the cache's data file is stored as an offset from the cache base with flag bits above bit 40
        # (measured on the 27.2 x86 cache: 0x20007aad1dd = base + 0x7aad1dd, with bit 41 set). Try the raw value first,
        # then the masked forms, then base + low 40 bits.
        base = (min(lo for lo, _hi, _im in segs) & ~0xFFFFFFFF) if segs else 0
        cands = [raw_val, raw_val & 0x7FFFFFFFFFFF] + ([base + (raw_val & 0xFFFFFFFFFF)] if base else [])
        val = next((v for v in cands if v in starts), raw_val)
        if val in starts:
            names[st] = starts[val]; image[st] = next((im for lo, hi, im in segs if lo <= val < hi), "?"); continue
        dec = cands[-1] if base else val      # the base-relative decode is the one that lands in the cache
        img = next((im for lo, hi, im in segs if lo <= dec < hi), None); val = dec
        why[st] = f"TARGET-NOT-A-START in {img}" if img else f"TARGET-OUTSIDE-ANY-IMAGE {val:#x}"
    return names, why, image

if __name__ == "__main__":
    cs = open(sys.argv[3], errors="replace").read() if len(sys.argv) > 3 else ""
    got = sys.argv[4] if len(sys.argv) > 4 else None
    names, why, _img = resolve(open(sys.argv[1], errors="replace").read(), sys.argv[2], cs, got)
    json.dump({f"{a:x}": names.get(a) for a in stub_addrs(open(sys.argv[1]).read())}, sys.stdout)
    import collections
    print(f"stubmap: {len(names)} named, {len(why)} not: {dict(collections.Counter(why.values()).most_common(8))}", file=sys.stderr)
    sys.exit(0 if names else 1)
