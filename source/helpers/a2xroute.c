/* a2xroute - give an arm64-only Mach-O an x86_64 slice (the interpreter host), or replace the one it has.
 *
 * macOS 27 has no lipo unless the developer tools are installed, and the routes must be made on the user's own
 * machine from the user's own system files, so the installer carries this instead.
 *
 *   a2xroute <signed x86_64 host> <program> <output>
 *   a2xroute --plist <unsigned x86_64 host copy> <program>      (run this BEFORE signing the copy)
 *   a2xroute --platform <program>                               prints the program's platform: 1 macOS, 6 Mac Catalyst
 *
 * --platform reads LC_BUILD_VERSION of the program's arm64 slice. That number, and nothing else, decides which host a
 * program gets: a Mac Catalyst program run on the macOS host cannot load the scene machinery and shows nothing (the
 * menu bar's own agent is one), and whether a binary mentions /System/iOSSupport does not tell the two apart.
 *
 * --plist copies the program's own embedded Info.plist (the __TEXT,__info_plist section of its arm64 slice) into the
 * host's reserved __TEXT,__info_plist section and declares the section exactly that long. A program that launchd or XPC identifies by that plist
 * (talagentd, sshd and 74 more of the 204 on macOS 27.2) does not start without it: with the bare host as its Intel half
 * talagentd exited 75 ms after every start and no application could finish launching. A program with no embedded plist
 * leaves the host's default in place, which is what the 127 other routes carry.
 *
 * The output is a universal file: the host slice first, then every non-x86_64 slice of <program> byte for byte and in
 * its original order with its original alignment. A thin <program> becomes the second slice. Nothing is written
 * unless the whole file was assembled; the output is created with the program's mode. Exit 0 only on success. */
#include <arpa/inet.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FAT_MAGIC 0xcafebabeu
#define MH_MAGIC_64 0xfeedfacfu
#define CPU_X86_64 0x01000007
#define CPU_ARM64 0x0100000c
#define MAXS 16
struct slice { int32_t cpu; uint32_t sub, align; const uint8_t *p; uint32_t size; };

static uint8_t *slurp(const char *path, size_t *n, mode_t *mode) {
    int fd = open(path, O_RDONLY); struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0) { perror(path); exit(2); }
    uint8_t *b = malloc(st.st_size ? (size_t)st.st_size : 1); size_t got = 0; ssize_t r;
    while (got < (size_t)st.st_size && (r = read(fd, b + got, (size_t)st.st_size - got)) > 0) got += (size_t)r;
    if (got != (size_t)st.st_size) { fprintf(stderr, "a2xroute: short read of %s\n", path); exit(2); }
    close(fd); *n = got; if (mode) *mode = st.st_mode & 07777; return b;
}
static uint32_t be(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return ntohl(v); }

/* file offset and size of a section in a thin 64-bit Mach-O, 0 when absent or malformed */
static int find_section(const uint8_t *m, size_t n, const char *seg, const char *sect, uint32_t *off, uint64_t *size, size_t *hdr) {
    uint32_t magic, ncmds; if (n < 32) return 0;
    memcpy(&magic, m, 4); if (magic != MH_MAGIC_64) return 0;
    memcpy(&ncmds, m + 16, 4); size_t p = 32;
    for (uint32_t i = 0; i < ncmds; i++) {
        uint32_t cmd, sz; if (p + 8 > n) return 0;
        memcpy(&cmd, m + p, 4); memcpy(&sz, m + p + 4, 4); if (sz < 8 || p + sz > n) return 0;
        if (cmd == 0x19 && sz >= 72) {
            uint32_t nsec; memcpy(&nsec, m + p + 64, 4);
            for (uint32_t k = 0; k < nsec; k++) {
                size_t q = p + 72 + 80ull * k; if (q + 80 > p + sz) return 0;
                if (!strncmp((const char *)m + q, sect, 16) && !strncmp((const char *)m + q + 16, seg, 16)) {
                    memcpy(size, m + q + 40, 8); memcpy(off, m + q + 48, 4); if (hdr) *hdr = q;
                    if ((uint64_t)*off + *size > n) return 0;
                    return 1;
                }
            }
        }
        p += sz;
    }
    return 0;
}

