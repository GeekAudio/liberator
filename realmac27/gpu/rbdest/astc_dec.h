/* ASTC LDR decoder: one 128-bit block to 8-bit RGBA texels (2D blocks only).

   GPUs from Apple read ASTC textures directly; the AMD GPUs in Intel Macs do not, and Metal on them stops a
   program that asks for one. rbdest gives such programs an RGBA8 texture instead and decodes the blocks with
   this as they are uploaded. Written from the ASTC specification (Khronos Data Format, chapter "ASTC"); checked
   against an Apple GPU's own decoding of random blocks (tools/oracles/astc).

   astc_decode_block(block, bw, bh, srgb, out): out receives bw*bh texels, row by row, 4 bytes each. A block the
   LDR profile cannot decode gives the error colour (magenta), as the specification says. */
#ifndef ASTC_DEC_H
#define ASTC_DEC_H
#include <stdint.h>
#include <string.h>
#ifdef ASTC_DEBUG
#include <stdio.h>
#define ADBG(...) fprintf(stderr, __VA_ARGS__)
#else
#define ADBG(...) do {} while (0)
#endif

static inline unsigned astc_bits(const uint8_t *b, int start, int n) {
    unsigned v = 0;
    for (int i = 0; i < n; i++) { int p = start + i; v |= (unsigned)((b[p >> 3] >> (p & 7)) & 1) << i; }
    return v;
}

static inline unsigned astc_bits_lim(const uint8_t *b, int start, int n, int end) {
    unsigned v = 0;
    for (int i = 0; i < n; i++) { int p = start + i; if (p < end) v |= (unsigned)((b[p >> 3] >> (p & 7)) & 1) << i; }
    return v;
}
/* quantization levels, as (trits, quints, bits) */
static const uint8_t astc_qt[21][3] = {
    {0,0,1},{1,0,0},{0,0,2},{0,1,0},{1,0,1},{0,0,3},{0,1,1},{1,0,2},{0,0,4},{0,1,2},{1,0,3},
    {0,0,5},{0,1,3},{1,0,4},{0,0,6},{0,1,4},{1,0,5},{0,0,7},{0,1,5},{1,0,6},{0,0,8}};

static int astc_ise_bits(int count, int q) {
    int t = astc_qt[q][0], qu = astc_qt[q][1], n = astc_qt[q][2];
    return n * count + (t ? (8 * count + 4) / 5 : 0) + (qu ? (7 * count + 2) / 3 : 0);
}

