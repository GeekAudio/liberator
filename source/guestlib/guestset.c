/* guestset: build loadable arm64e copies of a set of shared-cache libraries, each at its cache address.

   macOS 27 keeps its arm64e libraries only inside the dyld shared cache. The engine runs arm64 programs on
   Intel; for a few libraries the native (Intel) copy cannot be used, because Swift values cross between the
   arm64 program and the library and the two architectures lay some of them out differently. This tool reads
   the machine's own arm64e cache and writes ordinary dylibs for the named libraries, plus one more, the glue,
   that holds the outside pieces the set reaches (call-stub islands, Objective-C message stubs, selector and
   protocol pages of libobjc, shared pointer slots). Every image keeps its cache address (the engine loads the
   set with slide 0), so position-relative references inside and between the set stay valid.

   Nothing from the cache is shipped: the output is built on the machine that runs it, from its own cache.

   usage: guestset <cache main file> <list of image paths> <output dir> [--report-only]
          guestset --cache-uuid <cache main file>
*/
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

typedef uint64_t u64; typedef int64_t i64; typedef uint32_t u32; typedef int32_t i32;
typedef uint16_t u16; typedef uint8_t u8;

#define PG 0x1000ull
#define MASK48 ((1ull << 48) - 1)
static const char *GLUE = "/System/Library/PrivateFrameworks/A2XCacheGlue.framework/Versions/A/A2XCacheGlue";

static void die(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fputs("guestset: ", stderr); vfprintf(stderr, fmt, ap); fputc('\n', stderr);
    va_end(ap); exit(2);
}
static void *xrealloc(void *p, size_t n) { p = realloc(p, n ? n : 1); if (!p) die("out of memory"); return p; }
static void *xcalloc(size_t n, size_t s) { void *p = calloc(n ? n : 1, s ? s : 1); if (!p) die("out of memory"); return p; }
static char *xstrdup(const char *s) { char *p = strdup(s); if (!p) die("out of memory"); return p; }

#define VEC(T) struct { T *v; size_t n, cap; }
#define PUSH(vec, x) do { if ((vec).n == (vec).cap) { (vec).cap = (vec).cap ? (vec).cap * 2 : 16; \
    (vec).v = xrealloc((vec).v, (vec).cap * sizeof *(vec).v); } (vec).v[(vec).n++] = (x); } while (0)

static u32 rd32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u64 rd64(const u8 *p) { u64 v; memcpy(&v, p, 8); return v; }
static u16 rd16(const u8 *p) { u16 v; memcpy(&v, p, 2); return v; }
static void wr32(u8 *p, u32 v) { memcpy(p, &v, 4); }
static void wr64(u8 *p, u64 v) { memcpy(p, &v, 8); }

/* ---- an insertion-ordered map u64 -> u64 (a later put keeps the key's first position) ---------------- */
typedef struct { u64 *k, *val; size_t n, cap; u32 *tab; size_t tcap; } omap;
static size_t oh(u64 k) { k ^= k >> 33; k *= 0xff51afd7ed558ccdull; k ^= k >> 33; k *= 0xc4ceb9fe1a85ec53ull; k ^= k >> 33; return (size_t)k; }
static void om_grow(omap *m) {
    size_t nc = m->tcap ? m->tcap * 2 : 64;
    u32 *t = xcalloc(nc, sizeof *t);
    for (size_t i = 0; i < m->n; i++) {
        size_t h = oh(m->k[i]) & (nc - 1);
        while (t[h]) h = (h + 1) & (nc - 1);
        t[h] = (u32)(i + 1);
    }
    free(m->tab); m->tab = t; m->tcap = nc;
}
static long om_find(const omap *m, u64 k) {
    if (!m->tcap) return -1;
    size_t h = oh(k) & (m->tcap - 1);
    while (m->tab[h]) { if (m->k[m->tab[h] - 1] == k) return (long)m->tab[h] - 1; h = (h + 1) & (m->tcap - 1); }
    return -1;
}
static int om_has(const omap *m, u64 k) { return om_find(m, k) >= 0; }
static size_t om_put(omap *m, u64 k, u64 v) {
    long i = om_find(m, k);
    if (i >= 0) { m->val[i] = v; return (size_t)i; }
    if ((m->n + 1) * 2 > m->tcap) om_grow(m);
    if (m->n == m->cap) { m->cap = m->cap ? m->cap * 2 : 16; m->k = xrealloc(m->k, m->cap * 8); m->val = xrealloc(m->val, m->cap * 8); }
    m->k[m->n] = k; m->val[m->n] = v;
    size_t h = oh(k) & (m->tcap - 1);
    while (m->tab[h]) h = (h + 1) & (m->tcap - 1);
    m->tab[h] = (u32)(m->n + 1);
    return m->n++;
}
static void om_free(omap *m) { free(m->k); free(m->val); free(m->tab); memset(m, 0, sizeof *m); }
static int cmp_u64(const void *a, const void *b) { u64 x = *(const u64 *)a, y = *(const u64 *)b; return x < y ? -1 : x > y; }

/* ---- ranges: sorted [lo, hi) with a tag, equal starts kept in insertion order --------------------------- */
typedef struct { u64 lo, hi; long tag; size_t seq; } rng;
typedef struct { rng *r; size_t n, cap; } Ranges;
static void rg_add(Ranges *R, u64 lo, u64 hi, long tag) {
    if (R->n == R->cap) { R->cap = R->cap ? R->cap * 2 : 64; R->r = xrealloc(R->r, R->cap * sizeof *R->r); }
    R->r[R->n] = (rng){lo, hi, tag, R->n}; R->n++;
}
static int cmp_rng(const void *a, const void *b) {
    const rng *x = a, *y = b;
    if (x->lo != y->lo) return x->lo < y->lo ? -1 : 1;
    return x->seq < y->seq ? -1 : x->seq > y->seq;
}
static void rg_sort(Ranges *R) { qsort(R->r, R->n, sizeof *R->r, cmp_rng); }
static long rg_bisect_right(const Ranges *R, u64 a) {       /* number of ranges with lo <= a */
    size_t lo = 0, hi = R->n;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (a < R->r[m].lo) hi = m; else lo = m + 1; }
    return (long)lo;
}
static const rng *rg_find(const Ranges *R, u64 a) {
    long i = rg_bisect_right(R, a) - 1;
    if (i >= 0 && a < R->r[i].hi) return &R->r[i];
    return NULL;
}
static int rg_hits(const Ranges *R, u64 lo, u64 hi) {
    long i = rg_bisect_right(R, hi) - 1;
    while (i >= 0 && R->r[i].hi > lo) { if (R->r[i].lo < hi) return 1; i--; }
    return 0;
}

/* ---- the cache ------------------------------------------------------------------------------------------ */
typedef struct { u64 addr, size, fileoff; int fi; u64 slide_off, slide_size; } cmap;
typedef struct { u64 addr; char *path; } cimage;
typedef struct { char name[17]; u64 addr, size; u32 align, flags, r1, r2; int has_align; } csect;
typedef struct { char name[17]; u64 vmaddr, vmsize, fileoff, filesize; u32 maxp, initp, flags; csect *sects; u32 nsect; } cseg;
typedef struct { u32 cmd; char *name; u8 ver[12]; } cdylib;
typedef struct {
    int ok; cseg *segs; u32 nseg; cdylib *dylibs; u32 ndylib;
    int has_trie; u32 trie_off, trie_size; int has_fs; u32 fs_off, fs_size;
    int has_uuid; u8 uuid[16]; char *idname; u8 idver[12];
    const u8 *build; u32 build_len; const u8 *srcver; u32 srcver_len;
} cmacho;
typedef struct { u64 addr; char *name; u32 seq; } cexport;
typedef struct { cexport *e; size_t n; u64 *keys; size_t nkeys; omap first; /* addr -> first index in e (sorted by addr) */ } cexports;
typedef struct { u64 start, end, img; const char *path; const char *seg; } ownent;
typedef struct { u64 base; u32 n; u64 *slot, *tgt; u8 *bits; u32 psz; } ppage;

static struct {
    VEC(const u8 *) files; VEC(size_t) fsizes;
    cmap *maps; size_t nmaps;
    cimage *images; size_t nimages;
    omap macho_of;  VEC(cmacho *) machos;
    omap exp_of;    VEC(cexports *) exps;
    ownent *own; size_t nown; int own_built;
    omap pp_of;     VEC(ppage *) pps;
} C;

static const cmap *c_mapping(u64 a) {
    size_t lo = 0, hi = C.nmaps;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (a < C.maps[m].addr) hi = m; else lo = m + 1; }
    if (!lo) return NULL;
    const cmap *m = &C.maps[lo - 1];
    return (m->addr <= a && a < m->addr + m->size) ? m : NULL;
}
static const u8 *c_try(u64 a, u64 n) {
    const cmap *m = c_mapping(a);
    if (!m || a + n > m->addr + m->size) return NULL;
    return C.files.v[m->fi] + m->fileoff + (a - m->addr);
}
static const u8 *c_read(u64 a, u64 n) {
    const u8 *p = c_try(a, n);
    if (!p) die("unmapped 0x%llx+%llu", (unsigned long long)a, (unsigned long long)n);
    return p;
}
static u32 c_u32(u64 a) { return rd32(c_read(a, 4)); }

static int cmp_cmap(const void *a, const void *b) {
    const cmap *x = a, *y = b;
    if (x->addr != y->addr) return x->addr < y->addr ? -1 : 1;
    if (x->size != y->size) return x->size < y->size ? -1 : 1;
    return 0;
}
static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void c_open(const char *main_path) {
    VEC(char *) paths = {0};
    PUSH(paths, xstrdup(main_path));
    char pat[2048]; snprintf(pat, sizeof pat, "%s.*", main_path);
    glob_t g; memset(&g, 0, sizeof g);
    if (glob(pat, 0, NULL, &g) == 0) {
        char **list = xcalloc(g.gl_pathc, sizeof *list); size_t nl = 0;
        for (size_t i = 0; i < g.gl_pathc; i++) {
            const char *dot = strrchr(g.gl_pathv[i], '.');
            if (!strcmp(dot + 1, "symbols") || !strcmp(dot + 1, "map") || !strcmp(dot + 1, "atlas")) continue;
            list[nl++] = xstrdup(g.gl_pathv[i]);
        }
        qsort(list, nl, sizeof *list, cmp_str);
        for (size_t i = 0; i < nl; i++) PUSH(paths, list[i]);
        free(list); globfree(&g);
    }
    VEC(cmap) maps = {0};
    for (size_t pi = 0; pi < paths.n; pi++) {
        int fd = open(paths.v[pi], O_RDONLY);
        if (fd < 0) die("cannot open %s: %s", paths.v[pi], strerror(errno));
        struct stat st; if (fstat(fd, &st)) die("stat %s", paths.v[pi]);
        const u8 *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (m == MAP_FAILED) die("mmap %s", paths.v[pi]);
        close(fd);
        int fi = (int)C.files.n;
        PUSH(C.files, m); PUSH(C.fsizes, (size_t)st.st_size);
        if (memcmp(m, "dyld", 4)) die("not a dyld cache: %s", paths.v[pi]);
        u32 moff = rd32(m + 0x10), mcnt = rd32(m + 0x14), soff = rd32(m + 0x138), scnt = rd32(m + 0x13c);
        if (soff && scnt && soff < moff + 0x400) {
            for (u32 i = 0; i < scnt; i++) {
                const u8 *e = m + soff + 56 * i;
                PUSH(maps, ((cmap){rd64(e), rd64(e + 8), rd64(e + 16), fi, rd64(e + 24), rd64(e + 32)}));
            }
        } else {
            for (u32 i = 0; i < mcnt; i++) {
                const u8 *e = m + moff + 32 * i;
                PUSH(maps, ((cmap){rd64(e), rd64(e + 8), rd64(e + 16), fi, 0, 0}));
            }
        }
    }
    qsort(maps.v, maps.n, sizeof *maps.v, cmp_cmap);
    C.maps = maps.v; C.nmaps = maps.n;
    const u8 *mn = C.files.v[0];
    u32 ioff = rd32(mn + 0x1c0), icnt = rd32(mn + 0x1c4);
    if (!icnt) { ioff = rd32(mn + 0x18); icnt = rd32(mn + 0x1c); }
    C.images = xcalloc(icnt, sizeof *C.images); C.nimages = icnt;
    for (u32 i = 0; i < icnt; i++) {
        const u8 *e = mn + ioff + 32 * i;
        C.images[i].addr = rd64(e);
        C.images[i].path = xstrdup((const char *)mn + rd32(e + 24));
    }
}

