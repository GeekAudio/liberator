/*
 * H.265 for Vulkan video decode: the parsed parameter sets and pictures (nmx_hevc.h) as Vulkan's standard structures. Pure C over the Vulkan
 * headers; tools/test_vkdec_hevc.py checks the fields against the parsers' output.
 */
#ifndef NMX_VKH265_H
#define NMX_VKH265_H

#include <string.h>
#include <vulkan/vulkan.h>
#include "nmx_hevc.h"

struct nmx_vk_h265_vps {
    StdVideoH265VideoParameterSet std;
    StdVideoH265ProfileTierLevel ptl;
    StdVideoH265DecPicBufMgr dpb;
};

struct nmx_vk_h265_sps {
    StdVideoH265SequenceParameterSet std;
    StdVideoH265ProfileTierLevel ptl;
    StdVideoH265DecPicBufMgr dpb;
    StdVideoH265ScalingLists sl;
    StdVideoH265ShortTermRefPicSet rps[NMX_HEVC_MAX_RPS];
    StdVideoH265LongTermRefPicsSps lt;
};

struct nmx_vk_h265_pps {
    StdVideoH265PictureParameterSet std;
    StdVideoH265ScalingLists sl;
};

static inline StdVideoH265LevelIdc nmx_vk_h265_level(uint8_t level_idc)
{
    switch (level_idc) {
    case 30: return STD_VIDEO_H265_LEVEL_IDC_1_0;
    case 60: return STD_VIDEO_H265_LEVEL_IDC_2_0;
    case 63: return STD_VIDEO_H265_LEVEL_IDC_2_1;
    case 90: return STD_VIDEO_H265_LEVEL_IDC_3_0;
    case 93: return STD_VIDEO_H265_LEVEL_IDC_3_1;
    case 120: return STD_VIDEO_H265_LEVEL_IDC_4_0;
    case 123: return STD_VIDEO_H265_LEVEL_IDC_4_1;
    case 150: return STD_VIDEO_H265_LEVEL_IDC_5_0;
    case 153: return STD_VIDEO_H265_LEVEL_IDC_5_1;
    case 156: return STD_VIDEO_H265_LEVEL_IDC_5_2;
    case 180: return STD_VIDEO_H265_LEVEL_IDC_6_0;
    case 183: return STD_VIDEO_H265_LEVEL_IDC_6_1;
    case 186: return STD_VIDEO_H265_LEVEL_IDC_6_2;
    default: return STD_VIDEO_H265_LEVEL_IDC_6_2;
    }
}

static inline void nmx_vk_h265_ptl(const struct nmx_hevc_ptl *p, StdVideoH265ProfileTierLevel *o)
{
    memset(o, 0, sizeof(*o));
    o->flags.general_tier_flag = p->tier;
    o->flags.general_progressive_source_flag = p->progressive;
    o->flags.general_interlaced_source_flag = p->interlaced;
    o->flags.general_non_packed_constraint_flag = p->non_packed;
    o->flags.general_frame_only_constraint_flag = p->frame_only;
    o->general_profile_idc = (StdVideoH265ProfileIdc)p->profile_idc;
    o->general_level_idc = nmx_vk_h265_level(p->level_idc);
}

static inline void nmx_vk_h265_dpb(const uint8_t *max_dec_minus1, const uint8_t *reorder, const uint32_t *latency, StdVideoH265DecPicBufMgr *o)
{
    int i;

    memset(o, 0, sizeof(*o));
    for (i = 0; i < 7 && i < 8; i++) {
        o->max_dec_pic_buffering_minus1[i] = max_dec_minus1[i];
        o->max_num_reorder_pics[i] = reorder[i];
        o->max_latency_increase_plus1[i] = latency[i];
    }
}

static inline void nmx_vk_h265_scaling(const struct nmx_hevc_scaling *s, StdVideoH265ScalingLists *o)
{
    memset(o, 0, sizeof(*o));
    memcpy(o->ScalingList4x4, s->sl4, sizeof(o->ScalingList4x4));
    memcpy(o->ScalingList8x8, s->sl8, sizeof(o->ScalingList8x8));
    memcpy(o->ScalingList16x16, s->sl16, sizeof(o->ScalingList16x16));
    memcpy(o->ScalingList32x32, s->sl32, sizeof(o->ScalingList32x32));
    memcpy(o->ScalingListDCCoef16x16, s->dc16, sizeof(o->ScalingListDCCoef16x16));
    memcpy(o->ScalingListDCCoef32x32, s->dc32, sizeof(o->ScalingListDCCoef32x32));
}

