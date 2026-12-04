#!/usr/bin/env python3
"""Classifies the literal bytes of a bsdiff patch (APL-AF6 open point: the laydown deltas carry 2.4 MB and 151 KB).

    python3 tools/build/delta_classify.py <delta> [--base <the Apple file it patches>] [--own <file or folder>]...
  python3 tools/build/delta_classify.py <delta> --base-manifest <x.src> --root <folder> [--root <folder>]... [--own <path>]...
--describe-unexplained  also map each unexplained literal run to the file the patch makes and name what it lands in
(Mach-O header, prelink info plist, symbol/string table, chained fixups, code or data section, padding), with byte counts per
class and up to 5 samples (hex and printable). Derived metadata is its own class, apart from code sections.
--relaxed  (implies --describe-unexplained, needs --base-manifest) re-matches the unexplained bytes that land in code and
data sections against the SAME kext's base bytes with relocations masked, and against --own objects the same way.
--inspect <text>  (implies --describe-unexplained) shows what the unexplained runs whose label contains <text> look like:
entropy, zero share, pointer-like words, strings, magic numbers (xml/plist/ELF/Mach-O/PNG) and a hex head of the 6 largest.
--prove-fixups <text>  decodes the unexplained words under that label with the collection's own chained-fixup table and checks
each target lands in the same kext's segments (needs p1401/kc_fileset.py beside tools/; Python 3.9 stdlib only).
--level0-kc <made boot KC>  with --prove-fixups on a system or auxiliary collection: resolve its cache-level-0 pointers against that
file's entries (make it with --write-made on the boot delta).
--write-made <file>  writes the file the patch makes (atomic) when the base is complete.
--compare <entry id text>=<kext binary>  compares that entry's sections with the standalone kext binary, byte by byte.
Give one --own per path and one --root per folder (a shell may not split a list for you).

Every literal byte (new data the patch stores as it is) is put in one class, in this order:
  zero      a run of zero bytes (padding, not code)
  base      a 64-byte window that also occurs in the Apple base: Apple's own data, moved or repeated by the patch
  own       a window that occurs in one of our built objects (--own): our code or data
  unexplained   none of the above: new bytes that are neither in Apple's base nor in anything of ours that was given
Also reported: Apple evidence in the literals (x86-64 Mach-O header, build stamp, Apple code signature) and, with --base,
the size of the file the patch makes. A byte matched by neither --base nor --own is NOT called ours: it is unexplained,
and the report says so. A match is a 64-byte window at any alignment, so short coincidences are not counted: a window
that is all one byte value is skipped.

--base-manifest: the laydown deltas patch a file that lay-down-27.sh builds by laying slices of the user's own files end
to end. The manifest (x.src) has one line per slice, "<offset><TAB><size><TAB><path under the root>". The base is built from
exactly those slices. The lay-down does NOT cut them from an installed system: it takes the Intel kernel and the Intel
builds of the kexts from the Kernel Debug Kit for the build (make-kernel-collections.sh, ROOT=<kit>/KDK.pkg/Payload), so
that kit is the root to give (a folder made by `pkgutil --expand-full KernelDebugKit.pkg <dir>`; <dir>/KDK.pkg/Payload is
found on its own). Several --root folders may be given: the first that holds a path wins and the report counts slices per root. A path that is missing, or shorter than its slice, is reported as UNKNOWN: its bytes are left out of
the base (never guessed), so literals that would have matched it stay unexplained, and the patch is not applied.

With --base the patch is also applied (bsdiff 4 rules), and the changed-from-base bytes are counted.
"""
import bz2
import os
import struct
import sys

WINDOW = 64


def parse(data):
    """(new size, control triples, diff block, literal block) of a BSDIFF40 patch."""
    if data[:8] != b"BSDIFF40":
        raise ValueError("not a bsdiff patch")
    cl, dl, new = struct.unpack("<qqq", data[8:32])
    ctrl = bz2.decompress(data[32:32 + cl])
    diff = bz2.decompress(data[32 + cl:32 + cl + dl])
    extra = bz2.decompress(data[32 + cl + dl:])
    triples = []
    for i in range(0, len(ctrl) - 23, 24):
        vals = []
        for j in range(3):
            v = int.from_bytes(ctrl[i + 8 * j:i + 8 * j + 8], "little")
            vals.append(-(v & ~(1 << 63)) if v & (1 << 63) else v)
        triples.append(tuple(vals))
    return new, triples, diff, extra


def apply_patch(base, parsed):
    """The file the patch makes from `base`, and the byte offsets (in the new file) that came from the literals."""
    new, triples, diff, extra = parsed
    out = bytearray()
    lit = []
    op = dp = ep = 0
    for x, y, z in triples:
        chunk = bytearray(diff[dp:dp + x])
        for k in range(x):
            if 0 <= op + k < len(base):
                chunk[k] = (chunk[k] + base[op + k]) & 0xFF
        out += chunk
        dp += x
        op += x
        lit.append((len(out), len(out) + y, ep))
        out += extra[ep:ep + y]
        ep += y
        op += z
    if len(out) != new:
        raise ValueError(f"patch makes {len(out)} bytes, header says {new}")
    return bytes(out), lit


def read_manifest(path):
    """[(offset, size, rel path)] from a .src manifest; a malformed line raises ValueError with its number."""
    rows = []
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        for n, line in enumerate(fh, 1):
            line = line.rstrip("\n")
            if not line:
                continue
            parts = line.split("\t", 2)
            if len(parts) != 3 or not parts[0].isdigit() or not parts[1].isdigit():
                raise ValueError(f"{path} line {n} is not '<offset><TAB><size><TAB><path>'")
            rows.append((int(parts[0]), int(parts[1]), parts[2]))
    return rows


def expand_roots(roots):
    """A root may be a Kernel Debug Kit unpacked with `pkgutil --expand-full`: then its files are under KDK.pkg/Payload."""
    out = []
    for r in ([roots] if isinstance(roots, str) else list(roots)):
        kdk = os.path.join(r, "KDK.pkg", "Payload")
        out.append(kdk if os.path.isdir(kdk) else r)
    return out