static void astc_trits(unsigned T, unsigned t[5]) {
    unsigned C;
    if (((T >> 2) & 7) == 7) { C = (((T >> 5) & 7) << 2) | (T & 3); t[4] = 2; t[3] = 2; }
    else { C = T & 0x1f; if (((T >> 5) & 3) == 3) { t[4] = 2; t[3] = (T >> 7) & 1; } else { t[4] = (T >> 7) & 1; t[3] = (T >> 5) & 3; } }
    if ((C & 3) == 3) { t[2] = 2; t[1] = (C >> 4) & 1; t[0] = (((C >> 3) & 1) << 1) | (((C >> 2) & 1) & ~((C >> 3) & 1)); }
    else if (((C >> 2) & 3) == 3) { t[2] = 2; t[1] = 2; t[0] = C & 3; }
    else { t[2] = (C >> 4) & 1; t[1] = (C >> 2) & 3; t[0] = (((C >> 1) & 1) << 1) | ((C & 1) & ~((C >> 1) & 1)); }
}
static void astc_quints(unsigned Q, unsigned q[3]) {
    if (((Q >> 1) & 3) == 3 && ((Q >> 5) & 3) == 0) {
        unsigned q0b = Q & 1;
        q[2] = (q0b << 2) | ((((Q >> 4) & 1) & ~q0b) << 1) | (((Q >> 3) & 1) & ~q0b);
        q[1] = 4; q[0] = 4;
    } else {
        unsigned C;
        if (((Q >> 1) & 3) == 3) { q[2] = 4; C = (((Q >> 3) & 3) << 3) | ((~(Q >> 5) & 3) << 1) | (Q & 1); }
        else { q[2] = (Q >> 5) & 3; C = Q & 0x1f; }
        if ((C & 7) == 5) { q[1] = 4; q[0] = (C >> 3) & 3; }
        else { q[1] = (C >> 3) & 3; q[0] = C & 7; }
    }
}
/* count values of level q from bit position start (upward); val = high digit, low = low bits */
static void astc_ise(const uint8_t *b, int start, int count, int q, unsigned *hi, unsigned *lo) {
    int t = astc_qt[q][0], qu = astc_qt[q][1], n = astc_qt[q][2], p = start, end = start + astc_ise_bits(count, q);
    /* the last group may be short: its missing bits read as zero, never as what follows the sequence */
    #define ISEB(pos, nb) astc_bits_lim(b, (pos), (nb), end)
    for (int i = 0; i < count; ) {
        if (t) {
            unsigned m[5] = {0}, T = 0, tr[5];
            static const int tb[5][2] = {{0,2},{2,2},{4,1},{5,2},{7,1}};   /* which T bits follow each value */
            for (int k = 0; k < 5; k++) {
                m[k] = ISEB(p, n); p += n;
                T |= ISEB(p, tb[k][1]) << tb[k][0]; p += tb[k][1];
            }
            astc_trits(T, tr);
            for (int k = 0; k < 5 && i < count; k++, i++) { hi[i] = tr[k]; lo[i] = m[k]; }
        } else if (qu) {
            unsigned m[3] = {0}, Q = 0, qq[3];
            static const int qb[3][2] = {{0,3},{3,2},{5,2}};
            for (int k = 0; k < 3; k++) {
                m[k] = ISEB(p, n); p += n;
                Q |= ISEB(p, qb[k][1]) << qb[k][0]; p += qb[k][1];
            }
            astc_quints(Q, qq);
            for (int k = 0; k < 3 && i < count; k++, i++) { hi[i] = qq[k]; lo[i] = m[k]; }
        } else { hi[i] = 0; lo[i] = ISEB(p, n); p += n; i++; }
    }
    #undef ISEB
}

static unsigned astc_rep(unsigned v, int n, int to) {   /* replicate n bits to `to` bits */
    unsigned r = 0; int have = 0;
    while (have < to) { int s = to - have; if (s >= n) { r = (r << n) | v; have += n; } else { r = (r << s) | (v >> (n - s)); have += s; } }
    return r;
}
static unsigned astc_unq_color(unsigned hi, unsigned lo, int q) {
    int t = astc_qt[q][0], qu = astc_qt[q][1], n = astc_qt[q][2];
    if (!t && !qu) return astc_rep(lo, n, 8);
    unsigned a = lo & 1, A = a ? 0x1ff : 0, B = 0, C = 0;
    unsigned bb = (lo >> 1) & 1, c = (lo >> 2) & 1, d = (lo >> 3) & 1, e = (lo >> 4) & 1, f = (lo >> 5) & 1;
    if (t) {
        switch (n) {
        case 1: C = 204; break;
        case 2: C = 93; B = (bb << 8) | (bb << 4) | (bb << 2) | (bb << 1); break;
        case 3: C = 44; B = (c << 8) | (bb << 7) | (c << 3) | (bb << 2) | (c << 1) | bb; break;
        case 4: C = 22; B = (d << 8) | (c << 7) | (bb << 6) | (d << 2) | (c << 1) | bb; break;
        case 5: C = 11; B = (e << 8) | (d << 7) | (c << 6) | (bb << 5) | (e << 1) | d; break;
        case 6: C = 5;  B = (f << 8) | (e << 7) | (d << 6) | (c << 5) | (bb << 4) | f; break;
        }
    } else {
        switch (n) {
        case 1: C = 113; break;
        case 2: C = 54; B = (bb << 8) | (bb << 3) | (bb << 2); break;
        case 3: C = 26; B = (c << 8) | (bb << 7) | (c << 2) | (bb << 1) | c; break;
        case 4: C = 13; B = (d << 8) | (c << 7) | (bb << 6) | (d << 1) | c; break;
        case 5: C = 6;  B = (e << 8) | (d << 7) | (c << 6) | (bb << 5) | e; break;
        }
    }
    unsigned T = hi * C + B; T ^= A; T = (A & 0x80) | (T >> 2);
    return T & 0xff;
}
static unsigned astc_unq_weight(unsigned hi, unsigned lo, int q) {
    int t = astc_qt[q][0], qu = astc_qt[q][1], n = astc_qt[q][2];
    unsigned T;
    if (!t && !qu) T = astc_rep(lo, n, 6);
    else if (n == 0) { static const unsigned t3[3] = {0, 32, 63}, q5[5] = {0, 16, 32, 47, 63}; T = t ? t3[hi] : q5[hi]; }
    else {
        unsigned a = lo & 1, A = a ? 0x7f : 0, B = 0, C = 0, bb = (lo >> 1) & 1, c = (lo >> 2) & 1;
        if (t) {
            if (n == 1) C = 50;
            else if (n == 2) { C = 23; B = (bb << 6) | (bb << 2) | bb; }
            else { C = 11; B = (c << 6) | (bb << 5) | (c << 1) | bb; }
        } else {
            if (n == 1) C = 28;
            else { C = 13; B = (bb << 6) | (bb << 1); }
        }
        T = hi * C + B; T ^= A; T = (A & 0x20) | (T >> 2);
    }
    if (T > 32) T++;
    return T;
}

