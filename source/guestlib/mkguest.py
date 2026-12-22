#!/usr/bin/env python3
"""Build a loadable arm64e dylib for one library that exists only inside the arm64e shared cache.

A cache image cannot be loaded as a file: its segments sit at scattered cache addresses, its
pointers are stored in the cache's own packed form with every import already resolved to an
address in another cache image, its calls go through stubs and pointer tables that live outside
the image, and its export list is in the cache's shared link-edit area.

This tool rebuilds an ordinary position-independent dylib from the cache on the same machine:
  * every segment keeps its distance from the others, so position-relative code needs no change;
  * the few outside pages the code and the Swift metadata reach (call stubs, shared pointer
    tables) are carried along at the same distance, holding only the entries that are used;
  * every pointer becomes a rebase (target inside the output) or a bind by symbol name, the
    name found by looking the target address up in the export list of the image that owns it;
  * exports are written as ordinary external symbols.

usage: mkguest.py <cache main file> <image path suffix> <output file> [--report-only]
"""
import struct, sys, bisect
from dsc import Cache

PG = 0x1000      # cache images start on 4 KB boundaries; the loader maps with 4 KB pages
MASK48 = (1 << 48) - 1


def sx(v, bits):
    return v - (1 << bits) if v & (1 << (bits - 1)) else v


