#!/usr/bin/env python3
"""mkfix.py <default.metallib> <llvm-dis> [out.h]

Finds, in the drawing library's shader file, every place a shader indexes a table with a signed 16-bit index
(`sext i16 ... to i64`). The older AMD shader compiler reads the wrong memory for such an index from 128 up; the
same index taken as unsigned (`zext`) reads correctly. Each place is one field in the shader's stored form, and
the two spellings have the same width, so the correction is a change of a few bits in place.

Prints the corrections as a C table keyed by the file's SHA-256: (byte offset, old byte, new byte) and, for
each shader touched, where its hash field is and the bytes it covers (the helper recomputes it, so no cached
build of the old shader is reused). The result is checked by decoding both forms and comparing: only the chosen lines may differ.
"""
import hashlib, re, struct, subprocess, sys, tempfile, os


class Bits:
    def __init__(self, data):
        self.d, self.p = data, 0

    def read(self, n):
        v = 0
        for i in range(n):
            v |= ((self.d[(self.p + i) >> 3] >> ((self.p + i) & 7)) & 1) << i
        self.p += n
        return v

    def vbr(self, n):
        v, s = 0, 0
        while True:
            c = self.read(n)
            v |= (c & ((1 << (n - 1)) - 1)) << s
            s += n - 1
            if not c >> (n - 1):
                return v

    def align(self):
        self.p = (self.p + 31) & ~31


def read_abbrev_def(b):
    ops, n, i = [], b.vbr(5), 0
    while i < n:
        if b.read(1):
            ops.append(("lit", b.vbr(8)))
        else:
            e = b.read(3)
            if e == 1: ops.append(("fixed", b.vbr(5)))
            elif e == 2: ops.append(("vbr", b.vbr(5)))
            elif e == 3: ops.append(("array", 0))
            elif e == 4: ops.append(("char6", 0))
            elif e == 5: ops.append(("blob", 0))
            else: raise ValueError("abbreviation encoding %d" % e)
        i += 1
    return ops


def read_scalar(b, op):
    """One value: (value, bit position, kind, width)."""
    k, w = op
    pos = b.p
    if k == "lit": return (w, None, k, 0)
    if k == "fixed": return (b.read(w) if w else 0, pos, k, w)
    if k == "vbr": return (b.vbr(w) if w else 0, pos, k, w)
    if k == "char6": return (b.read(6), pos, k, 6)
    raise ValueError(k)


def casts_in_module(data):
    """Every cast instruction in function bodies, in order: (cast kind, bit position of the kind field, width)."""
    b = Bits(data)
    if b.read(32) != 0xdec04342:
        raise ValueError("not a bitcode module")
    out, info = [], {}

    def block(bid, width, end):
        abbrevs = list(info.get(bid, []))
        cur = None                              # block being described, inside the block-info block
        while b.p < end:
            a = b.read(width)
            if a == 0:                          # end of block
                b.align()
                return
            if a == 1:                          # sub-block
                nid, nw = b.vbr(8), b.vbr(4)
                b.align()
                words = b.read(32)
                block(nid, nw, b.p + words * 32)
                continue
            if a == 2:
                d = read_abbrev_def(b)
                if bid == 0: info.setdefault(cur, []).append(d)
                else: abbrevs.append(d)
                continue
            if a == 3:                          # record written without an abbreviation
                code, n = b.vbr(6), b.vbr(6)
                vals = [("x", None, "", 0)] * 0
                vals = []
                for _ in range(n):
                    pos = b.p
                    vals.append((b.vbr(6), pos, "vbr", 6))
            else:
                d, vals, i = abbrevs[a - 4], [], 0
                while i < len(d):
                    k = d[i][0]
                    if k == "array":
                        n = b.vbr(6)
                        for _ in range(n): vals.append(read_scalar(b, d[i + 1]))
                        i += 2
                    elif k == "blob":
                        n = b.vbr(6)
                        b.align()
                        b.p += n * 8
                        b.align()
                        i += 1
                    else:
                        vals.append(read_scalar(b, d[i]))
                        i += 1
                code, vals = vals[0][0], vals[1:]
            if bid == 0 and code == 1: cur = vals[0][0]
            if bid == 12 and code == 3:         # function block, cast instruction: the kind is the last value
                out.append((vals[-1][0], vals[-1][1], vals[-1][3]))

    block(-1, 2, len(data) * 8)
    return out


