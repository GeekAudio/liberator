/*
 * H.265 / HEVC (ITU-T H.265 / ISO 23008-2) front end for hardware decode through Vulkan video: NAL units, video, sequence and picture parameter
 * sets, the slice segment header up to the reference picture set and temporal MVP flag, picture order count (8.3.1), the reference picture set
 * (8.3.2) and the decoded picture buffer it implies. Vulkan video decode leaves exactly these to the application; the slices themselves are the GPU's.
 *
 * Main and Main 10 (4:2:0, 8 and 10 bit) with frame coding; other profiles, and the SPS/PPS extensions, are refused so that VideoToolbox uses
 * another decoder. The VUI is not read (nothing after it is needed for those profiles). Pure C over byte buffers, shared with the host tests
 * (tools/test_hevc.py), which compare every syntax element with the trace of an independent parser on streams made by a real encoder.
 */
#ifndef NMX_HEVC_H
#define NMX_HEVC_H

#include <stdint.h>
#include <string.h>
#include "nmx_h264.h"       /* the bit reader, exp-Golomb codes, NAL unescaping */

#define NMX_HEVC_MAX_VPS 16
#define NMX_HEVC_MAX_SPS 16
#define NMX_HEVC_MAX_PPS 64
#define NMX_HEVC_MAX_RPS 65
#define NMX_HEVC_MAX_DPB 16

enum { NMX_HEVC_OK = 0, NMX_HEVC_EBITS = -1, NMX_HEVC_EUNSUPPORTED = -2, NMX_HEVC_ENOPARAM = -3, NMX_HEVC_EINVAL = -5, NMX_HEVC_EREF = -6 };

struct nmx_hevc_ptl {
    uint8_t profile_space, tier, profile_idc, progressive, interlaced, non_packed, frame_only, level_idc;
    uint32_t compat;
};

struct nmx_hevc_vps {
    uint8_t valid, id, max_sub_layers_minus1, temporal_id_nesting, sub_layer_ordering_info_present;
    struct nmx_hevc_ptl ptl;
    uint8_t max_dec_pic_buffering_minus1[8], max_num_reorder_pics[8];
    uint32_t max_latency_increase_plus1[8];
};

struct nmx_hevc_rps {
    uint8_t inter, delta_rps_sign, num_negative, num_positive;
    uint32_t delta_idx_minus1, abs_delta_rps_minus1;
    uint16_t use_delta_flag, used_by_curr_pic_flag;     /* raw syntax of the inter prediction, bit j = flag j */
    int32_t delta_poc_s0[16], delta_poc_s1[16];          /* derived: DeltaPocS0 (negative), DeltaPocS1 (positive) */
    uint8_t used_s0[16], used_s1[16];
    uint8_t num_delta_pocs;
};

struct nmx_hevc_scaling {
    uint8_t sl4[6][16], sl8[6][64], sl16[6][64], sl32[2][64], dc16[6], dc32[2];
};

struct nmx_hevc_sps {
    uint8_t valid, id, vps_id, max_sub_layers_minus1, temporal_id_nesting;
    struct nmx_hevc_ptl ptl;
    uint8_t chroma_format_idc, separate_colour_plane, conformance_window;
    uint32_t width, height, conf_left, conf_right, conf_top, conf_bottom;
    uint8_t bit_depth_luma_minus8, bit_depth_chroma_minus8, log2_max_poc_lsb_minus4, sub_layer_ordering_info_present;
    uint8_t max_dec_pic_buffering_minus1[8], max_num_reorder_pics[8];
    uint32_t max_latency_increase_plus1[8];
    uint8_t log2_min_cb_minus3, log2_diff_max_min_cb, log2_min_tb_minus2, log2_diff_max_min_tb, max_th_depth_inter, max_th_depth_intra;
    uint8_t scaling_list_enabled, scaling_list_data_present;
    struct nmx_hevc_scaling sl;
    uint8_t amp_enabled, sao_enabled, pcm_enabled, pcm_bit_depth_luma_minus1, pcm_bit_depth_chroma_minus1, log2_min_pcm_cb_minus3, log2_diff_max_min_pcm_cb, pcm_loop_filter_disabled;
    uint8_t num_short_term_rps, long_term_ref_pics_present, num_long_term_ref_pics_sps, temporal_mvp_enabled, strong_intra_smoothing, vui_present;
    struct nmx_hevc_rps rps[NMX_HEVC_MAX_RPS];
    uint16_t lt_ref_pic_poc_lsb_sps[32];
    uint8_t used_by_curr_pic_lt_sps[32];
    uint32_t pic_size_in_ctbs;      /* derived */
};

struct nmx_hevc_pps {
    uint8_t valid, id, sps_id, dependent_slice_segments_enabled, output_flag_present, num_extra_slice_header_bits, sign_data_hiding, cabac_init_present;
    uint8_t num_ref_idx_l0_default_minus1, num_ref_idx_l1_default_minus1;
    int8_t init_qp_minus26;
    uint8_t constrained_intra_pred, transform_skip_enabled, cu_qp_delta_enabled, diff_cu_qp_delta_depth;
    int8_t cb_qp_offset, cr_qp_offset;
    uint8_t slice_chroma_qp_offsets_present, weighted_pred, weighted_bipred, transquant_bypass_enabled, tiles_enabled, entropy_coding_sync_enabled;
    uint8_t num_tile_columns_minus1, num_tile_rows_minus1, uniform_spacing;
    uint16_t column_width_minus1[20], row_height_minus1[22];
    uint8_t loop_filter_across_tiles, loop_filter_across_slices, deblocking_filter_control_present, deblocking_filter_override_enabled, deblocking_filter_disabled;
    int8_t beta_offset_div2, tc_offset_div2;
    uint8_t scaling_list_data_present;
    struct nmx_hevc_scaling sl;
    uint8_t lists_modification_present, log2_parallel_merge_level_minus2, slice_segment_header_extension_present, extension_present;
};

/* NAL unit types (Table 7-1) */
enum {
    NMX_HEVC_TRAIL_N = 0, NMX_HEVC_TRAIL_R = 1, NMX_HEVC_TSA_N = 2, NMX_HEVC_RADL_N = 6, NMX_HEVC_RADL_R = 7, NMX_HEVC_RASL_N = 8, NMX_HEVC_RASL_R = 9,
    NMX_HEVC_BLA_W_LP = 16, NMX_HEVC_BLA_N_LP = 18, NMX_HEVC_IDR_W_RADL = 19, NMX_HEVC_IDR_N_LP = 20, NMX_HEVC_CRA = 21,
    NMX_HEVC_VPS = 32, NMX_HEVC_SPS = 33, NMX_HEVC_PPS = 34, NMX_HEVC_EOS = 36, NMX_HEVC_EOB = 37
};