static inline void nmx_vk_h265_vps(const struct nmx_hevc_vps *v, struct nmx_vk_h265_vps *o)
{
    memset(o, 0, sizeof(*o));
    o->std.flags.vps_temporal_id_nesting_flag = v->temporal_id_nesting;
    o->std.flags.vps_sub_layer_ordering_info_present_flag = v->sub_layer_ordering_info_present;
    o->std.vps_video_parameter_set_id = v->id;
    o->std.vps_max_sub_layers_minus1 = v->max_sub_layers_minus1;
    nmx_vk_h265_ptl(&v->ptl, &o->ptl);
    nmx_vk_h265_dpb(v->max_dec_pic_buffering_minus1, v->max_num_reorder_pics, v->max_latency_increase_plus1, &o->dpb);
    o->std.pProfileTierLevel = &o->ptl;
    o->std.pDecPicBufMgr = &o->dpb;
}

static inline void nmx_vk_h265_rps(const struct nmx_hevc_rps *r, StdVideoH265ShortTermRefPicSet *o)
{
    int i;

    memset(o, 0, sizeof(*o));
    o->flags.inter_ref_pic_set_prediction_flag = r->inter;
    o->flags.delta_rps_sign = r->delta_rps_sign;
    o->delta_idx_minus1 = r->delta_idx_minus1;
    o->use_delta_flag = r->use_delta_flag;
    o->abs_delta_rps_minus1 = (uint16_t)r->abs_delta_rps_minus1;
    o->used_by_curr_pic_flag = r->used_by_curr_pic_flag;
    o->num_negative_pics = r->num_negative;
    o->num_positive_pics = r->num_positive;
    for (i = 0; i < r->num_negative; i++) {
        o->delta_poc_s0_minus1[i] = (uint16_t)((i ? r->delta_poc_s0[i - 1] : 0) - r->delta_poc_s0[i] - 1);
        if (r->used_s0[i]) o->used_by_curr_pic_s0_flag |= (uint16_t)(1u << i);
    }
    for (i = 0; i < r->num_positive; i++) {
        o->delta_poc_s1_minus1[i] = (uint16_t)(r->delta_poc_s1[i] - (i ? r->delta_poc_s1[i - 1] : 0) - 1);
        if (r->used_s1[i]) o->used_by_curr_pic_s1_flag |= (uint16_t)(1u << i);
    }
}

