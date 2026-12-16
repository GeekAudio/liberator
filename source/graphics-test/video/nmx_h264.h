/*
 * H.264 (ITU-T H.264 / ISO 14496-10) front end for hardware decode through Vulkan video: NAL units, sequence and picture parameter sets,
 * the slice header up to and including the reference picture marking, picture order count (8.2.1), and the decoded reference picture
 * marking process (8.2.5: sliding window and the memory management control operations). Vulkan video decode leaves exactly these to the
 * application: it needs the parameter sets, the order and marking of the reference frames, and the slice positions; the slices themselves
 * (entropy decoding, prediction, transform, deblocking) are the GPU's.
 *
 * Frame pictures only (frame_mbs_only_flag = 1, or field_pic_flag = 0 throughout); field and MBAFF coding is refused so that VideoToolbox
 * uses another decoder. Pure C over byte buffers, shared with the host tests (tools/test_h264.py), which compare every syntax element
 * with the trace of an independent parser on streams made by a real encoder.
 */
#ifndef NMX_H264_H
#define NMX_H264_H

#include <stdint.h>
#include <string.h>
#include "nmx_vp9.h"        /* struct nmx_bits */

typedef void (*nmx_trace_fn)(void *ctx, const char *name, int64_t value);

struct nmx_h26x_reader {
    struct nmx_bits b;
    nmx_trace_fn tr;
    void *trc;
};

static inline uint32_t nmx_rd_u(struct nmx_h26x_reader *r, uint32_t n, const char *name)
{
    uint32_t v = nmx_br(&r->b, n);

    if (r->tr && name)
        r->tr(r->trc, name, v);
    return v;
}

static inline uint32_t nmx_rd_ue(struct nmx_h26x_reader *r, const char *name)
{
    uint32_t zeros = 0, v;

    while (!r->b.err && nmx_br(&r->b, 1) == 0) {
        if (++zeros > 32) {
            r->b.err = 1;
            return 0;
        }
    }
    if (r->b.err)
        return 0;
    v = zeros ? (uint32_t)(((uint64_t)1 << zeros) - 1 + nmx_br(&r->b, zeros)) : 0;
    if (r->tr && name)
        r->tr(r->trc, name, v);
    return v;
}

static inline int32_t nmx_rd_se(struct nmx_h26x_reader *r, const char *name)
{
    struct nmx_h26x_reader q = *r;
    uint32_t k;
    int32_t v;

    q.tr = 0;
    k = nmx_rd_ue(&q, 0);
    r->b = q.b;
    v = (k & 1) ? (int32_t)((k + 1) / 2) : -(int32_t)(k / 2);
    if (r->tr && name && !r->b.err)
        r->tr(r->trc, name, v);
    return v;
}

/* RBSP of a NAL unit: the escape bytes (00 00 03) removed. n bytes in, returns bytes out. */
static inline uint32_t nmx_nal_unescape(const uint8_t *p, uint32_t n, uint8_t *out)
{
    uint32_t i, o = 0, zeros = 0;

    for (i = 0; i < n; i++) {
        if (zeros >= 2 && p[i] == 3) {
            zeros = 0;
            continue;
        }
        zeros = p[i] == 0 ? zeros + 1 : 0;
        out[o++] = p[i];
    }
    return o;
}

/* Is there more data before the RBSP trailing bits? */
static inline int nmx_more_rbsp_data(const struct nmx_h26x_reader *r)
{
    uint32_t end = r->b.len, last;

    while (end > 0 && r->b.p[end - 1] == 0)
        end--;
    if (end == 0)
        return 0;
    last = (end - 1) * 8 + 7;
    {
        uint8_t v = r->b.p[end - 1];
        uint32_t t = 0;

        while (!((v >> t) & 1))
            t++;
        last -= t;      /* bit position of the final 1 bit, the stop bit */
    }
    return r->b.pos < last;
}

/* ---- parameter sets ---- */

#define NMX_H264_MAX_SPS 32
#define NMX_H264_MAX_PPS 256

struct nmx_h264_sps {
    uint8_t valid, profile_idc, constraint_flags, level_idc, id;
    uint8_t chroma_format_idc, separate_colour_plane, bit_depth_luma_minus8, bit_depth_chroma_minus8, qpprime_y_zero_transform_bypass;
    uint8_t scaling_matrix_present;
    uint16_t scaling_list_present_mask, use_default_mask;
    uint8_t sl4[6][16], sl8[6][64];
    uint8_t log2_max_frame_num_minus4, poc_type, log2_max_poc_lsb_minus4, delta_pic_order_always_zero;
    int32_t offset_for_non_ref_pic, offset_for_top_to_bottom_field;
    uint8_t num_ref_frames_in_poc_cycle;
    int32_t offset_for_ref_frame[255];
    uint8_t max_num_ref_frames, gaps_allowed;
    uint32_t width_mbs_minus1, height_map_units_minus1;
    uint8_t frame_mbs_only, mb_adaptive, direct_8x8_inference, cropping, vui_present;
    uint32_t crop_left, crop_right, crop_top, crop_bottom;
};