static const uint8_t nmx_hevc_default_intra[64] = {
    16, 16, 16, 16, 17, 18, 21, 24, 16, 16, 16, 16, 17, 19, 22, 25, 16, 16, 17, 18, 20, 22, 25, 29, 16, 16, 18, 21, 24, 27, 31, 36,
    17, 17, 20, 24, 30, 35, 41, 47, 18, 19, 22, 27, 35, 44, 54, 65, 21, 22, 25, 31, 41, 54, 70, 88, 24, 25, 29, 36, 47, 65, 88, 115 };
static const uint8_t nmx_hevc_default_inter[64] = {
    16, 16, 16, 16, 17, 18, 20, 24, 16, 16, 16, 17, 18, 20, 24, 25, 16, 16, 17, 18, 20, 24, 25, 28, 16, 17, 18, 20, 24, 25, 28, 33,
    17, 18, 20, 24, 25, 28, 33, 41, 18, 20, 24, 25, 28, 33, 41, 54, 20, 24, 25, 28, 33, 41, 54, 71, 24, 25, 28, 33, 41, 54, 71, 91 };

/* 7.3.4 and Tables 7-5, 7-6: scaling_list_data(), with the prediction from a reference list and the defaults applied */
static inline void nmx_hevc_scaling_default(struct nmx_hevc_scaling *s)
{
    int m;

    for (m = 0; m < 6; m++) {
        memset(s->sl4[m], 16, 16);
        memcpy(s->sl8[m], m < 3 ? nmx_hevc_default_intra : nmx_hevc_default_inter, 64);
        memcpy(s->sl16[m], m < 3 ? nmx_hevc_default_intra : nmx_hevc_default_inter, 64);
        s->dc16[m] = 16;
    }
    for (m = 0; m < 2; m++) {
        memcpy(s->sl32[m], m == 0 ? nmx_hevc_default_intra : nmx_hevc_default_inter, 64);
        s->dc32[m] = 16;
    }
}

static inline int nmx_hevc_scaling_data(struct nmx_h26x_reader *r, struct nmx_hevc_scaling *s, int chroma_format_idc)
{
    int size, m;
    struct nmx_h26x_reader q = *r;

    q.tr = 0;
    nmx_hevc_scaling_default(s);
    for (size = 0; size < 4; size++) {
        for (m = 0; m < 6; m += (size == 3) ? 3 : 1) {
            uint8_t *list;
            uint8_t *dc = 0;
            int coef_num = size == 0 ? 16 : 64;

            list = size == 0 ? s->sl4[m] : size == 1 ? s->sl8[m] : size == 2 ? s->sl16[m] : s->sl32[m / 3];
            if (size == 2) dc = &s->dc16[m];
            if (size == 3) dc = &s->dc32[m / 3];
            if (!nmx_br(&q.b, 1)) {                     /* scaling_list_pred_mode_flag = 0: copy a list, or the default */
                uint32_t delta = nmx_rd_ue(&q, 0);
                int ref = (int)m - (int)delta * (size == 3 ? 3 : 1);

                if (delta > (uint32_t)(size == 3 ? m / 3 : m))
                    return NMX_HEVC_EINVAL;
                if (delta == 0) {
                    if (size == 0) memset(list, 16, 16); else memcpy(list, m < (size == 3 ? 1 : 3) ? nmx_hevc_default_intra : nmx_hevc_default_inter, 64);
                    if (dc) *dc = 16;
                } else {
                    const uint8_t *src = size == 0 ? s->sl4[ref] : size == 1 ? s->sl8[ref] : size == 2 ? s->sl16[ref] : s->sl32[ref / 3];

                    memcpy(list, src, (size_t)coef_num);
                    if (dc) *dc = size == 2 ? s->dc16[ref] : s->dc32[ref / 3];
                }
            } else {
                int next = 8, i;

                if (size > 1) {
                    next = nmx_rd_se(&q, 0) + 8;
                    *dc = (uint8_t)next;
                }
                for (i = 0; i < coef_num; i++) {
                    int d = nmx_rd_se(&q, 0);

                    next = (next + d + 256) & 255;
                    list[i] = (uint8_t)next;
                }
            }
        }
    }
    (void)chroma_format_idc;
    r->b = q.b;
    return q.b.err ? NMX_HEVC_EBITS : NMX_HEVC_OK;
}