static inline void nmx_vk_h265_sps(const struct nmx_hevc_sps *s, struct nmx_vk_h265_sps *o)
{
    int i;
    StdVideoH265SpsFlags *f;

    memset(o, 0, sizeof(*o));
    f = &o->std.flags;
    f->sps_temporal_id_nesting_flag = s->temporal_id_nesting;
    f->separate_colour_plane_flag = s->separate_colour_plane;
    f->conformance_window_flag = s->conformance_window;
    f->sps_sub_layer_ordering_info_present_flag = s->sub_layer_ordering_info_present;
    f->scaling_list_enabled_flag = s->scaling_list_enabled;
    f->sps_scaling_list_data_present_flag = s->scaling_list_data_present;
    f->amp_enabled_flag = s->amp_enabled;
    f->sample_adaptive_offset_enabled_flag = s->sao_enabled;
    f->pcm_enabled_flag = s->pcm_enabled;
    f->pcm_loop_filter_disabled_flag = s->pcm_loop_filter_disabled;
    f->long_term_ref_pics_present_flag = s->long_term_ref_pics_present;
    f->sps_temporal_mvp_enabled_flag = s->temporal_mvp_enabled;
    f->strong_intra_smoothing_enabled_flag = s->strong_intra_smoothing;
    f->vui_parameters_present_flag = 0;             /* the VUI is not passed: nothing in it changes the decoding */
    o->std.chroma_format_idc = (StdVideoH265ChromaFormatIdc)s->chroma_format_idc;
    o->std.pic_width_in_luma_samples = s->width;
    o->std.pic_height_in_luma_samples = s->height;
    o->std.sps_video_parameter_set_id = s->vps_id;
    o->std.sps_max_sub_layers_minus1 = s->max_sub_layers_minus1;
    o->std.sps_seq_parameter_set_id = s->id;
    o->std.bit_depth_luma_minus8 = s->bit_depth_luma_minus8;
    o->std.bit_depth_chroma_minus8 = s->bit_depth_chroma_minus8;
    o->std.log2_max_pic_order_cnt_lsb_minus4 = s->log2_max_poc_lsb_minus4;
    o->std.log2_min_luma_coding_block_size_minus3 = s->log2_min_cb_minus3;
    o->std.log2_diff_max_min_luma_coding_block_size = s->log2_diff_max_min_cb;
    o->std.log2_min_luma_transform_block_size_minus2 = s->log2_min_tb_minus2;
    o->std.log2_diff_max_min_luma_transform_block_size = s->log2_diff_max_min_tb;
    o->std.max_transform_hierarchy_depth_inter = s->max_th_depth_inter;
    o->std.max_transform_hierarchy_depth_intra = s->max_th_depth_intra;
    o->std.num_short_term_ref_pic_sets = s->num_short_term_rps;
    o->std.num_long_term_ref_pics_sps = s->num_long_term_ref_pics_sps;
    o->std.pcm_sample_bit_depth_luma_minus1 = s->pcm_bit_depth_luma_minus1;
    o->std.pcm_sample_bit_depth_chroma_minus1 = s->pcm_bit_depth_chroma_minus1;
    o->std.log2_min_pcm_luma_coding_block_size_minus3 = s->log2_min_pcm_cb_minus3;
    o->std.log2_diff_max_min_pcm_luma_coding_block_size = s->log2_diff_max_min_pcm_cb;
    o->std.conf_win_left_offset = s->conf_left;
    o->std.conf_win_right_offset = s->conf_right;
    o->std.conf_win_top_offset = s->conf_top;
    o->std.conf_win_bottom_offset = s->conf_bottom;
    nmx_vk_h265_ptl(&s->ptl, &o->ptl);
    nmx_vk_h265_dpb(s->max_dec_pic_buffering_minus1, s->max_num_reorder_pics, s->max_latency_increase_plus1, &o->dpb);
    o->std.pProfileTierLevel = &o->ptl;
    o->std.pDecPicBufMgr = &o->dpb;
    if (s->scaling_list_enabled) {
        nmx_vk_h265_scaling(&s->sl, &o->sl);
        o->std.pScalingLists = &o->sl;
    }
    for (i = 0; i < s->num_short_term_rps; i++)
        nmx_vk_h265_rps(&s->rps[i], &o->rps[i]);
    if (s->num_short_term_rps)
        o->std.pShortTermRefPicSet = o->rps;
    if (s->long_term_ref_pics_present) {
        for (i = 0; i < s->num_long_term_ref_pics_sps; i++) {
            o->lt.lt_ref_pic_poc_lsb_sps[i] = s->lt_ref_pic_poc_lsb_sps[i];
            if (s->used_by_curr_pic_lt_sps[i]) o->lt.used_by_curr_pic_lt_sps_flag |= 1u << i;
        }
        o->std.pLongTermRefPicsSps = &o->lt;
    }
}

