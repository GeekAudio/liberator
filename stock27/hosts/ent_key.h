/* The entitlements a program carries, found in its own file: the arm64 slice's code signature holds them as one XML
   blob. A short key made from those bytes names the host copy that is signed with the same entitlements. */
#ifndef A2X_ENT_KEY_H
#define A2X_ENT_KEY_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
static uint32_t ek_be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t ek_be64(const unsigned char *p) { return (uint64_t)ek_be32(p) << 32 | ek_be32(p + 4); }
/* 1 when the mapped file is an arm64 main executable; *xml / *len then give its entitlements (len 0 = none). */
static int a2x_ent_blob(const unsigned char *m, size_t n, const unsigned char **xml, size_t *len) {
    size_t off = 0, sz = n;
    *xml = 0; *len = 0;
    if (n < 32) return 0;
    uint32_t mg = ek_be32(m);
    if (mg == 0xcafebabeu || mg == 0xcafebabfu) {
        uint32_t na = ek_be32(m + 4); size_t w = mg == 0xcafebabfu ? 32 : 20; int ok = 0;
        if (na > 16 || 8 + (size_t)na * w > n) return 0;
        for (uint32_t i = 0; i < na; i++) {
            const unsigned char *p = m + 8 + i * w;
            if (ek_be32(p) != 0x0100000cu) continue;
            off = w == 20 ? ek_be32(p + 8) : ek_be64(p + 8);
            sz  = w == 20 ? ek_be32(p + 12) : ek_be64(p + 16);
            ok = 1; break;
        }
        if (!ok || off > n || sz > n - off) return 0;
    }
    const unsigned char *h = m + off;
    uint32_t magic, cpu, ft, ncmds, szc;
    if (sz < 32) return 0;
    memcpy(&magic, h, 4); memcpy(&cpu, h + 4, 4); memcpy(&ft, h + 12, 4); memcpy(&ncmds, h + 16, 4); memcpy(&szc, h + 20, 4);
    if (magic != 0xfeedfacfu || cpu != 0x0100000cu || ft != 2 || szc > sz - 32) return 0;
    const unsigned char *p = h + 32, *end = p + szc;
    uint32_t dataoff = 0, datasize = 0;
    for (uint32_t c = 0; c < ncmds && (size_t)(end - p) >= 8; c++) {
        uint32_t cmd, cs; memcpy(&cmd, p, 4); memcpy(&cs, p + 4, 4);
        if (cs < 8 || cs > (size_t)(end - p)) return 0;
        if (cmd == 0x1d && cs >= 16) { memcpy(&dataoff, p + 8, 4); memcpy(&datasize, p + 12, 4); break; }
        p += cs;
    }
    if (datasize < 12 || dataoff > sz || datasize > sz - dataoff) return 1;
    const unsigned char *sb = h + dataoff;
    uint32_t cnt = ek_be32(sb + 8);
    if (ek_be32(sb) != 0xfade0cc0u || cnt > 64 || 12 + (size_t)cnt * 8 > datasize) return 1;
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t type = ek_be32(sb + 12 + i * 8), o = ek_be32(sb + 16 + i * 8);
        if (type != 5) continue;
        if (o > datasize - 8) return 1;
        uint32_t l = ek_be32(sb + o + 4);
        if (ek_be32(sb + o) != 0xfade7171u || l < 8 || l > datasize - o) return 1;
        *xml = sb + o + 8; *len = l - 8;
        return 1;
    }
    return 1;
}
static void a2x_ent_key(const unsigned char *xml, size_t len, char out[17]) {
    uint64_t hsh = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < len; i++) { hsh ^= xml[i]; hsh *= 0x100000001b3ull; }
    snprintf(out, 17, "%016llx", (unsigned long long)hsh);
}
#endif