struct nmx_h264_pps {
    uint8_t valid, id, sps_id, entropy_coding_mode, bottom_field_pic_order_in_frame_present;
    uint8_t num_ref_idx_l0_default_minus1, num_ref_idx_l1_default_minus1, weighted_pred, weighted_bipred_idc;
    int8_t pic_init_qp_minus26, pic_init_qs_minus26, chroma_qp_index_offset, second_chroma_qp_index_offset;
    uint8_t deblocking_filter_control_present, constrained_intra_pred, redundant_pic_cnt_present;
    uint8_t transform_8x8_mode, scaling_matrix_present;
    uint16_t scaling_list_present_mask, use_default_mask;
    uint8_t sl4[6][16], sl8[6][64];
};

enum { NMX_H264_OK = 0, NMX_H264_EBITS = -1, NMX_H264_EUNSUPPORTED = -2, NMX_H264_ENOPARAM = -3, NMX_H264_EGAP = -4, NMX_H264_EINVAL = -5 };

/* 7.3.2.1.1.1: one scaling list; the fall-back rules are the decoder's, the list is kept as coded */
static inline void nmx_h264_scaling_list(struct nmx_h26x_reader *r, uint8_t *list, int size, uint16_t *present, uint16_t *usedef, int idx)
{
    int last = 8, next = 8, j, use_default = 0;
    struct nmx_h26x_reader q = *r;

    q.tr = 0;
    for (j = 0; j < size; j++) {
        if (next != 0) {
            int d = nmx_rd_se(&q, 0);

            next = (last + d + 256) & 255;
            use_default = (j == 0 && next == 0);
        }
        list[j] = (uint8_t)(next == 0 ? last : next);
        last = list[j];
    }
    r->b = q.b;
    *present |= (uint16_t)(1u << idx);
    if (use_default)
        *usedef |= (uint16_t)(1u << idx);
}

/* an exp-Golomb value that must not exceed max: read whole, checked, and only then narrowed by the caller (an out-of-range value sets *bad) */
static inline uint32_t nmx_rd_ue_max(struct nmx_h26x_reader *r, const char *name, uint32_t max, int *bad)
{
    uint32_t v = nmx_rd_ue(r, name);

    if (v > max) {
        *bad = 1;
        return 0;
    }
    return v;
}