def build_base(rows, roots, used=None):
    """(slices, problems): the bytes of every slice that could be read, in manifest order, and one line for each path that is
    missing or too short in every root. With several roots the first one that holds the path wins; `used` (a dict) gets the
    count of slices taken from each root. Nothing is invented for a problem path."""
    roots = expand_roots(roots)
    slices, problems = [], []
    for off, size, rel in rows:
        why = []
        for root in roots:
            full = os.path.join(root, rel)
            if not os.path.isfile(full):
                why.append(f"not found under {root}")
                continue
            with open(full, "rb") as fh:
                fh.seek(off)
                data = fh.read(size)
            if len(data) != size:
                why.append(f"slice {off}+{size} but the file under {root} gives {len(data)} bytes")
                continue
            slices.append(data)
            if used is not None:
                used[root] = used.get(root, 0) + 1
            break
        else:
            problems.append(f"UNKNOWN {rel}: " + "; ".join(why))
    return slices, problems


def index_windows(blobs):
    """Set of every 64-byte window at a 64-byte stride in each blob (a literal window at any alignment then overlaps one)."""
    seen = set()
    for b in blobs:
        for i in range(0, len(b) - WINDOW + 1, WINDOW):
            w = b[i:i + WINDOW]
            if w.count(w[:1]) != WINDOW:
                seen.add(w)
    return seen


def classify(extra, base_blobs, own_blobs, mask_out=None):
    """Per-byte class of the literal block: returns {"zero", "base", "own", "unexplained"} byte counts. When mask_out is a
    list, the per-byte class bytearray (0 unexplained, 1 zero, 2 base, 3 own) is appended to it."""
    n = len(extra)
    cls = bytearray(n)            # 0 unexplained, 1 zero, 2 base, 3 own
    i = 0
    while i < n:                  # zero runs of 16 or more
        if extra[i] == 0:
            j = i
            while j < n and extra[j] == 0:
                j += 1
            if j - i >= 16:
                cls[i:j] = b"\x01" * (j - i)
            i = j
        else:
            i += 1
    for code, blobs in ((2, base_blobs), (3, own_blobs)):
        win = index_windows(blobs)
        if not win:
            continue
        for i in range(0, n - WINDOW + 1):
            if cls[i] == 0 and extra[i:i + WINDOW] in win:
                for k in range(i, i + WINDOW):
                    if cls[k] == 0:
                        cls[k] = code
    names = ("unexplained", "zero", "base", "own")
    if mask_out is not None:
        mask_out.append(cls)
    return {names[c]: cls.count(c) for c in range(4)}


# ---- --describe-unexplained: what the unexplained literal bytes land in, in the file the patch makes -----------------------
import bisect  # noqa: E402
import heapq  # noqa: E402

LC_SEGMENT_64, LC_SYMTAB, LC_FUNCTION_STARTS, LC_DATA_IN_CODE, LC_CODE_SIGNATURE = 0x19, 0x2, 0x26, 0x29, 0x1D
LC_EXPORTS_TRIE, LC_CHAINED_FIXUPS, LC_FILESET_ENTRY = 0x80000033, 0x80000034, 0x80000035
CLASS_ORDER = ("padding outside any segment", "mach-o header and load commands", "prelink info plist",
               "linkedit: symbol table", "linkedit: string table", "linkedit: chained fixups", "linkedit: exports trie",
               "linkedit: function starts / data in code", "linkedit: code signature", "linkedit: other",
               "kext/kernel code section", "kext/kernel data section", "other section", "segment without a section")


def _cstr(raw):
    return raw.split(b"\0", 1)[0].decode("ascii", "replace")


def _walk_header(buf, base, prefix, out, prio):
    """Adds the intervals of one Mach-O header at file offset `base`: (start, end, label, kind, priority)."""
    if base + 32 > len(buf) or buf[base:base + 4] != b"\xcf\xfa\xed\xfe":
        return []
    ncmds, sizeofcmds = struct.unpack_from("<II", buf, base + 16)
    out.append((base, base + 32 + sizeofcmds, prefix + "header and load commands", "mach-o header and load commands", prio + 4))
    entries = []
    p = base + 32
    for _ in range(ncmds):
        if p + 8 > len(buf):
            break
        cmd, size = struct.unpack_from("<II", buf, p)
        if size < 8:
            break
        if cmd == LC_SEGMENT_64:
            seg = _cstr(buf[p + 8:p + 24])
            fileoff, filesize = struct.unpack_from("<QQ", buf, p + 40)
            nsects = struct.unpack_from("<I", buf, p + 64)[0]
            if filesize:
                out.append((fileoff, fileoff + filesize, f"{prefix}{seg}",
                            "linkedit: other" if seg == "__LINKEDIT" else "segment without a section", prio + 1))
            for k in range(nsects):
                q = p + 72 + 80 * k
                sect = _cstr(buf[q:q + 16])
                size_, off = struct.unpack_from("<QI", buf, q + 40)
                if not off or not size_:
                    continue
                if seg == "__PRELINK_INFO":
                    kind = "prelink info plist"
                elif seg.startswith("__TEXT") and sect in ("__text", "__stubs", "__stub_helper", "__auth_stubs", "__init_offsets"):
                    kind = "kext/kernel code section"
                elif seg.startswith(("__DATA", "__TEXT", "__KLD", "__HIB", "__BOOTDATA", "__PRELINK")):
                    kind = "kext/kernel data section"
                else:
                    kind = "other section"
                out.append((off, off + size_, f"{prefix}{seg},{sect}", kind, prio + 2))
        elif cmd == LC_SYMTAB:
            symoff, nsyms, stroff, strsize = struct.unpack_from("<IIII", buf, p + 8)
            if nsyms:
                out.append((symoff, symoff + 16 * nsyms, prefix + "symtab", "linkedit: symbol table", prio + 3))
            if strsize:
                out.append((stroff, stroff + strsize, prefix + "strtab", "linkedit: string table", prio + 3))
        elif cmd in (LC_CHAINED_FIXUPS, LC_EXPORTS_TRIE, LC_FUNCTION_STARTS, LC_DATA_IN_CODE, LC_CODE_SIGNATURE):
            dataoff, datasize = struct.unpack_from("<II", buf, p + 8)
            kind = {LC_CHAINED_FIXUPS: "linkedit: chained fixups", LC_EXPORTS_TRIE: "linkedit: exports trie",
                    LC_FUNCTION_STARTS: "linkedit: function starts / data in code",
                    LC_DATA_IN_CODE: "linkedit: function starts / data in code",
                    LC_CODE_SIGNATURE: "linkedit: code signature"}[cmd]
            if datasize:
                out.append((dataoff, dataoff + datasize, prefix + kind.split(": ")[1], kind, prio + 3))
        elif cmd == LC_FILESET_ENTRY:
            _vm, fileoff, eoff = struct.unpack_from("<QQI", buf, p + 8)
            entries.append((_cstr(buf[p + eoff:p + size]), fileoff))
        p += size
    return entries