/* 7.3.7: st_ref_pic_set(idx). sets: the SPS's sets decoded so far; count: num_short_term_ref_pic_sets (the slice header's own set is idx == count). */
static inline int nmx_hevc_st_rps(struct nmx_h26x_reader *r, struct nmx_hevc_rps *out, const struct nmx_hevc_rps *sets, int idx, int count)
{
    struct nmx_hevc_rps *o = out;
    int i;

    memset(o, 0, sizeof(*o));
    if (idx != 0)
        o->inter = (uint8_t)nmx_rd_u(r, 1, "inter_ref_pic_set_prediction_flag");
    if (o->inter) {
        const struct nmx_hevc_rps *ref;
        int ref_idx, j, k, delta_rps;
        uint32_t used[17], use_delta[17];

        if (idx == count)
            o->delta_idx_minus1 = nmx_rd_ue(r, "delta_idx_minus1");
        if (o->delta_idx_minus1 >= (uint32_t)idx)      /* compared before the +1, which would wrap */
            return NMX_HEVC_EINVAL;
        ref_idx = idx - (int)(o->delta_idx_minus1 + 1);
        ref = &sets[ref_idx];
        if (ref->num_delta_pocs > 16)                   /* used[] and use_delta[] hold 17 entries */
            return NMX_HEVC_EINVAL;
        o->delta_rps_sign = (uint8_t)nmx_rd_u(r, 1, "delta_rps_sign");
        o->abs_delta_rps_minus1 = nmx_rd_ue(r, "abs_delta_rps_minus1");
        if (o->abs_delta_rps_minus1 > 32767)
            return NMX_HEVC_EINVAL;
        delta_rps = (1 - 2 * o->delta_rps_sign) * (int)(o->abs_delta_rps_minus1 + 1);
        for (j = 0; j <= ref->num_delta_pocs; j++) {
            used[j] = nmx_rd_u(r, 1, "used_by_curr_pic_flag");
            use_delta[j] = 1;
            if (!used[j])
                use_delta[j] = nmx_rd_u(r, 1, "use_delta_flag");
            if (used[j]) o->used_by_curr_pic_flag |= (uint16_t)(1u << j);
            if (use_delta[j]) o->use_delta_flag |= (uint16_t)(1u << j);
        }
        i = 0;
        for (j = ref->num_positive - 1; j >= 0; j--) {
            int dp = ref->delta_poc_s1[j] + delta_rps;

            if (dp < 0 && use_delta[ref->num_negative + j] && i < 16) { o->delta_poc_s0[i] = dp; o->used_s0[i++] = (uint8_t)used[ref->num_negative + j]; }
        }
        if (delta_rps < 0 && use_delta[ref->num_delta_pocs] && i < 16) { o->delta_poc_s0[i] = delta_rps; o->used_s0[i++] = (uint8_t)used[ref->num_delta_pocs]; }
        for (j = 0; j < ref->num_negative; j++) {
            int dp = ref->delta_poc_s0[j] + delta_rps;

            if (dp < 0 && use_delta[j] && i < 16) { o->delta_poc_s0[i] = dp; o->used_s0[i++] = (uint8_t)used[j]; }
        }
        o->num_negative = (uint8_t)i;
        i = 0;
        for (j = ref->num_negative - 1; j >= 0; j--) {
            int dp = ref->delta_poc_s0[j] + delta_rps;

            if (dp > 0 && use_delta[j] && i < 16) { o->delta_poc_s1[i] = dp; o->used_s1[i++] = (uint8_t)used[j]; }
        }
        if (delta_rps > 0 && use_delta[ref->num_delta_pocs] && i < 16) { o->delta_poc_s1[i] = delta_rps; o->used_s1[i++] = (uint8_t)used[ref->num_delta_pocs]; }
        for (j = 0; j < ref->num_positive; j++) {
            int dp = ref->delta_poc_s1[j] + delta_rps;

            if (dp > 0 && use_delta[ref->num_negative + j] && i < 16) { o->delta_poc_s1[i] = dp; o->used_s1[i++] = (uint8_t)used[ref->num_negative + j]; }
        }
        o->num_positive = (uint8_t)i;
        if (o->num_negative + o->num_positive > 16)
            return NMX_HEVC_EINVAL;
        (void)k;
    } else {
        uint32_t nn = nmx_rd_ue(r, "num_negative_pics"), np = nmx_rd_ue(r, "num_positive_pics");
        int32_t prev = 0;

        if (nn > 16 || np > 16 || nn + np > 16)
            return NMX_HEVC_EINVAL;
        o->num_negative = (uint8_t)nn;
        o->num_positive = (uint8_t)np;
        for (i = 0; i < (int)nn; i++) {
            uint32_t dv = nmx_rd_ue(r, "delta_poc_s0_minus1");

            if (dv > 32767) return NMX_HEVC_EINVAL;
            prev -= (int32_t)dv + 1;
            o->delta_poc_s0[i] = prev;
            o->used_s0[i] = (uint8_t)nmx_rd_u(r, 1, "used_by_curr_pic_s0_flag");
        }
        prev = 0;
        for (i = 0; i < (int)np; i++) {
            uint32_t dv = nmx_rd_ue(r, "delta_poc_s1_minus1");

            if (dv > 32767) return NMX_HEVC_EINVAL;
            prev += (int32_t)dv + 1;
            o->delta_poc_s1[i] = prev;
            o->used_s1[i] = (uint8_t)nmx_rd_u(r, 1, "used_by_curr_pic_s1_flag");
        }
    }
    o->num_delta_pocs = (uint8_t)(o->num_negative + o->num_positive);
    return r->b.err ? NMX_HEVC_EBITS : NMX_HEVC_OK;
}

/* 7.3.3: profile_tier_level(1, max_sub_layers_minus1) */
static inline void nmx_hevc_ptl(struct nmx_h26x_reader *r, struct nmx_hevc_ptl *p, int max_sub_layers_minus1)
{
    int i, prof[8] = { 0 }, lev[8] = { 0 };

    memset(p, 0, sizeof(*p));
    p->profile_space = (uint8_t)nmx_rd_u(r, 2, "general_profile_space");
    p->tier = (uint8_t)nmx_rd_u(r, 1, "general_tier_flag");
    p->profile_idc = (uint8_t)nmx_rd_u(r, 5, "general_profile_idc");
    for (i = 0; i < 32; i++)
        p->compat |= nmx_rd_u(r, 1, 0) << i;
    p->progressive = (uint8_t)nmx_rd_u(r, 1, "general_progressive_source_flag");
    p->interlaced = (uint8_t)nmx_rd_u(r, 1, "general_interlaced_source_flag");
    p->non_packed = (uint8_t)nmx_rd_u(r, 1, "general_non_packed_constraint_flag");
    p->frame_only = (uint8_t)nmx_rd_u(r, 1, "general_frame_only_constraint_flag");
    nmx_rd_u(r, 32, 0); nmx_rd_u(r, 11, 0);     /* the 43 reserved / constraint bits ... */
    nmx_rd_u(r, 1, 0);                          /* ... and general_inbld_flag / reserved */
    p->level_idc = (uint8_t)nmx_rd_u(r, 8, "general_level_idc");
    for (i = 0; i < max_sub_layers_minus1; i++) {
        prof[i] = (int)nmx_rd_u(r, 1, 0);
        lev[i] = (int)nmx_rd_u(r, 1, 0);
    }
    if (max_sub_layers_minus1 > 0)
        for (i = max_sub_layers_minus1; i < 8; i++)
            nmx_rd_u(r, 2, 0);
    for (i = 0; i < max_sub_layers_minus1; i++) {
        if (prof[i]) { nmx_rd_u(r, 32, 0); nmx_rd_u(r, 32, 0); nmx_rd_u(r, 24, 0); }     /* the 88 bits of sub-layer profile information */
        if (lev[i]) nmx_rd_u(r, 8, 0);
    }
}