static int plist_mode(const char *hostpath, const char *progpath) {
    size_t hn, pn; uint8_t *h = slurp(hostpath, &hn, NULL), *p = slurp(progpath, &pn, NULL);
    uint32_t ho; uint64_t hs; size_t hq = 0; int32_t hc = 0; if (hn >= 8) memcpy(&hc, h + 4, 4);
    if (hc != CPU_X86_64 || !find_section(h, hn, "__TEXT", "__info_plist", &ho, &hs, &hq)) { fprintf(stderr, "a2xroute: %s is not a host with a reserved __info_plist section\n", hostpath); return 2; }
    const uint8_t *g = NULL; size_t gn = 0;
    if (pn >= 8 && be(p) == FAT_MAGIC) {
        uint32_t cnt = be(p + 4); if (cnt == 0 || cnt > MAXS || 8 + 20ull * cnt > pn) { fprintf(stderr, "a2xroute: bad universal header in %s\n", progpath); return 2; }
        for (uint32_t i = 0; i < cnt && !g; i++) { const uint8_t *a = p + 8 + 20 * i;
            if ((int32_t)be(a) == CPU_ARM64 && (uint64_t)be(a + 8) + be(a + 12) <= pn) { g = p + be(a + 8); gn = be(a + 12); } }
    } else { int32_t cpu = 0; if (pn >= 8) memcpy(&cpu, p + 4, 4); if (cpu == CPU_ARM64) { g = p; gn = pn; } }
    if (!g) { fprintf(stderr, "a2xroute: %s has no arm64 slice\n", progpath); return 2; }
    uint32_t go; uint64_t gs;
    if (!find_section(g, gn, "__TEXT", "__info_plist", &go, &gs, NULL)) { printf("a2xroute: %s has no embedded Info.plist; host default kept\n", progpath); return 0; }
    if (gs > hs) { fprintf(stderr, "a2xroute: the Info.plist of %s (%llu bytes) does not fit the host's %llu\n", progpath, (unsigned long long)gs, (unsigned long long)hs); return 2; }
    if (gs == 0) { printf("a2xroute: %s has an empty embedded Info.plist; host default kept\n", progpath); return 0; }
    /* The section is then declared exactly as long as the plist. Readers take the whole section as the document, and
     * the signature hashes the whole section: left at its reserved size, a binary plist ends in padding instead of its
     * trailer and the hash never equals the program's own. */
    memset(h + ho, 0, (size_t)hs); memcpy(h + ho, g + go, (size_t)gs); memcpy(h + hq + 40, &gs, 8);
    char tmp[1100]; snprintf(tmp, sizeof tmp, "%s.a2xtmp", hostpath);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0755); if (fd < 0) { perror(tmp); return 3; }
    size_t w = 0; ssize_t r; while (w < hn && (r = write(fd, h + w, hn - w)) > 0) w += (size_t)r;
    if (w != hn || close(fd) != 0 || rename(tmp, hostpath) != 0) { perror("a2xroute: write"); unlink(tmp); return 3; }
    printf("a2xroute: %llu-byte Info.plist of %s embedded\n", (unsigned long long)gs, progpath);
    return 0;
}