def entries(lib):
    """(name, offset of the hash field, offset of the shader's stored form, its size) for each function."""
    off, _ = struct.unpack("<2Q", lib[24:40])
    code = struct.unpack("<Q", lib[72:80])[0]
    n, p, out = struct.unpack("<I", lib[off:off + 4])[0], off + 4, []
    for _ in range(n):
        size, q, e = struct.unpack("<I", lib[p:p + 4])[0], p + 4, {}
        while lib[q:q + 4] != b"ENDT":
            tag, ln = lib[q:q + 4], struct.unpack("<H", lib[q + 4:q + 6])[0]
            e[tag] = (q + 6, lib[q + 6:q + 6 + ln])
            q += 6 + ln
        out.append((e[b"NAME"][1].rstrip(b"\0").decode(), e[b"HASH"][0], code + struct.unpack("<3Q", e[b"OFFT"][1])[2],
                    struct.unpack("<Q", e[b"MDSZ"][1])[0]))
        p += size
    return out


def decode(dis, data):
    with tempfile.TemporaryDirectory() as t:
        open(os.path.join(t, "m.bc"), "wb").write(data)
        text = subprocess.run([dis, os.path.join(t, "m.bc"), "-o", "-"], check=True, capture_output=True).stdout.decode().split("\n")
        return [l for l in text if not l.startswith("; ModuleID")]      # names the temporary file


def main():
    lib = bytearray(open(sys.argv[1], "rb").read())
    dis = sys.argv[2]
    orig = bytes(lib)
    sites, touched = 0, []
    for name, hoff, boff, size in entries(orig):
        whole = (boff, size)                                    # what the entry's hash covers
        mod = orig[boff:boff + size]
        if mod[:4] == b"\xde\xc0\x17\x0b":                    # wrapped: header gives where the code is
            inner, isize = struct.unpack("<2I", mod[8:16])
            boff, size = boff + inner, isize
            mod = orig[boff:boff + size]
        if mod[:4] != b"BC\xc0\xde":
            raise SystemExit("%s: no shader code where the entry points" % name)
        text = decode(dis, mod)
        sext = [l for l in text if re.search(r" = sext ", l)]
        want = [i for i, l in enumerate(sext) if re.search(r" = sext i16 %\S+ to i64", l)]
        if not want:
            continue
        casts = [c for c in casts_in_module(mod) if c[0] == 2]
        if len(casts) != len(sext):
            raise SystemExit("%s: %d sign extensions decoded but %d found in the stored form" % (name, len(sext), len(casts)))
        new = bytearray(mod)
        for i in want:
            _, pos, width = casts[i]
            if width < 2:
                raise SystemExit("%s: the field is too narrow to rewrite" % name)
            new[pos >> 3] |= 1 << (pos & 7)                     # kind 2 (sign) -> kind 1 (zero): set bit 0,
            new[(pos + 1) >> 3] &= ~(1 << ((pos + 1) & 7))      # clear bit 1
        after = decode(dis, bytes(new))
        diff = [(a, b) for a, b in zip(text, after) if a != b]
        ok = len(text) == len(after) and len(diff) == len(want) and all(
            re.search(r" = sext i16 %\S+ to i64", a) and b == a.replace(" = sext i16 ", " = zext i16 ", 1) for a, b in diff)
        if not ok:
            for x, y in diff[:6]: print("  - %s\n  + %s" % (x.strip()[:150], y.strip()[:150]), file=sys.stderr)
            raise SystemExit("%s: the rewrite changed something else (%d lines differ, %d wanted)" % (name, len(diff), len(want)))
        lib[boff:boff + size] = new
        sites += len(want)
        touched.append((name, hoff, whole[0], whole[1]))
    bytes_changed = [(i, orig[i], lib[i]) for i in range(len(orig)) if orig[i] != lib[i]]
    out = ["// Made by mkfix.py. Corrections for one build of the drawing library's shader file.",
           "{ { %s }," % ", ".join("0x%02x" % x for x in hashlib.sha256(orig).digest()),
           "  %d, (const struct rbfix_byte[]){ %s }," % (len(bytes_changed), ", ".join("{%d,0x%02x,0x%02x}" % b for b in bytes_changed)),
           "  %d, (const struct rbfix_hash[]){ %s } }," % (len(touched), ", ".join("{%d,%d,%d}" % t[1:] for t in touched))]
    print("%d places in %d shaders, %d bytes change" % (sites, len(touched), len(bytes_changed)), file=sys.stderr)
    for name, _, _, _ in touched:
        print("  " + name, file=sys.stderr)
    text = "\n".join(out) + "\n"
    if len(sys.argv) > 3:
        open(sys.argv[3] + ".n", "w").write(text)
        os.replace(sys.argv[3] + ".n", sys.argv[3])
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()