static uint32_t astc_hash52(uint32_t p) {
    p ^= p >> 15; p *= 0xEEDE0891u; p ^= p >> 5; p += p << 16; p ^= p >> 7; p ^= p >> 3; p ^= p << 6; p ^= p >> 17;
    return p;
}
static int astc_partition(int seed, int x, int y, int count, int small) {
    if (small) { x <<= 1; y <<= 1; }
    seed += (count - 1) * 1024;
    uint32_t r = astc_hash52((uint32_t)seed);
    unsigned s[12] = {r & 0xf, (r >> 4) & 0xf, (r >> 8) & 0xf, (r >> 12) & 0xf, (r >> 16) & 0xf, (r >> 20) & 0xf,
                      (r >> 24) & 0xf, (r >> 28) & 0xf, (r >> 18) & 0xf, (r >> 22) & 0xf, (r >> 26) & 0xf, ((r >> 30) | (r << 2)) & 0xf};
    for (int i = 0; i < 12; i++) s[i] *= s[i];
    int sh1, sh2;
    if (seed & 1) { sh1 = (seed & 2) ? 4 : 5; sh2 = count == 3 ? 6 : 5; }
    else { sh1 = count == 3 ? 6 : 5; sh2 = (seed & 2) ? 4 : 5; }
    for (int i = 0; i < 8; i++) s[i] >>= (i & 1) ? sh2 : sh1;
    int a = (int)((s[0] * x + s[1] * y + (r >> 14)) & 0x3f), bq = (int)((s[2] * x + s[3] * y + (r >> 10)) & 0x3f);
    int c = (int)((s[4] * x + s[5] * y + (r >> 6)) & 0x3f), d = (int)((s[6] * x + s[7] * y + (r >> 2)) & 0x3f);
    if (count <= 3) d = 0;
    if (count <= 2) c = 0;
    if (a >= bq && a >= c && a >= d) return 0;
    if (bq >= c && bq >= d) return 1;
    if (c >= d) return 2;
    return 3;
}