/* the arm64 slice of a thin or universal file, or NULL */
static const uint8_t *arm_slice(const uint8_t *p, size_t pn, size_t *gn) {
    if (pn >= 8 && be(p) == FAT_MAGIC) {
        uint32_t cnt = be(p + 4); if (cnt == 0 || cnt > MAXS || 8 + 20ull * cnt > pn) return NULL;
        for (uint32_t i = 0; i < cnt; i++) { const uint8_t *a = p + 8 + 20 * i;
            if ((int32_t)be(a) == CPU_ARM64 && (uint64_t)be(a + 8) + be(a + 12) <= pn) { *gn = be(a + 12); return p + be(a + 8); } }
        return NULL;
    }
    int32_t cpu = 0; if (pn >= 8) memcpy(&cpu, p + 4, 4);
    if (cpu == CPU_ARM64) { *gn = pn; return p; }
    return NULL;
}
static int platform_mode(const char *progpath) {
    size_t pn, gn = 0; uint8_t *p = slurp(progpath, &pn, NULL); const uint8_t *g = arm_slice(p, pn, &gn);
    uint32_t magic = 0, ncmds = 0; if (g && gn >= 32) { memcpy(&magic, g, 4); memcpy(&ncmds, g + 16, 4); }
    if (!g || magic != MH_MAGIC_64) { fprintf(stderr, "a2xroute: %s has no arm64 slice\n", progpath); return 2; }
    size_t q = 32; uint32_t platform = 0; int seen = 0;
    for (uint32_t i = 0; i < ncmds; i++) {
        uint32_t cmd, sz; if (q + 8 > gn) break;
        memcpy(&cmd, g + q, 4); memcpy(&sz, g + q + 4, 4); if (sz < 8 || q + sz > gn) break;
        if (cmd == 0x32 && sz >= 24) { if (seen) { fprintf(stderr, "a2xroute: %s declares more than one platform\n", progpath); return 2; }
            memcpy(&platform, g + q + 8, 4); seen = 1; }
        q += sz;
    }
    if (!seen || (platform != 1 && platform != 6)) { fprintf(stderr, "a2xroute: %s declares platform %u; only macOS (1) and Mac Catalyst (6) have a host\n", progpath, platform); return 2; }
    printf("%u\n", platform);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "--plist")) return plist_mode(argv[2], argv[3]);
    if (argc == 3 && !strcmp(argv[1], "--platform")) return platform_mode(argv[2]);
    if (argc != 4) { fprintf(stderr, "usage: a2xroute <signed x86_64 host> <program> <output>\n       a2xroute --plist <unsigned host copy> <program>\n       a2xroute --platform <program>\n"); return 2; }
    size_t hn, pn; mode_t mode; uint8_t *h = slurp(argv[1], &hn, NULL), *p = slurp(argv[2], &pn, &mode);
    uint32_t hm = 0; int32_t hc = 0;
    if (hn >= 32) { memcpy(&hm, h, 4); memcpy(&hc, h + 4, 4); }
    if (hn < 32 || hm != MH_MAGIC_64 || hc != CPU_X86_64) { fprintf(stderr, "a2xroute: %s is not a thin x86_64 Mach-O\n", argv[1]); return 2; }
    uint32_t hsub; memcpy(&hsub, h + 8, 4);
    struct slice s[MAXS]; int n = 0;
    s[n++] = (struct slice){ CPU_X86_64, hsub, 12, h, (uint32_t)hn };
    uint32_t pm = 0; if (pn >= 4) memcpy(&pm, p, 4);
    if (pn >= 8 && be(p) == FAT_MAGIC) {
        uint32_t cnt = be(p + 4);
        if (cnt == 0 || cnt > MAXS - 1 || 8 + 20ull * cnt > pn) { fprintf(stderr, "a2xroute: bad universal header in %s\n", argv[2]); return 2; }
        for (uint32_t i = 0; i < cnt; i++) {
            const uint8_t *a = p + 8 + 20 * i; int32_t cpu = (int32_t)be(a); uint32_t sub = be(a + 4), off = be(a + 8), size = be(a + 12), al = be(a + 16);
            if ((uint64_t)off + size > pn || al > 20) { fprintf(stderr, "a2xroute: slice %u of %s is out of bounds\n", i, argv[2]); return 2; }
            if (cpu == CPU_X86_64) continue;                 /* the old host slice, replaced */
            s[n++] = (struct slice){ cpu, sub, al, p + off, size };
        }
    } else if (pn >= 32 && pm == MH_MAGIC_64) {
        int32_t cpu; uint32_t sub; memcpy(&cpu, p + 4, 4); memcpy(&sub, p + 8, 4);
        if (cpu != CPU_ARM64) { fprintf(stderr, "a2xroute: %s is thin but not arm64\n", argv[2]); return 2; }
        s[n++] = (struct slice){ cpu, sub, 14, p, (uint32_t)pn };
    } else { fprintf(stderr, "a2xroute: %s is not a Mach-O\n", argv[2]); return 2; }
    if (n < 2) { fprintf(stderr, "a2xroute: %s has no arm64 slice to keep\n", argv[2]); return 2; }

    uint64_t off = 8 + 20ull * (uint64_t)n, offs[MAXS];
    for (int i = 0; i < n; i++) { uint64_t a = 1ull << s[i].align; off = (off + a - 1) & ~(a - 1); offs[i] = off; off += s[i].size; }
    if (off > 0xffffffffull) { fprintf(stderr, "a2xroute: output would exceed 4 GB\n"); return 2; }
    uint8_t *o = calloc(1, (size_t)off); uint32_t v;
    v = htonl(FAT_MAGIC); memcpy(o, &v, 4); v = htonl((uint32_t)n); memcpy(o + 4, &v, 4);
    for (int i = 0; i < n; i++) {
        uint8_t *a = o + 8 + 20 * i;
        v = htonl((uint32_t)s[i].cpu); memcpy(a, &v, 4); v = htonl(s[i].sub); memcpy(a + 4, &v, 4);
        v = htonl((uint32_t)offs[i]); memcpy(a + 8, &v, 4); v = htonl(s[i].size); memcpy(a + 12, &v, 4); v = htonl(s[i].align); memcpy(a + 16, &v, 4);
        memcpy(o + offs[i], s[i].p, s[i].size);
    }
    char tmp[1100]; snprintf(tmp, sizeof tmp, "%s.a2xtmp", argv[3]);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode ? mode : 0755);
    if (fd < 0) { perror(tmp); return 3; }
    size_t w = 0; ssize_t r;
    while (w < off && (r = write(fd, o + w, (size_t)off - w)) > 0) w += (size_t)r;
    if (w != off || fsync(fd) != 0 || close(fd) != 0) { perror("a2xroute: write"); unlink(tmp); return 3; }
    if (chmod(tmp, mode ? mode : 0755) != 0 || rename(tmp, argv[3]) != 0) { perror("a2xroute: rename"); unlink(tmp); return 3; }
    printf("a2xroute: %s: %d slices, %llu bytes\n", argv[3], n, (unsigned long long)off);
    return 0;
}