static inline int nmx_hevc_parse_vps(const uint8_t *rbsp, uint32_t n, struct nmx_hevc_vps *v, nmx_trace_fn tr, void *trc)
{
    struct nmx_h26x_reader r = { { rbsp, n, 0, 0 }, tr, trc };
    int i, from, bad = 0;

    memset(v, 0, sizeof(*v));
    v->id = (uint8_t)nmx_rd_u(&r, 4, "vps_video_parameter_set_id");
    nmx_rd_u(&r, 1, "vps_base_layer_internal_flag");
    nmx_rd_u(&r, 1, "vps_base_layer_available_flag");
    nmx_rd_u(&r, 6, "vps_max_layers_minus1");
    v->max_sub_layers_minus1 = (uint8_t)nmx_rd_u(&r, 3, "vps_max_sub_layers_minus1");
    v->temporal_id_nesting = (uint8_t)nmx_rd_u(&r, 1, "vps_temporal_id_nesting_flag");
    nmx_rd_u(&r, 16, "vps_reserved_0xffff_16bits");
    if (v->max_sub_layers_minus1 > 6)
        return NMX_HEVC_EINVAL;
    nmx_hevc_ptl(&r, &v->ptl, v->max_sub_layers_minus1);
    v->sub_layer_ordering_info_present = (uint8_t)nmx_rd_u(&r, 1, "vps_sub_layer_ordering_info_present_flag");
    from = v->sub_layer_ordering_info_present ? 0 : v->max_sub_layers_minus1;
    for (i = from; i <= v->max_sub_layers_minus1; i++) {
        v->max_dec_pic_buffering_minus1[i] = (uint8_t)nmx_rd_ue_max(&r, "vps_max_dec_pic_buffering_minus1", NMX_HEVC_MAX_DPB - 1, &bad);
        v->max_num_reorder_pics[i] = (uint8_t)nmx_rd_ue_max(&r, "vps_max_num_reorder_pics", NMX_HEVC_MAX_DPB - 1, &bad);
        v->max_latency_increase_plus1[i] = nmx_rd_ue(&r, "vps_max_latency_increase_plus1");
    }
    if (r.b.err)
        return NMX_HEVC_EBITS;
    if (bad)
        return NMX_HEVC_EINVAL;
    v->valid = 1;
    return NMX_HEVC_OK;
}

static inline int nmx_hevc_parse_sps(const uint8_t *rbsp, uint32_t n, struct nmx_hevc_sps *s, nmx_trace_fn tr, void *trc)
{
    struct nmx_h26x_reader r = { { rbsp, n, 0, 0 }, tr, trc };
    int i, from, rc, bad = 0;
    uint32_t ctb_log2;

    memset(s, 0, sizeof(*s));
    s->vps_id = (uint8_t)nmx_rd_u(&r, 4, "sps_video_parameter_set_id");
    s->max_sub_layers_minus1 = (uint8_t)nmx_rd_u(&r, 3, "sps_max_sub_layers_minus1");
    s->temporal_id_nesting = (uint8_t)nmx_rd_u(&r, 1, "sps_temporal_id_nesting_flag");
    if (s->max_sub_layers_minus1 > 6)
        return NMX_HEVC_EINVAL;
    nmx_hevc_ptl(&r, &s->ptl, s->max_sub_layers_minus1);
    s->id = (uint8_t)nmx_rd_ue_max(&r, "sps_seq_parameter_set_id", NMX_HEVC_MAX_SPS - 1, &bad);
    if (bad)
        return NMX_HEVC_EINVAL;
    s->chroma_format_idc = (uint8_t)nmx_rd_ue_max(&r, "chroma_format_idc", 3, &bad);
    if (s->chroma_format_idc == 3)
        s->separate_colour_plane = (uint8_t)nmx_rd_u(&r, 1, "separate_colour_plane_flag");
    s->width = nmx_rd_ue_max(&r, "pic_width_in_luma_samples", 16384, &bad);        /* far past any level; keeps every size product below 2^32 */
    s->height = nmx_rd_ue_max(&r, "pic_height_in_luma_samples", 16384, &bad);
    s->conformance_window = (uint8_t)nmx_rd_u(&r, 1, "conformance_window_flag");
    if (s->conformance_window) {
        s->conf_left = nmx_rd_ue_max(&r, "conf_win_left_offset", 16384, &bad);
        s->conf_right = nmx_rd_ue_max(&r, "conf_win_right_offset", 16384, &bad);
        s->conf_top = nmx_rd_ue_max(&r, "conf_win_top_offset", 16384, &bad);
        s->conf_bottom = nmx_rd_ue_max(&r, "conf_win_bottom_offset", 16384, &bad);
    }
    s->bit_depth_luma_minus8 = (uint8_t)nmx_rd_ue_max(&r, "bit_depth_luma_minus8", 8, &bad);
    s->bit_depth_chroma_minus8 = (uint8_t)nmx_rd_ue_max(&r, "bit_depth_chroma_minus8", 8, &bad);
    s->log2_max_poc_lsb_minus4 = (uint8_t)nmx_rd_ue_max(&r, "log2_max_pic_order_cnt_lsb_minus4", 12, &bad);
    s->sub_layer_ordering_info_present = (uint8_t)nmx_rd_u(&r, 1, "sps_sub_layer_ordering_info_present_flag");
    from = s->sub_layer_ordering_info_present ? 0 : s->max_sub_layers_minus1;
    for (i = from; i <= s->max_sub_layers_minus1; i++) {
        s->max_dec_pic_buffering_minus1[i] = (uint8_t)nmx_rd_ue_max(&r, "sps_max_dec_pic_buffering_minus1", NMX_HEVC_MAX_DPB - 1, &bad);
        s->max_num_reorder_pics[i] = (uint8_t)nmx_rd_ue_max(&r, "sps_max_num_reorder_pics", NMX_HEVC_MAX_DPB - 1, &bad);
        s->max_latency_increase_plus1[i] = nmx_rd_ue(&r, "sps_max_latency_increase_plus1");
    }
    s->log2_min_cb_minus3 = (uint8_t)nmx_rd_ue_max(&r, "log2_min_luma_coding_block_size_minus3", 3, &bad);
    s->log2_diff_max_min_cb = (uint8_t)nmx_rd_ue_max(&r, "log2_diff_max_min_luma_coding_block_size", 3, &bad);
    s->log2_min_tb_minus2 = (uint8_t)nmx_rd_ue_max(&r, "log2_min_luma_transform_block_size_minus2", 3, &bad);
    s->log2_diff_max_min_tb = (uint8_t)nmx_rd_ue_max(&r, "log2_diff_max_min_luma_transform_block_size", 3, &bad);
    s->max_th_depth_inter = (uint8_t)nmx_rd_ue_max(&r, "max_transform_hierarchy_depth_inter", 4, &bad);
    s->max_th_depth_intra = (uint8_t)nmx_rd_ue_max(&r, "max_transform_hierarchy_depth_intra", 4, &bad);
    s->scaling_list_enabled = (uint8_t)nmx_rd_u(&r, 1, "scaling_list_enabled_flag");
    if (s->scaling_list_enabled) {
        s->scaling_list_data_present = (uint8_t)nmx_rd_u(&r, 1, "sps_scaling_list_data_present_flag");
        if (s->scaling_list_data_present) {
            rc = nmx_hevc_scaling_data(&r, &s->sl, s->chroma_format_idc);
            if (rc) return rc;
        } else {
            nmx_hevc_scaling_default(&s->sl);
        }
    }
    s->amp_enabled = (uint8_t)nmx_rd_u(&r, 1, "amp_enabled_flag");
    s->sao_enabled = (uint8_t)nmx_rd_u(&r, 1, "sample_adaptive_offset_enabled_flag");
    s->pcm_enabled = (uint8_t)nmx_rd_u(&r, 1, "pcm_enabled_flag");
    if (s->pcm_enabled) {
        s->pcm_bit_depth_luma_minus1 = (uint8_t)nmx_rd_u(&r, 4, "pcm_sample_bit_depth_luma_minus1");
        s->pcm_bit_depth_chroma_minus1 = (uint8_t)nmx_rd_u(&r, 4, "pcm_sample_bit_depth_chroma_minus1");
        s->log2_min_pcm_cb_minus3 = (uint8_t)nmx_rd_ue_max(&r, "log2_min_pcm_luma_coding_block_size_minus3", 2, &bad);
        s->log2_diff_max_min_pcm_cb = (uint8_t)nmx_rd_ue_max(&r, "log2_diff_max_min_pcm_luma_coding_block_size", 2, &bad);
        s->pcm_loop_filter_disabled = (uint8_t)nmx_rd_u(&r, 1, "pcm_loop_filter_disabled_flag");
    }
    s->num_short_term_rps = (uint8_t)nmx_rd_ue_max(&r, "num_short_term_ref_pic_sets", 64, &bad);
    if (bad)
        return NMX_HEVC_EINVAL;
    for (i = 0; i < s->num_short_term_rps; i++) {
        rc = nmx_hevc_st_rps(&r, &s->rps[i], s->rps, i, s->num_short_term_rps);
        if (rc) return rc;
    }
    s->long_term_ref_pics_present = (uint8_t)nmx_rd_u(&r, 1, "long_term_ref_pics_present_flag");
    if (s->long_term_ref_pics_present) {
        s->num_long_term_ref_pics_sps = (uint8_t)nmx_rd_ue_max(&r, "num_long_term_ref_pics_sps", 32, &bad);
        if (bad)
            return NMX_HEVC_EINVAL;
        for (i = 0; i < s->num_long_term_ref_pics_sps; i++) {
            s->lt_ref_pic_poc_lsb_sps[i] = (uint16_t)nmx_rd_u(&r, (uint32_t)s->log2_max_poc_lsb_minus4 + 4, "lt_ref_pic_poc_lsb_sps");
            s->used_by_curr_pic_lt_sps[i] = (uint8_t)nmx_rd_u(&r, 1, "used_by_curr_pic_lt_sps_flag");
        }
    }
    s->temporal_mvp_enabled = (uint8_t)nmx_rd_u(&r, 1, "sps_temporal_mvp_enabled_flag");
    s->strong_intra_smoothing = (uint8_t)nmx_rd_u(&r, 1, "strong_intra_smoothing_enabled_flag");
    s->vui_present = (uint8_t)nmx_rd_u(&r, 1, "vui_parameters_present_flag");     /* the VUI and the extensions are not read */
    if (r.b.err)
        return NMX_HEVC_EBITS;
    if (bad)
        return NMX_HEVC_EINVAL;
    ctb_log2 = (uint32_t)s->log2_min_cb_minus3 + 3 + s->log2_diff_max_min_cb;
    if (ctb_log2 < 4 || ctb_log2 > 6 || s->width == 0 || s->height == 0)
        return NMX_HEVC_EINVAL;
    if (2 * ((uint64_t)s->conf_left + s->conf_right) >= s->width || 2 * ((uint64_t)s->conf_top + s->conf_bottom) >= s->height)   /* the window leaves nothing (4:2:0 units) */
        return NMX_HEVC_EINVAL;
    s->pic_size_in_ctbs = (uint32_t)((((uint64_t)s->width + (1u << ctb_log2) - 1) >> ctb_log2) * (((uint64_t)s->height + (1u << ctb_log2) - 1) >> ctb_log2));
    s->valid = 1;
    return NMX_HEVC_OK;
}

