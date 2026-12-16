/*
 * H.264 for Vulkan video decode: the parsed parameter sets and pictures (nmx_h264.h) as Vulkan's standard structures. Pure C over the Vulkan
 * headers; tools/test_vkdec_h264.py checks the fields against the parsers' output.
 */
#ifndef NMX_VKH264_H
#define NMX_VKH264_H

#include <string.h>
#include <vulkan/vulkan.h>
#include "nmx_h264.h"

struct nmx_vk_h264_sps {
    StdVideoH264SequenceParameterSet std;
    StdVideoH264ScalingLists sl;
    int32_t offset_for_ref_frame[255];
};

struct nmx_vk_h264_pps {
    StdVideoH264PictureParameterSet std;
    StdVideoH264ScalingLists sl;
};

static inline void nmx_vk_h264_scaling(StdVideoH264ScalingLists *o, uint16_t present, uint16_t use_default, uint8_t sl4[6][16], uint8_t sl8[6][64])
{
    memset(o, 0, sizeof(*o));
    o->scaling_list_present_mask = present;
    o->use_default_scaling_matrix_mask = use_default;
    memcpy(o->ScalingList4x4, sl4, sizeof(o->ScalingList4x4));
    memcpy(o->ScalingList8x8, sl8, sizeof(o->ScalingList8x8));   /* six 8x8 lists in both */
}

/* StdVideoH264LevelIdc is an enumeration over the level numbers, not the level_idc byte */
static inline StdVideoH264LevelIdc nmx_vk_h264_level(uint8_t level_idc, uint8_t constraint_set3, uint8_t profile_idc)
{
    switch (level_idc) {
    case 9: return STD_VIDEO_H264_LEVEL_IDC_1_0;
    case 10: return STD_VIDEO_H264_LEVEL_IDC_1_0;
    case 11: return (constraint_set3 && (profile_idc == 66 || profile_idc == 77 || profile_idc == 88)) ? STD_VIDEO_H264_LEVEL_IDC_1_0 : STD_VIDEO_H264_LEVEL_IDC_1_1;
    case 12: return STD_VIDEO_H264_LEVEL_IDC_1_2;
    case 13: return STD_VIDEO_H264_LEVEL_IDC_1_3;
    case 20: return STD_VIDEO_H264_LEVEL_IDC_2_0;
    case 21: return STD_VIDEO_H264_LEVEL_IDC_2_1;
    case 22: return STD_VIDEO_H264_LEVEL_IDC_2_2;
    case 30: return STD_VIDEO_H264_LEVEL_IDC_3_0;
    case 31: return STD_VIDEO_H264_LEVEL_IDC_3_1;
    case 32: return STD_VIDEO_H264_LEVEL_IDC_3_2;
    case 40: return STD_VIDEO_H264_LEVEL_IDC_4_0;
    case 41: return STD_VIDEO_H264_LEVEL_IDC_4_1;
    case 42: return STD_VIDEO_H264_LEVEL_IDC_4_2;
    case 50: return STD_VIDEO_H264_LEVEL_IDC_5_0;
    case 51: return STD_VIDEO_H264_LEVEL_IDC_5_1;
    case 52: return STD_VIDEO_H264_LEVEL_IDC_5_2;
    case 60: return STD_VIDEO_H264_LEVEL_IDC_6_0;
    case 61: return STD_VIDEO_H264_LEVEL_IDC_6_1;
    case 62: return STD_VIDEO_H264_LEVEL_IDC_6_2;
    default: return STD_VIDEO_H264_LEVEL_IDC_6_2;
    }
}

static inline void nmx_vk_h264_sps(const struct nmx_h264_sps *s, struct nmx_vk_h264_sps *o)
{
    StdVideoH264SpsFlags *f;

    memset(o, 0, sizeof(*o));
    f = &o->std.flags;
    f->constraint_set0_flag = (s->constraint_flags >> 7) & 1;
    f->constraint_set1_flag = (s->constraint_flags >> 6) & 1;
    f->constraint_set2_flag = (s->constraint_flags >> 5) & 1;
    f->constraint_set3_flag = (s->constraint_flags >> 4) & 1;
    f->constraint_set4_flag = (s->constraint_flags >> 3) & 1;
    f->constraint_set5_flag = (s->constraint_flags >> 2) & 1;
    f->direct_8x8_inference_flag = s->direct_8x8_inference;
    f->mb_adaptive_frame_field_flag = s->mb_adaptive;
    f->frame_mbs_only_flag = s->frame_mbs_only;
    f->delta_pic_order_always_zero_flag = s->delta_pic_order_always_zero;
    f->separate_colour_plane_flag = s->separate_colour_plane;
    f->gaps_in_frame_num_value_allowed_flag = s->gaps_allowed;
    f->qpprime_y_zero_transform_bypass_flag = s->qpprime_y_zero_transform_bypass;
    f->frame_cropping_flag = s->cropping;
    f->seq_scaling_matrix_present_flag = s->scaling_matrix_present;
    f->vui_parameters_present_flag = 0;     /* the VUI is not passed: nothing in it changes the decoding */
    o->std.profile_idc = (StdVideoH264ProfileIdc)s->profile_idc;
    o->std.level_idc = nmx_vk_h264_level(s->level_idc, (s->constraint_flags >> 4) & 1, s->profile_idc);
    o->std.chroma_format_idc = (StdVideoH264ChromaFormatIdc)s->chroma_format_idc;
    o->std.seq_parameter_set_id = s->id;
    o->std.bit_depth_luma_minus8 = s->bit_depth_luma_minus8;
    o->std.bit_depth_chroma_minus8 = s->bit_depth_chroma_minus8;
    o->std.log2_max_frame_num_minus4 = s->log2_max_frame_num_minus4;
    o->std.pic_order_cnt_type = (StdVideoH264PocType)s->poc_type;
    o->std.offset_for_non_ref_pic = s->offset_for_non_ref_pic;
    o->std.offset_for_top_to_bottom_field = s->offset_for_top_to_bottom_field;
    o->std.log2_max_pic_order_cnt_lsb_minus4 = s->log2_max_poc_lsb_minus4;
    o->std.num_ref_frames_in_pic_order_cnt_cycle = s->num_ref_frames_in_poc_cycle;
    o->std.max_num_ref_frames = s->max_num_ref_frames;
    o->std.pic_width_in_mbs_minus1 = s->width_mbs_minus1;
    o->std.pic_height_in_map_units_minus1 = s->height_map_units_minus1;
    o->std.frame_crop_left_offset = s->crop_left;
    o->std.frame_crop_right_offset = s->crop_right;
    o->std.frame_crop_top_offset = s->crop_top;
    o->std.frame_crop_bottom_offset = s->crop_bottom;
    memcpy(o->offset_for_ref_frame, s->offset_for_ref_frame, sizeof(o->offset_for_ref_frame));
    o->std.pOffsetForRefFrame = o->offset_for_ref_frame;
    if (s->scaling_matrix_present) {
        nmx_vk_h264_scaling(&o->sl, s->scaling_list_present_mask, s->use_default_mask, (uint8_t (*)[16])s->sl4, (uint8_t (*)[64])s->sl8);
        o->std.pScalingLists = &o->sl;
    }
}

