/* nmwifirename - rename the classes of the older Broadcom Wi-Fi stack so it can load on macOS 27.

   macOS 27 has its own IO80211Family and IOSkywalkFamily. The older Broadcom Wi-Fi driver (AirPortBrcmNIC) needs the
   older editions of both, and two kernel extensions cannot define a class of the same name. This tool takes copies of
   the older extensions from the user's own macOS 26 startup files and gives every class the stack itself defines a new
   prefix of the same length (IO80211 -> NM80211, IOSkywalk -> NMSkywalk, ...). Same length means no offset in a binary
   moves: only bytes inside the symbol string table, whole class-name strings and the property lists change. Nothing of
   Apple's is shipped: the input is the machine's own files.

   Rules, each one checked:
     - a symbol is renamed only if the stack defines it, or it is a member of a class the stack defines (an import the
       system provides keeps its name, even when the name mentions one of these classes);
     - a string is renamed only if it is exactly the name of a class the stack defines;
     - machine code is never touched: each binary's __text section must be byte-identical afterwards, or the tool stops.

   usage: nmwifirename <kext bundle>... [--id old.bundle.id=new.bundle.id]...
   The bundles are changed in place (give it copies). Exit 0 = all renamed and checked; anything else = stop, with why.
   Measured: run on a Mac Pro 6,1's own macOS 26 copies, the three binaries are byte-equal to the ones it runs with
   working Wi-Fi on macOS 27.2. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

/* Every prefix of a class the old stack defines that macOS 27 also defines (measured against the 27.2 kernel kit:
   no class name in common after these). Each pair has the same length. */
static const char *TOK_OLD[] = {"IO80211", "IOSkywalk", "IOUserNetwork", "IOCharacterDevice", "LogManager"};
static const char *TOK_NEW[] = {"NM80211", "NMSkywalk", "NMUserNetwork", "NMCharacterDevice", "NMgManager"};
#define NTOK (sizeof TOK_OLD / sizeof TOK_OLD[0])
/* Class names kept: the system's network settings call an interface Wi-Fi only when its controller is an
   IO80211Controller. This stack is for Macs whose card the newer family does not drive, so the two never load together. */
static const char *KEEP[] = {"IO80211Controller", "IO80211Interface"};
#define NKEEP (sizeof KEEP / sizeof KEEP[0])

static void die(const char *fmt, const char *a) { fprintf(stderr, "STOP "); fprintf(stderr, fmt, a); fputc('\n', stderr); exit(1); }

/* swap: o gets s with every token renamed, except inside a length-prefixed kept class name (as it appears in a
   mangled symbol). Returns 1 when anything changed. Same length in and out. */
static int swap(const char *s, size_t n, char *o) {
    memcpy(o, s, n);
    for (size_t k = 0; k < NKEEP; k++) if (n == strlen(KEEP[k]) && !memcmp(s, KEEP[k], n)) return 0;
    unsigned char *prot = calloc(n ? n : 1, 1);
    if (!prot) die("%s", "out of memory");
    for (size_t k = 0; k < NKEEP; k++) {
        char t[64]; int tl = snprintf(t, sizeof t, "%zu%s", strlen(KEEP[k]), KEEP[k]);
        for (size_t p = 0; p + (size_t)tl <= n;) {
            if (!memcmp(s + p, t, (size_t)tl)) { memset(prot + p, 1, (size_t)tl); p += (size_t)tl; } else p++;
        }
    }
    int changed = 0;
    for (size_t i = 0; i < NTOK; i++) {
        size_t tl = strlen(TOK_OLD[i]);
        for (size_t p = 0; p + tl <= n;) {
            int free_ = 1;
            for (size_t q = p; q < p + tl; q++) if (prot[q]) { free_ = 0; break; }
            if (free_ && !memcmp(o + p, TOK_OLD[i], tl)) { memcpy(o + p, TOK_NEW[i], tl); changed = 1; p += tl; } else p++;
        }
    }
    free(prot);
    return changed;
}

typedef struct { char seg[17], sect[17]; uint32_t off; uint64_t size; } section_t;
typedef struct {
    char path[1024], info[1024], dir[1024];
    unsigned char *d; size_t len;
    section_t sec[256]; int nsec;
    uint32_t symoff, nsyms, stroff, strsize;
} macho_t;

