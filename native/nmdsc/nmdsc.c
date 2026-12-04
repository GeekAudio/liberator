/* nmdsc - make the macOS 27 DriverKit x86_64 dyld cache an Intel start needs, from Apple's own copy on this machine.

   Apple ships the DriverKit x86_64 cache only inside the Rosetta cryptex of the macOS 27 restore image. The kit carries
   none of it: the installer takes Apple's file from the restore image the machine itself downloaded, and this tool
   applies the kit's recipe (driverkit/dsc-recipe.json) to it:
     1. the file must be Apple's exact base (its SHA-256 is given), or nothing is written;
     2. each patch is a single byte at an offset, and the byte there must be the recipe's old value;
     3. the signature is replaced by an ad-hoc one that hashes 4 KiB pages (an Intel kernel maps 4 KiB pages; Apple signs
        16 KiB ones): a SuperBlob with a CodeDirectory v2.4 (sha256, 2 special slots, identifier
        com.apple.dyld.cache.x86_64.development, exec-segment limit = the first mapping's size), an empty requirements
        blob and an empty CMS wrapper, each blob on an 8-byte boundary, zero-padded to a multiple of 16 KiB. The header's
        code-signature size (offset 48) is set before hashing, since page 0 holds it.
   The layout is the one p1401/dsc_sign.py wrote for the Beta 7 kit; from Apple's 27.2 base this tool's output is
   byte-equal to that file (sha256 e54e128a...).

   usage: nmdsc <base> <out> <base sha256 hex> [<offset>:<old>:<new>]...
   Prints the SHA-256 of what it wrote. Exit 0 = written; anything else = nothing written, with why. */
#include <CommonCrypto/CommonDigest.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PAGE 4096u
#define PAD 16384u
static const char IDENT[] = "com.apple.dyld.cache.x86_64.development";