/* pointer slots of the slide-info page holding addr, in chain order */
static const ppage *c_page_pointers(u64 page_addr) {
    static const ppage empty;
    const cmap *m = c_mapping(page_addr);
    if (!m || !m->slide_off || !m->slide_size) return &empty;
    const u8 *f = C.files.v[m->fi];
    const u8 *si = f + m->slide_off;
    u32 ver = rd32(si), psz = rd32(si + 4), cnt = rd32(si + 8);
    if (ver != 3 && ver != 5) {
        if (ver == 2) die("slide info version 2 is not handled");
        return &empty;
    }
    u64 vadd = rd64(si + 16); const u8 *starts = si + 24;
    u64 idx = (page_addr - m->addr) / psz;
    if (idx >= cnt) return &empty;
    u64 base = m->addr + idx * psz;
    long hit = om_find(&C.pp_of, base);
    if (hit >= 0) return C.pps.v[C.pp_of.val[hit]];
    ppage *P = xcalloc(1, sizeof *P);
    P->base = base; P->psz = psz;
    u16 st = rd16(starts + 2 * idx);
    if (st != 0xFFFF) {
        const u8 *fo = f + m->fileoff + idx * psz;
        u64 off = st; size_t cap = 0;
        P->bits = xcalloc(psz / 64 + 1, 1);
        for (;;) {
            if (off + 8 > psz) break;
            u64 raw = rd64(fo + off), auth = raw >> 63, tgt, nxt;
            if (ver == 5) {
                nxt = (raw >> 52) & 0x7ff;
                tgt = vadd + (raw & ((1ull << 34) - 1));
                if (!auth) tgt |= ((raw >> 34) & 0xff) << 56;
            } else {
                nxt = (raw >> 51) & 0x7ff;
                if (auth) tgt = vadd + (raw & 0xffffffffull);
                else { u64 v51 = raw & ((1ull << 51) - 1); tgt = ((v51 & 0x0007F80000000000ull) << 13) | (v51 & 0x7FFFFFFFFFFull); }
            }
            if (P->n == cap) { cap = cap ? cap * 2 : 64; P->slot = xrealloc(P->slot, cap * 8); P->tgt = xrealloc(P->tgt, cap * 8); }
            P->slot[P->n] = base + off; P->tgt[P->n] = tgt; P->n++;
            P->bits[(off >> 3) >> 3] |= (u8)(1u << ((off >> 3) & 7));
            if (!nxt) break;
            off += nxt * 8;
        }
    }
    PUSH(C.pps, P);
    om_put(&C.pp_of, base, C.pps.n - 1);
    return P;
}
/* the target held in slot s (1) or nothing (0); a slot listed twice keeps the last value, as a dict would */
static int pp_get(const ppage *P, u64 s, u64 *tgt) {
    if (!P->n || s < P->base || s >= P->base + P->psz) return 0;
    u64 off = s - P->base;
    if (!(P->bits[(off >> 3) >> 3] & (1u << ((off >> 3) & 7)))) return 0;
    int found = 0;
    for (u32 i = 0; i < P->n; i++) if (P->slot[i] == s) { if (tgt) *tgt = P->tgt[i]; found = 1; }
    return found;
}
static int c_is_slot(u64 a) { return pp_get(c_page_pointers(a & ~0xfffull), a, NULL); }

static cmacho *c_macho(u64 addr) {
    long hit = om_find(&C.macho_of, addr);
    if (hit >= 0) return C.machos.v[C.macho_of.val[hit]];
    cmacho *r = xcalloc(1, sizeof *r);
    PUSH(C.machos, r); om_put(&C.macho_of, addr, C.machos.n - 1);
    const u8 *h = c_try(addr, 32);
    if (!h || rd32(h) != 0xfeedfacf) return r;
    u32 ncmds = rd32(h + 16), szcmds = rd32(h + 20);
    const u8 *lc = c_try(addr + 32, szcmds);
    if (!lc) return r;
    VEC(cseg) segs = {0}; VEC(cdylib) dl = {0};
    u32 o = 0;
    for (u32 c = 0; c < ncmds; c++) {
        u32 cmd = rd32(lc + o), sz = rd32(lc + o + 4);
        if (cmd == 0x19) {
            cseg s; memset(&s, 0, sizeof s);
            memcpy(s.name, lc + o + 8, 16);
            s.vmaddr = rd64(lc + o + 24); s.vmsize = rd64(lc + o + 32); s.fileoff = rd64(lc + o + 40); s.filesize = rd64(lc + o + 48);
            s.maxp = rd32(lc + o + 56); s.initp = rd32(lc + o + 60); s.nsect = rd32(lc + o + 64); s.flags = rd32(lc + o + 68);
            s.sects = xcalloc(s.nsect, sizeof *s.sects);
            for (u32 k = 0; k < s.nsect; k++) {
                const u8 *x = lc + o + 72 + 80 * k;
                csect *q = &s.sects[k];
                memcpy(q->name, x, 16);
                q->addr = rd64(x + 32); q->size = rd64(x + 40); q->align = rd32(x + 52); q->flags = rd32(x + 64);
                q->r1 = rd32(x + 68); q->r2 = rd32(x + 72); q->has_align = 1;
            }
            PUSH(segs, s);
        } else if (cmd == 0xc || cmd == 0x80000018 || cmd == 0x8000001f || cmd == 0x80000023) {
            cdylib d; d.cmd = cmd; u32 no = rd32(lc + o + 8);
            d.name = strndup((const char *)lc + o + no, sz - no); memcpy(d.ver, lc + o + 12, 12);
            PUSH(dl, d);
        } else if (cmd == 0xd) {
            u32 no = rd32(lc + o + 8);
            r->idname = strndup((const char *)lc + o + no, sz - no); memcpy(r->idver, lc + o + 12, 12);
        } else if (cmd == 0x80000033) {
            r->has_trie = 1; r->trie_off = rd32(lc + o + 8); r->trie_size = rd32(lc + o + 12);
        } else if ((cmd == 0x22 || cmd == 0x80000022) && !r->has_trie) {
            u32 eo = rd32(lc + o + 40), es = rd32(lc + o + 44);
            if (es) { r->has_trie = 1; r->trie_off = eo; r->trie_size = es; }
        } else if (cmd == 0x26) {
            r->has_fs = 1; r->fs_off = rd32(lc + o + 8); r->fs_size = rd32(lc + o + 12);
        } else if (cmd == 0x1b) {
            r->has_uuid = 1; memcpy(r->uuid, lc + o + 8, 16);
        } else if (cmd == 0x32 && !r->build) {
            r->build = lc + o; r->build_len = sz;
        } else if (cmd == 0x2a) {
            r->srcver = lc + o; r->srcver_len = sz;
        }
        o += sz;
    }
    r->segs = segs.v; r->nseg = (u32)segs.n; r->dylibs = dl.v; r->ndylib = (u32)dl.n; r->ok = 1;
    return r;
}
static const u8 *c_linkedit(const cmacho *mo, u32 off, u32 size) {
    for (u32 i = 0; i < mo->nseg; i++)
        if (!strcmp(mo->segs[i].name, "__LINKEDIT"))
            return c_read(mo->segs[i].vmaddr + (off - mo->segs[i].fileoff), size);
    die("no __LINKEDIT");
    return NULL;
}
static u64 find_image(const char *suffix, const char **path) {
    size_t sl = strlen(suffix); int hits = 0; u64 a = 0;
    for (size_t i = 0; i < C.nimages; i++) {
        size_t pl = strlen(C.images[i].path);
        if (pl >= sl && !strcmp(C.images[i].path + pl - sl, suffix)) { hits++; a = C.images[i].addr; *path = C.images[i].path; }
    }
    if (hits != 1) die("%d images end with %s", hits, suffix);
    return a;
}

static int cmp_own(const void *a, const void *b) {
    const ownent *x = a, *y = b; int c;
    if (x->start != y->start) return x->start < y->start ? -1 : 1;
    if (x->end != y->end) return x->end < y->end ? -1 : 1;
    if (x->img != y->img) return x->img < y->img ? -1 : 1;
    if ((c = strcmp(x->path, y->path))) return c;
    return strcmp(x->seg, y->seg);
}
static const ownent *c_owner(u64 a) {
    if (!C.own_built) {
        VEC(ownent) v = {0};
        for (size_t i = 0; i < C.nimages; i++) {
            cmacho *mo = c_macho(C.images[i].addr);
            if (!mo->ok) continue;
            for (u32 k = 0; k < mo->nseg; k++) {
                cseg *s = &mo->segs[k];
                if (strcmp(s->name, "__LINKEDIT") && s->vmsize)
                    PUSH(v, ((ownent){s->vmaddr, s->vmaddr + s->vmsize, C.images[i].addr, C.images[i].path, s->name}));
            }
        }
        qsort(v.v, v.n, sizeof *v.v, cmp_own);
        C.own = v.v; C.nown = v.n; C.own_built = 1;
    }
    size_t lo = 0, hi = C.nown;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (a < C.own[m].start) hi = m; else lo = m + 1; }
    if (lo && C.own[lo - 1].start <= a && a < C.own[lo - 1].end) return &C.own[lo - 1];
    return NULL;
}