static inline int nmx_h264_parse_sps(const uint8_t *rbsp, uint32_t n, struct nmx_h264_sps *s, nmx_trace_fn tr, void *trc)
{
    struct nmx_h26x_reader r = { { rbsp, n, 0, 0 }, tr, trc };
    uint32_t i, profile;
    int bad = 0;

    memset(s, 0, sizeof(*s));
    s->profile_idc = (uint8_t)(profile = nmx_rd_u(&r, 8, "profile_idc"));
    s->constraint_flags = (uint8_t)(nmx_rd_u(&r, 1, "constraint_set0_flag") << 7 | nmx_rd_u(&r, 1, "constraint_set1_flag") << 6 | nmx_rd_u(&r, 1, "constraint_set2_flag") << 5 |
                                    nmx_rd_u(&r, 1, "constraint_set3_flag") << 4 | nmx_rd_u(&r, 1, "constraint_set4_flag") << 3 | nmx_rd_u(&r, 1, "constraint_set5_flag") << 2);
    nmx_rd_u(&r, 2, "reserved_zero_2bits");
    s->level_idc = (uint8_t)nmx_rd_u(&r, 8, "level_idc");
    s->id = (uint8_t)nmx_rd_ue_max(&r, "seq_parameter_set_id", NMX_H264_MAX_SPS - 1, &bad);
    if (bad)
        return NMX_H264_EINVAL;
    s->chroma_format_idc = 1;
    if (profile == 100 || profile == 110 || profile == 122 || profile == 244 || profile == 44 || profile == 83 || profile == 86 || profile == 118 ||
        profile == 128 || profile == 138 || profile == 139 || profile == 134 || profile == 135) {
        s->chroma_format_idc = (uint8_t)nmx_rd_ue_max(&r, "chroma_format_idc", 3, &bad);
        if (s->chroma_format_idc == 3)
            s->separate_colour_plane = (uint8_t)nmx_rd_u(&r, 1, "separate_colour_plane_flag");
        s->bit_depth_luma_minus8 = (uint8_t)nmx_rd_ue_max(&r, "bit_depth_luma_minus8", 6, &bad);
        s->bit_depth_chroma_minus8 = (uint8_t)nmx_rd_ue_max(&r, "bit_depth_chroma_minus8", 6, &bad);
        s->qpprime_y_zero_transform_bypass = (uint8_t)nmx_rd_u(&r, 1, "qpprime_y_zero_transform_bypass_flag");
        s->scaling_matrix_present = (uint8_t)nmx_rd_u(&r, 1, "seq_scaling_matrix_present_flag");
        if (s->scaling_matrix_present) {
            for (i = 0; i < (s->chroma_format_idc != 3 ? 8u : 12u); i++) {
                if (nmx_br(&r.b, 1)) {
                    if (i < 6)
                        nmx_h264_scaling_list(&r, s->sl4[i], 16, &s->scaling_list_present_mask, &s->use_default_mask, (int)i);
                    else
                        nmx_h264_scaling_list(&r, s->sl8[i - 6], 64, &s->scaling_list_present_mask, &s->use_default_mask, (int)i);
                }
            }
        }
    }
    s->log2_max_frame_num_minus4 = (uint8_t)nmx_rd_ue_max(&r, "log2_max_frame_num_minus4", 12, &bad);
    s->poc_type = (uint8_t)nmx_rd_ue_max(&r, "pic_order_cnt_type", 2, &bad);
    if (s->poc_type == 0) {
        s->log2_max_poc_lsb_minus4 = (uint8_t)nmx_rd_ue_max(&r, "log2_max_pic_order_cnt_lsb_minus4", 12, &bad);
    } else if (s->poc_type == 1) {
        s->delta_pic_order_always_zero = (uint8_t)nmx_rd_u(&r, 1, "delta_pic_order_always_zero_flag");
        s->offset_for_non_ref_pic = nmx_rd_se(&r, "offset_for_non_ref_pic");
        s->offset_for_top_to_bottom_field = nmx_rd_se(&r, "offset_for_top_to_bottom_field");
        s->num_ref_frames_in_poc_cycle = (uint8_t)nmx_rd_ue_max(&r, "num_ref_frames_in_pic_order_cnt_cycle", 255, &bad);
        if (bad)
            return NMX_H264_EINVAL;
        for (i = 0; i < s->num_ref_frames_in_poc_cycle; i++)
            s->offset_for_ref_frame[i] = nmx_rd_se(&r, "offset_for_ref_frame");
    } else if (s->poc_type != 2) {
        return NMX_H264_EINVAL;
    }
    s->max_num_ref_frames = (uint8_t)nmx_rd_ue_max(&r, "max_num_ref_frames", 16, &bad);
    s->gaps_allowed = (uint8_t)nmx_rd_u(&r, 1, "gaps_in_frame_num_allowed_flag");
    s->width_mbs_minus1 = nmx_rd_ue_max(&r, "pic_width_in_mbs_minus1", 1023, &bad);          /* 16384 samples: far past any level */
    s->height_map_units_minus1 = nmx_rd_ue_max(&r, "pic_height_in_map_units_minus1", 1023, &bad);
    s->frame_mbs_only = (uint8_t)nmx_rd_u(&r, 1, "frame_mbs_only_flag");
    if (!s->frame_mbs_only)
        s->mb_adaptive = (uint8_t)nmx_rd_u(&r, 1, "mb_adaptive_frame_field_flag");
    s->direct_8x8_inference = (uint8_t)nmx_rd_u(&r, 1, "direct_8x8_inference_flag");
    s->cropping = (uint8_t)nmx_rd_u(&r, 1, "frame_cropping_flag");
    if (s->cropping) {
        s->crop_left = nmx_rd_ue(&r, "frame_crop_left_offset");
        s->crop_right = nmx_rd_ue(&r, "frame_crop_right_offset");
        s->crop_top = nmx_rd_ue(&r, "frame_crop_top_offset");
        s->crop_bottom = nmx_rd_ue(&r, "frame_crop_bottom_offset");
    }
    s->vui_present = (uint8_t)nmx_rd_u(&r, 1, "vui_parameters_present_flag");   /* the VUI changes nothing the GPU needs; it is not read */
    if (r.b.err)
        return NMX_H264_EBITS;
    if (bad)
        return NMX_H264_EINVAL;
    if (s->cropping) {      /* the window must leave at least one sample (7.4.2.1.1): the crop units are 2 samples wide and 2 * (2 - frame_mbs_only) high for 4:2:0 */
        uint64_t cw = (uint64_t)(s->width_mbs_minus1 + 1) * 16, ch = (uint64_t)(s->height_map_units_minus1 + 1) * 16 * (2u - s->frame_mbs_only);

        if (2 * ((uint64_t)s->crop_left + s->crop_right) >= cw || 2 * (2u - s->frame_mbs_only) * ((uint64_t)s->crop_top + s->crop_bottom) >= ch)
            return NMX_H264_EINVAL;
    }
    s->valid = 1;
    return NMX_H264_OK;
}