static inline int nmx_hevc_parse_pps(const uint8_t *rbsp, uint32_t n, const struct nmx_hevc_sps sps[NMX_HEVC_MAX_SPS], struct nmx_hevc_pps *p, nmx_trace_fn tr, void *trc)
{
    struct nmx_h26x_reader r = { { rbsp, n, 0, 0 }, tr, trc };
    uint32_t i;
    int bad = 0;

    memset(p, 0, sizeof(*p));
    p->id = (uint8_t)nmx_rd_ue_max(&r, "pps_pic_parameter_set_id", NMX_HEVC_MAX_PPS - 1, &bad);
    p->sps_id = (uint8_t)nmx_rd_ue_max(&r, "pps_seq_parameter_set_id", NMX_HEVC_MAX_SPS - 1, &bad);
    if (bad)
        return NMX_HEVC_EINVAL;
    if (r.b.err || !sps[p->sps_id].valid)
        return r.b.err ? NMX_HEVC_EBITS : NMX_HEVC_ENOPARAM;
    p->dependent_slice_segments_enabled = (uint8_t)nmx_rd_u(&r, 1, "dependent_slice_segments_enabled_flag");
    p->output_flag_present = (uint8_t)nmx_rd_u(&r, 1, "output_flag_present_flag");
    p->num_extra_slice_header_bits = (uint8_t)nmx_rd_u(&r, 3, "num_extra_slice_header_bits");
    p->sign_data_hiding = (uint8_t)nmx_rd_u(&r, 1, "sign_data_hiding_enabled_flag");
    p->cabac_init_present = (uint8_t)nmx_rd_u(&r, 1, "cabac_init_present_flag");
    p->num_ref_idx_l0_default_minus1 = (uint8_t)nmx_rd_ue_max(&r, "num_ref_idx_l0_default_active_minus1", 14, &bad);
    p->num_ref_idx_l1_default_minus1 = (uint8_t)nmx_rd_ue_max(&r, "num_ref_idx_l1_default_active_minus1", 14, &bad);
    p->init_qp_minus26 = (int8_t)nmx_rd_se(&r, "init_qp_minus26");
    p->constrained_intra_pred = (uint8_t)nmx_rd_u(&r, 1, "constrained_intra_pred_flag");
    p->transform_skip_enabled = (uint8_t)nmx_rd_u(&r, 1, "transform_skip_enabled_flag");
    p->cu_qp_delta_enabled = (uint8_t)nmx_rd_u(&r, 1, "cu_qp_delta_enabled_flag");
    if (p->cu_qp_delta_enabled)
        p->diff_cu_qp_delta_depth = (uint8_t)nmx_rd_ue_max(&r, "diff_cu_qp_delta_depth", 3, &bad);
    p->cb_qp_offset = (int8_t)nmx_rd_se(&r, "pps_cb_qp_offset");
    p->cr_qp_offset = (int8_t)nmx_rd_se(&r, "pps_cr_qp_offset");
    p->slice_chroma_qp_offsets_present = (uint8_t)nmx_rd_u(&r, 1, "pps_slice_chroma_qp_offsets_present_flag");
    p->weighted_pred = (uint8_t)nmx_rd_u(&r, 1, "weighted_pred_flag");
    p->weighted_bipred = (uint8_t)nmx_rd_u(&r, 1, "weighted_bipred_flag");
    p->transquant_bypass_enabled = (uint8_t)nmx_rd_u(&r, 1, "transquant_bypass_enabled_flag");
    p->tiles_enabled = (uint8_t)nmx_rd_u(&r, 1, "tiles_enabled_flag");
    p->entropy_coding_sync_enabled = (uint8_t)nmx_rd_u(&r, 1, "entropy_coding_sync_enabled_flag");
    if (p->tiles_enabled) {
        p->num_tile_columns_minus1 = (uint8_t)nmx_rd_ue_max(&r, "num_tile_columns_minus1", 19, &bad);
        p->num_tile_rows_minus1 = (uint8_t)nmx_rd_ue_max(&r, "num_tile_rows_minus1", 21, &bad);
        if (bad)
            return NMX_HEVC_EINVAL;
        p->uniform_spacing = (uint8_t)nmx_rd_u(&r, 1, "uniform_spacing_flag");
        if (!p->uniform_spacing) {
            for (i = 0; i < p->num_tile_columns_minus1; i++)
                p->column_width_minus1[i] = (uint16_t)nmx_rd_ue_max(&r, "column_width_minus1", 1023, &bad);
            for (i = 0; i < p->num_tile_rows_minus1; i++)
                p->row_height_minus1[i] = (uint16_t)nmx_rd_ue_max(&r, "row_height_minus1", 1023, &bad);
        }
        p->loop_filter_across_tiles = (uint8_t)nmx_rd_u(&r, 1, "loop_filter_across_tiles_enabled_flag");
    }
    p->loop_filter_across_slices = (uint8_t)nmx_rd_u(&r, 1, "pps_loop_filter_across_slices_enabled_flag");
    p->deblocking_filter_control_present = (uint8_t)nmx_rd_u(&r, 1, "deblocking_filter_control_present_flag");
    if (p->deblocking_filter_control_present) {
        p->deblocking_filter_override_enabled = (uint8_t)nmx_rd_u(&r, 1, "deblocking_filter_override_enabled_flag");
        p->deblocking_filter_disabled = (uint8_t)nmx_rd_u(&r, 1, "pps_deblocking_filter_disabled_flag");
        if (!p->deblocking_filter_disabled) {
            p->beta_offset_div2 = (int8_t)nmx_rd_se(&r, "pps_beta_offset_div2");
            p->tc_offset_div2 = (int8_t)nmx_rd_se(&r, "pps_tc_offset_div2");
        }
    }
    p->scaling_list_data_present = (uint8_t)nmx_rd_u(&r, 1, "pps_scaling_list_data_present_flag");
    if (p->scaling_list_data_present) {
        int rc = nmx_hevc_scaling_data(&r, &p->sl, sps[p->sps_id].chroma_format_idc);

        if (rc) return rc;
    }
    p->lists_modification_present = (uint8_t)nmx_rd_u(&r, 1, "lists_modification_present_flag");
    p->log2_parallel_merge_level_minus2 = (uint8_t)nmx_rd_ue_max(&r, "log2_parallel_merge_level_minus2", 4, &bad);
    p->slice_segment_header_extension_present = (uint8_t)nmx_rd_u(&r, 1, "slice_segment_header_extension_present_flag");
    p->extension_present = (uint8_t)nmx_rd_u(&r, 1, "pps_extension_present_flag");    /* the extensions are not read */
    if (r.b.err)
        return NMX_HEVC_EBITS;
    if (bad)
        return NMX_HEVC_EINVAL;
    if (p->extension_present)
        return NMX_HEVC_EUNSUPPORTED;           /* range, multilayer and screen content extensions change the decoding and are not read */
    p->valid = 1;
    return NMX_HEVC_OK;
}

