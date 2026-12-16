/*
 * AV1 film grain synthesis (AV1 Bitstream & Decoding Process Specification, section 7.18.3) for decoded 4:2:0 frames in host
 * memory: the decoder's output carries no grain (the Vulkan decode profile does not ask the device for it), and this adds it.
 * Written from the specification's process; the Gaussian table is the specification's (video/vendor/gaussian_sequence.h).
 * Samples: 8 bit in bytes, or 10 bit in the high bits of 16-bit words (Vulkan's G10X6 layout). The chroma plane is interleaved
 * (Cb, Cr). Pure C over buffers; tools/test_filmgrain.py compares it with dav1d's implementation sample for sample.
 */
#ifndef NMX_FILMGRAIN_H
#define NMX_FILMGRAIN_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "vendor/gaussian_sequence.h"

struct nmx_fg {
    int seed;
    int num_y, num_cb, num_cr;
    int y_value[14], y_scaling[14], cb_value[10], cb_scaling[10], cr_value[10], cr_scaling[10];
    int chroma_scaling_from_luma;
    int grain_scaling_minus_8, ar_coeff_lag;
    int ar_y_plus_128[24], ar_cb_plus_128[25], ar_cr_plus_128[25];
    int ar_coeff_shift_minus_6, grain_scale_shift;
    int cb_mult, cb_luma_mult, cb_offset, cr_mult, cr_luma_mult, cr_offset;
    int overlap_flag, clip_to_restricted_range;
    int bit_depth;                  /* 8 or 10 */
    int mono;                       /* no chroma planes */
    int matrix_identity;            /* matrix_coefficients == MC_IDENTITY */
};

#define NMX_FG_W 82
#define NMX_FG_H 73

static inline int nmx_fg_round2(int x, int n) { return n ? (x + (1 << (n - 1))) >> n : x; }
static inline int nmx_fg_clip3(int lo, int hi, int x) { return x < lo ? lo : x > hi ? hi : x; }

struct nmx_fg_rng { unsigned reg; };
static inline int nmx_fg_rand(struct nmx_fg_rng *r, int bits)
{
    unsigned x = r->reg, bit = ((x >> 0) ^ (x >> 1) ^ (x >> 3) ^ (x >> 12)) & 1;

    x = (x >> 1) | (bit << 15);
    r->reg = x;
    return (int)((x >> (16 - bits)) & ((1u << bits) - 1));
}

/* 7.18.3.4: the scaling function as a 256-entry table */
static inline void nmx_fg_scaling_lut(int n, const int *value, const int *scaling, uint8_t lut[256])
{
    int i, x;

    memset(lut, 0, 256);
    if (n == 0)
        return;
    for (i = 0; i < value[0]; i++)
        lut[i] = (uint8_t)scaling[0];
    for (i = 0; i < n - 1; i++) {
        int dy = scaling[i + 1] - scaling[i], dx = value[i + 1] - value[i];
        int delta = dy * ((65536 + (dx >> 1)) / dx);

        for (x = 0; x < dx; x++)
            lut[value[i] + x] = (uint8_t)(scaling[i] + ((x * delta + 32768) >> 16));
    }
    for (i = value[n - 1]; i < 256; i++)
        lut[i] = (uint8_t)scaling[n - 1];
}

static inline int nmx_fg_scale(const uint8_t lut[256], int bd, int index)
{
    int shift = bd - 8, x = index >> shift, rem = index - (x << shift);

    if (bd == 8 || x == 255)
        return lut[x];
    return lut[x] + nmx_fg_round2((lut[x + 1] - lut[x]) * rem, shift);
}