static int astc_clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static void astc_bts(int *a, int *b) { *b >>= 1; *b |= *a & 0x80; *a >>= 1; *a &= 0x3f; if (*a & 0x20) *a -= 0x40; }
static int astc_endpoints(int mode, const int *v0, int e0[4], int e1[4]) {
    int v[8]; for (int i = 0; i < 8; i++) v[i] = v0[i];
    switch (mode) {
    case 0: e0[0]=e0[1]=e0[2]=v[0]; e0[3]=255; e1[0]=e1[1]=e1[2]=v[1]; e1[3]=255; return 1;
    case 1: { int L0 = (v[0] >> 2) | (v[1] & 0xc0), L1 = L0 + (v[1] & 0x3f); if (L1 > 255) L1 = 255;
              e0[0]=e0[1]=e0[2]=L0; e0[3]=255; e1[0]=e1[1]=e1[2]=L1; e1[3]=255; return 1; }
    case 4: e0[0]=e0[1]=e0[2]=v[0]; e0[3]=v[2]; e1[0]=e1[1]=e1[2]=v[1]; e1[3]=v[3]; return 1;
    case 5: astc_bts(&v[1], &v[0]); astc_bts(&v[3], &v[2]);
            e0[0]=e0[1]=e0[2]=v[0]; e0[3]=v[2]; e1[0]=e1[1]=e1[2]=astc_clamp(v[0]+v[1]); e1[3]=astc_clamp(v[2]+v[3]); return 1;
    case 6: e1[0]=v[0]; e1[1]=v[1]; e1[2]=v[2]; e1[3]=255;
            e0[0]=(v[0]*v[3])>>8; e0[1]=(v[1]*v[3])>>8; e0[2]=(v[2]*v[3])>>8; e0[3]=255; return 1;
    case 8: case 12: {
        int a0 = mode == 12 ? v[6] : 255, a1 = mode == 12 ? v[7] : 255;
        if (v[1]+v[3]+v[5] >= v[0]+v[2]+v[4]) { e0[0]=v[0]; e0[1]=v[2]; e0[2]=v[4]; e0[3]=a0; e1[0]=v[1]; e1[1]=v[3]; e1[2]=v[5]; e1[3]=a1; }
        else { e0[0]=(v[1]+v[5])>>1; e0[1]=(v[3]+v[5])>>1; e0[2]=v[5]; e0[3]=a1; e1[0]=(v[0]+v[4])>>1; e1[1]=(v[2]+v[4])>>1; e1[2]=v[4]; e1[3]=a0; }
        return 1; }
    case 9: case 13: {
        astc_bts(&v[1], &v[0]); astc_bts(&v[3], &v[2]); astc_bts(&v[5], &v[4]);
        int a0 = 255, a1 = 255;
        if (mode == 13) { astc_bts(&v[7], &v[6]); a0 = v[6]; a1 = astc_clamp(v[6] + v[7]); }
        if (v[1]+v[3]+v[5] >= 0) {
            e0[0]=v[0]; e0[1]=v[2]; e0[2]=v[4]; e0[3]=a0;
            e1[0]=astc_clamp(v[0]+v[1]); e1[1]=astc_clamp(v[2]+v[3]); e1[2]=astc_clamp(v[4]+v[5]); e1[3]=a1;
        } else {
            int r = v[0]+v[1], g = v[2]+v[3], bl = v[4]+v[5];          /* blue contraction first, clamping after */
            e0[0]=astc_clamp((r+bl)>>1); e0[1]=astc_clamp((g+bl)>>1); e0[2]=astc_clamp(bl); e0[3]=a1;
            e1[0]=(v[0]+v[4])>>1; e1[1]=(v[2]+v[4])>>1; e1[2]=v[4]; e1[3]=a0;
        }
        return 1; }
    case 10: e1[0]=v[0]; e1[1]=v[1]; e1[2]=v[2]; e1[3]=v[5];
             e0[0]=(v[0]*v[3])>>8; e0[1]=(v[1]*v[3])>>8; e0[2]=(v[2]*v[3])>>8; e0[3]=v[4]; return 1;
    }
    return 0;      /* HDR modes: not in the LDR profile */
}

static void astc_error(int n, uint8_t *out) { for (int i = 0; i < n; i++) { out[4*i] = 255; out[4*i+1] = 0; out[4*i+2] = 255; out[4*i+3] = 255; } }