class Builder:
    def __init__(self, cache, suffix):
        self.c = cache
        self.base, self.path = cache.find_image(suffix)
        self.mo = cache.macho(self.base)
        self.segs = [s for s in self.mo['segs'] if s['name'] != '__LINKEDIT']
        self.text = [s for s in self.segs if s['name'] == '__TEXT'][0]
        self.ptrs = {}            # slot address -> (target, auth)   (cache addresses)
        self.need_slots = {}      # outside slot address -> reason
        self.raw_pages = set()    # outside pages copied as plain bytes (call stubs)
        self.patches = {}         # cache address -> replacement 4-byte word
        self.newslots = []        # (symbol target address) for slots this tool adds
        self.notes = []
        self.stubs = []           # (outside stub, slot it loads | None, direct target | None, call sites)
        self._pp = {}

    # ---- helpers ---------------------------------------------------------
    def in_image(self, a, n=1):
        for s in self.segs:
            if s['vmaddr'] <= a and a + n <= s['vmaddr'] + s['vmsize']:
                return s
        return None

    def page_ptrs(self, a):
        p = a & ~0xfff
        if p not in self._pp:
            try:
                self._pp[p] = self.c.page_pointers(p)
            except KeyError:
                self._pp[p] = {}
        return self._pp[p]

    def is_slot(self, a):
        return a in self.page_ptrs(a)

    # ---- 1. pointers inside the image ------------------------------------
    def collect_image_pointers(self):
        for s in self.segs:
            if s['name'] == '__TEXT':
                continue
            a = s['vmaddr'] & ~0xfff
            while a < s['vmaddr'] + s['vmsize']:
                for slot, v in self.page_ptrs(a).items():
                    if s['vmaddr'] <= slot < s['vmaddr'] + s['vmsize']:
                        self.ptrs[slot] = v
                a += 0x1000

    # ---- 2. code: calls and address materialisation ----------------------
    def decode_stub(self, s):
        w = struct.unpack('<4I', self.c.read(s, 16))
        if (w[0] & 0x9f000000) != 0x90000000:
            return None
        rd = w[0] & 31
        page = (s & ~0xfff) + (sx(((w[0] >> 5) & 0x7ffff) << 2 | ((w[0] >> 29) & 3), 21) << 12)
        if (w[1] & 0xffc00000) == 0x91000000 and ((w[1] >> 5) & 31) == rd and (w[1] & 31) == rd:
            a = page + ((w[1] >> 10) & 0xfff)
            if w[2] == (0xf9400000 | (rd << 5) | 16) and (w[3] & 0xfffffc1f) in (0xd71f0800 | 0, 0xd71f0800):
                return ('slot', a)
            if (w[2] & 0xfffffc1f) == 0xd61f0000 and ((w[2] >> 5) & 31) == rd:
                return ('direct', a)
            if w[2] == (0xf9400000 | (rd << 5) | 16):
                return ('slot', a)
        if (w[1] & 0xffc00000) == 0xf9400000 and ((w[1] >> 5) & 31) == rd:
            a = page + (((w[1] >> 10) & 0xfff) << 3)
            return ('slot', a)
        return None

    def scan_code(self):
        t = self.text
        code = [x for x in t['sects'] if x['flags'] & 0x80000400]
        calls = {}
        for sec in code:
            data = self.c.read(sec['addr'], sec['size'])
            n = len(data) // 4
            words = struct.unpack('<%dI' % n, data[:4 * n])
            for i, w in enumerate(words):
                pc = sec['addr'] + 4 * i
                if (w & 0x7c000000) == 0x14000000:
                    tgt = pc + sx(w & 0x3ffffff, 26) * 4
                    if not (t['vmaddr'] <= tgt < t['vmaddr'] + t['vmsize']):
                        calls.setdefault(tgt, []).append(pc)
                elif (w & 0x9f000000) == 0x90000000:
                    rd = w & 31
                    page = (pc & ~0xfff) + (sx(((w >> 5) & 0x7ffff) << 2 | ((w >> 29) & 3), 21) << 12)
                    self.pair_adrp(words, i, sec['addr'], rd, page)
        for tgt, pcs in sorted(calls.items()):
            st = self.decode_stub(tgt)
            if not st:
                self.notes.append('UNRESOLVED call target 0x%x from 0x%x: not a stub' % (tgt, pcs[0]))
                continue
            kind, a = st
            # the loader only runs guest code that sits in __TEXT, so each outside stub gets a
            # twin at the end of __TEXT and the calls are pointed at the twin
            if kind == 'slot':
                if not self.in_image(a, 8):
                    self.need_slots.setdefault(a, 'stub')
                self.stubs.append((tgt, a, None, pcs))
            else:
                self.stubs.append((tgt, None, a, pcs))    # jumps straight to a function elsewhere
        self.calls = calls

    def pair_adrp(self, words, i, base, rd, page):
        """Find how the page address in rd is used; note every use that leaves the image."""
        used = False
        for j in range(i + 1, min(i + 16, len(words))):
            w = words[j]
            pc = base + 4 * j
            if (w & 0xff800000) == 0x91000000 and ((w >> 5) & 31) == rd:      # add xN, rd, #imm
                a = page + (((w >> 10) & 0xfff) << (12 if (w >> 22) & 1 else 0))
                used = True
                if not self.in_image(a):
                    if a % 8 == 0 and self.is_slot(a) and self.c.owner(a) is None:
                        self.need_slots.setdefault(a, 'code')     # a shared table entry, loaded just after
                    else:
                        self.ext_add(base + 4 * i, pc, a, w)
                if (w & 31) == rd:
                    return
                continue
            if (w & 0x3b000000) == 0x39000000 and ((w >> 5) & 31) == rd:      # load/store, unsigned offset
                size, vec, opc = (w >> 30) & 3, (w >> 26) & 1, (w >> 22) & 3
                scale = 4 if (vec and opc >= 2) else size
                a = page + (((w >> 10) & 0xfff) << scale)
                used = True
                if not self.in_image(a):
                    if size == 3 and not vec and opc == 1 and self.is_slot(a):
                        self.need_slots.setdefault(a, 'code')
                    else:
                        self.notes.append('UNRESOLVED data access outside the image: pc 0x%x -> 0x%x' % (pc, a))
                if not vec and opc == 1 and (w & 31) == rd:
                    return
                continue
            op = w & 0x7c000000
            if op == 0x14000000 or (w & 0xfe000000) == 0xd6000000 or (w & 0x7e000000) in (0x34000000, 0x36000000) \
                    or (w & 0xff000010) == 0x54000000:
                break                                                         # control flow: stop looking
            if (w & 31) == rd and (w & 0x1f000000) in (0x0a000000, 0x0b000000, 0x11000000, 0x12000000, 0x10000000,
                                                         0x1a000000, 0x1b000000, 0x13000000):
                break                                                         # rd overwritten
        if not used and not self.in_image(page, 1) and not self.page_touches_image(page):
            self.notes.append('UNRESOLVED adrp to outside page 0x%x at 0x%x: use not found' % (page, base + 4 * i))

    def page_touches_image(self, page):
        for s in self.segs:
            if s['vmaddr'] < page + 0x1000 and page < s['vmaddr'] + s['vmsize']:
                return True
        return False

    def ext_add(self, adrp_pc, add_pc, a, w):
        # the address of something in another image, formed without a pointer table:
        # give it a slot of ours and turn the add into a load from that slot
        self.newslots.append(((adrp_pc, add_pc, w), a))

    # ---- 3. Swift metadata: relative references to shared pointer tables --
    def scan_relative(self):
        t = self.text
        for sec in t['sects']:
            if sec['flags'] & 0x80000400 or sec['name'] in ('__unwind_info', '__eh_frame', '__cstring'):
                continue
            data = self.c.read(sec['addr'], sec['size'])
            for o in range(0, len(data) - 3):
                v = struct.unpack_from('<i', data, o)[0]
                if not v:
                    continue
                p = sec['addr'] + o
                for a in ((p + v) & ~1, (p + v) & ~3):
                    if a % 8 == 0 and not self.in_image(a, 8) and self.is_slot(a) and self.c.owner(a) is None:
                        self.need_slots.setdefault(a, 'rel ' + sec['name'])
                        break

    # ---- 4. names for outside targets ------------------------------------
    def symbol_for(self, tgt):
        t = tgt & MASK48
        own = self.c.owner(t)
        if not own:
            return None, 0, 'no image owns 0x%x' % t
        ex = self.c.exports(own[0])
        names = ex.get(t)
        if names:
            names = sorted(names, key=lambda n: (n.startswith('$ld$'), len(n), n))
            return names[0], 0, None
        keys = getattr(self, '_exk', {}).get(own[0])
        if keys is None:
            keys = sorted(ex)
            self.__dict__.setdefault('_exk', {})[own[0]] = keys
        i = bisect.bisect_right(keys, t) - 1
        if i >= 0 and t - keys[i] < 0x10000 and self.c.owner(keys[i])[2] == own[2]:
            n = sorted(ex[keys[i]], key=len)[0]
            return n, t - keys[i], 'inexact: 0x%x = %s + 0x%x in %s' % (t, n, t - keys[i], own[1].rsplit('/', 1)[1])
        return None, 0, 'no export at 0x%x in %s %s' % (t, own[1].rsplit('/', 1)[1], own[2])

    # ---- 5. layout and output --------------------------------------------
    def build(self, out_path, report_only=False):
        self.collect_image_pointers()
        self.scan_code()
        self.scan_relative()

        # pages of the output: image segments, outside slots, stub pages
        pages = {}                                     # page -> set of image seg names on it
        for s in self.segs:
            a = s['vmaddr'] & ~(PG - 1)
            while a < s['vmaddr'] + s['vmsize']:
                pages.setdefault(a, set()).add(s['name'])
                a += PG
        stub_base = (self.text['vmaddr'] + self.text['vmsize'] + 15) & ~15
        stub_size = 16 * len(self.stubs)
        a = self.text['vmaddr'] & ~(PG - 1)
        while a < stub_base + stub_size:
            pages.setdefault(a, set()).add('__TEXT')
            a += PG
        for a in self.need_slots:
            pages.setdefault(a & ~(PG - 1), set())
        for p in self.raw_pages:
            pages.setdefault(p & ~(PG - 1), set())
        order = sorted(pages)
        runs = []
        for p in order:
            if runs and runs[-1][1] == p and not ('__TEXT' in pages[p]) and not runs[-1][3]:
                runs[-1][1] = p + PG
                runs[-1][2] |= pages[p]
            else:
                runs.append([p, p + PG, set(pages[p]), False])
            if '__TEXT' in pages[p]:
                runs[-1][3] = True                    # text runs are kept to themselves
        # merge consecutive text pages back into one run
        merged = []
        for r in runs:
            if merged and merged[-1][1] == r[0] and merged[-1][3] and r[3]:
                merged[-1][1] = r[1]; merged[-1][2] |= r[2]
            else:
                merged.append(r)
        # neighbours a short gap apart become one run: fewer segments, and the header has to fit
        runs = []
        for r in merged:
            if runs and not runs[-1][3] and not r[3] and r[0] - runs[-1][1] <= 0x10000:
                runs[-1][1] = r[1]; runs[-1][2] |= r[2]
            else:
                runs.append(r)
        # our own slots go on a fresh page after everything else
        lo = runs[0][0]
        hi = runs[-1][1]
        newgot = hi + PG
        direct = [x for x in self.stubs if x[1] is None]
        if self.newslots or direct:
            runs.append([newgot, newgot + PG, set(), False])
        span = runs[-1][1] - lo
        delta = -lo
        text_run = [r for r in runs if '__TEXT' in r[2]][0]

        # bytes of every run
        blobs = []
        for r in runs:
            b = bytearray(r[1] - r[0])
            for s in self.segs:
                if s['name'] in r[2]:
                    d = self.c.read(s['vmaddr'], s['vmsize'])
                    b[s['vmaddr'] - r[0]:s['vmaddr'] - r[0] + len(d)] = d
            for p in self.raw_pages:
                if r[0] <= p < r[1] and not self.page_touches_image(p):
                    b[p - r[0]:p - r[0] + 0x1000] = self.c.read(p, 0x1000)
            blobs.append(b)

        def run_of(a):
            for k, r in enumerate(runs):
                if r[0] <= a < r[1]:
                    return k
            return -1

        def put(a, data):
            k = run_of(a)
            blobs[k][a - runs[k][0]:a - runs[k][0] + len(data)] = data

        # slots this tool adds, and the code that now uses them
        slot_target = {}
        for n, (who, tgt) in enumerate(self.newslots):
            slot = newgot + 8 * n
            slot_target[slot] = (tgt, 0)
            if isinstance(who, tuple):
                adrp_pc, add_pc, w = who
                rd = struct.unpack('<I', self.c.read(adrp_pc, 4))[0] & 31
                pd = ((slot & ~0xfff) - (adrp_pc & ~0xfff)) >> 12
                put(adrp_pc, struct.pack('<I', 0x90000000 | ((pd & 3) << 29) | (((pd >> 2) & 0x7ffff) << 5) | rd))
                put(add_pc, struct.pack('<I', 0xf9400000 | (((slot & 0xfff) >> 3) << 10) | (((w >> 5) & 31) << 5) | (w & 31)))
            else:
                s = who                                # a stub that branched directly
                pd = ((slot & ~0xfff) - (s & ~0xfff)) >> 12
                put(s, struct.pack('<4I',
                                   0x90000000 | ((pd & 3) << 29) | (((pd >> 2) & 0x7ffff) << 5) | 17,
                                   0x91000000 | ((slot & 0xfff) << 10) | (17 << 5) | 17,
                                   0xf9400230, 0xd61f0200))

        def stub_words(pc, slot):
            pd = ((slot & ~0xfff) - (pc & ~0xfff)) >> 12
            return struct.pack('<4I', 0x90000000 | ((pd & 3) << 29) | (((pd >> 2) & 0x7ffff) << 5) | 17,
                               0x91000000 | ((slot & 0xfff) << 10) | (17 << 5) | 17, 0xf9400230, 0xd61f0200)
        nnew = len(self.newslots)
        for n, (old, slot, tgt, pcs) in enumerate(self.stubs):
            if slot is None:
                slot = newgot + 8 * nnew
                nnew += 1
                slot_target[slot] = (tgt, 0)
            pc = stub_base + 16 * n
            put(pc, stub_words(pc, slot))
            for site in pcs:
                w = struct.unpack('<I', self.c.read(site, 4))[0]
                put(site, struct.pack('<I', (w & 0xfc000000) | (((pc - site) >> 2) & 0x3ffffff)))
        if nnew * 8 > PG:
            raise SystemExit('%d added slots do not fit one page' % nnew)

        # every pointer the output holds
        allp = dict(self.ptrs)
        for a in self.need_slots:
            allp[a] = self.page_ptrs(a)[a]
        allp.update(slot_target)
        fix = {}                                       # slot -> ('r', new target) | ('b', name, addend)
        unresolved = inexact = 0
        for slot, (tgt, auth) in sorted(allp.items()):
            if run_of(slot) < 0:
                continue
            t = tgt & MASK48
            if t == 0:
                continue
            if self.in_image(t) or (run_of(t) >= 0 and (t & ~0xfff) in self.raw_pages):
                fix[slot] = ('r', (t + delta) | (tgt & ~MASK48))
                continue
            name, add, why = self.symbol_for(t)
            if name is None:
                unresolved += 1
                self.notes.append('UNRESOLVED pointer at 0x%x (%s): %s' % (slot, self.need_slots.get(slot, 'image'), why))
                continue
            if why:
                inexact += 1
                self.notes.append(why)
            fix[slot] = ('b', name, add)

        nb = sum(1 for v in fix.values() if v[0] == 'b')
        print('image   %s  base 0x%x' % (self.path, self.base))
        print('span    0x%x in %d runs; text run at +0x%x' % (span, len(runs), text_run[0] + delta))
        print('ptrs    %d in image, %d outside slots (%s), %d added slots' % (
            len(self.ptrs), len(self.need_slots),
            ', '.join('%s %d' % (k, sum(1 for v in self.need_slots.values() if v.split()[0] == k))
                      for k in ('stub', 'code', 'rel')), len(self.newslots)))
        print('fixups  %d rebases, %d binds, %d inexact, %d unresolved' % (len(fix) - nb, nb, inexact, unresolved))
        print('calls   %d outside stubs given twins in __TEXT (%d jumped directly)' % (len(self.stubs), len(direct)))
        for n in self.notes[:40]:
            print('  note:', n)
        if len(self.notes) > 40:
            print('  ... %d more notes' % (len(self.notes) - 40))
        if report_only:
            return unresolved
        if span > 0x38000000:
            raise SystemExit('the output would span 0x%x, more than the loader reserves' % span)

        # ---- write the Mach-O --------------------------------------------
        ex = self.c.exports(self.base)
        exports = sorted((a + delta, n) for a, names in ex.items() for n in names)

        # file layout: text run first (it holds the header), then the others in address order
        file_order = [runs.index(text_run)] + [k for k in range(len(runs)) if runs[k] is not text_run]
        fo = 0
        run_fo = {}
        for k in file_order:
            run_fo[k] = fo
            fo += len(blobs[k])
        le_fo = fo

        seg_order = sorted(range(len(runs)), key=lambda k: runs[k][0])     # load command order = address order
        # chained fixups, pointer format 2 (plain 64-bit)
        imports, impidx, strs = [], {}, bytearray(b'\0')
        for slot in sorted(fix):
            v = fix[slot]
            if v[0] == 'b' and (v[1], v[2]) not in impidx:
                impidx[(v[1], v[2])] = len(imports)
                imports.append((len(strs), v[2]))
                strs += v[1].encode() + b'\0'
        starts = {}
        for k in seg_order:
            r = runs[k]
            slots = [s for s in sorted(fix) if r[0] <= s < r[1]]
            if not slots:
                continue
            npg = (r[1] - r[0]) // PG
            ps = [0xFFFF] * npg
            for n, s in enumerate(slots):
                v = fix[s]
                pg = (s - r[0]) // PG
                nxt = 0
                if n + 1 < len(slots) and (slots[n + 1] - r[0]) // PG == pg:
                    nxt = (slots[n + 1] - s) // 4
                if ps[pg] == 0xFFFF:
                    ps[pg] = (s - r[0]) % PG
                if v[0] == 'r':
                    raw = (v[1] & 0xfffffffff) | (((v[1] >> 56) & 0xff) << 36) | (nxt << 51)
                else:
                    raw = impidx[(v[1], v[2])] | (nxt << 51) | (1 << 63)
                put(s, struct.pack('<Q', raw))
            starts[k] = ps
        nseg = len(runs) + 1
        seg_info = bytearray()
        offs = [0] * nseg
        hdr_starts = 4 + 4 * nseg
        for n, k in enumerate(seg_order):
            if k not in starts:
                continue
            while (hdr_starts + len(seg_info)) % 8:
                seg_info += b'\0'
            offs[n] = hdr_starts + len(seg_info)
            ps = starts[k]
            seg_info += struct.pack('<IHHQIH', 22 + 2 * len(ps), PG, 2, runs[k][0] + delta, 0, len(ps))
            seg_info += struct.pack('<%dH' % len(ps), *ps)
        starts_blob = struct.pack('<I', nseg) + struct.pack('<%dI' % nseg, *offs) + seg_info
        while len(starts_blob) % 8:
            starts_blob += b'\0'
        imp_blob = b''.join(struct.pack('<QQ', 0xfffe | (so << 32), add) for so, add in imports)   # flat lookup
        cf = struct.pack('<IIIIIII', 0, 28 + 4, 28 + 4 + len(starts_blob), 28 + 4 + len(starts_blob) + len(imp_blob),
                         len(imports), 3, 0) + b'\0' * 4 + starts_blob + imp_blob + bytes(strs)
        while len(cf) % 8:
            cf += b'\0'

        fs = b''
        if self.mo['fstarts'] and self.mo['fstarts'][1]:
            fs = self.c.linkedit_bytes(self.mo, *self.mo['fstarts'])
            while len(fs) % 8:
                fs += b'\0'

        # sections: keep the image's own, in the run that holds them
        seg_cmds = []
        sect_no = {}
        nsect_total = 0
        text_first_sect = None
        for n, k in enumerate(seg_order):
            r = runs[k]
            sects = []
            for s in self.segs:
                if s['name'] in r[2]:
                    for x in s['sects']:
                        sects.append((x, s['name']))
            if '__TEXT' in r[2] and stub_size:
                sects.append(({'name': '__a2x_stubs', 'addr': stub_base, 'size': stub_size, 'align': 2,
                               'flags': 0x80000400, 'r1': 0, 'r2': 0}, '__TEXT'))
            rp = sorted(p for p in self.raw_pages if r[0] <= p < r[1] and not self.page_touches_image(p))
            if rp:
                if r[2]:
                    raise SystemExit('call stubs and image data share the run at 0x%x' % r[0])
                sects.append(({'name': '__stubs', 'addr': rp[0], 'size': rp[-1] + 0x1000 - rp[0], 'align': 2,
                               'flags': 0x80000400, 'r1': 0, 'r2': 0}, None))
            if len(r[2]) == 1:
                name = next(iter(r[2]))
            elif r[2]:
                name = sorted(r[2])[0]
            else:
                name = '__A2X_GOT' if r[0] == newgot else '__SHARED_%d' % n
            prot = 5 if (r[3] or any(x['flags'] & 0x400 for x, _ in sects)) else 3
            body = b''
            for x, sn in sects:
                nsect_total += 1
                zero = (x['flags'] & 0xff) in (1, 12, 18)
                off = 0 if zero else run_fo[k] + (x['addr'] - r[0])
                if name == '__TEXT' and text_first_sect is None:
                    text_first_sect = x['addr'] - r[0]
                body += struct.pack('<16s16sQQIIIIIIII', x['name'].encode(), (sn or name).encode(),
                                    x['addr'] + delta, x['size'], off, x['align'], 0, 0, x['flags'], x['r1'], x['r2'], 0)
            seg_cmds.append(struct.pack('<II16sQQQQIIII', 0x19, 72 + len(body), name.encode(), r[0] + delta,
                                        r[1] - r[0], run_fo[k], r[1] - r[0], 7 if prot == 3 else 5, prot,
                                        len(sects), 0x10 if name in ('__DATA_CONST', '__AUTH_CONST') else 0) + body)

        # link-edit: fixups, function starts, symbols
        strtab = bytearray(b'\0')
        syms = b''
        for a, n in exports:
            syms += struct.pack('<IBBHQ', len(strtab), 0x0f, 1, 0, a)
            strtab += n.encode() + b'\0'
        while len(strtab) % 8:
            strtab += b'\0'
        cf_fo = le_fo
        fs_fo = cf_fo + len(cf)
        sym_fo = fs_fo + len(fs)
        str_fo = sym_fo + len(syms)
        le_size = str_fo + len(strtab) - le_fo
        le_vm = (runs[-1][1] + PG) + delta
        cmds = list(seg_cmds)
        cmds.append(struct.pack('<II16sQQQQIIII', 0x19, 72, b'__LINKEDIT', le_vm, (le_size + PG - 1) & ~(PG - 1),
                                le_fo, le_size, 1, 1, 0, 0))
        idn, idv = self.mo['id']
        pad = lambda b: b + b'\0' * (-len(b) % 8)
        nm = pad(idn.encode() + b'\0')
        cmds.append(struct.pack('<III', 0xd, 24 + len(nm), 24) + idv + nm)
        cmds.append(struct.pack('<IIII', 0x80000034, 16, cf_fo, len(cf)))
        cmds.append(struct.pack('<IIIIII', 0x2, 24, sym_fo, len(exports), str_fo, len(strtab)))
        cmds.append(struct.pack('<II18I', 0xb, 80, 0, 0, 0, len(exports), len(exports), 0, *([0] * 12)))
        if self.mo['uuid']:
            cmds.append(struct.pack('<II', 0x1b, 24) + self.mo['uuid'])
        if self.mo['build']:
            cmds.append(self.mo['build'])
        if self.mo['srcver']:
            cmds.append(self.mo['srcver'])
        for cmd, name, ver in self.mo['dylibs']:
            if cmd != 0xc:
                continue                               # weak and re-exported libraries: binds are by name
            nm = pad(name.encode() + b'\0')
            cmds.append(struct.pack('<III', cmd, 24 + len(nm), 24) + ver + nm)
        if fs:
            cmds.append(struct.pack('<IIII', 0x26, 16, fs_fo, len(fs)))
        lc = b''.join(cmds)
        head = struct.pack('<IIIIIIII', 0xfeedfacf, 0x0100000c, 0x80000002, 6, len(cmds), len(lc), 0x00100085, 0) + lc
        if text_first_sect is None or len(head) > text_first_sect:
            raise SystemExit('header needs %d bytes, the image leaves %s' % (len(head), text_first_sect))
        tk = runs.index(text_run)
        blobs[tk][0:len(head)] = head
        with open(out_path, 'wb') as f:
            for k in file_order:
                f.write(blobs[k])
            f.write(cf); f.write(fs); f.write(syms); f.write(strtab)
        print('wrote   %s: %d bytes, %d load commands, %d sections, %d exports, header %d of %d' % (
            out_path, str_fo + len(strtab), len(cmds), nsect_total, len(exports), len(head), text_first_sect))
        return unresolved


if __name__ == '__main__':
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    b = Builder(Cache(sys.argv[1]), sys.argv[2])
    rc = b.build(sys.argv[3], '--report-only' in sys.argv)
    sys.exit(1 if rc else 0)