static inline int nmx_h264_parse_pps(const uint8_t *rbsp, uint32_t n, const struct nmx_h264_sps sps[NMX_H264_MAX_SPS], struct nmx_h264_pps *p, nmx_trace_fn tr, void *trc)
{
    struct nmx_h26x_reader r = { { rbsp, n, 0, 0 }, tr, trc };
    const struct nmx_h264_sps *s;
    uint32_t i, groups;
    int bad = 0;

    memset(p, 0, sizeof(*p));
    p->id = (uint8_t)nmx_rd_ue_max(&r, "pic_parameter_set_id", 255, &bad);
    p->sps_id = (uint8_t)nmx_rd_ue_max(&r, "seq_parameter_set_id", NMX_H264_MAX_SPS - 1, &bad);
    if (bad)
        return NMX_H264_EINVAL;
    if (r.b.err || p->sps_id >= NMX_H264_MAX_SPS || !sps[p->sps_id].valid)
        return r.b.err ? NMX_H264_EBITS : NMX_H264_ENOPARAM;
    s = &sps[p->sps_id];
    p->entropy_coding_mode = (uint8_t)nmx_rd_u(&r, 1, "entropy_coding_mode_flag");
    p->bottom_field_pic_order_in_frame_present = (uint8_t)nmx_rd_u(&r, 1, "bottom_field_pic_order_in_frame_present_flag");
    groups = nmx_rd_ue(&r, "num_slice_groups_minus1");
    if (groups)
        return NMX_H264_EUNSUPPORTED;               /* flexible macroblock ordering (Baseline only) is not decoded in hardware */
    p->num_ref_idx_l0_default_minus1 = (uint8_t)nmx_rd_ue_max(&r, "num_ref_idx_l0_default_active_minus1", 31, &bad);
    p->num_ref_idx_l1_default_minus1 = (uint8_t)nmx_rd_ue_max(&r, "num_ref_idx_l1_default_active_minus1", 31, &bad);
    if (bad)
        return NMX_H264_EINVAL;
    p->weighted_pred = (uint8_t)nmx_rd_u(&r, 1, "weighted_pred_flag");
    p->weighted_bipred_idc = (uint8_t)nmx_rd_u(&r, 2, "weighted_bipred_idc");
    p->pic_init_qp_minus26 = (int8_t)nmx_rd_se(&r, "pic_init_qp_minus26");
    p->pic_init_qs_minus26 = (int8_t)nmx_rd_se(&r, "pic_init_qs_minus26");
    p->chroma_qp_index_offset = (int8_t)nmx_rd_se(&r, "chroma_qp_index_offset");
    p->deblocking_filter_control_present = (uint8_t)nmx_rd_u(&r, 1, "deblocking_filter_control_present_flag");
    p->constrained_intra_pred = (uint8_t)nmx_rd_u(&r, 1, "constrained_intra_pred_flag");
    p->redundant_pic_cnt_present = (uint8_t)nmx_rd_u(&r, 1, "redundant_pic_cnt_present_flag");
    p->second_chroma_qp_index_offset = p->chroma_qp_index_offset;
    if (nmx_more_rbsp_data(&r)) {
        p->transform_8x8_mode = (uint8_t)nmx_rd_u(&r, 1, "transform_8x8_mode_flag");
        p->scaling_matrix_present = (uint8_t)nmx_rd_u(&r, 1, "pic_scaling_matrix_present_flag");
        if (p->scaling_matrix_present) {
            uint32_t cnt = 6 + ((s->chroma_format_idc != 3) ? 2u : 6u) * p->transform_8x8_mode;

            for (i = 0; i < cnt; i++) {
                if (nmx_br(&r.b, 1)) {
                    if (i < 6)
                        nmx_h264_scaling_list(&r, p->sl4[i], 16, &p->scaling_list_present_mask, &p->use_default_mask, (int)i);
                    else
                        nmx_h264_scaling_list(&r, p->sl8[i - 6], 64, &p->scaling_list_present_mask, &p->use_default_mask, (int)i);
                }
            }
        }
        p->second_chroma_qp_index_offset = (int8_t)nmx_rd_se(&r, "second_chroma_qp_index_offset");
    }
    if (r.b.err)
        return NMX_H264_EBITS;
    p->valid = 1;
    return NMX_H264_OK;
}

/* ---- slice header ---- */

struct nmx_h264_mmco {
    uint8_t op;
    uint32_t difference_of_pic_nums_minus1, long_term_pic_num, long_term_frame_idx, max_long_term_frame_idx_plus1;
};

struct nmx_h264_slice {
    uint8_t nal_ref_idc, nal_unit_type, idr;
    uint32_t first_mb_in_slice, slice_type, pps_id, frame_num, idr_pic_id, poc_lsb;
    uint8_t field_pic, bottom_field;
    int32_t delta_poc_bottom, delta_poc[2];
    uint32_t redundant_pic_cnt;
    uint8_t no_output_of_prior_pics, long_term_reference, adaptive_marking;
    uint8_t nmmco;
    struct nmx_h264_mmco mmco[66];
    uint8_t intra;      /* all slices of the picture are I or SI: tracked by the caller */
};

enum { NMX_H264_P = 0, NMX_H264_B = 1, NMX_H264_I = 2, NMX_H264_SP = 3, NMX_H264_SI = 4 };