/* 7.18.3.3: the grain templates (luma 73x82; chroma 38x44 for 4:2:0) */
static inline void nmx_fg_generate(const struct nmx_fg *p, int8_t *dummy, int luma[NMX_FG_H][NMX_FG_W], int cb[NMX_FG_H][NMX_FG_W], int cr[NMX_FG_H][NMX_FG_W])
{
    int bd = p->bit_depth, shift = 12 - bd + p->grain_scale_shift;
    int center = 128 << (bd - 8), gmin = -center, gmax = (256 << (bd - 8)) - 1 - center;
    int arshift = p->ar_coeff_shift_minus_6 + 6, lag = p->ar_coeff_lag;
    int y, x, dr, dc, pos, cw = 44, ch = 38;
    struct nmx_fg_rng r;

    (void)dummy;
    r.reg = (unsigned)p->seed;
    for (y = 0; y < NMX_FG_H; y++)
        for (x = 0; x < NMX_FG_W; x++) {
            int g = 0;

            if (p->num_y)
                g = nmx_gaussian_sequence[nmx_fg_rand(&r, 11)];
            luma[y][x] = nmx_fg_round2(g, shift);
        }
    for (y = 3; y < NMX_FG_H; y++)
        for (x = 3; x < NMX_FG_W - 3; x++) {
            int sum = 0;

            pos = 0;
            for (dr = -lag; dr <= 0; dr++)
                for (dc = -lag; dc <= lag; dc++) {
                    if (dr == 0 && dc == 0)
                        goto done_y;
                    sum += luma[y + dr][x + dc] * (p->ar_y_plus_128[pos] - 128);
                    pos++;
                }
done_y:
            luma[y][x] = nmx_fg_clip3(gmin, gmax, luma[y][x] + nmx_fg_round2(sum, arshift));
        }
    if (p->mono)
        return;
    for (int plane = 1; plane <= 2; plane++) {
        int (*g)[NMX_FG_W] = plane == 1 ? cb : cr;
        const int *ar = plane == 1 ? p->ar_cb_plus_128 : p->ar_cr_plus_128;
        int npts = plane == 1 ? p->num_cb : p->num_cr;

        r.reg = (unsigned)p->seed ^ (plane == 1 ? 0xb524u : 0x49d8u);
        for (y = 0; y < ch; y++)
            for (x = 0; x < cw; x++) {
                int v = 0;

                if (npts || p->chroma_scaling_from_luma)
                    v = nmx_gaussian_sequence[nmx_fg_rand(&r, 11)];
                g[y][x] = nmx_fg_round2(v, shift);
            }
        for (y = 3; y < ch; y++)
            for (x = 3; x < cw - 3; x++) {
                int sum = 0;

                pos = 0;
                for (dr = -lag; dr <= 0; dr++)
                    for (dc = -lag; dc <= lag; dc++) {
                        int c = ar[pos] - 128;

                        if (dr == 0 && dc == 0) {
                            if (p->num_y) {
                                int l = 0, lx = ((x - 3) << 1) + 3, ly = ((y - 3) << 1) + 3, i, j;

                                for (i = 0; i <= 1; i++)
                                    for (j = 0; j <= 1; j++)
                                        l += luma[ly + i][lx + j];
                                l = nmx_fg_round2(l, 2);
                                sum += l * c;
                            }
                            goto done_c;
                        }
                        sum += c * g[y + dr][x + dc];
                        pos++;
                    }
done_c:
                g[y][x] = nmx_fg_clip3(gmin, gmax, g[y][x] + nmx_fg_round2(sum, arshift));
            }
    }
}

static inline int nmx_fg_get(const uint8_t *base, uint32_t pitch, int bd, int x, int y)
{
    return bd == 8 ? base[(size_t)y * pitch + x] : (int)(((const uint16_t *)(const void *)(base + (size_t)y * pitch))[x] >> 6);
}
static inline void nmx_fg_put(uint8_t *base, uint32_t pitch, int bd, int x, int y, int v)
{
    if (bd == 8)
        base[(size_t)y * pitch + x] = (uint8_t)v;
    else
        ((uint16_t *)(void *)(base + (size_t)y * pitch))[x] = (uint16_t)(v << 6);
}