static u64 uleb(const u8 *b, size_t n, size_t *o) {
    u64 v = 0; unsigned sh = 0;
    for (;;) {
        if (*o >= n) die("export trie runs off its end");
        u8 c = b[(*o)++];
        if (sh < 64) v |= (u64)(c & 0x7f) << sh;
        sh += 7;
        if (!(c & 0x80)) return v;
    }
}
static int cmp_export(const void *a, const void *b) {
    const cexport *x = a, *y = b;
    if (x->addr != y->addr) return x->addr < y->addr ? -1 : 1;
    return x->seq < y->seq ? -1 : x->seq > y->seq;
}
/* regular exports of one image, sorted by address; seq keeps the walk order of names at one address */
static cexports *c_exports(u64 img) {
    long hit = om_find(&C.exp_of, img);
    if (hit >= 0) return C.exps.v[C.exp_of.val[hit]];
    cexports *X = xcalloc(1, sizeof *X);
    PUSH(C.exps, X); om_put(&C.exp_of, img, C.exps.n - 1);
    cmacho *mo = c_macho(img);
    if (!mo->ok) die("no Mach-O header at 0x%llx", (unsigned long long)img);
    if (!mo->has_trie || !mo->trie_size) return X;
    const u8 *t = c_linkedit(mo, mo->trie_off, mo->trie_size); size_t tn = mo->trie_size;
    typedef struct { size_t off; char *pre; size_t plen; } fr;
    VEC(fr) stack = {0}; omap seen = {0}; VEC(cexport) out = {0}; u32 seq = 0;
    PUSH(stack, ((fr){0, xstrdup(""), 0}));
    while (stack.n) {
        fr f = stack.v[--stack.n];
        if (om_has(&seen, f.off) || f.off >= tn) { free(f.pre); continue; }
        om_put(&seen, f.off, 1);
        size_t o = f.off;
        u64 tsz = uleb(t, tn, &o);
        if (tsz) {
            size_t p = o; u64 flags = uleb(t, tn, &p);
            if (!(flags & 0x8)) {
                u64 val = uleb(t, tn, &p);
                PUSH(out, ((cexport){img + val, xstrdup(f.pre), seq++}));
            }
        }
        o += tsz;
        if (o >= tn) die("export trie runs off its end");
        u8 nchild = t[o++];
        for (u8 i = 0; i < nchild; i++) {
            const u8 *e = memchr(t + o, 0, tn - o);
            if (!e) die("export trie label runs off its end");
            size_t ll = (size_t)(e - (t + o));
            char *np = xcalloc(f.plen + ll + 1, 1);
            memcpy(np, f.pre, f.plen); memcpy(np + f.plen, t + o, ll);
            o += ll + 1;
            u64 child = uleb(t, tn, &o);
            PUSH(stack, ((fr){(size_t)child, np, f.plen + ll}));
        }
        free(f.pre);
    }
    free(stack.v); om_free(&seen);
    qsort(out.v, out.n, sizeof *out.v, cmp_export);
    X->e = out.v; X->n = out.n;
    X->keys = xcalloc(out.n, 8);
    for (size_t i = 0; i < out.n; i++) {
        if (!i || out.v[i].addr != out.v[i - 1].addr) { X->keys[X->nkeys++] = out.v[i].addr; om_put(&X->first, out.v[i].addr, i); }
    }
    return X;
}

/* ---- one image of the set ------------------------------------------------------------------------------- */
typedef struct { u64 adrp_pc, add_pc; u32 w; u64 a; } newref;
typedef struct {
    u64 base; const char *path; cmacho *mo;
    cseg **segs; u32 nseg; cseg *text;
    omap ptrs;        /* slot -> target (cache form) */
    omap need_slots;  /* outside slot -> 1 */
    VEC(newref) newslots;
    omap calls;       /* target -> first call site, in first-seen order */
    size_t notes;
} Builder;

static i64 sx(u64 v, int bits) { return (v & (1ull << (bits - 1))) ? (i64)v - (i64)(1ull << bits) : (i64)v; }
static u64 adrp_page(u64 pc, u32 w) { return (u64)((i64)(pc & ~0xfffull) + (sx(((u64)((w >> 5) & 0x7ffff) << 2) | ((w >> 29) & 3), 21) << 12)); }

static cseg *b_in_image(Builder *b, u64 a, u64 n) {
    for (u32 i = 0; i < b->nseg; i++) if (b->segs[i]->vmaddr <= a && a + n <= b->segs[i]->vmaddr + b->segs[i]->vmsize) return b->segs[i];
    return NULL;
}
static int b_page_touches(Builder *b, u64 page) {
    for (u32 i = 0; i < b->nseg; i++) if (b->segs[i]->vmaddr < page + PG && page < b->segs[i]->vmaddr + b->segs[i]->vmsize) return 1;
    return 0;
}
static void b_init(Builder *b, const char *suffix) {
    memset(b, 0, sizeof *b);
    b->base = find_image(suffix, &b->path);
    b->mo = c_macho(b->base);
    if (!b->mo->ok) die("no Mach-O header at 0x%llx", (unsigned long long)b->base);
    b->segs = xcalloc(b->mo->nseg, sizeof *b->segs);
    for (u32 i = 0; i < b->mo->nseg; i++)
        if (strcmp(b->mo->segs[i].name, "__LINKEDIT")) b->segs[b->nseg++] = &b->mo->segs[i];
    for (u32 i = 0; i < b->nseg && !b->text; i++) if (!strcmp(b->segs[i]->name, "__TEXT")) b->text = b->segs[i];
    if (!b->text) die("%s has no __TEXT", suffix);
}
static void b_collect_image_pointers(Builder *b) {
    for (u32 i = 0; i < b->nseg; i++) {
        cseg *s = b->segs[i];
        if (!strcmp(s->name, "__TEXT")) continue;
        for (u64 a = s->vmaddr & ~0xfffull; a < s->vmaddr + s->vmsize; a += PG) {
            const ppage *P = c_page_pointers(a);
            for (u32 j = 0; j < P->n; j++)
                if (s->vmaddr <= P->slot[j] && P->slot[j] < s->vmaddr + s->vmsize) om_put(&b->ptrs, P->slot[j], P->tgt[j]);
        }
    }
}
/* 1 = through a slot, 2 = straight to a function; 0 = not a stub */
static int decode_stub(u64 s, u64 *a) {
    const u8 *p = c_read(s, 16);
    u32 w0 = rd32(p), w1 = rd32(p + 4), w2 = rd32(p + 8), w3 = rd32(p + 12);
    if ((w0 & 0x9f000000) != 0x90000000) return 0;
    u32 rd = w0 & 31; u64 page = adrp_page(s, w0);
    if ((w1 & 0xffc00000) == 0x91000000 && ((w1 >> 5) & 31) == rd && (w1 & 31) == rd) {
        *a = page + ((w1 >> 10) & 0xfff);
        if (w2 == (0xf9400000 | (rd << 5) | 16) && (w3 & 0xfffffc1f) == 0xd71f0800) return 1;
        if ((w2 & 0xfffffc1f) == 0xd61f0000 && ((w2 >> 5) & 31) == rd) return 2;
        if (w2 == (0xf9400000 | (rd << 5) | 16)) return 1;
    }
    if ((w1 & 0xffc00000) == 0xf9400000 && ((w1 >> 5) & 31) == rd) { *a = page + ((u64)((w1 >> 10) & 0xfff) << 3); return 1; }
    return 0;
}
static void b_pair_adrp(Builder *b, const u8 *words, size_t nw, size_t i, u64 base, u32 rd, u64 page) {
    int used = 0;
    size_t lim = i + 16 < nw ? i + 16 : nw;
    for (size_t j = i + 1; j < lim; j++) {
        u32 w = rd32(words + 4 * j); u64 pc = base + 4 * j;
        if ((w & 0xff800000) == 0x91000000 && ((w >> 5) & 31) == rd) {
            u64 a = page + ((u64)((w >> 10) & 0xfff) << (((w >> 22) & 1) ? 12 : 0));
            used = 1;
            if (!b_in_image(b, a, 1)) {
                if (a % 8 == 0 && c_is_slot(a) && !c_owner(a)) om_put(&b->need_slots, a, 1);
                else PUSH(b->newslots, ((newref){base + 4 * i, pc, w, a}));
            }
            if ((w & 31) == rd) return;
            continue;
        }
        if ((w & 0x3b000000) == 0x39000000 && ((w >> 5) & 31) == rd) {
            u32 size = (w >> 30) & 3, vec = (w >> 26) & 1, opc = (w >> 22) & 3;
            u32 scale = (vec && opc >= 2) ? 4 : size;
            u64 a = page + ((u64)((w >> 10) & 0xfff) << scale);
            used = 1;
            if (!b_in_image(b, a, 1)) {
                if (size == 3 && !vec && opc == 1 && c_is_slot(a)) om_put(&b->need_slots, a, 1);
                else b->notes++;
            }
            if (!vec && opc == 1 && (w & 31) == rd) return;
            continue;
        }
        u32 op = w & 0x7c000000;
        if (op == 0x14000000 || (w & 0xfe000000) == 0xd6000000 || (w & 0x7e000000) == 0x34000000 ||
            (w & 0x7e000000) == 0x36000000 || (w & 0xff000010) == 0x54000000) break;
        u32 cls = w & 0x1f000000;
        if ((w & 31) == rd && (cls == 0x0a000000 || cls == 0x0b000000 || cls == 0x11000000 || cls == 0x12000000 ||
                               cls == 0x10000000 || cls == 0x1a000000 || cls == 0x1b000000 || cls == 0x13000000)) break;
    }
    if (!used && !b_in_image(b, page, 1) && !b_page_touches(b, page)) b->notes++;
}
static void b_scan_code(Builder *b) {
    cseg *t = b->text;
    for (u32 si = 0; si < t->nsect; si++) {
        csect *sec = &t->sects[si];
        if (!(sec->flags & 0x80000400)) continue;
        const u8 *data = c_read(sec->addr, sec->size);
        size_t n = sec->size / 4;
        for (size_t i = 0; i < n; i++) {
            u32 w = rd32(data + 4 * i); u64 pc = sec->addr + 4 * i;
            if ((w & 0x7c000000) == 0x14000000) {
                u64 tgt = (u64)((i64)pc + sx(w & 0x3ffffff, 26) * 4);
                if (!(t->vmaddr <= tgt && tgt < t->vmaddr + t->vmsize) && !om_has(&b->calls, tgt)) om_put(&b->calls, tgt, pc);
            } else if ((w & 0x9f000000) == 0x90000000) {
                b_pair_adrp(b, data, n, i, sec->addr, w & 31, adrp_page(pc, w));
            }
        }
    }
    /* outside stubs: the slots they load must be carried */
    u64 *keys = xcalloc(b->calls.n, 8); memcpy(keys, b->calls.k, b->calls.n * 8);
    qsort(keys, b->calls.n, 8, cmp_u64);
    for (size_t i = 0; i < b->calls.n; i++) {
        u64 a; int kind = decode_stub(keys[i], &a);
        if (!kind) { b->notes++; continue; }
        if (kind == 1 && !b_in_image(b, a, 8)) om_put(&b->need_slots, a, 1);
    }
    free(keys);
}
static void b_scan_relative(Builder *b) {
    cseg *t = b->text;
    for (u32 si = 0; si < t->nsect; si++) {
        csect *sec = &t->sects[si];
        if ((sec->flags & 0x80000400) || !strcmp(sec->name, "__unwind_info") || !strcmp(sec->name, "__eh_frame") ||
            !strcmp(sec->name, "__cstring")) continue;
        const u8 *data = c_read(sec->addr, sec->size);
        if (sec->size < 4) continue;
        for (u64 o = 0; o + 4 <= sec->size; o++) {
            i32 v = (i32)rd32(data + o);
            if (!v) continue;
            i64 pv = (i64)(sec->addr + o) + v;
            u64 cand[2] = {(u64)(pv & ~1ll), (u64)(pv & ~3ll)};
            for (int c = 0; c < 2; c++) {
                u64 a = cand[c];
                if (a % 8 == 0 && !b_in_image(b, a, 8) && c_is_slot(a) && !c_owner(a)) { om_put(&b->need_slots, a, 1); break; }
            }
        }
    }
}