static inline int nmx_h264_parse_slice(const uint8_t *rbsp, uint32_t n, uint8_t nal_ref_idc, uint8_t nal_unit_type,
                                       const struct nmx_h264_sps sps[NMX_H264_MAX_SPS], const struct nmx_h264_pps pps[NMX_H264_MAX_PPS],
                                       struct nmx_h264_slice *h, nmx_trace_fn tr, void *trc)
{
    struct nmx_h26x_reader r = { { rbsp, n, 0, 0 }, tr, trc };
    const struct nmx_h264_pps *p;
    const struct nmx_h264_sps *s;
    uint32_t type, i, nl0 = 0, nl1 = 0, chroma_array;

    memset(h, 0, sizeof(*h));
    h->nal_ref_idc = nal_ref_idc;
    h->nal_unit_type = nal_unit_type;
    h->idr = nal_unit_type == 5;
    h->first_mb_in_slice = nmx_rd_ue(&r, "first_mb_in_slice");
    h->slice_type = nmx_rd_ue(&r, "slice_type");
    h->pps_id = nmx_rd_ue(&r, "pic_parameter_set_id");
    if (r.b.err)
        return NMX_H264_EBITS;
    if (h->pps_id >= NMX_H264_MAX_PPS || !pps[h->pps_id].valid || !sps[pps[h->pps_id].sps_id].valid)
        return NMX_H264_ENOPARAM;
    p = &pps[h->pps_id];
    s = &sps[p->sps_id];
    type = h->slice_type % 5;
    if (s->separate_colour_plane)
        nmx_rd_u(&r, 2, "colour_plane_id");
    h->frame_num = nmx_rd_u(&r, (uint32_t)s->log2_max_frame_num_minus4 + 4, "frame_num");
    if (!s->frame_mbs_only) {
        h->field_pic = (uint8_t)nmx_rd_u(&r, 1, "field_pic_flag");
        if (h->field_pic)
            h->bottom_field = (uint8_t)nmx_rd_u(&r, 1, "bottom_field_flag");
    }
    if (h->idr)
        h->idr_pic_id = nmx_rd_ue(&r, "idr_pic_id");
    if (s->poc_type == 0) {
        h->poc_lsb = nmx_rd_u(&r, (uint32_t)s->log2_max_poc_lsb_minus4 + 4, "pic_order_cnt_lsb");
        if (p->bottom_field_pic_order_in_frame_present && !h->field_pic)
            h->delta_poc_bottom = nmx_rd_se(&r, "delta_pic_order_cnt_bottom");
    }
    if (s->poc_type == 1 && !s->delta_pic_order_always_zero) {
        h->delta_poc[0] = nmx_rd_se(&r, "delta_pic_order_cnt[0]");
        if (p->bottom_field_pic_order_in_frame_present && !h->field_pic)
            h->delta_poc[1] = nmx_rd_se(&r, "delta_pic_order_cnt[1]");
    }
    if (p->redundant_pic_cnt_present)
        h->redundant_pic_cnt = nmx_rd_ue(&r, "redundant_pic_cnt");
    if (type == NMX_H264_B)
        nmx_rd_u(&r, 1, "direct_spatial_mv_pred_flag");
    if (type == NMX_H264_P || type == NMX_H264_SP || type == NMX_H264_B) {
        nl0 = (uint32_t)p->num_ref_idx_l0_default_minus1 + 1;
        nl1 = (uint32_t)p->num_ref_idx_l1_default_minus1 + 1;
        if (nmx_rd_u(&r, 1, "num_ref_idx_active_override_flag")) {
            nl0 = nmx_rd_ue(&r, "num_ref_idx_l0_active_minus1") + 1;
            if (type == NMX_H264_B)
                nl1 = nmx_rd_ue(&r, "num_ref_idx_l1_active_minus1") + 1;
        }
        if (type != NMX_H264_B)
            nl1 = 0;
    }
    if (nl0 > 32 || nl1 > 32)
        return NMX_H264_EINVAL;
    /* ref_pic_list_modification */
    if (type != NMX_H264_I && type != NMX_H264_SI) {
        for (i = 0; i < (type == NMX_H264_B ? 2u : 1u); i++) {
            if (nmx_rd_u(&r, 1, i ? "ref_pic_list_modification_flag_l1" : "ref_pic_list_modification_flag_l0")) {
                uint32_t idc, guard = 0;

                do {
                    idc = nmx_rd_ue(&r, "modification_of_pic_nums_idc");
                    if (idc == 0 || idc == 1)
                        nmx_rd_ue(&r, "abs_diff_pic_num_minus1");
                    else if (idc == 2)
                        nmx_rd_ue(&r, "long_term_pic_num");
                } while (idc != 3 && !r.b.err && ++guard < 100);
                if (guard >= 100)
                    return NMX_H264_EINVAL;
            }
        }
    }
    chroma_array = s->separate_colour_plane ? 0 : s->chroma_format_idc;
    if ((p->weighted_pred && (type == NMX_H264_P || type == NMX_H264_SP)) || (p->weighted_bipred_idc == 1 && type == NMX_H264_B)) {
        nmx_rd_ue(&r, "luma_log2_weight_denom");
        if (chroma_array)
            nmx_rd_ue(&r, "chroma_log2_weight_denom");
        for (i = 0; i < (type == NMX_H264_B ? 2u : 1u); i++) {
            uint32_t cnt = i ? nl1 : nl0, k;

            for (k = 0; k < cnt; k++) {
                if (nmx_rd_u(&r, 1, i ? "luma_weight_l1_flag" : "luma_weight_l0_flag")) {
                    nmx_rd_se(&r, i ? "luma_weight_l1" : "luma_weight_l0");
                    nmx_rd_se(&r, i ? "luma_offset_l1" : "luma_offset_l0");
                }
                if (chroma_array && nmx_rd_u(&r, 1, i ? "chroma_weight_l1_flag" : "chroma_weight_l0_flag")) {
                    uint32_t j;

                    for (j = 0; j < 2; j++) {
                        nmx_rd_se(&r, i ? "chroma_weight_l1" : "chroma_weight_l0");
                        nmx_rd_se(&r, i ? "chroma_offset_l1" : "chroma_offset_l0");
                    }
                }
            }
        }
    }
    if (nal_ref_idc != 0) {
        if (h->idr) {
            h->no_output_of_prior_pics = (uint8_t)nmx_rd_u(&r, 1, "no_output_of_prior_pics_flag");
            h->long_term_reference = (uint8_t)nmx_rd_u(&r, 1, "long_term_reference_flag");
        } else {
            h->adaptive_marking = (uint8_t)nmx_rd_u(&r, 1, "adaptive_ref_pic_marking_mode_flag");
            if (h->adaptive_marking) {
                uint32_t op;

                do {
                    struct nmx_h264_mmco *m;

                    op = nmx_rd_ue(&r, "memory_management_control_operation");
                    if (op == 0 || r.b.err)
                        break;
                    if (op > 6 || h->nmmco >= 64)
                        return NMX_H264_EINVAL;
                    m = &h->mmco[h->nmmco++];
                    m->op = (uint8_t)op;
                    if (op == 1 || op == 3)
                        m->difference_of_pic_nums_minus1 = nmx_rd_ue(&r, "difference_of_pic_nums_minus1");
                    if (op == 2)
                        m->long_term_pic_num = nmx_rd_ue(&r, "long_term_pic_num");
                    if (op == 3 || op == 6)
                        m->long_term_frame_idx = nmx_rd_ue(&r, "long_term_frame_idx");
                    if (op == 4)
                        m->max_long_term_frame_idx_plus1 = nmx_rd_ue(&r, "max_long_term_frame_idx_plus1");
                } while (1);
            }
        }
    }
    return r.b.err ? NMX_H264_EBITS : NMX_H264_OK;
}

