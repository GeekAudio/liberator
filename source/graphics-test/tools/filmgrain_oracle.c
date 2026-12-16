/* Compares video/nmx_filmgrain.h with dav1d's film grain code on random parameter sets and frames; build and run by
   tools/test_filmgrain.py against a dav1d source tree (DAV1D_DIR). Not shipped. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "src/fg_apply.h"
#include "src/filmgrain.h"
#include "nmx_filmgrain.h"

static unsigned long long st = 88172645463325252ull;
static unsigned rnd(unsigned n) { st ^= st << 13; st ^= st >> 7; st ^= st << 17; return (unsigned)((st >> 11) % n); }

static void points(int n, int *val, int *sc, int maxn)
{
    int v = rnd(40);
    for (int i = 0; i < n && i < maxn; i++) { val[i] = v; sc[i] = rnd(256); v += 1 + rnd(((255 - v) / (n - i)) + 1); if (v > 255) v = 255; }
}

int main(int argc, char **argv)
{
    int cases = argc > 1 ? atoi(argv[1]) : 60, bad = 0;
    Dav1dFilmGrainDSPContext dsp8, dsp16;
    dav1d_film_grain_dsp_init_8bpc(&dsp8);
    dav1d_film_grain_dsp_init_16bpc(&dsp16);
    for (int c = 0; c < cases; c++) {
        struct nmx_fg p; memset(&p, 0, sizeof p);
        int bd = (c & 1) ? 10 : 8, w = 17 + rnd(190), h = 9 + rnd(150), mono = 0;
        p.bit_depth = bd; p.seed = rnd(65536); p.mono = mono;
        p.num_y = rnd(4) ? 1 + rnd(14) : 0;
        p.chroma_scaling_from_luma = rnd(4) == 0 && p.num_y;
        p.num_cb = p.chroma_scaling_from_luma ? 0 : rnd(3) ? 1 + rnd(10) : 0;
        p.num_cr = p.chroma_scaling_from_luma ? 0 : rnd(3) ? 1 + rnd(10) : 0;
        if (p.num_y) points(p.num_y, p.y_value, p.y_scaling, 14);
        if (p.num_cb) points(p.num_cb, p.cb_value, p.cb_scaling, 10);
        if (p.num_cr) points(p.num_cr, p.cr_value, p.cr_scaling, 10);
        p.grain_scaling_minus_8 = rnd(4); p.ar_coeff_lag = rnd(4); p.ar_coeff_shift_minus_6 = rnd(4); p.grain_scale_shift = rnd(4);
        for (int i = 0; i < 24; i++) p.ar_y_plus_128[i] = 128 + (int)rnd(41) - 20;
        for (int i = 0; i < 25; i++) { p.ar_cb_plus_128[i] = 128 + (int)rnd(41) - 20; p.ar_cr_plus_128[i] = 128 + (int)rnd(41) - 20; }
        p.cb_mult = rnd(256); p.cb_luma_mult = rnd(256); p.cb_offset = rnd(512); p.cr_mult = rnd(256); p.cr_luma_mult = rnd(256); p.cr_offset = rnd(512);
        p.overlap_flag = rnd(2); p.clip_to_restricted_range = rnd(2); p.matrix_identity = rnd(5) == 0;

        int pix_max = (1 << bd) - 1, cw = (w + 1) / 2, ch = (h + 1) / 2;
        uint16_t *Y = malloc(sizeof(uint16_t) * w * h), *U = malloc(sizeof(uint16_t) * cw * ch), *V = malloc(sizeof(uint16_t) * cw * ch);
        for (int i = 0; i < w * h; i++) Y[i] = rnd(pix_max + 1);
        for (int i = 0; i < cw * ch; i++) { U[i] = rnd(pix_max + 1); V[i] = rnd(pix_max + 1); }
        /* mine: 8 bit in bytes, 10 bit in the high bits of words, chroma interleaved */
        uint32_t bps = bd == 8 ? 1 : 2, yp = w * bps, cp = cw * 2 * bps;
        uint8_t *my = malloc(yp * h), *mc = malloc(cp * ch);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) nmx_fg_put(my, yp, bd, x, y, Y[y * w + x]);
        for (int y = 0; y < ch; y++) for (int x = 0; x < cw; x++) { nmx_fg_put(mc, cp, bd, 2 * x, y, U[y * cw + x]); nmx_fg_put(mc, cp, bd, 2 * x + 1, y, V[y * cw + x]); }
        nmx_fg_apply(&p, w, h, my, yp, mc, cp);

        /* dav1d */
        Dav1dFrameHeader fh; memset(&fh, 0, sizeof fh);
        Dav1dSequenceHeader sh; memset(&sh, 0, sizeof sh);
        Dav1dFilmGrainData *d = &fh.film_grain.data;
        d->seed = p.seed; d->num_y_points = p.num_y;
        for (int i = 0; i < p.num_y; i++) { d->y_points[i][0] = p.y_value[i]; d->y_points[i][1] = p.y_scaling[i]; }
        d->chroma_scaling_from_luma = p.chroma_scaling_from_luma; d->num_uv_points[0] = p.num_cb; d->num_uv_points[1] = p.num_cr;
        for (int i = 0; i < p.num_cb; i++) { d->uv_points[0][i][0] = p.cb_value[i]; d->uv_points[0][i][1] = p.cb_scaling[i]; }
        for (int i = 0; i < p.num_cr; i++) { d->uv_points[1][i][0] = p.cr_value[i]; d->uv_points[1][i][1] = p.cr_scaling[i]; }
        d->scaling_shift = p.grain_scaling_minus_8 + 8; d->ar_coeff_lag = p.ar_coeff_lag;
        for (int i = 0; i < 24; i++) d->ar_coeffs_y[i] = p.ar_y_plus_128[i] - 128;
        for (int i = 0; i < 25; i++) { d->ar_coeffs_uv[0][i] = p.ar_cb_plus_128[i] - 128; d->ar_coeffs_uv[1][i] = p.ar_cr_plus_128[i] - 128; }
        d->ar_coeff_shift = p.ar_coeff_shift_minus_6 + 6; d->grain_scale_shift = p.grain_scale_shift;
        d->uv_mult[0] = p.cb_mult - 128; d->uv_mult[1] = p.cr_mult - 128; d->uv_luma_mult[0] = p.cb_luma_mult - 128; d->uv_luma_mult[1] = p.cr_luma_mult - 128;
        d->uv_offset[0] = p.cb_offset - 256; d->uv_offset[1] = p.cr_offset - 256; d->overlap_flag = p.overlap_flag; d->clip_to_restricted_range = p.clip_to_restricted_range;
        fh.film_grain.present = 1;
        sh.mtrx = p.matrix_identity ? DAV1D_MC_IDENTITY : DAV1D_MC_BT709; sh.hbd = bd > 8;
        Dav1dPicture in, out; memset(&in, 0, sizeof in); memset(&out, 0, sizeof out);
        size_t ps = bd == 8 ? 1 : 2;
        ptrdiff_t ys = ((w * ps + 63) / 64) * 64, cs = ((cw * ps + 63) / 64) * 64;
        uint8_t *buf[2][3];
        for (int k = 0; k < 2; k++) { buf[k][0] = calloc(ys * (h + 2), 1); buf[k][1] = calloc(cs * (ch + 2), 1); buf[k][2] = calloc(cs * (ch + 2), 1); }
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { if (bd == 8) buf[0][0][y * ys + x] = Y[y * w + x]; else ((uint16_t *)(buf[0][0] + y * ys))[x] = Y[y * w + x]; }
        for (int y = 0; y < ch; y++) for (int x = 0; x < cw; x++) {
            if (bd == 8) { buf[0][1][y * cs + x] = U[y * cw + x]; buf[0][2][y * cs + x] = V[y * cw + x]; }
            else { ((uint16_t *)(buf[0][1] + y * cs))[x] = U[y * cw + x]; ((uint16_t *)(buf[0][2] + y * cs))[x] = V[y * cw + x]; }
        }
        for (int k = 0; k < 2; k++) {
            Dav1dPicture *pc = k ? &out : &in;
            pc->p.w = w; pc->p.h = h; pc->p.layout = DAV1D_PIXEL_LAYOUT_I420; pc->p.bpc = bd;
            pc->stride[0] = ys; pc->stride[1] = cs; pc->data[0] = buf[k][0]; pc->data[1] = buf[k][1]; pc->data[2] = buf[k][2];
            pc->frame_hdr = &fh; pc->seq_hdr = &sh;
        }
        if (bd == 8) dav1d_apply_grain_8bpc(&dsp8, &out, &in); else dav1d_apply_grain_16bpc(&dsp16, &out, &in);
        int diff = 0, changed = 0;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) changed += nmx_fg_get(my, yp, bd, x, y) != (int)Y[y * w + x];
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            int a = nmx_fg_get(my, yp, bd, x, y), b = bd == 8 ? buf[1][0][y * ys + x] : ((uint16_t *)(buf[1][0] + y * ys))[x];
            diff += a != b;
        }
        for (int y = 0; y < ch; y++) for (int x = 0; x < cw; x++) for (int q = 0; q < 2; q++) {
            int a = nmx_fg_get(mc, cp, bd, 2 * x + q, y);
            int b = bd == 8 ? buf[1][1 + q][y * cs + x] : ((uint16_t *)(buf[1][1 + q] + y * cs))[x];
            diff += a != b;
        }
        printf("case %d changed=%d %dbit %dx%d y=%d cb=%d cr=%d cfl=%d lag=%d overlap=%d clip=%d: %s%s\n", c, changed, bd, w, h, p.num_y, p.num_cb, p.num_cr, p.chroma_scaling_from_luma, p.ar_coeff_lag,
               p.overlap_flag, p.clip_to_restricted_range, diff ? "DIFF " : "same", diff ? "" : "");
        if (diff) { printf("  %d samples differ\n", diff); bad++; }
        free(Y); free(U); free(V); free(my); free(mc);
        for (int k = 0; k < 2; k++) for (int q = 0; q < 3; q++) free(buf[k][q]);
    }
    printf("%s %d\n", bad ? "FAILED" : "ALLSAME", bad);
    return bad != 0;
}