/* name for an address in another image: exact export, or the nearest export below it in the same segment */
typedef struct { const char *name; i64 add; int exact; } symres;
static int name_better(const char *a, const char *b) {         /* sort key ($ld$ last, shorter, then by text) */
    int la = !strncmp(a, "$ld$", 4), lb = !strncmp(b, "$ld$", 4);
    if (la != lb) return la < lb;
    size_t na = strlen(a), nb = strlen(b);
    if (na != nb) return na < nb;
    return strcmp(a, b) < 0;
}
static symres symbol_for(u64 tgt) {
    u64 t = tgt & MASK48;
    symres r = {NULL, 0, 0};
    const ownent *own = c_owner(t);
    if (!own) return r;
    cexports *X = c_exports(own->img);
    long f = om_find(&X->first, t);
    if (f >= 0) {
        size_t i = X->first.val[f]; const char *best = X->e[i].name;
        for (size_t j = i + 1; j < X->n && X->e[j].addr == t; j++) if (name_better(X->e[j].name, best)) best = X->e[j].name;
        r.name = best; r.exact = 1; return r;
    }
    size_t lo = 0, hi = X->nkeys;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (t < X->keys[m]) hi = m; else lo = m + 1; }
    if (lo) {
        u64 k = X->keys[lo - 1];
        const ownent *o2 = c_owner(k);
        if (t - k < 0x10000 && o2 && !strcmp(o2->seg, own->seg)) {
            size_t i = X->first.val[om_find(&X->first, k)]; const char *best = X->e[i].name;
            for (size_t j = i + 1; j < X->n && X->e[j].addr == k; j++) if (strlen(X->e[j].name) < strlen(best)) best = X->e[j].name;
            r.name = best; r.add = (i64)(t - k); r.exact = 0; return r;
        }
    }
    return r;
}

/* ---- the set ------------------------------------------------------------------------------------------- */
typedef struct { char kind; u64 val; const char *name; i64 add; } fixup;    /* kind 0 none, 'r' rebase, 'b' bind */
typedef struct { char kind; u64 a; } nskey;                                 /* 't' target address, 'b' _objc_msgSend */
typedef struct { int is_slot; u64 v; } qent;

typedef struct {
    Builder *b; size_t nb;
    Ranges segs;
    u64 ro_lo, ro_hi, rw_lo, rw_hi, relbase;
    size_t notes;
    omap code_pages; VEC(u8 *) code_buf;
    omap data_pages; VEC(u8 *) data_buf;
    omap whole_pages;
    omap gslots; VEC(fixup) gfix;      /* slot -> index into gfix (kind 0 = None) */
    VEC(nskey) newslots; omap newslot_t; long newslot_ms;
    omap selref_of; VEC(u64) sel_list;
    omap *img_patch; omap *img_fix; VEC(fixup) ifix;
    omap msgsend_bodies;
    u64 ml_lo, ml_hi; int ml_any;
    VEC(qent) queue;
    u64 SELREF0, SLOT0, RELSEL, LE0, HDR;
    VEC(fixup) newslot_fix;
} SetB;

static int in_set(SetB *S, u64 a) { return rg_find(&S->segs, a) != NULL; }
static int objc_seg(SetB *S, u64 a) {
    if (S->ro_lo <= a && a < S->ro_hi) return 1;
    if (S->rw_lo <= a && a < S->rw_hi) return 2;
    return 0;
}
static u8 *page_of(omap *m, void *bufvec, u64 p) {
    VEC(u8 *) *bv = bufvec;
    long i = om_find(m, p);
    return i >= 0 ? bv->v[m->val[i]] : NULL;
}
static void carry_ro(SetB *S, u64 a) {
    u64 p = a & ~0xfffull;
    for (;;) {
        u8 *d = page_of(&S->data_pages, &S->data_buf, p);
        if (!d) {
            d = xcalloc(PG, 1); memcpy(d, c_read(p, PG), PG);
            PUSH(S->data_buf, d); om_put(&S->data_pages, p, S->data_buf.n - 1);
            om_put(&S->whole_pages, p, 1);
            PUSH(S->queue, ((qent){0, p}));
        }
        u64 st = a >= p ? a - p : 0;
        if (st < PG && memchr(d + st, 0, PG - st)) return;
        p += PG;
    }
}
static void carry_page(SetB *S, u64 p) {
    if (!om_has(&S->data_pages, p)) {
        u8 *d = xcalloc(PG, 1); memcpy(d, c_read(p, PG), PG);
        PUSH(S->data_buf, d); om_put(&S->data_pages, p, S->data_buf.n - 1);
        om_put(&S->whole_pages, p, 1);
        PUSH(S->queue, ((qent){0, p}));
    }
}
static void carry_slot(SetB *S, u64 s) {
    u64 p = s & ~0xfffull;
    if (!om_has(&S->data_pages, p)) { u8 *d = xcalloc(PG, 1); PUSH(S->data_buf, d); om_put(&S->data_pages, p, S->data_buf.n - 1); }
    if (!om_has(&S->gslots, s)) {
        PUSH(S->gfix, ((fixup){0, 0, NULL, 0}));
        om_put(&S->gslots, s, S->gfix.n - 1);
        PUSH(S->queue, ((qent){1, s}));
    }
}
static fixup classify(SetB *S, u64 tgt) {
    fixup none = {0, 0, NULL, 0};
    u64 t = tgt & MASK48;
    if (!t) return none;
    if (in_set(S, t) || om_has(&S->code_pages, t & ~0xfffull)) return (fixup){'r', t, NULL, 0};
    int seg = objc_seg(S, t);
    if (seg) {
        symres r = symbol_for(t);
        if (r.name && r.exact) return (fixup){'b', 0, r.name, 0};
    }
    if (seg == 1) { carry_ro(S, t); return (fixup){'r', t, NULL, 0}; }
    if (seg == 2) { carry_page(S, t & ~0xfffull); carry_page(S, (t + 0x60) & ~0xfffull); return (fixup){'r', t, NULL, 0}; }
    if (!c_owner(t)) {
        if (c_is_slot(t)) { carry_slot(S, t); return (fixup){'r', t, NULL, 0}; }
        S->notes++; return none;
    }
    symres r = symbol_for(t);
    if (!r.name) { S->notes++; return none; }
    return (fixup){'b', 0, r.name, r.add};
}
static size_t newslot_t(SetB *S, u64 a) {
    long i = om_find(&S->newslot_t, a);
    if (i >= 0) return S->newslot_t.val[i];
    PUSH(S->newslots, ((nskey){'t', a}));
    om_put(&S->newslot_t, a, S->newslots.n - 1);
    return S->newslots.n - 1;
}
static size_t newslot_ms(SetB *S) {
    if (S->newslot_ms < 0) { PUSH(S->newslots, ((nskey){'b', 0})); S->newslot_ms = (long)S->newslots.n - 1; }
    return (size_t)S->newslot_ms;
}
static size_t selref(SetB *S, u64 s) {
    long i = om_find(&S->selref_of, s);
    if (i >= 0) return S->selref_of.val[i];
    carry_ro(S, s);
    PUSH(S->sel_list, s);
    om_put(&S->selref_of, s, S->sel_list.n - 1);
    return S->sel_list.n - 1;
}
static size_t selref_block(SetB *S, const u64 *strs, size_t n) {
    size_t cur = S->sel_list.n;
    if ((cur % 512) + n > 4096) {                       /* kept as built: counts slots against a byte figure */
        cur = (cur + 511) / 512 * 512;
        while (S->sel_list.n < cur) PUSH(S->sel_list, 0);
    }
    for (size_t i = 0; i < n; i++) { carry_ro(S, strs[i]); PUSH(S->sel_list, strs[i]); }
    return cur;
}
static u8 *code_page(SetB *S, u64 p) {
    u8 *d = page_of(&S->code_pages, &S->code_buf, p);
    if (!d) { d = xcalloc(PG, 1); memcpy(d, c_read(p, PG), PG); PUSH(S->code_buf, d); om_put(&S->code_pages, p, S->code_buf.n - 1); }
    return d;
}
static void put_code(SetB *S, u64 a, const u32 *w, int n) {
    for (int i = 0; i < n; i++) { u64 x = a + 4 * (u64)i; wr32(code_page(S, x & ~0xfffull) + (x & 0xfff), w[i]); }
}
static u32 enc_adrp(u64 pc, u64 target, u32 rd) {
    i64 pd = ((i64)(target & ~0xfffull) - (i64)(pc & ~0xfffull)) >> 12;
    if (!(-(1ll << 20) <= pd && pd < (1ll << 20))) die("adrp out of range 0x%llx -> 0x%llx", (unsigned long long)pc, (unsigned long long)target);
    return 0x90000000u | (u32)((pd & 3) << 29) | (u32)(((pd >> 2) & 0x7ffff) << 5) | rd;
}
static u32 enc_ldr64(u32 rt, u32 rn, u64 target) {
    if (target % 8) die("ldr target 0x%llx not 8-aligned", (unsigned long long)target);
    return 0xf9400000u | (u32)(((target & 0xfff) >> 3) << 10) | (rn << 5) | rt;
}
static void ipatch(SetB *S, size_t k, u64 a, u32 w) { om_put(&S->img_patch[k], a, w); }

static void walk_methlists(SetB *S, Builder *b, size_t k) {
    for (u32 si = 0; si < b->nseg; si++) {
        cseg *s = b->segs[si];
        for (u32 xi = 0; xi < s->nsect; xi++) {
            csect *x = &s->sects[xi];
            if (strcmp(x->name, "__objc_methlist")) continue;
            const u8 *d = c_read(x->addr, x->size); u64 len = x->size, o = 0;
            while (o + 8 <= len) {
                u32 ef = rd32(d + o), n = rd32(d + o + 4);
                if (ef == 0) { o += 4; continue; }
                u32 es = ef & 0xfffc;
                if (!(ef & 0x80000000) || es != 12 || n > 100000) { S->notes++; break; }
                u64 la = x->addr + o;
                if (ef & 0x60000000) {
                    if (strcmp(s->name, "__TEXT")) S->notes++;
                    ipatch(S, k, la, ef & ~0x60000003u);
                }
                if (n && o + 8 + 12ull * (n - 1) + 8 > len) die("method list at 0x%llx runs past its section", (unsigned long long)la);
                for (u32 i = 0; i < n; i++) {
                    u64 e = o + 8 + 12ull * i;
                    i32 no = (i32)rd32(d + e), to = (i32)rd32(d + e + 4);
                    u64 ea = x->addr + e;
                    if (ea < S->ml_lo) S->ml_lo = ea;
                    if (ea > S->ml_hi) S->ml_hi = ea;
                    S->ml_any = 1;
                    if (ef & 0x40000000) {
                        size_t r = selref(S, (u64)((i64)S->relbase + no));
                        i64 nn = (i64)(S->SELREF0 + 8 * r) - (i64)ea;
                        if (!(-0x80000000ll <= nn && nn < 0x80000000ll)) { S->notes++; nn = 0; }
                        ipatch(S, k, ea, (u32)(nn & 0xffffffff));
                    }
                    if (ef & 0x20000000) {
                        u64 t = (u64)((i64)S->relbase + to);
                        carry_ro(S, t);
                        ipatch(S, k, ea + 4, (u32)((t - (ea + 4)) & 0xffffffff));
                    }
                }
                o += 8 + 12ull * n;
                o = (o + 3) & ~3ull;
            }
        }
    }
}