/* 7.4.1.2.4: does this slice start a new picture? */
static inline int nmx_h264_new_picture(const struct nmx_h264_slice *a, const struct nmx_h264_slice *b, const struct nmx_h264_sps *s)
{
    if (a->frame_num != b->frame_num || a->pps_id != b->pps_id || a->field_pic != b->field_pic || a->bottom_field != b->bottom_field)
        return 1;
    if ((a->nal_ref_idc == 0) != (b->nal_ref_idc == 0) || a->idr != b->idr)
        return 1;
    if (a->idr && b->idr && a->idr_pic_id != b->idr_pic_id)
        return 1;
    if (s->poc_type == 0 && (a->poc_lsb != b->poc_lsb || a->delta_poc_bottom != b->delta_poc_bottom))
        return 1;
    if (s->poc_type == 1 && (a->delta_poc[0] != b->delta_poc[0] || a->delta_poc[1] != b->delta_poc[1]))
        return 1;
    return 0;
}

/* ---- picture order count and reference marking ---- */

#define NMX_H264_MAX_REFS 16

struct nmx_h264_ref {
    uint8_t used;           /* occupied: a frame marked as short-term or long-term reference */
    uint8_t long_term;
    uint8_t non_existing;
    int pool;               /* which picture buffer holds it */
    uint32_t frame_num;     /* FrameNum (short-term) */
    uint32_t lt_idx;        /* LongTermFrameIdx */
    int32_t poc[2];
};

struct nmx_h264_state {
    struct nmx_h264_ref ref[NMX_H264_MAX_REFS];
    /* 8.2.1 */
    int32_t prev_poc_msb, prev_poc_lsb;
    uint32_t prev_frame_num, prev_frame_num_offset, prev_ref_frame_num;
    int prev_had_mmco5;
    int32_t max_long_term_frame_idx;        /* -1: none */
    int have_prev;
};