static void astc_decode_block(const uint8_t blk[16], int bw, int bh, int srgb, uint8_t *out) {
    int N = bw * bh;
    unsigned mode = astc_bits(blk, 0, 11);
    if ((mode & 0x1ff) == 0x1fc) {                         /* void extent: one colour */
        if ((mode & 0x200) || astc_bits(blk, 10, 2) != 3) { astc_error(N, out); return; }
        unsigned s0 = astc_bits(blk, 12, 13), s1 = astc_bits(blk, 25, 13), t0 = astc_bits(blk, 38, 13), t1 = astc_bits(blk, 51, 13);
        if (!(s0 == 0x1fff && s1 == 0x1fff && t0 == 0x1fff && t1 == 0x1fff) && (s0 >= s1 || t0 >= t1)) { astc_error(N, out); return; }
        uint8_t c[4];
        for (int k = 0; k < 4; k++) {
            unsigned u = astc_bits(blk, 64 + 16 * k, 16);
            c[k] = srgb ? (uint8_t)(u >> 8) : (uint8_t)((u * 255u + 32767u) / 65535u);
        }
        for (int i = 0; i < N; i++) memcpy(out + 4 * i, c, 4);
        return;
    }
    /* block mode: weight grid, weight range, dual plane */
    unsigned bq = (mode >> 4) & 1, H = (mode >> 9) & 1, D = (mode >> 10) & 1, A = (mode >> 5) & 3;
    int xw = 0, yw = 0;
    if (mode & 3) {
        bq |= (mode & 3) << 1;
        unsigned B = (mode >> 7) & 3;
        switch ((mode >> 2) & 3) {
        case 0: xw = B + 4; yw = A + 2; break;
        case 1: xw = B + 8; yw = A + 2; break;
        case 2: xw = A + 2; yw = B + 8; break;
        case 3: B &= 1; if (mode & 0x100) { xw = B + 2; yw = A + 2; } else { xw = A + 2; yw = B + 6; } break;
        }
    } else {
        bq |= ((mode >> 2) & 3) << 1;
        if (((mode >> 2) & 3) == 0) { astc_error(N, out); return; }
        unsigned B = (mode >> 9) & 3;
        switch ((mode >> 7) & 3) {
        case 0: xw = 12; yw = A + 2; break;
        case 1: xw = A + 2; yw = 12; break;
        case 2: xw = A + 6; yw = B + 6; D = 0; H = 0; break;
        case 3: if (((mode >> 5) & 3) == 0) { xw = 6; yw = 10; } else if (((mode >> 5) & 3) == 1) { xw = 10; yw = 6; }
                else { astc_error(N, out); return; } break;
        }
    }
    int wq = (int)(bq - 2) + 6 * (int)H;                     /* 0..11 in the level table */
    int planes = D + 1, wcount = xw * yw * planes;
    int wbits = astc_ise_bits(wcount, wq);
    if (wcount > 64 || wbits < 24 || wbits > 96 || xw > bw || yw > bh) { astc_error(N, out); return; }
    int parts = (int)astc_bits(blk, 11, 2) + 1;
    if (parts == 4 && D) { astc_error(N, out); return; }
    int cem[4], below = 128 - wbits, extra = 0, pindex = 0;
    if (parts == 1) cem[0] = (int)astc_bits(blk, 13, 4);
    else {
        pindex = (int)astc_bits(blk, 13, 10);
        unsigned et = astc_bits(blk, 23, 6);
        if ((et & 3) == 0) for (int i = 0; i < parts; i++) cem[i] = (int)((et >> 2) & 0xf);
        else {
            extra = 3 * parts - 4; below -= extra;
            et |= astc_bits(blk, below, extra) << 6;
            int base = (int)(et & 3) - 1, bp = 2;
            for (int i = 0; i < parts; i++) cem[i] = (int)((((et >> bp++) & 1) + base) << 2);
            for (int i = 0; i < parts; i++) { cem[i] |= (int)((et >> bp) & 3); bp += 2; }
        }
    }
    int nvals = 0;
    for (int i = 0; i < parts; i++) nvals += ((cem[i] >> 2) + 1) * 2;
    if (nvals > 18) { astc_error(N, out); return; }
    int cbits = (parts == 1 ? 111 : 99) - wbits - extra - (D ? 2 : 0);
    if (cbits < 0) cbits = 0;
    int cq = -1;
    for (int q = 20; q >= 0; q--) if (astc_ise_bits(nvals, q) <= cbits) { cq = q; break; }
    if (cq < 4) { astc_error(N, out); return; }
    int ccs = D ? (int)astc_bits(blk, below - 2, 2) : -1;
    ADBG("grid %dx%d planes %d wq %d wbits %d parts %d cem %d %d %d %d nvals %d cq %d cbits %d ccs %d pindex %d\n", xw, yw, planes, wq, wbits, parts, cem[0], cem[1], cem[2], cem[3], nvals, cq, cbits, ccs, pindex);
    /* colour values */
    unsigned hi[18], lo[18]; int cv[18];
    astc_ise(blk, parts == 1 ? 17 : 29, nvals, cq, hi, lo);
    for (int i = 0; i < nvals; i++) cv[i] = (int)astc_unq_color(hi[i], lo[i], cq);
    for (int i = 0; i < nvals; i++) ADBG("cv%d=%u/%u->%d ", i, hi[i], lo[i], cv[i]); ADBG("\n");
    int e0[4][4], e1[4][4], vi = 0;
    for (int i = 0; i < parts; i++) {
        int v8[8] = {0};
        int nv = ((cem[i] >> 2) + 1) * 2;
        for (int k = 0; k < nv; k++) v8[k] = cv[vi + k];
        vi += nv;
        if (!astc_endpoints(cem[i], v8, e0[i], e1[i])) { astc_error(N, out); return; }
    }
    /* weights: stored from the top of the block, bits reversed */
    uint8_t rev[16];
    for (int i = 0; i < 16; i++) { uint8_t x = blk[15 - i], r = 0; for (int k = 0; k < 8; k++) r |= ((x >> k) & 1) << (7 - k); rev[i] = r; }
    unsigned whi[64], wlo[64]; unsigned wv[64 + 16];
    astc_ise(rev, 0, wcount, wq, whi, wlo);
    for (int i = 0; i < wcount; i++) wv[i] = astc_unq_weight(whi[i], wlo[i], wq);
    for (int i = 0; i < wcount; i++) ADBG("%u ", wv[i]); ADBG("<- weights\n");
    for (int i = 0; i < parts; i++) ADBG("e0 %d %d %d %d  e1 %d %d %d %d\n", e0[i][0], e0[i][1], e0[i][2], e0[i][3], e1[i][0], e1[i][1], e1[i][2], e1[i][3]);
    for (int i = wcount; i < 64 + 16; i++) wv[i] = 0;
    int Ds = (1024 + bw / 2) / (bw - 1), Dt = (1024 + bh / 2) / (bh - 1);
    int small = N < 31;
    for (int t = 0; t < bh; t++) for (int s = 0; s < bw; s++) {
        int gs = (Ds * s * (xw - 1) + 32) >> 6, gt = (Dt * t * (yw - 1) + 32) >> 6;
        int js = gs >> 4, fs = gs & 0xf, jt = gt >> 4, ft = gt & 0xf;
        int w11 = (fs * ft + 8) >> 4, w10 = ft - w11, w01 = fs - w11, w00 = 16 - fs - ft + w11;
        int v0 = js + jt * xw, w[2];
        for (int p = 0; p < planes; p++) {
            #define WAT(i) ((i) < xw * yw ? (int)wv[(i) * planes + p] : 0)
            w[p] = (WAT(v0) * w00 + WAT(v0 + 1) * w01 + WAT(v0 + xw) * w10 + WAT(v0 + xw + 1) * w11 + 8) >> 4;
            #undef WAT
        }
        int pi = parts > 1 ? astc_partition(pindex, s, t, parts, small) : 0;
        uint8_t *o = out + 4 * (t * bw + s);
        for (int ch = 0; ch < 4; ch++) {
            int wt = (D && ch == ccs) ? w[1] : w[0];
            unsigned c0 = (unsigned)e0[pi][ch], c1 = (unsigned)e1[pi][ch];
            if (srgb) { c0 = (c0 << 8) | 0x80; c1 = (c1 << 8) | 0x80; } else { c0 = (c0 << 8) | c0; c1 = (c1 << 8) | c1; }
            unsigned C = (c0 * (64 - wt) + c1 * wt + 32) >> 6;
            o[ch] = srgb ? (uint8_t)(C >> 8) : (uint8_t)((C * 255u + 32767u) / 65535u);
        }
    }
}

/* ASTC pixel formats (LDR and sRGB) -> block size; 0 = not ASTC LDR */
static int astc_format(unsigned fmt, int *bw, int *bh, int *srgb) {
    static const uint8_t dims[15][2] = {{4,4},{5,4},{5,5},{6,5},{6,6},{8,5},{8,6},{8,8},{10,5},{10,6},{10,8},{10,10},{12,10},{12,12},{0,0}};
    int i;
    if (fmt >= 186 && fmt <= 200) { i = (int)fmt - 186; *srgb = 1; }      /* MTLPixelFormatASTC_4x4_sRGB .. 12x12_sRGB, 191 unused */
    else if (fmt >= 204 && fmt <= 218) { i = (int)fmt - 204; *srgb = 0; }
    else return 0;
    /* Metal numbers: 4x4 5x4 5x5 6x5 6x6 (+1 gap) 8x5 8x6 8x8 10x5 10x6 10x8 10x10 12x10 12x12 */
    if (i == 5) return 0;
    if (i > 5) i--;
    if (i > 13) return 0;
    *bw = dims[i][0]; *bh = dims[i][1];
    return 1;
}
#endif