static void sb_init(SetB *S, Builder *b, size_t nb) {
    memset(S, 0, sizeof *S);
    S->b = b; S->nb = nb; S->newslot_ms = -1;
    for (size_t k = 0; k < nb; k++)
        for (u32 i = 0; i < b[k].nseg; i++) rg_add(&S->segs, b[k].segs[i]->vmaddr, b[k].segs[i]->vmaddr + b[k].segs[i]->vmsize, (long)k);
    rg_sort(&S->segs);
    const char *op; u64 ob = find_image("/usr/lib/libobjc.A.dylib", &op);
    cmacho *omo = c_macho(ob);
    u64 opt = 0; int got = 0;
    for (u32 i = 0; i < omo->nseg; i++) {
        cseg *s = &omo->segs[i];
        if (!strcmp(s->name, "__OBJC_RO")) { S->ro_lo = s->vmaddr; S->ro_hi = s->vmaddr + s->vmsize; }
        if (!strcmp(s->name, "__OBJC_RW")) { S->rw_lo = s->vmaddr; S->rw_hi = s->vmaddr + s->vmsize; }
        for (u32 j = 0; j < s->nsect && !got; j++) if (!strcmp(s->sects[j].name, "__objc_opt_ro")) { opt = s->sects[j].addr; got = 1; }
    }
    if (!got) die("libobjc has no __objc_opt_ro");
    u32 ver = c_u32(opt);
    if (ver != 16) die("objc opt version %u, this tool knows 16", ver);
    S->relbase = (u64)((i64)opt + (i64)rd64(c_read(opt + 40, 8)));
    S->img_patch = xcalloc(nb, sizeof *S->img_patch);
    S->img_fix = xcalloc(nb, sizeof *S->img_fix);
    S->ml_lo = ~0ull; S->ml_hi = 0;
}

static void sb_collect(SetB *S) {
    for (size_t k = 0; k < S->nb; k++) {
        Builder *b = &S->b[k];
        walk_methlists(S, b, k);
        for (size_t ci = 0; ci < b->calls.n; ci++) {
            u64 tgt = b->calls.k[ci];
            if (in_set(S, tgt)) continue;
            u64 a; int kind = decode_stub(tgt, &a);
            if (kind) {
                code_page(S, tgt & ~0xfffull);
                if (kind == 1) { if (!in_set(S, a)) carry_slot(S, a); }
                else if (!in_set(S, a)) {
                    size_t k2 = newslot_t(S, a);
                    u32 w[3] = {enc_adrp(tgt, S->SLOT0 + 8 * k2, 16), enc_ldr64(16, 16, S->SLOT0 + 8 * k2), 0xd61f0200};
                    put_code(S, tgt, w, 3);
                }
                continue;
            }
            const u8 *p = c_read(tgt, 16);
            u32 w0 = rd32(p), w1 = rd32(p + 4), w2 = rd32(p + 8);
            if ((w0 & 0x9f00001f) == 0x90000001 && (w1 & 0xffc003ff) == 0x91000021 && (w2 & 0xfc000000) == 0x14000000) {
                u64 sel = adrp_page(tgt, w0) + ((w1 >> 10) & 0xfff);
                size_t r = selref(S, sel);
                u32 w[2] = {enc_adrp(tgt, S->SELREF0 + 8 * r, 1), enc_ldr64(1, 1, S->SELREF0 + 8 * r)};
                put_code(S, tgt, w, 2);
                u64 body = (u64)((i64)tgt + 8 + sx(w2 & 0x3ffffff, 26) * 4);
                if (!om_has(&S->msgsend_bodies, body)) {
                    om_put(&S->msgsend_bodies, body, 1);
                    size_t ms = newslot_ms(S);
                    u32 w3[3] = {enc_adrp(body, S->SLOT0 + 8 * ms, 16), enc_ldr64(16, 16, S->SLOT0 + 8 * ms), 0xd61f0200};
                    put_code(S, body, w3, 3);
                }
                continue;
            }
            S->notes++;
        }
        for (size_t i = 0; i < b->need_slots.n; i++) if (!in_set(S, b->need_slots.k[i])) carry_slot(S, b->need_slots.k[i]);
        /* selector strings formed with adrp+add become loads from glue selector references, one page per adrp */
        omap gidx = {0}; VEC(VEC(size_t)) groups = {0}; VEC(u64) gpc = {0};
        for (size_t i = 0; i < b->newslots.n; i++) {
            newref *nr = &b->newslots.v[i];
            if (objc_seg(S, nr->a) != 1) continue;
            long g = om_find(&gidx, nr->adrp_pc);
            if (g < 0) {
                PUSH(gpc, nr->adrp_pc);
                typeof(*groups.v) empty = {0}; PUSH(groups, empty);
                om_put(&gidx, nr->adrp_pc, groups.n - 1); g = (long)groups.n - 1;
            } else g = (long)gidx.val[g];
            PUSH(groups.v[g], i);
        }
        for (size_t g = 0; g < groups.n; g++) {
            size_t nu = groups.v[g].n; u64 *strs = xcalloc(nu, 8);
            for (size_t j = 0; j < nu; j++) strs[j] = b->newslots.v[groups.v[g].v[j]].a;
            size_t base = selref_block(S, strs, nu);
            free(strs);
            u64 page = (S->SELREF0 + 8 * base) & ~0xfffull;
            u32 rd = c_u32(gpc.v[g]) & 31;
            ipatch(S, k, gpc.v[g], enc_adrp(gpc.v[g], page, rd));
            for (size_t j = 0; j < nu; j++) {
                newref *nr = &b->newslots.v[groups.v[g].v[j]];
                u64 off = S->SELREF0 + 8 * (base + j) - page;
                if (off >= 0x8000) die("selector reference out of ldr reach");
                ipatch(S, k, nr->add_pc, 0xf9400000u | (u32)((off >> 3) << 10) | (((nr->w >> 5) & 31) << 5) | (nr->w & 31));
            }
            free(groups.v[g].v);
        }
        free(groups.v); free(gpc.v); om_free(&gidx);
        for (size_t i = 0; i < b->newslots.n; i++) {
            newref *nr = &b->newslots.v[i];
            u64 a = nr->a;
            if (in_set(S, a) || om_has(&S->code_pages, a & ~0xfffull)) continue;
            int seg = objc_seg(S, a);
            if (seg) { if (seg != 1) carry_page(S, a & ~0xfffull); continue; }
            size_t ns = newslot_t(S, a);
            u32 rd = c_u32(nr->adrp_pc) & 31;
            ipatch(S, k, nr->adrp_pc, enc_adrp(nr->adrp_pc, S->SLOT0 + 8 * ns, rd));
            ipatch(S, k, nr->add_pc, enc_ldr64(nr->w & 31, (nr->w >> 5) & 31, S->SLOT0 + 8 * ns));
        }
        for (size_t i = 0; i < b->ptrs.n; i++) {
            fixup f = classify(S, b->ptrs.val[i]);
            if (f.kind) { PUSH(S->ifix, f); om_put(&S->img_fix[k], b->ptrs.k[i], S->ifix.n - 1); }
        }
    }
    for (size_t i = 0; i < S->newslots.n; i++) {
        fixup f;
        if (S->newslots.v[i].kind == 'b') f = (fixup){'b', 0, "_objc_msgSend", 0};
        else f = classify(S, S->newslots.v[i].a);
        PUSH(S->newslot_fix, f);
    }
    /* closure: carried pages and slots name further targets */
    while (S->queue.n) {
        qent q = S->queue.v[--S->queue.n];
        if (q.is_slot) {
            u64 s = q.v, tv; fixup f = {0, 0, NULL, 0};
            if (pp_get(c_page_pointers(s & ~0xfffull), s, &tv)) f = classify(S, tv);
            long gi = om_find(&S->gslots, s);
            S->gfix.v[S->gslots.val[gi]] = f;
            continue;
        }
        const ppage *P = c_page_pointers(q.v);
        for (u32 j = 0; j < P->n; j++) {
            u64 s = P->slot[j];
            if ((s & ~0xfffull) == q.v && !om_has(&S->gslots, s)) {
                fixup f = classify(S, P->tgt[j]);           /* the value first, then the key, as a dict does */
                long gi = om_find(&S->gslots, s);
                if (gi >= 0) S->gfix.v[S->gslots.val[gi]] = f;
                else { PUSH(S->gfix, f); om_put(&S->gslots, s, S->gfix.n - 1); }
            }
        }
    }
    for (size_t i = 0; i < S->newslot_fix.n; i++) if (!S->newslot_fix.v[i].kind) S->notes++;
}

static u64 plan_window(SetB *S, u64 need) {
    Ranges used = {0};
    for (size_t i = 0; i < S->segs.n; i++) rg_add(&used, S->segs.r[i].lo, S->segs.r[i].hi, 1);
    for (size_t i = 0; i < S->code_pages.n; i++) rg_add(&used, S->code_pages.k[i], S->code_pages.k[i] + PG, 1);
    for (size_t i = 0; i < S->data_pages.n; i++) rg_add(&used, S->data_pages.k[i], S->data_pages.k[i] + PG, 1);
    rg_sort(&used);
    u64 lo_all = ~0ull, hi_all = 0;
    for (size_t i = 0; i < S->segs.n; i++) { if (S->segs.r[i].lo < lo_all) lo_all = S->segs.r[i].lo; if (S->segs.r[i].hi > hi_all) hi_all = S->segs.r[i].hi; }
    for (size_t i = 0; i < S->code_pages.n; i++) { u64 p = S->code_pages.k[i]; if (p < lo_all) lo_all = p; if (p + PG > hi_all) hi_all = p + PG; }
    __int128 ml_lo = S->ml_any ? (__int128)S->ml_lo : ((__int128)1 << 64), ml_hi = S->ml_hi;
    u64 mid = (S->ml_hi ? (u64)((ml_lo + ml_hi) / 2) : (lo_all + hi_all) / 2) & ~0xffffffull;
    for (u64 d = 0; d < 0x100000000ull; d += 0x1000000) {
        for (int s = 0; s < 2; s++) {
            __int128 A = s ? (__int128)mid - d : (__int128)mid + d;
            u64 a = (u64)A;
            if (!rg_hits(&used, a - PG, a + need + PG) && A + need - lo_all < 0xf0000000 && (__int128)hi_all - A < 0xf0000000 &&
                A + 0x200000 - ml_lo < 0x7f000000 && ml_hi - A < 0x7f000000) { free(used.r); return a; }
        }
    }
    die("no free window of 0x%llx bytes within reach of the whole set", (unsigned long long)need);
    return 0;
}