def layout(buf):
    """Non-overlapping [(start, end, label, kind)] covering the Mach-O's own structure, the finest description winning."""
    raw = []
    entries = _walk_header(buf, 0, "", raw, 0)
    for ident, fileoff in entries[:5000]:
        _walk_header(buf, fileoff, ident + ": ", raw, 10)
    raw = [r for r in raw if 0 <= r[0] < r[1] <= len(buf)]
    # "segment without a section" is only the part of a segment no section covers: sections have higher priority.
    bounds = sorted({r[0] for r in raw} | {r[1] for r in raw})
    by_start = sorted(raw, key=lambda r: r[0])
    out, heap, i = [], [], 0
    for a, b in zip(bounds, bounds[1:]):
        while i < len(by_start) and by_start[i][0] <= a:
            r = by_start[i]
            heapq.heappush(heap, (-r[4], -r[0], r[1], r[2], r[3]))
            i += 1
        while heap and heap[0][2] <= a:
            heapq.heappop(heap)
        if heap:
            _pr, _s, _e, label, kind = heap[0]
        else:
            label, kind = "outside any segment", "padding outside any segment"
        if out and out[-1][2] == label and out[-1][1] == a:
            out[-1] = (out[-1][0], b, label, kind)
        else:
            out.append((a, b, label, kind))
    return out


def unexplained_runs(mask, lits):
    """[(output start, output end)] of every run of unexplained literal bytes, in the file the patch makes."""
    runs = []
    for out_start, out_end, ep in lits:
        n = out_end - out_start
        i = 0
        while i < n:
            if mask[ep + i] == 0:
                j = i
                while j < n and mask[ep + j] == 0:
                    j += 1
                runs.append((out_start + i, out_start + j))
                i = j
            else:
                i += 1
    return runs


