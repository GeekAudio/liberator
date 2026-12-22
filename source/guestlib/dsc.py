#!/usr/bin/env python3
"""Reader for a split dyld shared cache: bytes by address, images, pointers, exports.

Only what the guest-library builder needs. Works on the cache files as they sit on disk
(main file plus numbered sub-caches); nothing is extracted or modified.
"""
import glob, os, struct, mmap, bisect

U16, U32, U64 = struct.Struct('<H'), struct.Struct('<I'), struct.Struct('<Q')


class Cache:
    def __init__(self, main_path):
        self.files = []          # mmap objects
        self.maps = []           # (addr, size, fileoff, file_index, slide_off, slide_size)
        paths = [main_path] + sorted(p for p in glob.glob(main_path + '.*')
                                     if p.rsplit('.', 1)[1] not in ('symbols', 'map', 'atlas'))
        for p in paths:
            f = open(p, 'rb')
            m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
            fi = len(self.files)
            self.files.append(m)
            if m[:4] != b'dyld':
                raise SystemExit('not a dyld cache: ' + p)
            moff, mcnt = U32.unpack_from(m, 0x10)[0], U32.unpack_from(m, 0x14)[0]
            soff, scnt = U32.unpack_from(m, 0x138)[0], U32.unpack_from(m, 0x13c)[0]
            if soff and scnt and soff < moff + 0x400:
                for i in range(scnt):
                    a, s, fo, so, ss, _fl, _mp, _ip = struct.unpack_from('<QQQQQQII', m, soff + 56 * i)
                    self.maps.append((a, s, fo, fi, so, ss))
            else:
                for i in range(mcnt):
                    a, s, fo, _mp, _ip = struct.unpack_from('<QQQII', m, moff + 32 * i)
                    self.maps.append((a, s, fo, fi, 0, 0))
        self.maps.sort()
        self._starts = [m[0] for m in self.maps]
        main = self.files[0]
        ioff, icnt = U32.unpack_from(main, 0x1c0)[0], U32.unpack_from(main, 0x1c4)[0]
        if not icnt:
            ioff, icnt = U32.unpack_from(main, 0x18)[0], U32.unpack_from(main, 0x1c)[0]
        self.images = []         # (addr, path)
        for i in range(icnt):
            a, _mt, _ino, po, _pad = struct.unpack_from('<QQQII', main, ioff + 32 * i)
            e = main.find(b'\0', po)
            self.images.append((a, main[po:e].decode()))
        self._slide = {}
        self._segidx = None
        self._exports = {}

    # ---- raw bytes -------------------------------------------------------
    def mapping(self, addr):
        i = bisect.bisect_right(self._starts, addr) - 1
        if i >= 0:
            m = self.maps[i]
            if m[0] <= addr < m[0] + m[1]:
                return m
        return None

    def read(self, addr, n):
        m = self.mapping(addr)
        if not m or addr + n > m[0] + m[1]:
            raise KeyError('unmapped 0x%x+%d' % (addr, n))
        o = m[2] + (addr - m[0])
        return self.files[m[3]][o:o + n]

    def u32(self, a): return U32.unpack(self.read(a, 4))[0]
    def u64(self, a): return U64.unpack(self.read(a, 8))[0]

    def cstr(self, addr):
        m = self.mapping(addr)
        o = m[2] + (addr - m[0])
        f = self.files[m[3]]
        return f[o:f.find(b'\0', o)].decode('utf-8', 'replace')

    # ---- pointers (slide info) -------------------------------------------
    def _slideinfo(self, m):
        key = (m[3], m[4])
        if key in self._slide:
            return self._slide[key]
        info = None
        if m[4] and m[5]:
            f = self.files[m[3]]
            ver, psz, cnt = struct.unpack_from('<III', f, m[4])
            if ver == 5:
                vadd = U64.unpack_from(f, m[4] + 16)[0]
                info = (5, psz, cnt, vadd, m[4] + 24)
            elif ver == 3:
                vadd = U64.unpack_from(f, m[4] + 16)[0]
                info = (3, psz, cnt, vadd, m[4] + 24)
            elif ver == 2:
                info = (2, psz, cnt, 0, 0)
        self._slide[key] = info
        return info

    def slide_version(self, addr):
        m = self.mapping(addr)
        si = self._slideinfo(m) if m else None
        return si[0] if si else 0

    def page_pointers(self, page_addr):
        """Every pointer slot in the cache page holding page_addr: {slot_addr: (target, auth)}."""
        m = self.mapping(page_addr)
        out = {}
        if not m:
            return out
        si = self._slideinfo(m)
        if not si:
            return out
        ver, psz, cnt, vadd, starts = si
        if ver not in (3, 5):
            raise SystemExit('slide info version %d is not handled' % ver)
        idx = (page_addr - m[0]) // psz
        if idx >= cnt:
            return out
        f = self.files[m[3]]
        st = U16.unpack_from(f, starts + 2 * idx)[0]
        if st == 0xFFFF:
            return out
        base = m[0] + idx * psz
        fo = m[2] + idx * psz
        off = st
        while True:
            if off + 8 > psz:
                break
            raw = U64.unpack_from(f, fo + off)[0]
            auth = raw >> 63
            if ver == 5:
                nxt = (raw >> 52) & 0x7ff
                tgt = vadd + (raw & ((1 << 34) - 1))
                if not auth:
                    tgt |= ((raw >> 34) & 0xff) << 56
            else:
                nxt = (raw >> 51) & 0x7ff
                if auth:
                    tgt = vadd + (raw & 0xffffffff)
                else:
                    v51 = raw & ((1 << 51) - 1)
                    tgt = ((v51 & 0x0007F80000000000) << 13) | (v51 & 0x7FFFFFFFFFF)
            out[base + off] = (tgt, auth)
            if not nxt:
                break
            off += nxt * 8
        return out

    # ---- images ----------------------------------------------------------
    def macho(self, addr):
        """Load commands of the image at addr: dict with segs, dylibs, trie, fstarts, uuid, id."""
        magic, _ct, _cs, _ft, ncmds, szcmds, _fl, _r = struct.unpack('<IIIIIIII', self.read(addr, 32))
        if magic != 0xfeedfacf:
            raise SystemExit('no Mach-O header at 0x%x' % addr)
        lc = self.read(addr + 32, szcmds)
        r = {'segs': [], 'dylibs': [], 'trie': None, 'fstarts': None, 'uuid': None, 'id': None,
             'build': None, 'srcver': None}
        o = 0
        for _ in range(ncmds):
            cmd, sz = struct.unpack_from('<II', lc, o)
            if cmd == 0x19:
                name = lc[o + 8:o + 24].rstrip(b'\0').decode()
                vmaddr, vmsize, fileoff, filesize, maxp, initp, nsect, flags = \
                    struct.unpack_from('<QQQQIIII', lc, o + 24)
                sects = []
                for k in range(nsect):
                    so = o + 72 + 80 * k
                    sn = lc[so:so + 16].rstrip(b'\0').decode()
                    sa, ssz, sfo, sal, _ro, _nr, sfl, r1, r2, _r3 = struct.unpack_from('<QQIIIIIIII', lc, so + 32)
                    sects.append({'name': sn, 'addr': sa, 'size': ssz, 'align': sal, 'flags': sfl, 'r1': r1, 'r2': r2})
                r['segs'].append({'name': name, 'vmaddr': vmaddr, 'vmsize': vmsize, 'fileoff': fileoff,
                                  'filesize': filesize, 'maxprot': maxp, 'initprot': initp, 'flags': flags,
                                  'sects': sects})
            elif cmd in (0xc, 0x80000018, 0x8000001f, 0x80000023):
                no = U32.unpack_from(lc, o + 8)[0]
                r['dylibs'].append((cmd, lc[o + no:o + sz].split(b'\0')[0].decode(), lc[o + 12:o + 24]))
            elif cmd == 0xd:
                no = U32.unpack_from(lc, o + 8)[0]
                r['id'] = (lc[o + no:o + sz].split(b'\0')[0].decode(), lc[o + 12:o + 24])
            elif cmd == 0x80000033:
                r['trie'] = struct.unpack_from('<II', lc, o + 8)
            elif cmd in (0x22, 0x80000022) and not r['trie']:
                eo, es = struct.unpack_from('<II', lc, o + 40)
                if es:
                    r['trie'] = (eo, es)
            elif cmd == 0x26:
                r['fstarts'] = struct.unpack_from('<II', lc, o + 8)
            elif cmd == 0x1b:
                r['uuid'] = lc[o + 8:o + 24]
            elif cmd == 0x32 and not r['build']:
                r['build'] = lc[o:o + sz]
            elif cmd == 0x2a:
                r['srcver'] = lc[o:o + sz]
            o += sz
        return r

    def linkedit_bytes(self, mo, off, size):
        le = [s for s in mo['segs'] if s['name'] == '__LINKEDIT'][0]
        return self.read(le['vmaddr'] + (off - le['fileoff']), size)

    def find_image(self, suffix):
        hits = [(a, p) for a, p in self.images if p.endswith(suffix)]
        if len(hits) != 1:
            raise SystemExit('%d images end with %s' % (len(hits), suffix))
        return hits[0]

    def owner(self, addr):
        """(image_addr, path, segment name) owning addr, or None."""
        if self._segidx is None:
            idx = []
            for a, p in self.images:
                try:
                    mo = self.macho(a)
                except (KeyError, SystemExit):
                    continue
                for s in mo['segs']:
                    if s['name'] != '__LINKEDIT' and s['vmsize']:
                        idx.append((s['vmaddr'], s['vmaddr'] + s['vmsize'], a, p, s['name']))
            idx.sort()
            self._segidx = idx
            self._segstarts = [x[0] for x in idx]
        i = bisect.bisect_right(self._segstarts, addr) - 1
        if i >= 0 and self._segidx[i][0] <= addr < self._segidx[i][1]:
            return self._segidx[i][2:]
        return None

    def exports(self, image_addr):
        """{address: [names]} of one image's export trie (regular exports only)."""
        if image_addr in self._exports:
            return self._exports[image_addr]
        mo = self.macho(image_addr)
        out = {}
        if mo['trie'] and mo['trie'][1]:
            t = self.linkedit_bytes(mo, mo['trie'][0], mo['trie'][1])
            for name, flags, val in walk_trie(t):
                if flags & 0x8:          # re-export: no address here
                    continue
                out.setdefault(image_addr + val, []).append(name)
        self._exports[image_addr] = out
        return out