static inline void nmx_h264_state_reset(struct nmx_h264_state *st)
{
    memset(st, 0, sizeof(*st));
    st->max_long_term_frame_idx = -1;
}

/* 8.2.1: the picture order counts of a frame; also advances the state that later pictures need. out: top, bottom. */
static inline void nmx_h264_poc(struct nmx_h264_state *st, const struct nmx_h264_sps *s, const struct nmx_h264_slice *h, int32_t out[2])
{
    uint32_t max_frame_num = 1u << (s->log2_max_frame_num_minus4 + 4);

    if (s->poc_type == 0) {
        int32_t max_lsb = 1 << (s->log2_max_poc_lsb_minus4 + 4), msb, pmsb, plsb;

        if (h->idr) {
            pmsb = plsb = 0;
        } else {
            pmsb = st->prev_poc_msb;
            plsb = st->prev_poc_lsb;
        }
        if ((int32_t)h->poc_lsb < plsb && plsb - (int32_t)h->poc_lsb >= max_lsb / 2)
            msb = pmsb + max_lsb;
        else if ((int32_t)h->poc_lsb > plsb && (int32_t)h->poc_lsb - plsb > max_lsb / 2)
            msb = pmsb - max_lsb;
        else
            msb = pmsb;
        out[0] = msb + (int32_t)h->poc_lsb;
        out[1] = out[0] + h->delta_poc_bottom;
        if (h->nal_ref_idc) {       /* kept for the next reference picture (mmco5 adjusts it afterwards) */
            st->prev_poc_msb = msb;
            st->prev_poc_lsb = (int32_t)h->poc_lsb;
        }
        return;
    }
    {
        uint32_t offset;

        if (h->idr)
            offset = 0;
        else if (st->prev_frame_num > h->frame_num)
            offset = st->prev_frame_num_offset + max_frame_num;
        else
            offset = st->prev_frame_num_offset;
        if (s->poc_type == 1) {
            int32_t abs_fn = s->num_ref_frames_in_poc_cycle ? (int32_t)(offset + h->frame_num) : 0, expected = 0;

            if (h->nal_ref_idc == 0 && abs_fn > 0)
                abs_fn--;
            if (abs_fn > 0) {
                int32_t cycle = (abs_fn - 1) / s->num_ref_frames_in_poc_cycle, in_cycle = (abs_fn - 1) % s->num_ref_frames_in_poc_cycle, delta = 0, i;

                for (i = 0; i < s->num_ref_frames_in_poc_cycle; i++)
                    delta += s->offset_for_ref_frame[i];
                expected = cycle * delta;
                for (i = 0; i <= in_cycle; i++)
                    expected += s->offset_for_ref_frame[i];
            }
            if (h->nal_ref_idc == 0)
                expected += s->offset_for_non_ref_pic;
            out[0] = expected + h->delta_poc[0];
            out[1] = out[0] + s->offset_for_top_to_bottom_field + h->delta_poc[1];
        } else {
            int32_t t = h->idr ? 0 : (int32_t)(2 * (offset + h->frame_num) - (h->nal_ref_idc == 0 ? 1 : 0));

            out[0] = out[1] = t;
        }
        st->prev_frame_num_offset = offset;
        st->prev_frame_num = h->frame_num;
    }
}

static inline int nmx_h264_count_refs(const struct nmx_h264_state *st, int *shorts, int *longs)
{
    int i, sh = 0, lg = 0;

    for (i = 0; i < NMX_H264_MAX_REFS; i++) {
        if (!st->ref[i].used)
            continue;
        if (st->ref[i].long_term) lg++; else sh++;
    }
    if (shorts) *shorts = sh;
    if (longs) *longs = lg;
    return sh + lg;
}

static inline int nmx_h264_free_slot(const struct nmx_h264_state *st)
{
    int i;

    for (i = 0; i < NMX_H264_MAX_REFS; i++)
        if (!st->ref[i].used)
            return i;
    return -1;
}

/* 8.2.5: after a picture is decoded, mark it and update the other reference frames. cur: the picture (its pool buffer, frame_num and poc are
   set by the caller). Returns 0, or an error when the stream asks for something impossible. After a call with had_mmco5 the picture's poc
   and frame_num are those the specification gives it after the operation. */