def describe(buf, runs, samples=5):
    """Text and {kind: bytes} for the unexplained runs against the layout of `buf`. Samples are spread over each class."""
    if buf[:4] != b"\xcf\xfa\xed\xfe":
        return "the made file is not a 64-bit Mach-O: cannot describe where the unexplained bytes land", {}
    spans = layout(buf)
    starts = [x[0] for x in spans]
    per_kind, per_label, seen = {}, {}, {}
    for a, b in runs:
        pos = a
        while pos < b:
            k = bisect.bisect_right(starts, pos) - 1
            if k >= 0 and spans[k][0] <= pos < spans[k][1]:
                _s, e, label, kind = spans[k]
            else:
                e = spans[k + 1][0] if k + 1 < len(spans) else len(buf)
                label, kind = "outside any segment", "padding outside any segment"
            e = min(e, b)
            per_kind[kind] = per_kind.get(kind, 0) + (e - pos)
            per_label[(kind, label)] = per_label.get((kind, label), 0) + (e - pos)
            seen.setdefault(kind, []).append((pos, e))
            pos = e
    lines = ["unexplained literal bytes by what they land in (output file offsets):"]
    for kind in sorted(per_kind, key=lambda k: -per_kind[k]):
        lines.append(f"  {per_kind[kind]:>10} bytes  {kind}")
        top = sorted((v, lab) for (kd, lab), v in per_label.items() if kd == kind)[::-1][:3]
        lines += [f"             {v:>10} in {lab}" for v, lab in top]
        pieces = [x for x in seen[kind] if x[1] - x[0] >= 16] or seen[kind]
        step = max(1, len(pieces) // samples)
        for a, b in pieces[::step][:samples]:
            chunk = buf[a:min(b, a + 32)]
            text = "".join(chr(c) if 32 <= c < 127 else "." for c in chunk)
            lines.append(f"             @{a:#x}+{b - a}: {chunk[:16].hex()}  |{text}|")
    return "\n".join(lines), per_kind



# ---- --relaxed: are the unexplained code/data bytes Apple's, with relocations applied? ---------------------------------------
MAX_SLICE = 16 << 20     # a kext slice larger than this (the kernel) is not indexed: reported UNKNOWN, not matched
RWIN, RMIN = 32, 12       # window size, and the least unmasked non-zero bytes a window must keep to count as a match


RIP_OPS = frozenset([0x01, 0x03, 0x09, 0x0B, 0x21, 0x23, 0x29, 0x2B, 0x31, 0x33, 0x39, 0x3B, 0x63, 0x85, 0x89, 0x8B, 0x8D])
RIP_MODRM = frozenset([0x05, 0x0D, 0x15, 0x1D, 0x25, 0x2D, 0x35, 0x3D])


def mask_code(data):
    """x86-64 code with the operands that move when code is relinked zeroed: the rel32 after an e8/e9 (call, jmp), the disp32
    of a RIP-relative operand (REX prefix, one of the common ALU/mov/lea opcodes, modrm mod=00 rm=101) and of ff 15 / ff 25
    (call/jmp [rip+x]). Scanning the original bytes means a false match only masks bytes that are masked the same way on both
    sides; instruction forms outside this list are not masked."""
    out = bytearray(data)
    n = len(data)
    for i in range(n - 4):
        c = data[i]
        if c in (0xE8, 0xE9):
            out[i + 1:i + 5] = b"\0\0\0\0"
        elif c == 0xFF and i + 6 <= n and data[i + 1] in (0x15, 0x25):
            out[i + 2:i + 6] = b"\0\0\0\0"
        elif c in RIP_OPS and i + 6 <= n and data[i + 1] in RIP_MODRM and (i == 0 or 0x40 <= data[i - 1] <= 0x4F):
            out[i + 2:i + 6] = b"\0\0\0\0"
    return bytes(out)


def pointer_like(word):
    """A 64-bit word that is an address or a fixup-chain entry rather than plain data: a kernel address (top 16 bits set), or a
    chain entry shape (bits 62-63 clear, bits 32-50 clear, value at least 0x10000: target in the low 30 bits, link in bits
    51-61). Text and ordinary values do not have that shape; a small integer under 0x10000 is left unmasked."""
    return (word >> 48) == 0xFFFF or ((word >> 62) == 0 and ((word >> 32) & 0x7FFFF) == 0 and word >= 0x10000)


def mask_data(data, file_offset):
    """Data with every pointer-like 8-byte word (at a file offset divisible by 8) zeroed: a relink changes addresses and the
    collection stores them as chain entries. Assumes a section sits at the same offset modulo 8 in the kext's own file and in
    the collection, which holds for page-aligned segments."""
    out = bytearray(data)
    for i in range((-file_offset) % 8, len(data) - 7, 8):
        if pointer_like(int.from_bytes(data[i:i + 8], "little")):
            out[i:i + 8] = b"\0" * 8
    return bytes(out)


def strong_windows(data, stride=1):
    """Set of every RWIN-byte window of masked data that still holds at least RMIN non-zero bytes."""
    seen = set()
    for i in range(0, len(data) - RWIN + 1, stride):
        w = data[i:i + RWIN]
        if RWIN - w.count(0) >= RMIN:
            seen.add(w)
    return seen


def covered(run_bytes, windows):
    """How many bytes of run_bytes lie in some window that is in `windows`."""
    cov = bytearray(len(run_bytes))
    for i in range(0, len(run_bytes) - RWIN + 1):
        if run_bytes[i:i + RWIN] in windows:
            cov[i:i + RWIN] = b"\x01" * RWIN
    return cov.count(1)


def place(buf, runs):
    """[(start, end, label, kind)] for each run, split at layout boundaries (the same walk describe() does)."""
    spans = layout(buf)
    starts = [x[0] for x in spans]
    out = []
    for a, b in runs:
        pos = a
        while pos < b:
            k = bisect.bisect_right(starts, pos) - 1
            if k >= 0 and spans[k][0] <= pos < spans[k][1]:
                _s, e, label, kind = spans[k]
            else:
                e = spans[k + 1][0] if k + 1 < len(spans) else len(buf)
                label, kind = "outside any segment", "padding outside any segment"
            e = min(e, b)
            out.append((pos, e, label, kind))
            pos = e
    return out


def entry_slices(rows, slices):
    """{entry id: [(file offset, bytes)]} for each kext (id from its Info.plist slice) and the kernel, from the manifest rows
    and their slices (same order). The executable of a kext is the row under <kext>/Contents/MacOS/."""
    import plistlib  # noqa: PLC0415
    ids, code = {}, {}
    for (off, _size, rel), data in zip(rows, slices):
        if rel.endswith("/Contents/Info.plist") and off == 0:
            try:
                ids[rel[:-len("/Contents/Info.plist")]] = plistlib.loads(data).get("CFBundleIdentifier", "")
            except Exception:   # noqa: BLE001 - a plist that cannot be read just leaves that kext without an id
                pass
        elif "/Contents/MacOS/" in rel:
            code.setdefault(rel.split("/Contents/MacOS/")[0], []).append((off, data))
        elif rel.endswith("Kernels/kernel"):
            code.setdefault("", []).append((off, data))
    out = {}
    for key, parts in code.items():
        ident = "com.apple.kernel" if key == "" else ids.get(key, "")
        if ident:
            out.setdefault(ident, []).extend(parts)
    return out


def relaxed_report(made, runs, entries, own_blobs=()):
    """Text: for the unexplained bytes in code and data sections, how many match the SAME kext's base bytes once rel32
    operands (code) or pointer-sized words (data) are masked, and how many match our own objects the same way."""
    recs = [r for r in place(made, runs) if r[3] in ("kext/kernel code section", "kext/kernel data section")]
    own_code = strong_windows(mask_code(b"".join(own_blobs))) if own_blobs else set()
    cache, per, lines = {}, {}, []
    for a, b, label, kind in recs:
        ident = label.split(": ")[0] if ": " in label else "com.apple.kernel"
        code = kind.endswith("code section")
        if (ident, code) not in cache:
            wins = set()
            parts = entries.get(ident, [])
            big = sum(len(d) for _o, d in parts) > MAX_SLICE
            for off, data in ([] if big else parts):
                wins |= strong_windows(mask_code(data) if code else mask_data(data, off))
            cache[(ident, code)] = (wins, ident in entries and not big)
        wins, known = cache[(ident, code)]
        raw = made[a:b]
        masked = mask_code(raw) if code else mask_data(raw, a)
        hit = covered(masked, wins) if wins else 0
        own = covered(masked, own_code) if code and own_code else 0
        row = per.setdefault((kind, label), [0, 0, 0, known])
        row[0] += b - a
        row[1] += hit
        row[2] += own
    lines.append(f"relaxed match ({RWIN}-byte windows, >={RMIN} unmasked bytes; code: rel32 and RIP-relative disp32 masked, data: pointer-like words masked):")
    for kind in ("kext/kernel code section", "kext/kernel data section"):
        rows = {k[1]: v for k, v in per.items() if k[0] == kind}
        tot = sum(v[0] for v in rows.values())
        hit = sum(v[1] for v in rows.values())
        own = sum(v[2] for v in rows.values())
        lines.append(f"  {kind}: {tot} bytes; {hit} match the same kext's base; {own} match our own objects; "
                     f"{tot - min(tot, hit + own)} match neither")
        for label, v in sorted(rows.items(), key=lambda kv: -kv[1][0])[:8]:
            note = "" if v[3] else "  (no base slice for this entry: UNKNOWN)"
            lines.append(f"      {v[0]:>8} {label}: base {v[1]}, own {v[2]}{note}")
    lines.append("NOT CHECKED by --relaxed: instruction forms other than the e8/e9 rel32, ff 15/25 and REX-prefixed RIP-relative ALU/mov/lea operands, a section whose "
                 "offset modulo 8 differs between the kext file and the collection, runs shorter than "
                 f"{RWIN} bytes (they cannot match).")
    return "\n".join(lines)



def entropy(data):
    """Shannon entropy in bits per byte (8.0 is random or compressed, below 4 is text or tables)."""
    import math  # noqa: PLC0415
    if not data:
        return 0.0
    counts = [0] * 256
    for c in data:
        counts[c] += 1
    return -sum(n / len(data) * math.log2(n / len(data)) for n in counts if n)


def printable_strings(data, minimum=6, limit=12):
    out, cur = [], bytearray()
    for c in data + b"\0":
        if 32 <= c < 127:
            cur.append(c)
        else:
            if len(cur) >= minimum:
                out.append(cur.decode("ascii"))
            cur = bytearray()
    return out[:limit], len(out)


def inspect_runs(made, runs, needle, head=96):
    """What the unexplained runs whose layout label contains `needle` look like: per run its size, entropy, zero fraction,
    share of pointer-like words, the strings in it and a hex head. Shape hints only: no run is called code or data by this."""
    recs = [r for r in place(made, runs) if needle in r[2]]
    if not recs:
        return f"INSPECT: no unexplained run lands in a label containing {needle!r}"
    lines = [f"inspect {needle!r}: {len(recs)} run(s), {sum(e - a for a, e, _l, _k in recs)} bytes"]
    for a, e, label, _kind in sorted(recs, key=lambda r: r[0] - r[1])[:6]:
        d = made[a:e]
        words = [int.from_bytes(d[i:i + 8], "little") for i in range(0, len(d) - 7, 8)]
        ptr = sum(1 for w in words if pointer_like(w))
        strs, total = printable_strings(d)
        marks = [m for m in (b"<?xml", b"<plist", b"bplist", b"\x7fELF", b"MZ", b"\xcf\xfa\xed\xfe", b"\x89PNG") if m in d[:4096]]
        lines.append(f"  {label} @{a:#x}+{e - a}: entropy {entropy(d):.2f} b/byte, zero {100 * d.count(0) // max(1, len(d))}%, "
                     f"pointer-like words {ptr}/{len(words)}, {total} string(s) of 6+ chars" + (f", magic {marks}" if marks else ""))
        lines += [f"      string: {x[:80]!r}" for x in strs]
        for i in range(0, min(len(d), head), 32):
            chunk = d[i:i + 32]
            lines.append(f"      +{i:04x}  {chunk.hex()}  |{''.join(chr(c) if 32 <= c < 127 else '.' for c in chunk)}|")
    return "\n".join(lines)



# ---- --prove-fixups / --compare: settle what the code and data runs are ------------------------------------------------------
def _kc():
    here = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    if here not in sys.path:
        sys.path.insert(0, here)
    from p1401 import kc_fileset  # noqa: PLC0415
    return kc_fileset


def _page_state(kc, fix, segs, off):
    """Why a word the walk did not reach is where it is: the segment has no fixup starts, its page start says NONE, or the page
    does have a chain (so the word lies off the chain)."""
    for i, sg in enumerate(segs):
        if sg["fileoff"] <= off < sg["fileoff"] + sg["filesize"]:
            info = fix["segments"].get(i)
            if info is None:
                return f"segment {sg['name']} has no fixup starts"
            page = (off - sg["fileoff"]) // info["page_size"]
            if page >= len(info["page_starts"]):
                return f"segment {sg['name']}: page {page} is beyond its {len(info['page_starts'])} page starts"
            st = info["page_starts"][page]
            if st == kc.START_NONE:
                return f"segment {sg['name']}: page start NONE"
            return f"segment {sg['name']}: the page has a chain (start {st & 0x7FFF}{', multi' if st & kc.START_MULTI else ''}) but the word is not on it"
    return "word is in no top-level segment"


def _decode_anyway(made, nonfix, kc, fix, segs, own_level, base, holder):
    """The words the chains do not reach, decoded as kernel-cache pointers anyway: cache level, next stride, and whether the
    target lands in an entry; plus why the walk did not reach them."""
    shapes = decoded_in = 0
    nexts, levels, land, why = {}, {}, {}, {}
    for w, word, ident in nonfix:
        ptr = kc._decode(word)
        nexts[ptr["next"]] = nexts.get(ptr["next"], 0) + 1
        levels[ptr["level"]] = levels.get(ptr["level"], 0) + 1
        if word >> 63 == 0 and ptr["level"] == own_level:
            shapes += 1
            n = holder(ptr)
            key = "same kext" if n == ident else ("another entry" if n else "no entry")
            land[key] = land.get(key, 0) + 1
            decoded_in += 1 if n else 0
        if fix:
            state = _page_state(kc, fix, segs, w)
            why[state] = why.get(state, 0) + 1
    out = [f"  decoded anyway as kernel-cache pointers: {len(nonfix)} word(s); cache levels {dict(sorted(levels.items()))}; "
           f"next field top values {sorted(nexts.items(), key=lambda kv: -kv[1])[:4]}",
           f"      {shapes} have the collection's cache level and no auth bit: targets land " +
           (", ".join(f"{k} {v}" for k, v in sorted(land.items())) or "nowhere")]
    out += [f"      not reached because: {k} ({v})" for k, v in sorted(why.items(), key=lambda kv: -kv[1])[:4]]
    return out


def prove_fixups(made, runs, needle, level0=None):
    """Are the unexplained words under labels containing `needle` chained-fixup pointers of the made collection, and where do
    their targets land? Uses the collection's OWN fixup table (the chains are walked, nothing is guessed from word shape), then
    checks every target against the segments of the kext the word sits in. `level0` is the made BOOT collection (bytes): pointers
    of cache level 0 in a system or auxiliary collection point into it, and are checked against its entries. Returns text."""
    kc = _kc()
    try:
        hdr = kc.parse_header(made)
        segs = kc.segments(made, hdr)
        fix = kc.chained_fixups(made, hdr)
        entries = kc.fileset_entries(made, hdr)
    except kc.KCError as error:
        return f"PROVE not possible: {error}"
    # The chains come from every table the file has: the collection's own table AND each entry's own table (a system or auxiliary
    # collection can keep its starts in the entries while the top-level table covers other segments only).
    chain, cut, fmts = [], 0, set()
    tables = [(fix, segs)] if fix else []
    ranges = []                                       # (vm start, vm end, entry id)
    entry_tables = dyld_info = 0
    for e in entries:
        try:
            eh, es = kc.entry_header(made, e)
        except kc.KCError:
            continue
        ranges += [(x["vmaddr"], x["vmaddr"] + x["vmsize"], e["id"]) for x in es if x["vmsize"]]
        own_fix = kc.chained_fixups(made, eh)
        if own_fix:
            tables.append((own_fix, es))
            entry_tables += 1
        if any(c in (kc.LC_DYLD_INFO, kc.LC_DYLD_INFO_ONLY) for c, _p, _s in eh["cmds"]):
            dyld_info += 1
    if not tables:
        return "PROVE not possible: neither the collection nor its entries have a chained-fixups table"
    for table, tsegs in tables:
        got, c = kc.walk_fixups(made, tsegs, table)
        chain += got
        cut += c
        fmts |= {kc.PTR_FORMATS.get(v["pointer_format"], str(v["pointer_format"])) for v in table["segments"].values()}
    ranges0, base0 = [], 0
    if level0 is not None:
        try:
            h0 = kc.parse_header(level0)
            s0 = kc.segments(level0, h0)
            base0 = min((x["vmaddr"] for x in s0 if x["vmsize"] or x["name"] != "__PRELINK_TEXT"), default=0)
            for e0 in kc.fileset_entries(level0, h0):
                try:
                    _h, es0 = kc.entry_header(level0, e0)
                except kc.KCError:
                    continue
                ranges0 += [(x["vmaddr"], x["vmaddr"] + x["vmsize"], e0["id"]) for x in es0 if x["vmsize"]]
        except kc.KCError as error:
            return f"PROVE not possible: the level-0 collection cannot be read: {error}"
    census = (f"  fixup tables: top-level {('yes, ' + str(len(fix['segments'])) + ' segment(s) with starts') if fix else 'none'}; "
              f"entry tables in {entry_tables} of {len(entries)} entries; {dyld_info} entries with classic LC_DYLD_INFO")
    at = {off: ptr for off, ptr in chain}
    base = min((x["vmaddr"] for x in segs if x["vmsize"] or x["name"] != "__PRELINK_TEXT"), default=0)
    ranges.sort()
    recs = [r for r in place(made, runs) if needle in r[2]]
    if not recs:
        return f"PROVE: no unexplained run lands in a label containing {needle!r}"
    total = zero = nonfix_nonzero = 0
    nonfix = []
    found, bad = [], []                               # found: (entry id of the word, decoded pointer)
    for a, b, label, _k in recs:
        ident = label.split(": ")[0] if ": " in label else ""
        for w in range(a + (-a) % 8, b - 7, 8):
            total += 1
            word = int.from_bytes(made[w:w + 8], "little")
            ptr = at.get(w)
            if ptr is not None:
                found.append((ident, ptr))
            elif word == 0:
                zero += 1
            else:
                nonfix_nonzero += 1
                nonfix.append((w, word, ident))
                if len(bad) < 5:
                    bad.append((w, word, label))

    def holder(ptr):
        vm = base + ptr["target"]
        return next((r[2] for r in ranges if r[0] <= vm < r[1]), None)
    # the collection's own cache level is the one whose targets land inside its entries; other levels point elsewhere
    tally = {}
    for _i, ptr in found:
        t = tally.setdefault(ptr["level"], [0, 0])
        t[1] += 1
        t[0] += 1 if holder(ptr) else 0
    own_level = max(tally, key=lambda lv: (tally[lv][0] / tally[lv][1], tally[lv][1]), default=None)
    same = elsewhere = outside = lvl = l0_ok = l0_none = 0
    where, where0 = {}, {}
    for ident, ptr in found:
        if ptr["level"] != own_level:
            if level0 is not None and ptr["level"] == 0:
                vm0 = base0 + ptr["target"]
                n0 = next((r[2] for r in ranges0 if r[0] <= vm0 < r[1]), None)
                if n0:
                    l0_ok += 1
                    where0[n0] = where0.get(n0, 0) + 1
                else:
                    l0_none += 1
            else:
                lvl += 1
            continue
        n = holder(ptr)
        if n is None:
            outside += 1
        elif n == ident:
            same += 1
        else:
            elsewhere += 1
            where[n] = where.get(n, 0) + 1
    fixup = len(found)
    lines = [f"prove-fixups {needle!r}: {len(recs)} run(s), {total} aligned 8-byte word(s)", census,
             f"  {fixup} word(s) sit at a location the fixup chains list ({', '.join(sorted(fmts))}; "
             f"{len(chain)} pointers walked, {cut} chain(s) cut; the collection's own cache level is {own_level})",
             f"  {zero} word(s) are zero; {nonfix_nonzero} non-zero word(s) are NOT at a fixup location",
             f"  of the {fixup} fixup pointers: {same} target the same kext's own segments, {elsewhere} another entry, "
             f"{outside} no entry, {lvl} another cache level"]
    lines += [f"      -> {k}: {v}" for k, v in sorted(where.items(), key=lambda kv: -kv[1])[:5]]
    if level0 is not None:
        lines.append(f"  level-0 pointers resolved against the boot collection ({len(ranges0)} segments): {l0_ok} land in a boot entry, "
                     f"{l0_none} in none")
        lines += [f"      -> {k}: {v}" for k, v in sorted(where0.items(), key=lambda kv: -kv[1])[:5]]
    lines += [f"  NOT a fixup: @{w:#x} {word:#018x} in {label}" for w, word, label in bad]
    if nonfix:
        lines += _decode_anyway(made, nonfix, kc, fix, segs, own_level, base, holder)
    ok = fixup and not nonfix_nonzero and same + elsewhere + l0_ok == fixup
    lines.append("  verdict: " + ("relocated pointer tables (derived): every non-zero word is on a walked fixup chain and every "
                                  "target lands inside a valid fileset entry (a pointer into another entry, a superclass vtable "
                                  "for instance, is expected)" if ok else "NOT proven: see the counts above"))
    return "\n".join(lines)


def sections_of(buf, base=0):
    """[(segment, section, file offset, size)] of the Mach-O at `base` (a fat file is cut to its x86_64 slice first)."""
    if buf[:4] == b"\xca\xfe\xba\xbe":
        n = struct.unpack_from(">I", buf, 4)[0]
        for i in range(n):
            cpu, _sub, off, size, _al = struct.unpack_from(">5I", buf, 8 + 20 * i)
            if cpu == 0x01000007:
                return [(a, b, o + off, sz) for a, b, o, sz in sections_of(buf[off:off + size], 0)]
        return []
    out = []
    if buf[base:base + 4] != b"\xcf\xfa\xed\xfe":
        return out
    ncmds = struct.unpack_from("<I", buf, base + 16)[0]
    p = base + 32
    for _ in range(ncmds):
        cmd, size = struct.unpack_from("<II", buf, p)
        if cmd == LC_SEGMENT_64:
            seg = _cstr(buf[p + 8:p + 24])
            nsects = struct.unpack_from("<I", buf, p + 64)[0]
            for k in range(nsects):
                q = p + 72 + 80 * k
                sz, off = struct.unpack_from("<QI", buf, q + 40)
                out.append((seg, _cstr(buf[q:q + 16]), off, sz))
        p += size
    return out


def compare_entry(made, needle, own_path, spans=5):
    """Compares each section of the collection's entry whose id contains `needle` with the same section of one standalone kext
    binary (rel32/RIP operands masked in code, pointer-like words in data): sizes, share of equal bytes, and the first
    differing spans with both sides in hex. Settles whether the laid-in code is that kext relinked, or a different build."""
    kc = _kc()
    try:
        hdr = kc.parse_header(made)
        entries = [e for e in kc.fileset_entries(made, hdr) if needle in e["id"]]
    except kc.KCError as error:
        return f"COMPARE not possible: {error}"
    if len(entries) != 1:
        return f"COMPARE: {len(entries)} entries match {needle!r} (need exactly 1): " + ", ".join(e["id"] for e in entries[:6])
    entry = entries[0]
    with open(own_path, "rb") as fh:
        own = fh.read()
    theirs = {(a, b): (o, sz) for a, b, o, sz in sections_of(own)}
    lines = [f"compare {entry['id']} (collection @{entry['fileoff']:#x}) with {os.path.basename(own_path)} ({len(own)} bytes):"]
    for seg, sect, off, size in sections_of(made, entry["fileoff"]):
        if not size:
            continue
        mine = made[off:off + size]
        if (seg, sect) not in theirs:
            lines.append(f"  {seg},{sect}: {size} bytes in the collection; the kext binary has no such section")
            continue
        o2, s2 = theirs[(seg, sect)]
        other = own[o2:o2 + s2]
        code = sect in ("__text", "__stubs") and seg.startswith("__TEXT")
        a, b = (mask_code(mine), mask_code(other)) if code else (mask_data(mine, off), mask_data(other, o2))
        n = min(len(a), len(b))
        eq = sum(1 for i in range(n) if a[i] == b[i])
        diffs, i = [], 0
        while i < n and len(diffs) < spans:
            if a[i] != b[i]:
                j = i
                while j < n and a[j] != b[j]:
                    j += 1
                diffs.append((i, j))
                i = j
            else:
                i += 1
        lines.append(f"  {seg},{sect}: collection {size} bytes, kext {s2} bytes; {eq} of {n} compared bytes equal "
                     f"({100 * eq // max(1, n)}%){'; SIZES DIFFER' if size != s2 else ''}")
        for x, y in diffs:
            lines.append(f"      differs +{x:#x}..+{y:#x}: collection {mine[x:min(y, x + 16)].hex()}  kext {other[x:min(y, x + 16)].hex()}")
        if size != s2 and eq < n:
            w = mine[:RWIN]
            at = other.find(w) if len(w) == RWIN else -1
            lines.append(f"      first {RWIN} bytes of the collection section " +
                         (f"occur in the kext at +{at:#x}" if at >= 0 else "do not occur in the kext section"))
    lines.append("NOT CHECKED by --compare: anything outside the sections both sides name; instruction forms outside the masks.")
    return "\n".join(lines)



def evidence(extra):
    """Apple code in the literals, by the same three markers the kit gate uses."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import v3_kit  # noqa: PLC0415
    return v3_kit.literal_apple_evidence(extra)


def _read_all(paths):
    blobs = []
    for p in paths:
        if os.path.isdir(p):
            for here, _d, files in os.walk(p):
                for f in sorted(files):
                    with open(os.path.join(here, f), "rb") as fh:
                        blobs.append(fh.read())
        else:
            with open(p, "rb") as fh:
                blobs.append(fh.read())
    return blobs


def report(delta_path, base_path=None, own_paths=(), manifest=None, root=None, describe_unexplained=False,
           relaxed=False, inspect=None, prove=None, compare=None, level0_path=None, write_made=None):
    # root: one folder or a list of them (first root that holds a path wins)
    with open(delta_path, "rb") as fh:
        parsed = parse(fh.read())
    new, _t, diff, extra = parsed
    lines = [f"{os.path.basename(delta_path)}: makes {new} bytes, {len(extra)} literal bytes, "
             f"{sum(1 for b in diff if b)} diff bytes non-zero"]
    base = None
    blobs, rows, slices = [], [], []
    if manifest:
        rows = read_manifest(manifest)
        used = {}
        blobs, problems = build_base(rows, root, used)
        lines.append(f"base from {os.path.basename(manifest)}: {len(rows) - len(problems)} of {len(rows)} slices read "
                     f"({sum(len(b) for b in blobs)} bytes)")
        lines += [f"  {n} slice(s) from {r}" for r, n in used.items()]
        lines += ["  " + p for p in problems[:20]]
        if len(problems) > 20:
            lines.append(f"  ... and {len(problems) - 20} more")
        if problems:
            lines.append(f"UNKNOWN base: {len(problems)} slice(s) could not be read, so the patch was NOT applied and literals "
                         "that match those files are counted as unexplained")
        else:
            slices = blobs
            base = b"".join(blobs)
            blobs = [base]
    if base_path:
        with open(base_path, "rb") as fh:
            base = fh.read()
        blobs = [base]
        out, _lit = apply_patch(base, parsed)
        changed = sum(1 for a, b in zip(out, base) if a != b)
        lines.append(f"applied to {os.path.basename(base_path)} ({len(base)} bytes): {changed} bytes differ from the base")
    if base is not None and manifest:
        out, _lit = apply_patch(base, parsed)
        lines.append(f"applied to the manifest base ({len(base)} bytes): {sum(1 for a, b in zip(out, base) if a != b)} "
                     "bytes differ from it")
    mask = []
    counts = classify(extra, blobs, _read_all(own_paths), mask)
    total = len(extra) or 1
    for k in ("zero", "base", "own", "unexplained"):
        lines.append(f"  {k:12} {counts[k]:>10} bytes  {100 * counts[k] / total:5.1f}%")
    if describe_unexplained:
        if base is None:
            lines.append("DESCRIBE not possible: the made file needs a complete base (--base, or a manifest whose slices all read)")
        else:
            made, lits = apply_patch(base, parsed)
            text, _k = describe(made, unexplained_runs(mask[0], lits))
            lines.append(text)
            if write_made:
                tmp = write_made + ".part"
                with open(tmp, "wb") as fh:
                    fh.write(made)
                os.replace(tmp, write_made)
                lines.append(f"wrote the made file ({len(made)} bytes) to {write_made}")
            if prove:
                level0 = None
                if level0_path:
                    with open(level0_path, "rb") as fh:
                        level0 = fh.read()
                lines.append(prove_fixups(made, unexplained_runs(mask[0], lits), prove, level0))
            if compare:
                lines.append(compare_entry(made, compare[0], compare[1]))
            if inspect:
                lines.append(inspect_runs(made, unexplained_runs(mask[0], lits), inspect))
            if relaxed:
                if not manifest:
                    lines.append("RELAXED not possible: it needs --base-manifest (the kext of each entry comes from the manifest)")
                else:
                    lines.append(relaxed_report(made, unexplained_runs(mask[0], lits), entry_slices(rows, slices),
                                                _read_all(own_paths)))
    ev = evidence(extra)
    lines.append("Apple code evidence in the literals: " + (", ".join(ev) if ev else "none (no Mach-O header, build stamp or Apple code signature)"))
    if not base_path and not manifest:
        lines.append("NOT CHECKED: no --base given, so literal bytes that repeat Apple's data are counted as unexplained")
    if not own_paths:
        lines.append("NOT CHECKED: no --own given, so none of the literal bytes can be called ours")
    if counts["unexplained"]:
        lines.append(f"UNEXPLAINED {counts['unexplained']} bytes: neither zero, in the base, nor in anything given as ours; "
                     "not called ours and not called Apple's")
    return "\n".join(lines), counts


def main(argv):
    base, own, rest, i, manifest, root = None, [], [], 0, None, []
    desc = relaxed = False
    inspect = prove = compare = level0_path = write_made = None
    while i < len(argv):
        if argv[i] == "--base" and i + 1 < len(argv):
            base, i = argv[i + 1], i + 2
        elif argv[i] == "--base-manifest" and i + 1 < len(argv):
            manifest, i = argv[i + 1], i + 2
        elif argv[i] == "--root" and i + 1 < len(argv):
            root.append(argv[i + 1])
            i += 2
        elif argv[i] == "--level0-kc" and i + 1 < len(argv):
            level0_path, i = argv[i + 1], i + 2
        elif argv[i] == "--write-made" and i + 1 < len(argv):
            write_made, desc, i = argv[i + 1], True, i + 2
        elif argv[i] == "--prove-fixups" and i + 1 < len(argv):
            prove, desc, i = argv[i + 1], True, i + 2
        elif argv[i] == "--compare" and i + 1 < len(argv) and "=" in argv[i + 1]:
            compare, desc, i = tuple(argv[i + 1].split("=", 1)), True, i + 2
        elif argv[i] == "--inspect" and i + 1 < len(argv):
            inspect, desc, i = argv[i + 1], True, i + 2
        elif argv[i] == "--relaxed":
            relaxed, desc, i = True, True, i + 1
        elif argv[i] == "--describe-unexplained":
            desc, i = True, i + 1
        elif argv[i] == "--own" and i + 1 < len(argv):
            own.append(argv[i + 1])
            i += 2
        else:
            rest.append(argv[i])
            i += 1
    if len(rest) != 1 or bool(manifest) != bool(root) or (manifest and base):
        print(__doc__)
        return 2
    try:
        text, _ = report(rest[0], base, own, manifest, root, desc, relaxed, inspect, prove, compare, level0_path, write_made)
    except (OSError, ValueError) as error:
        print(f"STOP {error}", file=sys.stderr)
        return 1
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