def uleb(b, o):
    v = sh = 0
    while True:
        c = b[o]; o += 1
        v |= (c & 0x7f) << sh; sh += 7
        if not c & 0x80:
            return v, o


def walk_trie(t):
    """Yield (name, flags, value) for every terminal of an export trie."""
    stack = [(0, b'')]
    seen = set()
    while stack:
        off, pre = stack.pop()
        if off in seen or off >= len(t):
            continue
        seen.add(off)
        tsz, o = uleb(t, off)
        if tsz:
            flags, p = uleb(t, o)
            if flags & 0x8:
                yield pre.decode('utf-8', 'replace'), flags, 0
            else:
                val, p = uleb(t, p)
                yield pre.decode('utf-8', 'replace'), flags, val
        o += tsz
        n = t[o]; o += 1
        for _ in range(n):
            e = t.index(b'\0', o)
            lab = t[o:e]; o = e + 1
            child, o = uleb(t, o)
            stack.append((child, pre + lab))


if __name__ == '__main__':
    import sys
    c = Cache(sys.argv[1])
    print('files', len(c.files), 'mappings', len(c.maps), 'images', len(c.images))
    a, p = c.find_image(sys.argv[2])
    mo = c.macho(a)
    print('image 0x%x %s' % (a, p))
    for s in mo['segs']:
        print('  %-14s 0x%x +0x%x  slide v%d' % (s['name'], s['vmaddr'], s['vmsize'], c.slide_version(s['vmaddr'])))
    ex = c.exports(a)
    print('exports', sum(len(v) for v in ex.values()))