static inline void nmx_vk_h264_pps(const struct nmx_h264_pps *p, struct nmx_vk_h264_pps *o)
{
    memset(o, 0, sizeof(*o));
    o->std.flags.transform_8x8_mode_flag = p->transform_8x8_mode;
    o->std.flags.redundant_pic_cnt_present_flag = p->redundant_pic_cnt_present;
    o->std.flags.constrained_intra_pred_flag = p->constrained_intra_pred;
    o->std.flags.deblocking_filter_control_present_flag = p->deblocking_filter_control_present;
    o->std.flags.weighted_pred_flag = p->weighted_pred;
    o->std.flags.bottom_field_pic_order_in_frame_present_flag = p->bottom_field_pic_order_in_frame_present;
    o->std.flags.entropy_coding_mode_flag = p->entropy_coding_mode;
    o->std.flags.pic_scaling_matrix_present_flag = p->scaling_matrix_present;
    o->std.seq_parameter_set_id = p->sps_id;
    o->std.pic_parameter_set_id = p->id;
    o->std.num_ref_idx_l0_default_active_minus1 = p->num_ref_idx_l0_default_minus1;
    o->std.num_ref_idx_l1_default_active_minus1 = p->num_ref_idx_l1_default_minus1;
    o->std.weighted_bipred_idc = (StdVideoH264WeightedBipredIdc)p->weighted_bipred_idc;
    o->std.pic_init_qp_minus26 = p->pic_init_qp_minus26;
    o->std.pic_init_qs_minus26 = p->pic_init_qs_minus26;
    o->std.chroma_qp_index_offset = p->chroma_qp_index_offset;
    o->std.second_chroma_qp_index_offset = p->second_chroma_qp_index_offset;
    if (p->scaling_matrix_present) {
        nmx_vk_h264_scaling(&o->sl, p->scaling_list_present_mask, p->use_default_mask, (uint8_t (*)[16])p->sl4, (uint8_t (*)[64])p->sl8);
        o->std.pScalingLists = &o->sl;
    }
}

/* the picture being decoded (frame pictures) */
static inline void nmx_vk_h264_picture(const struct nmx_h264_slice *h, int is_intra, const int32_t poc[2], StdVideoDecodeH264PictureInfo *o, uint8_t sps_id)
{
    memset(o, 0, sizeof(*o));
    o->flags.is_intra = is_intra;
    o->flags.IdrPicFlag = h->idr;
    o->flags.is_reference = h->nal_ref_idc != 0;
    o->seq_parameter_set_id = sps_id;
    o->pic_parameter_set_id = (uint8_t)h->pps_id;
    o->frame_num = (uint16_t)h->frame_num;
    o->idr_pic_id = (uint16_t)h->idr_pic_id;
    o->PicOrderCnt[0] = poc[0];
    o->PicOrderCnt[1] = poc[1];
}

/* a reference frame in the DPB: a long-term frame is identified by its LongTermFrameIdx in FrameNum */
static inline void nmx_vk_h264_reference(const struct nmx_h264_ref *r, StdVideoDecodeH264ReferenceInfo *o)
{
    memset(o, 0, sizeof(*o));
    o->flags.top_field_flag = 1;
    o->flags.bottom_field_flag = 1;                 /* a frame: both fields */
    o->flags.used_for_long_term_reference = r->long_term;
    o->flags.is_non_existing = r->non_existing;
    o->FrameNum = (uint16_t)(r->long_term ? r->lt_idx : r->frame_num);
    o->PicOrderCnt[0] = r->poc[0];
    o->PicOrderCnt[1] = r->poc[1];
}

#endif