/* ---- Mach-O writer --------------------------------------------------------------------------------------- */
typedef struct { const char *name; u64 addr, size; u32 align, flags, r1, r2; int has_align; } wsect;
typedef struct { char name[17]; u64 addr, size; u8 *data; u64 dlen; u32 prot, flags; wsect *sects; u32 nsect; u64 fo, fsize; } wseg;
typedef struct { u64 slot; fixup f; } sfix;
typedef struct { VEC(u8) b; } buf;
static void bput(buf *B, const void *p, size_t n) { for (size_t i = 0; i < n; i++) PUSH(B->b, ((const u8 *)p)[i]); }
static void bpad8(buf *B) { while (B->b.n % 8) PUSH(B->b, 0); }
static void b32(buf *B, u32 v) { bput(B, &v, 4); }
static void b64(buf *B, u64 v) { bput(B, &v, 8); }
static void b16(buf *B, u16 v) { bput(B, &v, 2); }
static void bname16(buf *B, const char *s) { char n[16] = {0}; strncpy(n, s, 16); bput(B, n, 16); }

static int cmp_sfix(const void *a, const void *b) { u64 x = ((const sfix *)a)->slot, y = ((const sfix *)b)->slot; return x < y ? -1 : x > y; }

static void seg_reserve(wseg *g, u64 n) {
    if (g->dlen >= n) return;
    g->data = xrealloc(g->data, n); memset(g->data + g->dlen, 0, n - g->dlen); g->dlen = n;
}

/* writes the chain words into the segments; returns the LC_DYLD_CHAINED_FIXUPS payload */
static void chained(wseg **segs, size_t nseg, sfix *fx, size_t nfx, u64 base, buf *cf, size_t *nimp_out) {
    qsort(fx, nfx, sizeof *fx, cmp_sfix);
    typedef struct { const char *name; i64 add; u32 so; } imp;
    VEC(imp) imports = {0}; buf strs = {0}; PUSH(strs.b, 0);
    size_t *impi = xcalloc(nfx, sizeof *impi);
    for (size_t i = 0; i < nfx; i++) {
        if (fx[i].f.kind != 'b') continue;
        size_t j;
        for (j = 0; j < imports.n; j++) if (imports.v[j].add == fx[i].f.add && !strcmp(imports.v[j].name, fx[i].f.name)) break;
        if (j == imports.n) { PUSH(imports, ((imp){fx[i].f.name, fx[i].f.add, (u32)strs.b.n})); bput(&strs, fx[i].f.name, strlen(fx[i].f.name) + 1); }
        impi[i] = j;
    }
    u32 *offs = xcalloc(nseg + 1, 4);
    buf info = {0};
    size_t head = 4 + 4 * (nseg + 1);
    size_t i0 = 0;
    for (size_t n = 0; n < nseg; n++) {
        wseg *sg = segs[n]; u64 lo = sg->addr, hi = sg->addr + sg->size;
        while (i0 < nfx && fx[i0].slot < lo) i0++;
        size_t i1 = i0; while (i1 < nfx && fx[i1].slot < hi) i1++;
        if (i1 == i0) continue;
        u64 npg = (sg->size + PG - 1) / PG;
        u16 *ps = xcalloc(npg, 2); for (u64 p = 0; p < npg; p++) ps[p] = 0xFFFF;
        for (size_t j = i0; j < i1; j++) {
            u64 s = fx[j].slot, pg = (s - lo) / PG, nxt = 0;
            if (j + 1 < i1 && (fx[j + 1].slot - lo) / PG == pg) nxt = (fx[j + 1].slot - s) / 4;
            if (ps[pg] == 0xFFFF) ps[pg] = (u16)((s - lo) % PG);
            u64 raw;
            if (fx[j].f.kind == 'r') {
                if (fx[j].f.val >= (1ull << 36)) die("rebase target 0x%llx too wide", (unsigned long long)fx[j].f.val);
                raw = fx[j].f.val | (nxt << 51);
            } else raw = (u64)impi[j] | (nxt << 51) | (1ull << 63);
            seg_reserve(sg, s - lo + 8);
            wr64(sg->data + (s - lo), raw);
        }
        while ((head + info.b.n) % 8) PUSH(info.b, 0);
        offs[n] = (u32)(head + info.b.n);
        b32(&info, (u32)(22 + 2 * npg)); b16(&info, (u16)PG); b16(&info, 2); b64(&info, lo - base); b32(&info, 0); b16(&info, (u16)npg);
        for (u64 p = 0; p < npg; p++) b16(&info, ps[p]);
        free(ps);
        i0 = i1;
    }
    buf starts = {0};
    b32(&starts, (u32)(nseg + 1));
    for (size_t n = 0; n <= nseg; n++) b32(&starts, offs[n]);
    bput(&starts, info.b.v, info.b.n); bpad8(&starts);
    buf ib = {0};
    for (size_t j = 0; j < imports.n; j++) { b64(&ib, 0xfffeull | ((u64)imports.v[j].so << 32)); b64(&ib, (u64)imports.v[j].add); }
    b32(cf, 0); b32(cf, 32); b32(cf, (u32)(32 + starts.b.n)); b32(cf, (u32)(32 + starts.b.n + ib.b.n));
    b32(cf, (u32)imports.n); b32(cf, 3); b32(cf, 0); b32(cf, 0);
    bput(cf, starts.b.v, starts.b.n); bput(cf, ib.b.v, ib.b.n); bput(cf, strs.b.v, strs.b.n); bpad8(cf);
    *nimp_out = imports.n;
    free(impi); free(offs); free(info.b.v); free(starts.b.v); free(ib.b.v); free(strs.b.v); free(imports.v);
}

typedef struct { u64 addr; const char *name; } wexp;
static int cmp_wexp(const void *a, const void *b) {
    const wexp *x = a, *y = b;
    if (x->addr != y->addr) return x->addr < y->addr ? -1 : 1;
    return strcmp(x->name, y->name);
}
typedef struct { const char *name; const u8 *ver; } wdylib;

static void mkdirs(const char *path) {
    char tmp[2048]; snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(tmp, 0755); *p = '/'; }
}
static u32 ctz64(u64 v) { u32 n = 0; while (!(v & 1)) { v >>= 1; n++; } return n; }

static u64 write_macho(const char *path, wseg *segs_in, size_t nseg, sfix *fx, size_t nfx, wexp *ex, size_t nex,
                       const char *idname, const u8 *idver, wdylib *dl, size_t ndl, const u8 *fs, size_t fslen,
                       buf *extra, u64 le_vm, u64 hdr_room, size_t *nimp) {
    wseg *hdr = &segs_in[0];
    wseg **segs = xcalloc(nseg, sizeof *segs);
    for (size_t i = 0; i < nseg; i++) segs[i] = &segs_in[i];
    /* load commands in address order (a stable sort, as built) */
    for (size_t i = 1; i < nseg; i++) for (size_t j = i; j > 0 && segs[j - 1]->addr > segs[j]->addr; j--) { wseg *t = segs[j]; segs[j] = segs[j - 1]; segs[j - 1] = t; }
    buf cf = {0};
    chained(segs, nseg, fx, nfx, hdr->addr, &cf, nimp);
    u64 fo = 0;
    hdr->fo = fo; hdr->fsize = (hdr->dlen + PG - 1) & ~(PG - 1); fo += hdr->fsize;
    for (size_t i = 0; i < nseg; i++) { if (segs[i] == hdr) continue; segs[i]->fo = fo; segs[i]->fsize = (segs[i]->dlen + PG - 1) & ~(PG - 1); fo += segs[i]->fsize; }
    u64 le_fo = fo;
    qsort(ex, nex, sizeof *ex, cmp_wexp);
    buf strtab = {0}, syms = {0}; PUSH(strtab.b, 0);
    for (size_t i = 0; i < nex; i++) {
        b32(&syms, (u32)strtab.b.n); PUSH(syms.b, 0x0f); PUSH(syms.b, 1); b16(&syms, 0); b64(&syms, ex[i].addr);
        bput(&strtab, ex[i].name, strlen(ex[i].name) + 1);
    }
    bpad8(&strtab);
    u64 cf_fo = le_fo, fs_fo = cf_fo + cf.b.n, sym_fo = fs_fo + fslen, str_fo = sym_fo + syms.b.n;
    u64 le_size = str_fo + strtab.b.n - le_fo;
    buf lc = {0}; u32 ncmds = 0;
    for (size_t i = 0; i < nseg; i++) {
        wseg *sg = segs[i];
        b32(&lc, 0x19); b32(&lc, 72 + 80 * sg->nsect); bname16(&lc, sg->name);
        b64(&lc, sg->addr); b64(&lc, sg->size); b64(&lc, sg->fo); b64(&lc, sg->dlen);
        b32(&lc, sg->prot); b32(&lc, sg->prot); b32(&lc, sg->nsect); b32(&lc, sg->flags);
        for (u32 j = 0; j < sg->nsect; j++) {
            wsect *x = &sg->sects[j];
            u32 ty = x->flags & 0xff; int zero = ty == 1 || ty == 12 || ty == 18;
            u32 al = x->has_align ? x->align : 3, lim = x->addr ? ctz64(x->addr) : 15;
            bname16(&lc, x->name); bname16(&lc, sg->name); b64(&lc, x->addr); b64(&lc, x->size);
            b32(&lc, zero ? 0 : (u32)(sg->fo + (x->addr - sg->addr))); b32(&lc, al < lim ? al : lim);
            b32(&lc, 0); b32(&lc, 0); b32(&lc, x->flags); b32(&lc, x->r1); b32(&lc, x->r2); b32(&lc, 0);
        }
        ncmds++;
    }
    b32(&lc, 0x19); b32(&lc, 72); bname16(&lc, "__LINKEDIT"); b64(&lc, le_vm); b64(&lc, (le_size + PG - 1) & ~(PG - 1));
    b64(&lc, le_fo); b64(&lc, le_size); b32(&lc, 1); b32(&lc, 1); b32(&lc, 0); b32(&lc, 0); ncmds++;
    size_t nl = strlen(idname) + 1, nlp = (nl + 7) & ~(size_t)7;
    b32(&lc, 0xd); b32(&lc, (u32)(24 + nlp)); b32(&lc, 24); bput(&lc, idver, 12); bput(&lc, idname, nl); for (size_t i = nl; i < nlp; i++) PUSH(lc.b, 0); ncmds++;
    b32(&lc, 0x80000034); b32(&lc, 16); b32(&lc, (u32)cf_fo); b32(&lc, (u32)cf.b.n); ncmds++;
    b32(&lc, 0x2); b32(&lc, 24); b32(&lc, (u32)sym_fo); b32(&lc, (u32)nex); b32(&lc, (u32)str_fo); b32(&lc, (u32)strtab.b.n); ncmds++;
    b32(&lc, 0xb); b32(&lc, 80); b32(&lc, 0); b32(&lc, 0); b32(&lc, 0); b32(&lc, (u32)nex); b32(&lc, (u32)nex); b32(&lc, 0);
    for (int i = 0; i < 12; i++) b32(&lc, 0);
    ncmds++;
    if (extra) {     /* whole load commands, one after another */
        size_t o = 0;
        while (o < extra->b.n) { u32 sz = rd32(extra->b.v + o + 4); bput(&lc, extra->b.v + o, sz); o += sz; ncmds++; }
    }
    for (size_t i = 0; i < ndl; i++) {
        size_t n2 = strlen(dl[i].name) + 1, n2p = (n2 + 7) & ~(size_t)7;
        b32(&lc, 0xc); b32(&lc, (u32)(24 + n2p)); b32(&lc, 24); bput(&lc, dl[i].ver, 12); bput(&lc, dl[i].name, n2);
        for (size_t j = n2; j < n2p; j++) PUSH(lc.b, 0);
        ncmds++;
    }
    if (fslen) { b32(&lc, 0x26); b32(&lc, 16); b32(&lc, (u32)fs_fo); b32(&lc, (u32)fslen); ncmds++; }
    buf head = {0};
    b32(&head, 0xfeedfacf); b32(&head, 0x0100000c); b32(&head, 0x80000002); b32(&head, 6); b32(&head, ncmds);
    b32(&head, (u32)lc.b.n); b32(&head, 0x00100085); b32(&head, 0);
    bput(&head, lc.b.v, lc.b.n);
    if (head.b.n > hdr_room) die("%s: header needs %zu bytes, %llu free", path, head.b.n, (unsigned long long)hdr_room);
    seg_reserve(hdr, head.b.n);
    memcpy(hdr->data, head.b.v, head.b.n);
    mkdirs(path);
    char tmp[2100]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) die("cannot write %s: %s", tmp, strerror(errno));
    wseg **byfo = xcalloc(nseg, sizeof *byfo);
    for (size_t i = 0; i < nseg; i++) byfo[i] = &segs_in[i];
    for (size_t i = 1; i < nseg; i++) for (size_t j = i; j > 0 && byfo[j - 1]->fo > byfo[j]->fo; j--) { wseg *t = byfo[j]; byfo[j] = byfo[j - 1]; byfo[j - 1] = t; }
    static const u8 zeros[PG];
    for (size_t i = 0; i < nseg; i++) {
        if (byfo[i]->dlen && fwrite(byfo[i]->data, 1, byfo[i]->dlen, f) != byfo[i]->dlen) die("write %s", tmp);
        for (u64 r = byfo[i]->fsize - byfo[i]->dlen; r; ) { u64 c = r < PG ? r : PG; fwrite(zeros, 1, c, f); r -= c; }
    }
    fwrite(cf.b.v, 1, cf.b.n, f); if (fslen) fwrite(fs, 1, fslen, f);
    fwrite(syms.b.v, 1, syms.b.n, f); fwrite(strtab.b.v, 1, strtab.b.n, f);
    if (fclose(f)) die("write %s", tmp);
    if (rename(tmp, path)) die("rename %s", path);
    free(byfo); free(segs); free(cf.b.v); free(strtab.b.v); free(syms.b.v); free(lc.b.v); free(head.b.v);
    return le_size;
}