/* ---- slice segment header ---- */

struct nmx_hevc_slice {
    uint8_t nal_type, temporal_id, irap, idr;
    uint8_t first_slice_segment_in_pic, no_output_of_prior_pics, dependent_slice_segment;
    uint32_t pps_id, slice_segment_address, slice_type, poc_lsb;
    uint8_t pic_output_flag, short_term_ref_pic_set_sps_flag, temporal_mvp_enabled;
    struct nmx_hevc_rps rps;            /* the slice's short-term set (copied from the SPS when it is chosen there) */
    uint32_t st_rps_idx, st_rps_bits, num_delta_pocs_of_ref_rps_idx;
    uint8_t num_long_term;
    uint16_t poc_lsb_lt[33];
    uint8_t used_by_curr_pic_lt[33], delta_poc_msb_present[33];
    uint32_t delta_poc_msb_cycle_lt[33];
};

static inline uint32_t nmx_ceil_log2(uint32_t v)
{
    uint32_t n = 0;

    while (((uint64_t)1 << n) < v)
        n++;
    return n;
}

static inline int nmx_hevc_parse_slice(const uint8_t *rbsp, uint32_t n, uint8_t nal_type, uint8_t temporal_id, const struct nmx_hevc_sps sps[NMX_HEVC_MAX_SPS],
                                       const struct nmx_hevc_pps pps[NMX_HEVC_MAX_PPS], struct nmx_hevc_slice *h, nmx_trace_fn tr, void *trc)
{
    struct nmx_h26x_reader r = { { rbsp, n, 0, 0 }, tr, trc };
    const struct nmx_hevc_pps *p;
    const struct nmx_hevc_sps *s;
    uint32_t i;

    memset(h, 0, sizeof(*h));
    h->nal_type = nal_type;
    h->temporal_id = temporal_id;
    h->irap = nal_type >= 16 && nal_type <= 23;
    h->idr = nal_type == NMX_HEVC_IDR_W_RADL || nal_type == NMX_HEVC_IDR_N_LP;
    h->first_slice_segment_in_pic = (uint8_t)nmx_rd_u(&r, 1, "first_slice_segment_in_pic_flag");
    if (h->irap)
        h->no_output_of_prior_pics = (uint8_t)nmx_rd_u(&r, 1, "no_output_of_prior_pics_flag");
    h->pps_id = nmx_rd_ue(&r, "slice_pic_parameter_set_id");
    if (r.b.err)
        return NMX_HEVC_EBITS;
    if (h->pps_id >= NMX_HEVC_MAX_PPS || !pps[h->pps_id].valid || !sps[pps[h->pps_id].sps_id].valid)
        return NMX_HEVC_ENOPARAM;
    p = &pps[h->pps_id];
    s = &sps[p->sps_id];
    if (!h->first_slice_segment_in_pic) {
        if (p->dependent_slice_segments_enabled)
            h->dependent_slice_segment = (uint8_t)nmx_rd_u(&r, 1, "dependent_slice_segment_flag");
        h->slice_segment_address = nmx_rd_u(&r, nmx_ceil_log2(s->pic_size_in_ctbs), "slice_segment_address");
        if (!r.b.err && h->slice_segment_address >= s->pic_size_in_ctbs)
            return NMX_HEVC_EINVAL;
    }
    if (h->dependent_slice_segment)
        return r.b.err ? NMX_HEVC_EBITS : NMX_HEVC_OK;      /* everything else is the previous segment's */
    for (i = 0; i < p->num_extra_slice_header_bits; i++)
        nmx_rd_u(&r, 1, "slice_reserved_flag");
    h->slice_type = nmx_rd_ue(&r, "slice_type");
    h->pic_output_flag = 1;
    if (p->output_flag_present)
        h->pic_output_flag = (uint8_t)nmx_rd_u(&r, 1, "pic_output_flag");
    if (s->separate_colour_plane)
        nmx_rd_u(&r, 2, "colour_plane_id");
    if (!h->idr) {
        uint32_t start;
        int rc;

        h->poc_lsb = nmx_rd_u(&r, (uint32_t)s->log2_max_poc_lsb_minus4 + 4, "slice_pic_order_cnt_lsb");
        h->short_term_ref_pic_set_sps_flag = (uint8_t)nmx_rd_u(&r, 1, "short_term_ref_pic_set_sps_flag");
        if (!h->short_term_ref_pic_set_sps_flag) {
            start = r.b.pos;
            rc = nmx_hevc_st_rps(&r, &h->rps, s->rps, s->num_short_term_rps, s->num_short_term_rps);
            if (rc) return rc;
            h->st_rps_bits = r.b.pos - start;
            if (h->rps.inter)
                h->num_delta_pocs_of_ref_rps_idx = s->rps[s->num_short_term_rps - (h->rps.delta_idx_minus1 + 1)].num_delta_pocs;
        } else {
            if (s->num_short_term_rps > 1)
                h->st_rps_idx = nmx_rd_u(&r, nmx_ceil_log2(s->num_short_term_rps), "short_term_ref_pic_set_idx");
            if (h->st_rps_idx >= s->num_short_term_rps)
                return NMX_HEVC_EINVAL;
            h->rps = s->rps[h->st_rps_idx];
            if (h->rps.inter)
                h->num_delta_pocs_of_ref_rps_idx = 0;       /* only the slice-level set reports it */
        }
        if (s->long_term_ref_pics_present) {
            uint32_t num_lt_sps = 0, num_lt_pics;

            if (s->num_long_term_ref_pics_sps > 0)
                num_lt_sps = nmx_rd_ue(&r, "num_long_term_sps");
            num_lt_pics = nmx_rd_ue(&r, "num_long_term_pics");
            if ((uint64_t)num_lt_sps + num_lt_pics > 32 || num_lt_sps > s->num_long_term_ref_pics_sps)
                return NMX_HEVC_EINVAL;
            h->num_long_term = (uint8_t)(num_lt_sps + num_lt_pics);
            for (i = 0; i < num_lt_sps + num_lt_pics; i++) {
                if (i < num_lt_sps) {
                    uint32_t idx = 0;

                    if (s->num_long_term_ref_pics_sps > 1)
                        idx = nmx_rd_u(&r, nmx_ceil_log2(s->num_long_term_ref_pics_sps), "lt_idx_sps");
                    if (idx >= s->num_long_term_ref_pics_sps)
                        return NMX_HEVC_EINVAL;
                    h->poc_lsb_lt[i] = s->lt_ref_pic_poc_lsb_sps[idx];
                    h->used_by_curr_pic_lt[i] = s->used_by_curr_pic_lt_sps[idx];
                } else {
                    h->poc_lsb_lt[i] = (uint16_t)nmx_rd_u(&r, (uint32_t)s->log2_max_poc_lsb_minus4 + 4, "poc_lsb_lt");
                    h->used_by_curr_pic_lt[i] = (uint8_t)nmx_rd_u(&r, 1, "used_by_curr_pic_lt_flag");
                }
                h->delta_poc_msb_present[i] = (uint8_t)nmx_rd_u(&r, 1, "delta_poc_msb_present_flag");
                if (h->delta_poc_msb_present[i])
                    h->delta_poc_msb_cycle_lt[i] = nmx_rd_ue(&r, "delta_poc_msb_cycle_lt");
                if (h->delta_poc_msb_cycle_lt[i] > 65535)       /* the accumulated cycle times MaxPicOrderCntLsb must stay inside 32 bits */
                    return NMX_HEVC_EINVAL;
                /* 7-52: the cycle accumulates over the entries of each group */
                if (i != 0 && i != num_lt_sps)
                    h->delta_poc_msb_cycle_lt[i] += h->delta_poc_msb_cycle_lt[i - 1];
                if (h->delta_poc_msb_cycle_lt[i] > 65535)
                    return NMX_HEVC_EINVAL;
            }
        }
        if (s->temporal_mvp_enabled)
            h->temporal_mvp_enabled = (uint8_t)nmx_rd_u(&r, 1, "slice_temporal_mvp_enabled_flag");
    }
    return r.b.err ? NMX_HEVC_EBITS : NMX_HEVC_OK;
}