static inline int nmx_h264_mark(struct nmx_h264_state *st, const struct nmx_h264_sps *s, const struct nmx_h264_slice *h, struct nmx_h264_ref *cur)
{
    uint32_t max_frame_num = 1u << (s->log2_max_frame_num_minus4 + 4);
    int i, slot, mmco5 = 0, cur_long = 0, shorts, longs;

    if (h->nal_ref_idc == 0)
        return 0;
    if (h->idr) {
        for (i = 0; i < NMX_H264_MAX_REFS; i++)
            st->ref[i].used = 0;
        if (h->long_term_reference) {
            cur_long = 1;
            cur->lt_idx = 0;
            st->max_long_term_frame_idx = 0;
        } else {
            st->max_long_term_frame_idx = -1;
        }
    } else if (h->adaptive_marking) {
        for (i = 0; i < h->nmmco; i++) {
            const struct nmx_h264_mmco *m = &h->mmco[i];
            int k;

            switch (m->op) {
            case 1: {   /* unmark a short-term picture by picNum */
                int64_t picnum = (int64_t)h->frame_num - ((int64_t)m->difference_of_pic_nums_minus1 + 1);

                for (k = 0; k < NMX_H264_MAX_REFS; k++) {
                    int64_t wrap = st->ref[k].frame_num > h->frame_num ? (int64_t)st->ref[k].frame_num - max_frame_num : (int64_t)st->ref[k].frame_num;

                    if (st->ref[k].used && !st->ref[k].long_term && wrap == picnum)
                        st->ref[k].used = 0;
                }
                break;
            }
            case 2:     /* unmark a long-term picture */
                for (k = 0; k < NMX_H264_MAX_REFS; k++)
                    if (st->ref[k].used && st->ref[k].long_term && st->ref[k].lt_idx == m->long_term_pic_num)
                        st->ref[k].used = 0;
                break;
            case 3: {   /* a short-term picture becomes long-term */
                int64_t picnum = (int64_t)h->frame_num - ((int64_t)m->difference_of_pic_nums_minus1 + 1);

                for (k = 0; k < NMX_H264_MAX_REFS; k++)
                    if (st->ref[k].used && st->ref[k].long_term && st->ref[k].lt_idx == m->long_term_frame_idx)
                        st->ref[k].used = 0;
                for (k = 0; k < NMX_H264_MAX_REFS; k++) {
                    int64_t wrap = st->ref[k].frame_num > h->frame_num ? (int64_t)st->ref[k].frame_num - max_frame_num : (int64_t)st->ref[k].frame_num;

                    if (st->ref[k].used && !st->ref[k].long_term && wrap == picnum) {
                        st->ref[k].long_term = 1;
                        st->ref[k].lt_idx = m->long_term_frame_idx;
                    }
                }
                break;
            }
            case 4:
                st->max_long_term_frame_idx = (int32_t)m->max_long_term_frame_idx_plus1 - 1;
                for (k = 0; k < NMX_H264_MAX_REFS; k++)
                    if (st->ref[k].used && st->ref[k].long_term && (int32_t)st->ref[k].lt_idx > st->max_long_term_frame_idx)
                        st->ref[k].used = 0;
                break;
            case 5:
                for (k = 0; k < NMX_H264_MAX_REFS; k++)
                    st->ref[k].used = 0;
                st->max_long_term_frame_idx = -1;
                mmco5 = 1;
                break;
            case 6:
                for (k = 0; k < NMX_H264_MAX_REFS; k++)
                    if (st->ref[k].used && st->ref[k].long_term && st->ref[k].lt_idx == m->long_term_frame_idx)
                        st->ref[k].used = 0;
                cur_long = 1;
                cur->lt_idx = m->long_term_frame_idx;
                break;
            }
        }
    } else {    /* sliding window (8.2.5.3) */
        int max = s->max_num_ref_frames ? s->max_num_ref_frames : 1;

        nmx_h264_count_refs(st, &shorts, &longs);
        if (shorts + longs >= max && shorts > 0) {
            int best = -1;
            int64_t best_wrap = 0;

            for (i = 0; i < NMX_H264_MAX_REFS; i++) {
                int64_t wrap;

                if (!st->ref[i].used || st->ref[i].long_term)
                    continue;
                wrap = st->ref[i].frame_num > h->frame_num ? (int64_t)st->ref[i].frame_num - max_frame_num : (int64_t)st->ref[i].frame_num;
                if (best < 0 || wrap < best_wrap) {
                    best = i;
                    best_wrap = wrap;
                }
            }
            if (best >= 0)
                st->ref[best].used = 0;
        }
    }
    slot = nmx_h264_free_slot(st);
    if (slot < 0)
        return NMX_H264_EINVAL;
    cur->used = 1;
    cur->long_term = (uint8_t)cur_long;
    if (mmco5) {    /* 8.2.1: the picture is treated as having frame_num 0 and its order counts relative to itself */
        int32_t t = cur->poc[0] < cur->poc[1] ? cur->poc[0] : cur->poc[1];

        cur->poc[0] -= t;
        cur->poc[1] -= t;
        cur->frame_num = 0;
    }
    st->ref[slot] = *cur;
    st->prev_ref_frame_num = mmco5 ? 0 : h->frame_num;
    st->prev_had_mmco5 = mmco5;
    if (mmco5) {
        st->prev_frame_num_offset = 0;
        st->prev_frame_num = 0;
        st->prev_poc_msb = 0;
        st->prev_poc_lsb = cur->poc[0];     /* tempPicOrderCnt-adjusted TopFieldOrderCnt of a frame */
    }
    st->have_prev = 1;
    return 0;
}

#endif