static unsigned char *slurp(const char *p, size_t *len) {
    int fd = open(p, O_RDONLY);
    if (fd < 0) die("cannot open %s", p);
    struct stat st; if (fstat(fd, &st)) die("cannot read %s", p);
    unsigned char *b = malloc((size_t)st.st_size + 1);
    if (!b) die("%s", "out of memory");
    size_t got = 0;
    while (got < (size_t)st.st_size) { ssize_t r = read(fd, b + got, (size_t)st.st_size - got); if (r <= 0) die("cannot read %s", p); got += (size_t)r; }
    close(fd); b[got] = 0; *len = got; return b;
}
static void spit(const char *p, const unsigned char *b, size_t len) {
    char tmp[1100]; snprintf(tmp, sizeof tmp, "%s.nmw", p);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644);
    if (fd < 0) die("cannot write %s", tmp);
    size_t put = 0;
    while (put < len) { ssize_t w = write(fd, b + put, len - put); if (w <= 0) die("cannot write %s", tmp); put += (size_t)w; }
    if (close(fd) || rename(tmp, p)) die("cannot replace %s", p);
}
static uint32_t u32(const unsigned char *d, size_t o) { uint32_t v; memcpy(&v, d + o, 4); return v; }
static uint64_t u64(const unsigned char *d, size_t o) { uint64_t v; memcpy(&v, d + o, 8); return v; }

static void load(macho_t *m) {
    m->d = slurp(m->path, &m->len);
    if (m->len < 32 || u32(m->d, 0) != 0xfeedfacf) die("%s: not a 64-bit Mach-O (thin x86_64 expected)", m->path);
    uint32_t ncmds = u32(m->d, 16); size_t o = 32; m->nsyms = 0;
    for (uint32_t c = 0; c < ncmds; c++) {
        if (o + 8 > m->len) die("%s: load commands run past the file", m->path);
        uint32_t cmd = u32(m->d, o), sz = u32(m->d, o + 4);
        if (cmd == 0x19) {
            uint32_t ns = u32(m->d, o + 64);
            for (uint32_t k = 0; k < ns && m->nsec < 256; k++) {
                size_t so = o + 72 + 80 * (size_t)k; section_t *s = &m->sec[m->nsec++];
                memcpy(s->sect, m->d + so, 16); s->sect[16] = 0; memcpy(s->seg, m->d + so + 16, 16); s->seg[16] = 0;
                s->size = u64(m->d, so + 40); s->off = u32(m->d, so + 48);
                if ((uint64_t)s->off + s->size > m->len) die("%s: a section runs past the file", m->path);
            }
        } else if (cmd == 0x2) {
            m->symoff = u32(m->d, o + 8); m->nsyms = u32(m->d, o + 12); m->stroff = u32(m->d, o + 16); m->strsize = u32(m->d, o + 20);
            if ((uint64_t)m->symoff + 16ull * m->nsyms > m->len || (uint64_t)m->stroff + m->strsize > m->len) die("%s: symbol table runs past the file", m->path);
        }
        if (!sz) die("%s: a load command of size 0", m->path);
        o += sz;
    }
    if (!m->nsyms) die("%s: no symbol table", m->path);
}
static section_t *find_sec(macho_t *m, const char *seg, const char *sect) {
    section_t *r = NULL;   /* the last one of a name wins, as a dictionary keyed by name would */
    for (int i = 0; i < m->nsec; i++) if (!strcmp(m->sec[i].seg, seg) && !strcmp(m->sec[i].sect, sect)) r = &m->sec[i];
    return r;
}
static const char *sym_name(macho_t *m, uint32_t i, uint8_t *type, uint32_t *so) {
    size_t e = m->symoff + 16 * (size_t)i;
    uint32_t strx = u32(m->d, e); *type = m->d[e + 4];
    if (strx >= m->strsize) die("%s: a symbol name outside the string table", m->path);
    *so = m->stroff + strx;
    return (const char *)m->d + *so;
}

typedef struct { char **v; size_t n, cap; } strs_t;
static void push(strs_t *s, const char *x) {
    if (s->n == s->cap) { s->cap = s->cap ? 2 * s->cap : 256; s->v = realloc(s->v, s->cap * sizeof *s->v); if (!s->v) die("%s", "out of memory"); }
    s->v[s->n++] = strdup(x);
}
static int cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static int has(strs_t *s, const char *x) { return bsearch(&x, s->v, s->n, sizeof *s->v, cmp) != NULL; }