static inline void nmx_vk_h265_pps(const struct nmx_hevc_pps *p, const struct nmx_hevc_sps *s, struct nmx_vk_h265_pps *o)
{
    int i;
    StdVideoH265PpsFlags *f;

    memset(o, 0, sizeof(*o));
    f = &o->std.flags;
    f->dependent_slice_segments_enabled_flag = p->dependent_slice_segments_enabled;
    f->output_flag_present_flag = p->output_flag_present;
    f->sign_data_hiding_enabled_flag = p->sign_data_hiding;
    f->cabac_init_present_flag = p->cabac_init_present;
    f->constrained_intra_pred_flag = p->constrained_intra_pred;
    f->transform_skip_enabled_flag = p->transform_skip_enabled;
    f->cu_qp_delta_enabled_flag = p->cu_qp_delta_enabled;
    f->pps_slice_chroma_qp_offsets_present_flag = p->slice_chroma_qp_offsets_present;
    f->weighted_pred_flag = p->weighted_pred;
    f->weighted_bipred_flag = p->weighted_bipred;
    f->transquant_bypass_enabled_flag = p->transquant_bypass_enabled;
    f->tiles_enabled_flag = p->tiles_enabled;
    f->entropy_coding_sync_enabled_flag = p->entropy_coding_sync_enabled;
    f->uniform_spacing_flag = p->uniform_spacing;
    f->loop_filter_across_tiles_enabled_flag = p->loop_filter_across_tiles;
    f->pps_loop_filter_across_slices_enabled_flag = p->loop_filter_across_slices;
    f->deblocking_filter_control_present_flag = p->deblocking_filter_control_present;
    f->deblocking_filter_override_enabled_flag = p->deblocking_filter_override_enabled;
    f->pps_deblocking_filter_disabled_flag = p->deblocking_filter_disabled;
    f->pps_scaling_list_data_present_flag = p->scaling_list_data_present;
    f->lists_modification_present_flag = p->lists_modification_present;
    f->slice_segment_header_extension_present_flag = p->slice_segment_header_extension_present;
    f->pps_extension_present_flag = p->extension_present;
    o->std.pps_pic_parameter_set_id = p->id;
    o->std.pps_seq_parameter_set_id = p->sps_id;
    o->std.sps_video_parameter_set_id = s->vps_id;
    o->std.num_extra_slice_header_bits = p->num_extra_slice_header_bits;
    o->std.num_ref_idx_l0_default_active_minus1 = p->num_ref_idx_l0_default_minus1;
    o->std.num_ref_idx_l1_default_active_minus1 = p->num_ref_idx_l1_default_minus1;
    o->std.init_qp_minus26 = p->init_qp_minus26;
    o->std.diff_cu_qp_delta_depth = p->diff_cu_qp_delta_depth;
    o->std.pps_cb_qp_offset = p->cb_qp_offset;
    o->std.pps_cr_qp_offset = p->cr_qp_offset;
    o->std.pps_beta_offset_div2 = p->beta_offset_div2;
    o->std.pps_tc_offset_div2 = p->tc_offset_div2;
    o->std.log2_parallel_merge_level_minus2 = p->log2_parallel_merge_level_minus2;
    o->std.num_tile_columns_minus1 = p->num_tile_columns_minus1;
    o->std.num_tile_rows_minus1 = p->num_tile_rows_minus1;
    for (i = 0; i < 19 && i < 20; i++)
        o->std.column_width_minus1[i] = p->column_width_minus1[i];
    for (i = 0; i < 21 && i < 22; i++)
        o->std.row_height_minus1[i] = p->row_height_minus1[i];
    if (p->scaling_list_data_present) {
        nmx_vk_h265_scaling(&p->sl, &o->sl);
        o->std.pScalingLists = &o->sl;
    }
}

/* the picture being decoded; the three lists hold the pool indices (the slot indices of the reference slots) of the pictures the set names */
static inline void nmx_vk_h265_picture(const struct nmx_hevc_slice *h, const struct nmx_hevc_pps *p, const struct nmx_hevc_sps *s, int32_t poc, int is_reference,
                                       const uint8_t before[8], const uint8_t after[8], const uint8_t lt[8], StdVideoDecodeH265PictureInfo *o)
{
    memset(o, 0, sizeof(*o));
    o->flags.IrapPicFlag = h->irap;
    o->flags.IdrPicFlag = h->idr;
    o->flags.IsReference = is_reference;
    o->flags.short_term_ref_pic_set_sps_flag = h->short_term_ref_pic_set_sps_flag;
    o->sps_video_parameter_set_id = s->vps_id;
    o->pps_seq_parameter_set_id = p->sps_id;
    o->pps_pic_parameter_set_id = p->id;
    o->NumDeltaPocsOfRefRpsIdx = (uint8_t)h->num_delta_pocs_of_ref_rps_idx;
    o->PicOrderCntVal = poc;
    o->NumBitsForSTRefPicSetInSlice = (uint16_t)h->st_rps_bits;
    memcpy(o->RefPicSetStCurrBefore, before, 8);
    memcpy(o->RefPicSetStCurrAfter, after, 8);
    memcpy(o->RefPicSetLtCurr, lt, 8);
}

static inline void nmx_vk_h265_reference(const struct nmx_hevc_pic *r, StdVideoDecodeH265ReferenceInfo *o)
{
    memset(o, 0, sizeof(*o));
    o->flags.used_for_long_term_reference = r->long_term;
    o->PicOrderCntVal = r->poc;
}

#endif