/* runs of pages: neighbours join while gap_ok allows */
typedef struct { u64 lo, hi; } prun;
static int glue_gap_ok(SetB *S, omap *other, u64 G, u64 a, u64 b) {
    if (b - a > G || rg_hits(&S->segs, a, b)) return 0;
    for (u64 q = a; q < b; q += PG) if (om_has(other, q)) return 0;
    return 1;
}
static prun *merged_runs(SetB *S, omap *pages, omap *other, size_t *nr) {
    static const u64 Gs[4] = {0x10000, 0x100000, 0x1000000, 0x4000000};
    u64 *ps = xcalloc(pages->n, 8); memcpy(ps, pages->k, pages->n * 8); qsort(ps, pages->n, 8, cmp_u64);
    for (int gi = 0; gi < 4; gi++) {
        VEC(prun) out = {0};
        for (size_t i = 0; i < pages->n; i++) {
            u64 p = ps[i];
            if (out.n && p >= out.v[out.n - 1].hi && glue_gap_ok(S, other, Gs[gi], out.v[out.n - 1].hi, p)) out.v[out.n - 1].hi = p + PG;
            else PUSH(out, ((prun){p, p + PG}));
        }
        if (out.n <= 110) { free(ps); *nr = out.n; return out.v; }
        free(out.v);
    }
    die("glue pages do not merge into 110 segments");
    return NULL;
}

static int write_all(SetB *S, const char *outdir) {
    u64 le_next = S->LE0, le_end = S->LE0 + 0x7000000;
    size_t total_unres = 0;
    static const u8 gver[12] = {2, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0};
    for (size_t k = 0; k < S->nb; k++) {
        Builder *b = &S->b[k];
        wseg *segs = xcalloc(b->nseg, sizeof *segs);
        for (u32 i = 0; i < b->nseg; i++) {
            cseg *s = b->segs[i]; wseg *g = &segs[i];
            snprintf(g->name, sizeof g->name, "%s", s->name);
            g->addr = s->vmaddr; g->size = s->vmsize;
            if (strcmp(s->name, "__PAGEZERO")) { g->dlen = s->vmsize; g->data = xcalloc(g->dlen, 1); memcpy(g->data, c_read(s->vmaddr, s->vmsize), g->dlen); }
            g->prot = strcmp(s->name, "__TEXT") ? 3 : 5;
            g->flags = (!strcmp(s->name, "__DATA_CONST") || !strcmp(s->name, "__AUTH_CONST")) ? 0x10 : 0;
            g->nsect = s->nsect; g->sects = xcalloc(s->nsect, sizeof *g->sects);
            for (u32 j = 0; j < s->nsect; j++) {
                csect *x = &s->sects[j];
                g->sects[j] = (wsect){x->name, x->addr, x->size, x->align, x->flags, x->r1, x->r2, 1};
                u32 ty = x->flags & 0xff;
                if ((ty == 1 || ty == 12 || ty == 18) && x->size) {
                    u64 o = x->addr - s->vmaddr;
                    if (o + x->size > g->dlen) seg_reserve(g, o + x->size);
                    memset(g->data + o, 0, x->size);
                }
            }
        }
        /* __TEXT first, then by address */
        for (u32 i = 1; i < b->nseg; i++) for (u32 j = i; j > 0; j--) {
            int ka = strcmp(segs[j - 1].name, "__TEXT") != 0, kb = strcmp(segs[j].name, "__TEXT") != 0;
            if (ka > kb || (ka == kb && segs[j - 1].addr > segs[j].addr)) { wseg t = segs[j]; segs[j] = segs[j - 1]; segs[j - 1] = t; } else break;
        }
        /* zero every slot first: a cache-packed value in a slot that is not fixed must not look like a pointer */
        for (size_t i = 0; i < b->ptrs.n; i++) {
            u64 slot = b->ptrs.k[i];
            for (u32 j = 0; j < b->nseg; j++)
                if (segs[j].addr <= slot && slot < segs[j].addr + segs[j].size && strcmp(segs[j].name, "__TEXT")) { seg_reserve(&segs[j], slot - segs[j].addr + 8); wr64(segs[j].data + (slot - segs[j].addr), 0); }
        }
        for (size_t i = 0; i < S->img_patch[k].n; i++) {
            u64 a = S->img_patch[k].k[i];
            if (a < segs[0].addr || a + 4 > segs[0].addr + segs[0].dlen) die("code patch 0x%llx outside __TEXT", (unsigned long long)a);
            wr32(segs[0].data + (a - segs[0].addr), (u32)S->img_patch[k].val[i]);
        }
        sfix *fx = xcalloc(S->img_fix[k].n, sizeof *fx);
        for (size_t i = 0; i < S->img_fix[k].n; i++) fx[i] = (sfix){S->img_fix[k].k[i], S->ifix.v[S->img_fix[k].val[i]]};
        total_unres += b->ptrs.n - S->img_fix[k].n;
        cexports *X = c_exports(b->base);
        wexp *ex = xcalloc(X->n, sizeof *ex);
        for (size_t i = 0; i < X->n; i++) ex[i] = (wexp){X->e[i].addr, X->e[i].name};
        u64 first = PG;
        if (segs[0].nsect) { first = ~0ull; for (u32 j = 0; j < segs[0].nsect; j++) if (segs[0].sects[j].addr < first) first = segs[0].sects[j].addr; first -= segs[0].addr; }
        const u8 *fs = NULL; size_t fslen = 0; u8 *fsbuf = NULL;
        if (b->mo->has_fs && b->mo->fs_size) {
            fslen = (b->mo->fs_size + 7) & ~7u; fsbuf = xcalloc(fslen, 1);
            memcpy(fsbuf, c_linkedit(b->mo, b->mo->fs_off, b->mo->fs_size), b->mo->fs_size); fs = fsbuf;
        }
        buf extra = {0};
        if (b->mo->has_uuid) { b32(&extra, 0x1b); b32(&extra, 24); bput(&extra, b->mo->uuid, 16); }
        if (b->mo->build) bput(&extra, b->mo->build, b->mo->build_len);
        if (b->mo->srcver) bput(&extra, b->mo->srcver, b->mo->srcver_len);
        wdylib *dl = xcalloc(b->mo->ndylib + 1, sizeof *dl); size_t ndl = 0;
        for (u32 i = 0; i < b->mo->ndylib; i++) if (b->mo->dylibs[i].cmd == 0xc) dl[ndl++] = (wdylib){b->mo->dylibs[i].name, b->mo->dylibs[i].ver};
        dl[ndl++] = (wdylib){GLUE, gver};
        char out[2048]; snprintf(out, sizeof out, "%s%s", outdir, b->path);
        size_t nimp;
        u64 le_size = write_macho(out, segs, b->nseg, fx, S->img_fix[k].n, ex, X->n, b->mo->idname, b->mo->idver, dl, ndl,
                                  fs, fslen, &extra, le_next, first, &nimp);
        printf("wrote   %s  %zu fixups (%zu imports), linkedit at 0x%llx\n", strrchr(b->path, '/') + 1, S->img_fix[k].n, nimp, (unsigned long long)le_next);
        le_next = (le_next + le_size + 0xfffff) & ~0xfffffull;
        if (le_next > le_end) die("link-edit window overflowed");
        for (u32 i = 0; i < b->nseg; i++) { free(segs[i].data); free(segs[i].sects); }
        free(segs); free(fx); free(ex); free(fsbuf); free(extra.b.v); free(dl);
    }

    /* ---- glue ---- */
    VEC(sfix) gf = {0};
    for (size_t i = 0; i < S->gslots.n; i++) { fixup f = S->gfix.v[S->gslots.val[i]]; if (f.kind) PUSH(gf, ((sfix){S->gslots.k[i], f})); }
    for (size_t i = 0; i < S->whole_pages.n; i++) {
        u64 p = S->whole_pages.k[i]; u8 *d = page_of(&S->data_pages, &S->data_buf, p);
        const ppage *P = c_page_pointers(p);
        for (u32 j = 0; j < P->n; j++) if ((P->slot[j] & ~0xfffull) == p) wr64(d + (P->slot[j] - p), 0);
    }
    size_t nsl = 0;
    for (size_t i = 0; i < S->newslot_fix.n; i++) if (S->newslot_fix.v[i].kind) { PUSH(gf, ((sfix){S->SLOT0 + 8 * i, S->newslot_fix.v[i]})); nsl++; }
    for (size_t i = 0; i < S->sel_list.n; i++) if (S->sel_list.v[i]) PUSH(gf, ((sfix){S->SELREF0 + 8 * i, ((fixup){'r', S->sel_list.v[i], NULL, 0})}));
    PUSH(gf, ((sfix){S->RELSEL, ((fixup){'r', S->relbase, NULL, 0})}));
    /* a slot listed twice keeps its last fixup, as a dict would */
    {
        omap last = {0};
        for (size_t i = 0; i < gf.n; i++) om_put(&last, gf.v[i].slot, i);
        VEC(sfix) g2 = {0};
        for (size_t i = 0; i < last.n; i++) PUSH(g2, gf.v[last.val[i]]);
        free(gf.v); gf.v = g2.v; gf.n = g2.n; gf.cap = g2.cap; om_free(&last);
    }
    VEC(wseg) segs = {0};
    wseg t = {0}; snprintf(t.name, sizeof t.name, "__TEXT"); t.addr = S->HDR; t.size = 0x100000; t.dlen = 0x100000; t.data = xcalloc(t.dlen, 1); t.prot = 5;
    PUSH(segs, t);
    u64 dsize = S->RELSEL + PG - S->SELREF0;
    wseg d = {0}; snprintf(d.name, sizeof d.name, "__DATA"); d.addr = S->SELREF0; d.size = dsize; d.dlen = dsize; d.data = xcalloc(dsize, 1); d.prot = 3;
    d.nsect = 3; d.sects = xcalloc(3, sizeof *d.sects);
    d.sects[0] = (wsect){"__objc_selrefs", S->SELREF0, 8 * (S->sel_list.n ? S->sel_list.n : 1), 0, 0x10000005, 0, 0, 0};
    d.sects[1] = (wsect){"__a2x_slots", S->SLOT0, 8 * (S->newslots.n ? S->newslots.n : 1), 0, 0, 0, 0, 0};
    d.sects[2] = (wsect){"__a2x_relsel", S->RELSEL, 8, 0, 0, 0, 0, 0};
    PUSH(segs, d);
    size_t ncr, ndr;
    prun *cr = merged_runs(S, &S->code_pages, &S->data_pages, &ncr);
    prun *dr = merged_runs(S, &S->data_pages, &S->code_pages, &ndr);
    for (size_t n = 0; n < ncr; n++) {
        wseg g = {0}; snprintf(g.name, sizeof g.name, "__TEXT_C%zu", n);
        g.addr = cr[n].lo; g.size = cr[n].hi - cr[n].lo; g.dlen = g.size; g.data = xcalloc(g.dlen, 1); g.prot = 5;
        for (u64 p = cr[n].lo; p < cr[n].hi; p += PG) { u8 *src = page_of(&S->code_pages, &S->code_buf, p); if (src) memcpy(g.data + (p - g.addr), src, PG); }
        g.nsect = 1; g.sects = xcalloc(1, sizeof *g.sects);
        g.sects[0] = (wsect){"__a2x_isl", g.addr, g.size, 2, 0x80000400, 0, 0, 1};
        PUSH(segs, g);
    }
    for (size_t n = 0; n < ndr; n++) {
        wseg g = {0}; snprintf(g.name, sizeof g.name, "__DATA_G%zu", n);
        g.addr = dr[n].lo; g.size = dr[n].hi - dr[n].lo; g.dlen = g.size; g.data = xcalloc(g.dlen, 1); g.prot = 3;
        for (u64 p = dr[n].lo; p < dr[n].hi; p += PG) { u8 *src = page_of(&S->data_pages, &S->data_buf, p); if (src) memcpy(g.data + (p - g.addr), src, PG); }
        PUSH(segs, g);
    }
    for (size_t i = 0; i < gf.n; i++) {
        int in = 0;
        for (size_t j = 0; j < segs.n && !in; j++) if (segs.v[j].addr <= gf.v[i].slot && gf.v[i].slot < segs.v[j].addr + segs.v[j].size) in = 1;
        if (!in) die("glue slot 0x%llx lies in no glue segment", (unsigned long long)gf.v[i].slot);
    }
    char out[2048]; snprintf(out, sizeof out, "%s%s", outdir, GLUE);
    size_t nimp;
    write_macho(out, segs.v, segs.n, gf.v, gf.n, NULL, 0, GLUE, gver, NULL, 0, NULL, 0, NULL, le_next, 0x100000, &nimp);
    printf("wrote   glue: %zu segments, %zu fixups (%zu imports), %zu new slots bound, linkedit at 0x%llx\n",
           segs.n, gf.n, nimp, nsl, (unsigned long long)le_next);
    printf("images  %zu pointers left unfixed in all\n", total_unres);
    return 0;
}