/* ---- picture order count, reference picture set, decoded picture buffer ---- */

struct nmx_hevc_pic {
    uint8_t used, long_term;
    int pool;
    int32_t poc;
};

struct nmx_hevc_state {
    struct nmx_hevc_pic dpb[NMX_HEVC_MAX_DPB];
    int32_t prev_tid0_poc_lsb, prev_tid0_poc_msb;
    int first_picture;          /* the next picture is the first of the stream or follows an end of sequence: NoRaslOutputFlag */
    int no_rasl_output;         /* of the last IRAP picture: RASL pictures that follow it are not decodable */
};

static inline void nmx_hevc_state_reset(struct nmx_hevc_state *st)
{
    memset(st, 0, sizeof(*st));
    st->first_picture = 1;
}

/* 8.3.1. Also records prevTid0Pic. Returns the picture order count. */
static inline int32_t nmx_hevc_poc(struct nmx_hevc_state *st, const struct nmx_hevc_sps *s, const struct nmx_hevc_slice *h, int no_rasl_output)
{
    int32_t max_lsb = 1 << (s->log2_max_poc_lsb_minus4 + 4), msb, lsb = (int32_t)h->poc_lsb;

    if (h->irap && no_rasl_output) {
        msb = 0;
    } else if (lsb < st->prev_tid0_poc_lsb && st->prev_tid0_poc_lsb - lsb >= max_lsb / 2) {
        msb = st->prev_tid0_poc_msb + max_lsb;
    } else if (lsb > st->prev_tid0_poc_lsb && lsb - st->prev_tid0_poc_lsb > max_lsb / 2) {
        msb = st->prev_tid0_poc_msb - max_lsb;
    } else {
        msb = st->prev_tid0_poc_msb;
    }
    /* prevTid0Pic: temporal id 0 and not a RASL, RADL or sub-layer non-reference picture */
    if (h->temporal_id == 0 && !(h->nal_type >= 6 && h->nal_type <= 9) && !(h->nal_type <= 14 && (h->nal_type & 1) == 0)) {
        st->prev_tid0_poc_lsb = lsb;
        st->prev_tid0_poc_msb = msb;
    }
    return msb + lsb;
}