/* 7.18.3.5: adds the grain to a w x h frame in place. Returns 0, or -1 when memory runs out. */
static inline int nmx_fg_apply(const struct nmx_fg *p, uint32_t w, uint32_t h, uint8_t *yp, uint32_t ypitch, uint8_t *cp, uint32_t cpitch)
{
    int bd = p->bit_depth, center = 128 << (bd - 8), gmin = -center, gmax = (256 << (bd - 8)) - 1 - center;
    int (*grain[3])[NMX_FG_W];
    uint8_t lut[3][256];
    int nplanes = p->mono ? 1 : 3, pl, stripes, wide = (int)w + 128;
    int16_t *stripe[3] = { 0, 0, 0 };
    int16_t *noise[3] = { 0, 0, 0 };
    int pw[3], ph[3], rc = -1;
    int sx[3] = { 0, 1, 1 }, sy[3] = { 0, 1, 1 };
    struct nmx_fg_rng r;
    int lumaNum, x, y, i, j;

    for (pl = 0; pl < 3; pl++)
        grain[pl] = (int (*)[NMX_FG_W])calloc(NMX_FG_H, sizeof(*grain[pl]));
    if (!grain[0] || !grain[1] || !grain[2])
        goto out;
    nmx_fg_generate(p, 0, grain[0], grain[1], grain[2]);
    nmx_fg_scaling_lut(p->num_y, p->y_value, p->y_scaling, lut[0]);
    if (p->chroma_scaling_from_luma) {
        memcpy(lut[1], lut[0], 256);
        memcpy(lut[2], lut[0], 256);
    } else {
        nmx_fg_scaling_lut(p->num_cb, p->cb_value, p->cb_scaling, lut[1]);
        nmx_fg_scaling_lut(p->num_cr, p->cr_value, p->cr_scaling, lut[2]);
    }
    stripes = (((int)h + 1) / 2 + 15) / 16;
    for (pl = 0; pl < nplanes; pl++) {
        pw[pl] = ((int)w + sx[pl]) >> sx[pl];
        ph[pl] = ((int)h + sy[pl]) >> sy[pl];
        stripe[pl] = (int16_t *)calloc((size_t)stripes * 34 * wide, sizeof(int16_t));
        noise[pl] = (int16_t *)calloc((size_t)pw[pl] * ph[pl], sizeof(int16_t));
        if (!stripe[pl] || !noise[pl])
            goto out;
    }
#define ST(pl, n, row, col) stripe[pl][((size_t)(n) * 34 + (row)) * wide + (col)]
    /* noise stripes */
    lumaNum = 0;
    for (y = 0; y < ((int)h + 1) / 2; y += 16) {
        r.reg = (unsigned)p->seed;
        r.reg ^= (unsigned)(((lumaNum * 37 + 178) & 255) << 8);
        r.reg ^= (unsigned)((lumaNum * 173 + 105) & 255);
        for (x = 0; x < ((int)w + 1) / 2; x += 16) {
            int rnd = nmx_fg_rand(&r, 8), offx = rnd >> 4, offy = rnd & 15;

            for (pl = 0; pl < nplanes; pl++) {
                int psx = sx[pl], psy = sy[pl];
                int pox = psx ? 6 + offx : 9 + offx * 2, poy = psy ? 6 + offy : 9 + offy * 2;

                for (i = 0; i < (34 >> psy); i++)
                    for (j = 0; j < (34 >> psx); j++) {
                        int g = grain[pl][poy + i][pox + j];

                        if (psx == 0) {
                            if (j < 2 && p->overlap_flag && x > 0) {
                                int old = ST(pl, lumaNum, i, x * 2 + j);

                                g = j == 0 ? old * 27 + g * 17 : old * 17 + g * 27;
                                g = nmx_fg_clip3(gmin, gmax, nmx_fg_round2(g, 5));
                            }
                            ST(pl, lumaNum, i, x * 2 + j) = (int16_t)g;
                        } else {
                            if (j == 0 && p->overlap_flag && x > 0) {
                                int old = ST(pl, lumaNum, i, x + j);

                                g = old * 23 + g * 22;
                                g = nmx_fg_clip3(gmin, gmax, nmx_fg_round2(g, 5));
                            }
                            ST(pl, lumaNum, i, x + j) = (int16_t)g;
                        }
                    }
            }
        }
        lumaNum++;
    }
    /* the noise image, with the vertical overlap between stripes */
    for (pl = 0; pl < nplanes; pl++) {
        int psy = sy[pl];

        for (y = 0; y < ph[pl]; y++) {
            int ln = y >> (5 - psy), ii = y - (ln << (5 - psy));

            for (x = 0; x < pw[pl]; x++) {
                int g = ST(pl, ln, ii, x);

                if (psy == 0) {
                    if (ii < 2 && ln > 0 && p->overlap_flag) {
                        int old = ST(pl, ln - 1, ii + 32, x);

                        g = ii == 0 ? old * 27 + g * 17 : old * 17 + g * 27;
                        g = nmx_fg_clip3(gmin, gmax, nmx_fg_round2(g, 5));
                    }
                } else if (ii < 1 && ln > 0 && p->overlap_flag) {
                    int old = ST(pl, ln - 1, ii + 16, x);

                    g = old * 23 + g * 22;
                    g = nmx_fg_clip3(gmin, gmax, nmx_fg_round2(g, 5));
                }
                noise[pl][(size_t)y * pw[pl] + x] = (int16_t)g;
            }
        }
    }
#undef ST
    /* blend: chroma first, from the luma before its noise is added (the specification reads the unmodified luma) */
    {
        int minv, maxl, maxc, sshift = p->grain_scaling_minus_8 + 8, pix_max = (256 << (bd - 8)) - 1;

        if (p->clip_to_restricted_range) {
            minv = 16 << (bd - 8); maxl = 235 << (bd - 8);
            maxc = p->matrix_identity ? maxl : 240 << (bd - 8);
        } else {
            minv = 0; maxl = maxc = pix_max;
        }
        if (!p->mono) {
            for (pl = 1; pl <= 2; pl++) {
                int npts = pl == 1 ? p->num_cb : p->num_cr;
                int lm = pl == 1 ? p->cb_luma_mult : p->cr_luma_mult, m = pl == 1 ? p->cb_mult : p->cr_mult, off = pl == 1 ? p->cb_offset : p->cr_offset;

                if (!npts && !p->chroma_scaling_from_luma)
                    continue;
                for (y = 0; y < ph[pl]; y++)
                    for (x = 0; x < pw[pl]; x++) {
                        int lx = x << 1, ly = y << 1, lnx = lx + 1 < (int)w ? lx + 1 : (int)w - 1, avg, orig, combined, nz;

                        if (ly >= (int)h) ly = (int)h - 1;
                        avg = nmx_fg_round2(nmx_fg_get(yp, ypitch, bd, lx, ly) + nmx_fg_get(yp, ypitch, bd, lnx, ly), 1);
                        orig = nmx_fg_get(cp, cpitch, bd, x * 2 + (pl - 1), y);
                        if (p->chroma_scaling_from_luma) {
                            combined = avg;
                        } else {
                            int merged = (lm - 128) * avg + (m - 128) * orig;

                            combined = nmx_fg_clip3(0, pix_max, (merged >> 6) + ((off - 256) << (bd - 8)));
                        }
                        nz = noise[pl][(size_t)y * pw[pl] + x];
                        nz = nmx_fg_round2(nmx_fg_scale(lut[pl], bd, combined) * nz, sshift);
                        nmx_fg_put(cp, cpitch, bd, x * 2 + (pl - 1), y, nmx_fg_clip3(minv, maxc, orig + nz));
                    }
            }
        }
        if (p->num_y) {
            for (y = 0; y < (int)h; y++)
                for (x = 0; x < (int)w; x++) {
                    int orig = nmx_fg_get(yp, ypitch, bd, x, y), nz = noise[0][(size_t)y * pw[0] + x];

                    nz = nmx_fg_round2(nmx_fg_scale(lut[0], bd, orig) * nz, sshift);
                    nmx_fg_put(yp, ypitch, bd, x, y, nmx_fg_clip3(minv, maxl, orig + nz));
                }
        }
    }
    rc = 0;
out:
    for (pl = 0; pl < 3; pl++) {
        free(grain[pl]);
        free(stripe[pl]);
        free(noise[pl]);
    }
    return rc;
}

#endif