static void sb_free(SetB *S) {
    om_free(&S->code_pages); for (size_t i = 0; i < S->code_buf.n; i++) free(S->code_buf.v[i]); free(S->code_buf.v);
    om_free(&S->data_pages); for (size_t i = 0; i < S->data_buf.n; i++) free(S->data_buf.v[i]); free(S->data_buf.v);
    om_free(&S->whole_pages); om_free(&S->gslots); free(S->gfix.v); free(S->newslots.v); om_free(&S->newslot_t);
    om_free(&S->selref_of); free(S->sel_list.v);
    for (size_t k = 0; k < S->nb; k++) { om_free(&S->img_patch[k]); om_free(&S->img_fix[k]); }
    free(S->img_patch); free(S->img_fix); free(S->ifix.v); om_free(&S->msgsend_bodies); free(S->queue.v);
    free(S->newslot_fix.v); free(S->segs.r);
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--cache-uuid")) {
        int fd = open(argv[2], O_RDONLY); u8 h[0x68];
        if (fd < 0 || read(fd, h, sizeof h) != (ssize_t)sizeof h || memcmp(h, "dyld", 4)) die("not a dyld cache: %s", argv[2]);
        for (int i = 0; i < 16; i++) printf("%02X", h[0x58 + i]);
        printf("\n"); return 0;
    }
    if (argc < 4) { fprintf(stderr, "usage: guestset <cache main file> <list of image paths> <output dir> [--report-only]\n"
                                    "       guestset --cache-uuid <cache main file>\n"); return 2; }
    int report = argc > 4 && !strcmp(argv[4], "--report-only");
    c_open(argv[1]);
    FILE *lf = fopen(argv[2], "r"); if (!lf) die("cannot read %s", argv[2]);
    VEC(char *) libs = {0}; char w[1024];
    while (fscanf(lf, "%1023s", w) == 1) PUSH(libs, xstrdup(w));
    fclose(lf);
    if (!libs.n) die("the list %s names no library", argv[2]);
    Builder *b = xcalloc(libs.n, sizeof *b);
    for (size_t k = 0; k < libs.n; k++) {
        b_init(&b[k], libs.v[k]);
        b_collect_image_pointers(&b[k]); b_scan_code(&b[k]); b_scan_relative(&b[k]);
    }
    /* first pass with placeholder addresses to size the window, second for real */
    SetB S1; sb_init(&S1, b, libs.n);
    S1.SLOT0 = S1.SELREF0 = ((S1.segs.r[0].lo + ({ u64 m = 0; for (size_t i = 0; i < S1.segs.n; i++) if (S1.segs.r[i].hi > m) m = S1.segs.r[i].hi; m; })) / 2) & ~0xfffull;
    sb_collect(&S1);
    u64 need = 0x400000 + 8 * (S1.newslots.n + S1.sel_list.n) + 0x8000000;
    u64 win = plan_window(&S1, need);
    size_t nsel1 = S1.sel_list.n, nnew1 = S1.newslots.n;
    sb_free(&S1);
    SetB S; sb_init(&S, b, libs.n);
    S.HDR = win;
    S.SELREF0 = win + 0x100000;
    S.SLOT0 = S.SELREF0 + ((8 * nsel1 + 0x10000 + 0xfff) & ~0xfffull);
    S.RELSEL = S.SLOT0 + ((8 * nnew1 + 0x2000 + 0xfff) & ~0xfffull);
    S.LE0 = (S.RELSEL + PG + 0xfffff) & ~0xfffffull;
    sb_collect(&S);
    /* the glue's header must be its lowest segment (Mach-O wants segments in address and file order) */
    u64 glo = S.SELREF0;
    for (size_t i = 0; i < S.code_pages.n; i++) if (S.code_pages.k[i] < glo) glo = S.code_pages.k[i];
    for (size_t i = 0; i < S.data_pages.n; i++) if (S.data_pages.k[i] < glo) glo = S.data_pages.k[i];
    glo &= ~0xfffffull;
    S.HDR = 0; int found = 0;
    for (u64 a = glo - 0x100000; a > glo - 0x40000000; a -= 0x100000) {
        if (rg_hits(&S.segs, a, a + 0x100000)) continue;
        int busy = 0;
        for (u64 q = a; q < a + 0x100000 && !busy; q += PG) if (om_has(&S.code_pages, q) || om_has(&S.data_pages, q)) busy = 1;
        if (!busy) { S.HDR = a; found = 1; break; }
    }
    if (!found) die("no free megabyte below the glue for its header");
    if (S.SELREF0 + 8 * S.sel_list.n > S.SLOT0 || S.SLOT0 >= S.RELSEL) die("window plan overflowed");
    size_t unres = 0, npt = 0, npatch = 0;
    for (size_t k = 0; k < S.nb; k++) { npt += b[k].ptrs.n; unres += b[k].ptrs.n - S.img_fix[k].n; npatch += S.img_patch[k].n; }
    printf("set     %zu images, window at 0x%llx\n", libs.n, (unsigned long long)win);
    printf("glue    %zu code pages, %zu data pages (%zu whole), %zu slots, %zu new slots, %zu selrefs, %zu msgSend bodies\n",
           S.code_pages.n, S.data_pages.n, S.whole_pages.n, S.gslots.n, S.newslots.n, S.sel_list.n, S.msgsend_bodies.n);
    printf("images  %zu pointers, %zu left unfixed, %zu code patches, %zu notes\n", npt, unres, npatch, S.notes);
    if (report) return 0;
    char outdir[1024]; snprintf(outdir, sizeof outdir, "%s", argv[3]);
    size_t ol = strlen(outdir); while (ol > 1 && outdir[ol - 1] == '/') outdir[--ol] = 0;
    return write_all(&S, outdir);
}