static int run(char *const argv[]) {
    pid_t pid; if (posix_spawn(&pid, argv[0], NULL, NULL, argv, environ)) return -1;
    int st; if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* the one executable in Contents/MacOS */
static void exe_of(macho_t *m) {
    char d[1100]; snprintf(d, sizeof d, "%s/Contents/MacOS", m->dir);
    DIR *dd = opendir(d); if (!dd) die("%s has no Contents/MacOS", m->dir);
    struct dirent *e; int n = 0;
    while ((e = readdir(dd))) {
        if (e->d_name[0] == '.') continue;
        snprintf(m->path, sizeof m->path, "%s/%s", d, e->d_name); n++;
    }
    closedir(dd);
    if (n != 1) die("%s: Contents/MacOS must hold exactly one file", m->dir);
    snprintf(m->info, sizeof m->info, "%s/Contents/Info.plist", m->dir);
}

typedef struct { char *from, *to; } idmap_t;

/* Info.plist, as XML: a <key> named by an --id is renamed; a <string> that is exactly a renamed class gets the new
   name, else one named by an --id is renamed. */
static int fix_plist(const char *info, strs_t *renamed, idmap_t *ids, int nids) {
    char *conv[] = {"/usr/bin/plutil", "-convert", "xml1", (char *)info, NULL};
    if (run(conv) != 0) die("plutil could not read %s", info);
    size_t len; unsigned char *b = slurp(info, &len);
    size_t cap = len * 2 + 64, ol = 0; char *o = malloc(cap); if (!o) die("%s", "out of memory");
    int n = 0;
    for (size_t p = 0; p < len;) {
        const char *open_ = NULL, *close_ = NULL; int is_key = 0;
        if (!strncmp((char *)b + p, "<key>", 5)) { open_ = "<key>"; close_ = "</key>"; is_key = 1; }
        else if (!strncmp((char *)b + p, "<string>", 8)) { open_ = "<string>"; close_ = "</string>"; }
        if (open_) {
            size_t a = p + strlen(open_); char *end = strstr((char *)b + a, close_);
            if (end) {
                size_t vl = (size_t)(end - (char *)b) - a; char *v = strndup((char *)b + a, vl); const char *put = v; char *sw = NULL;
                if (!is_key && has(renamed, v)) { sw = malloc(vl + 1); swap(v, vl, sw); sw[vl] = 0; put = sw; }
                else for (int i = 0; i < nids; i++) if (!strcmp(v, ids[i].from)) { put = ids[i].to; break; }
                if (put != v) n++;
                size_t need = strlen(open_) + strlen(put) + strlen(close_);
                if (ol + need + 1 > cap) { cap = 2 * cap + need; o = realloc(o, cap); if (!o) die("%s", "out of memory"); }
                ol += (size_t)sprintf(o + ol, "%s%s%s", open_, put, close_);
                p = (size_t)(end - (char *)b) + strlen(close_); free(v); free(sw); continue;
            }
        }
        if (ol + 2 > cap) { cap *= 2; o = realloc(o, cap); if (!o) die("%s", "out of memory"); }
        o[ol++] = (char)b[p++];
    }
    spit(info, (unsigned char *)o, ol);
    char *lint[] = {"/usr/bin/plutil", "-lint", "-s", (char *)info, NULL};
    if (run(lint) != 0) die("the renamed %s is not a valid property list", info);
    free(b); free(o);
    return n;
}

int main(int argc, char **argv) {
    macho_t ms[16]; int nm = 0; idmap_t ids[16]; int nids = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--id") && i + 1 < argc) {
            char *eq = strchr(argv[++i], '='); if (!eq || nids == 16) die("bad --id %s", argv[i]);
            ids[nids].from = strndup(argv[i], (size_t)(eq - argv[i])); ids[nids].to = strdup(eq + 1); nids++;
        } else if (nm < 16) { memset(&ms[nm], 0, sizeof ms[nm]); snprintf(ms[nm].dir, sizeof ms[nm].dir, "%s", argv[i]); nm++; }
        else die("%s", "at most 16 bundles");
    }
    if (!nm) { fprintf(stderr, "usage: nmwifirename <kext bundle>... [--id old.bundle.id=new.bundle.id]...\n"); return 2; }
    for (int i = 0; i < nm; i++) { size_t l = strlen(ms[i].dir); while (l > 1 && ms[i].dir[l - 1] == '/') ms[i].dir[--l] = 0; exe_of(&ms[i]); load(&ms[i]); }

    /* pass 1, over the untouched binaries: the classes the stack defines (<Class>::gMetaClass) and every symbol it
       defines and exports */
    strs_t classes = {0}, defined = {0}, renamed = {0};
    for (int i = 0; i < nm; i++) {
        macho_t *m = &ms[i];
        for (uint32_t k = 0; k < m->nsyms; k++) {
            uint8_t t; uint32_t so; const char *nme = sym_name(m, k, &t, &so);
            if ((t & 0x0e) != 0x0e) continue;
            if (t & 0x01) push(&defined, nme);
            size_t L = strlen(nme);
            if (L > 17 && !strncmp(nme, "__ZN", 4) && !strcmp(nme + L - 13, "10gMetaClassE")) {
                const char *body = nme + 4; size_t bl = L - 17, dn = 0;
                while (dn < bl && body[dn] >= '0' && body[dn] <= '9') dn++;
                if (dn && (size_t)atol(body) == bl - dn) { char *c = strndup(body + dn, bl - dn); push(&classes, c); free(c); }
            }
        }
    }
    qsort(defined.v, defined.n, sizeof *defined.v, cmp);
    qsort(classes.v, classes.n, sizeof *classes.v, cmp);
    for (size_t i = 0; i < classes.n; i++) {
        if (i && !strcmp(classes.v[i], classes.v[i - 1])) continue;
        size_t l = strlen(classes.v[i]); char *o = malloc(l + 1);
        if (swap(classes.v[i], l, o)) push(&renamed, classes.v[i]);
        free(o);
    }
    qsort(renamed.v, renamed.n, sizeof *renamed.v, cmp);

    static const char *SECS[][2] = {{"__TEXT", "__cstring"}, {"__TEXT", "__const"}, {"__DATA", "__const"},
                                    {"__DATA", "__data"}, {"__DATA_CONST", "__const"}, {"__TEXT", "__os_log"}};
    for (int i = 0; i < nm; i++) {
        macho_t *m = &ms[i];
        section_t *tx = find_sec(m, "__TEXT", "__text"); if (!tx) die("%s: no __TEXT,__text", m->path);
        unsigned char *before = malloc(tx->size ? tx->size : 1); memcpy(before, m->d + tx->off, tx->size);
        int nsym = 0, nstr = 0;
        /* symbols in table order, each name read from the buffer as it now stands (names can share string bytes) */
        for (uint32_t k = 0; k < m->nsyms; k++) {
            uint8_t t; uint32_t so; const char *nme = sym_name(m, k, &t, &so);
            size_t L = strlen(nme); char *nw = malloc(L + 1);
            if (!swap(nme, L, nw)) { free(nw); continue; }
            int is_def = (t & 0x0e) == 0x0e, own = 0;
            for (size_t c = 0; c < renamed.n && !own; c++) {
                static const char *PRE[] = {"__ZN", "__ZNK", "__ZTV"};
                for (int q = 0; q < 3 && !own; q++) {
                    char pre[600]; int pl = snprintf(pre, sizeof pre, "%s%zu%s", PRE[q], strlen(renamed.v[c]), renamed.v[c]);
                    if (pl > 0 && (size_t)pl < sizeof pre && !strncmp(nme, pre, (size_t)pl)) own = 1;
                }
            }
            if (is_def || has(&defined, nme) || own) { memcpy(m->d + so, nw, L); nsym++; }
            free(nw);
        }
        for (size_t s = 0; s < sizeof SECS / sizeof SECS[0]; s++) {
            section_t *sc = find_sec(m, SECS[s][0], SECS[s][1]); if (!sc) continue;
            unsigned char *blob = malloc(sc->size ? sc->size : 1); memcpy(blob, m->d + sc->off, sc->size);   /* searched as it was */
            for (size_t c = 0; c < renamed.n; c++) {
                size_t cl = strlen(renamed.v[c]); char *sw = malloc(cl + 1); swap(renamed.v[c], cl, sw);
                for (size_t p = 0; p + cl + 1 <= sc->size; p++) {
                    if (memcmp(blob + p, renamed.v[c], cl) || blob[p + cl] != 0) continue;
                    if (p == 0 || blob[p - 1] == 0) { memcpy(m->d + sc->off + p, sw, cl); nstr++; }
                }
                free(sw);
            }
            free(blob);
        }
        if (memcmp(before, m->d + tx->off, tx->size)) die("%s: machine code changed", m->path);
        free(before);
        spit(m->path, m->d, m->len);
        int npl = fix_plist(m->info, &renamed, ids, nids);
        char sig[1100]; snprintf(sig, sizeof sig, "%s/Contents/_CodeSignature", m->dir);
        char *rm[] = {"/bin/rm", "-rf", sig, NULL};   /* it described the bytes before the change */
        if (run(rm) != 0) die("could not remove %s", sig);
        printf("%s: %d symbols, %d class-name strings, %d property list values; code unchanged\n", m->dir, nsym, nstr, npl);
    }
    printf("classes defined by the stack: %zu, renamed: %zu\n", classes.n, renamed.n);
    return 0;
}