static void die(const char *m, const char *a) { fprintf(stderr, "STOP "); fprintf(stderr, m, a); fputc('\n', stderr); exit(1); }
static void be32(unsigned char *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void be64(unsigned char *p, uint64_t v) { be32(p, (uint32_t)(v >> 32)); be32(p + 4, (uint32_t)v); }
static void hex(const unsigned char *d, char *o) { for (int i = 0; i < 32; i++) sprintf(o + 2 * i, "%02x", d[i]); }

/* the signature blob for body[0..n); writes into out (sized by siglen) and returns its length */
static size_t signature(const unsigned char *body, size_t n, uint64_t exec_limit, unsigned char *out) {
    size_t npages = (n + PAGE - 1) / PAGE, idl = strlen(IDENT);
    uint32_t ident_off = 88, hash_off = ident_off + (uint32_t)idl + 1 + 2 * 32;
    size_t cd_len = hash_off + 32 * npages;
    static const unsigned char REQ[12] = {0xfa, 0xde, 0x0c, 0x01, 0, 0, 0, 12, 0, 0, 0, 0};
    static const unsigned char CMS[8] = {0xfa, 0xde, 0x0b, 0x01, 0, 0, 0, 8};
    /* SuperBlob header (12) + 3 index entries (24) = 36, then each blob on an 8-byte boundary */
    size_t at = 36, off_cd, off_req, off_cms;
    at += (8 - at % 8) % 8; off_cd = at; at += cd_len;
    at += (8 - at % 8) % 8; off_req = at; at += sizeof REQ;
    at += (8 - at % 8) % 8; off_cms = at; at += sizeof CMS;
    size_t total = at + (PAD - at % PAD) % PAD;
    if (!out) return total;
    memset(out, 0, total);
    be32(out, 0xfade0cc0); be32(out + 4, (uint32_t)at); be32(out + 8, 3);
    be32(out + 12, 0); be32(out + 16, (uint32_t)off_cd);
    be32(out + 20, 2); be32(out + 24, (uint32_t)off_req);
    be32(out + 28, 0x10000); be32(out + 32, (uint32_t)off_cms);
    unsigned char *cd = out + off_cd;
    be32(cd, 0xfade0c02); be32(cd + 4, (uint32_t)cd_len); be32(cd + 8, 0x20400); be32(cd + 12, 0x2);
    be32(cd + 16, hash_off); be32(cd + 20, ident_off); be32(cd + 24, 2); be32(cd + 28, (uint32_t)npages); be32(cd + 32, (uint32_t)n);
    cd[36] = 32; cd[37] = 2; cd[38] = 0; cd[39] = 12;           /* hash size, sha256, spare, page shift 12 */
    /* 40..55 zero, then four 8-byte fields 0, 0, exec limit, 0: the place the Beta 7 kit's signer wrote the limit (offset
       72), which is the layout of the cache Intel starts have run since; the bytes must match that file, not a reading
       of the header */
    be64(cd + 56, 0); be64(cd + 64, 0); be64(cd + 72, exec_limit); be64(cd + 80, 0);
    memcpy(cd + ident_off, IDENT, idl + 1);
    unsigned char *sp = cd + ident_off + idl + 1;               /* slot -2: requirements, slot -1: no Info.plist */
    CC_SHA256(REQ, sizeof REQ, sp); memset(sp + 32, 0, 32);
    for (size_t i = 0; i < npages; i++) {
        size_t len = (i + 1) * PAGE <= n ? PAGE : n - i * PAGE;
        CC_SHA256(body + i * PAGE, (CC_LONG)len, cd + hash_off + 32 * i);
    }
    memcpy(out + off_req, REQ, sizeof REQ);
    memcpy(out + off_cms, CMS, sizeof CMS);
    return total;
}

int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: nmdsc <base> <out> <base sha256 hex> [<offset>:<old>:<new>]...\n"); return 2; }
    int fd = open(argv[1], O_RDONLY); if (fd < 0) die("cannot open %s", argv[1]);
    struct stat st; if (fstat(fd, &st)) die("cannot read %s", argv[1]);
    size_t n = (size_t)st.st_size; unsigned char *d = malloc(n ? n : 1); if (!d) die("%s", "out of memory");
    for (size_t got = 0; got < n;) { ssize_t r = read(fd, d + got, n - got); if (r <= 0) die("cannot read %s", argv[1]); got += (size_t)r; }
    close(fd);
    unsigned char h[32]; char hx[65]; CC_SHA256(d, (CC_LONG)n, h); hex(h, hx);
    if (strcasecmp(hx, argv[3])) die("the base is not Apple's file the recipe names (its sha256 is %s)", hx);
    for (int i = 4; i < argc; i++) {
        unsigned long long off; unsigned o, nw; int used = -1;
        /* the whole argument must be one patch: a list passed as one word must stop, not apply its first patch only */
        if (sscanf(argv[i], "%llu:%u:%u%n", &off, &o, &nw, &used) != 3 || used != (int)strlen(argv[i]) || off >= n || o > 255 || nw > 255)
            die("bad patch %s", argv[i]);
        if (d[off] != o) die("the byte a patch changes is not the recipe's old value (%s)", argv[i]);
        d[off] = (unsigned char)nw;
    }
    if (n < 64 || memcmp(d, "dyld_v1", 7)) die("%s is not a dyld shared cache", argv[1]);
    uint64_t sig_off, map_off32, map_n; memcpy(&sig_off, d + 40, 8);
    uint32_t mo, mn; memcpy(&mo, d + 16, 4); memcpy(&mn, d + 20, 4); map_off32 = mo; map_n = mn;
    if (!sig_off || sig_off > n) die("%s", "the header has no usable code-signature offset");
    if (!map_n || map_off32 + 16 > n) die("%s", "the cache has no mappings");
    uint64_t exec_limit; memcpy(&exec_limit, d + map_off32 + 8, 8);
    size_t body = (size_t)sig_off, siglen = signature(d, body, exec_limit, NULL);
    uint64_t sl = siglen; memcpy(d + 48, &sl, 8);                  /* page 0 holds the size: set it before hashing */
    unsigned char *out = malloc(body + siglen); if (!out) die("%s", "out of memory");
    memcpy(out, d, body);
    signature(out, body, exec_limit, out + body);
    char part[1100]; snprintf(part, sizeof part, "%s.part", argv[2]);
    int o = open(part, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644); if (o < 0) die("cannot write %s", part);
    for (size_t put = 0; put < body + siglen;) { ssize_t w = write(o, out + put, body + siglen - put); if (w <= 0) die("cannot write %s", part); put += (size_t)w; }
    if (close(o) || rename(part, argv[2])) die("cannot place %s", argv[2]);
    CC_SHA256(out, (CC_LONG)(body + siglen), h); hex(h, hx);
    printf("%s\n", hx);
    return 0;
}