/* 8.3.2: the reference picture set of a picture. Fills the DPB indices of the three lists the decoder needs (StCurrBefore, StCurrAfter, LtCurr:
   0xff = empty), unmarks every DPB picture that is in none of the five sets, and reports pictures that a list needs and the DPB does not have. */
struct nmx_hevc_rpsout {
    uint8_t st_before[8], st_after[8], lt_curr[8];
    int n_before, n_after, n_lt;
    int missing;
};

static inline int nmx_hevc_rps_apply(struct nmx_hevc_state *st, const struct nmx_hevc_sps *s, const struct nmx_hevc_slice *h, int32_t poc, int no_rasl_output,
                                     struct nmx_hevc_rpsout *o)
{
    int32_t max_lsb = 1 << (s->log2_max_poc_lsb_minus4 + 4);
    int keep[NMX_HEVC_MAX_DPB] = { 0 };
    int i, k;

    memset(o, 0, sizeof(*o));
    memset(o->st_before, 0xff, 8); memset(o->st_after, 0xff, 8); memset(o->lt_curr, 0xff, 8);
    if (h->irap && no_rasl_output)
        for (i = 0; i < NMX_HEVC_MAX_DPB; i++)
            st->dpb[i].used = 0;
    if (h->idr) {
        for (i = 0; i < NMX_HEVC_MAX_DPB; i++)
            st->dpb[i].used = 0;
        return 0;
    }
    /* short-term */
    for (k = 0; k < 2; k++) {
        int cnt = k ? h->rps.num_positive : h->rps.num_negative;

        for (i = 0; i < cnt; i++) {
            int32_t p = poc + (k ? h->rps.delta_poc_s1[i] : h->rps.delta_poc_s0[i]);
            int used = k ? h->rps.used_s1[i] : h->rps.used_s0[i], j, found = -1;

            for (j = 0; j < NMX_HEVC_MAX_DPB; j++)
                if (st->dpb[j].used && !st->dpb[j].long_term && st->dpb[j].poc == p) { found = j; break; }
            if (found >= 0)
                keep[found] = 1;
            if (used) {
                if (found < 0) { o->missing++; continue; }
                if (k) { if (o->n_after < 8) o->st_after[o->n_after++] = (uint8_t)found; }
                else { if (o->n_before < 8) o->st_before[o->n_before++] = (uint8_t)found; }
            }
        }
    }
    /* long-term */
    for (i = 0; i < h->num_long_term; i++) {
        int32_t plt = h->poc_lsb_lt[i];
        int j, found = -1;

        if (h->delta_poc_msb_present[i])
            plt += poc - (int32_t)h->delta_poc_msb_cycle_lt[i] * max_lsb - (poc & (max_lsb - 1));
        for (j = 0; j < NMX_HEVC_MAX_DPB; j++) {
            if (!st->dpb[j].used)
                continue;
            if (h->delta_poc_msb_present[i] ? st->dpb[j].poc == plt : (st->dpb[j].poc & (max_lsb - 1)) == plt) { found = j; break; }
        }
        if (found >= 0) {
            keep[found] = 1;
            st->dpb[found].long_term = 1;
        }
        if (h->used_by_curr_pic_lt[i]) {
            if (found < 0) { o->missing++; continue; }
            if (o->n_lt < 8) o->lt_curr[o->n_lt++] = (uint8_t)found;
        }
    }
    for (i = 0; i < NMX_HEVC_MAX_DPB; i++)
        if (!keep[i])
            st->dpb[i].used = 0;
    return 0;
}

/* The picture just decoded becomes a short-term reference picture (8.3.1: marked as used for short-term reference). */
static inline int nmx_hevc_add(struct nmx_hevc_state *st, int pool, int32_t poc)
{
    int i;

    for (i = 0; i < NMX_HEVC_MAX_DPB; i++)
        if (!st->dpb[i].used) {
            st->dpb[i].used = 1;
            st->dpb[i].long_term = 0;
            st->dpb[i].pool = pool;
            st->dpb[i].poc = poc;
            return i;
        }
    return -1;
}

#endif
