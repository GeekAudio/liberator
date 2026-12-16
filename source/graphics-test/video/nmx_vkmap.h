/*
 * Vulkan video decode, the part below the GPU: what the parsed AV1 and VP9 headers become in Vulkan's standard structures
 * (StdVideoDecodeAV1PictureInfo and its parts, StdVideoDecodeVP9PictureInfo), and the reference bookkeeping that decides
 * which decoded picture each reference name reads and which slot a new picture is written to. Pure C over the Vulkan
 * headers (no device, no calls), so tools/test_vkdec.py checks every field against the parsers' output.
 *
 * The AV1 header values come from video/vendor/av1parse.h (MIT), the VP9 ones from nmx_vp9.h. Field meanings follow the
 * Vulkan video specification (VK_KHR_video_decode_av1, VK_KHR_video_decode_vp9) and the AV1 and VP9 bitstream
 * specifications; where Mesa's drivers read a field in a way the specification text leaves open, the driver's reading is
 * followed (noted at the field).
 */
#ifndef NMX_VKMAP_H
#define NMX_VKMAP_H

#include <stdint.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "vendor/av1parse.h"
#include "nmx_vp9.h"

/* ---- AV1 ---- */

struct nmx_vk_av1_seq {
    StdVideoAV1ColorConfig color;
    StdVideoAV1TimingInfo timing;
    StdVideoAV1SequenceHeader hdr;
};

static inline void nmx_vk_av1_sequence(const Av1Seq *s, struct nmx_vk_av1_seq *o)
{
    memset(o, 0, sizeof(*o));
    o->color.flags.mono_chrome = s->mono_chrome;
    o->color.flags.color_range = s->color_range;
    o->color.flags.separate_uv_delta_q = s->separate_uv_delta_q;
    o->color.flags.color_description_present_flag = s->color_description_present;
    o->color.BitDepth = (uint8_t)s->bit_depth;
    o->color.subsampling_x = (uint8_t)s->subsampling_x;
    o->color.subsampling_y = (uint8_t)s->subsampling_y;
    o->color.color_primaries = (StdVideoAV1ColorPrimaries)s->color_primaries;
    o->color.transfer_characteristics = (StdVideoAV1TransferCharacteristics)s->transfer_characteristics;
    o->color.matrix_coefficients = (StdVideoAV1MatrixCoefficients)s->matrix_coefficients;
    o->color.chroma_sample_position = (StdVideoAV1ChromaSamplePosition)s->chroma_sample_position;
    o->timing.flags.equal_picture_interval = s->equal_picture_interval;

    o->hdr.flags.still_picture = s->still_picture;
    o->hdr.flags.reduced_still_picture_header = s->reduced_still_picture_header;
    o->hdr.flags.use_128x128_superblock = s->use_128x128_superblock;
    o->hdr.flags.enable_filter_intra = s->enable_filter_intra;
    o->hdr.flags.enable_intra_edge_filter = s->enable_intra_edge_filter;
    o->hdr.flags.enable_interintra_compound = s->enable_interintra_compound;
    o->hdr.flags.enable_masked_compound = s->enable_masked_compound;
    o->hdr.flags.enable_warped_motion = s->enable_warped_motion;
    o->hdr.flags.enable_dual_filter = s->enable_dual_filter;
    o->hdr.flags.enable_order_hint = s->enable_order_hint;
    o->hdr.flags.enable_jnt_comp = s->enable_jnt_comp;
    o->hdr.flags.enable_ref_frame_mvs = s->enable_ref_frame_mvs;
    o->hdr.flags.frame_id_numbers_present_flag = s->frame_id_numbers_present;
    o->hdr.flags.enable_superres = s->enable_superres;
    o->hdr.flags.enable_cdef = s->enable_cdef;
    o->hdr.flags.enable_restoration = s->enable_restoration;
    o->hdr.flags.film_grain_params_present = s->film_grain_params_present;
    o->hdr.flags.timing_info_present_flag = s->timing_info_present;
    o->hdr.seq_profile = (StdVideoAV1Profile)s->profile;
    o->hdr.frame_width_bits_minus_1 = (uint8_t)s->frame_width_bits_minus_1;
    o->hdr.frame_height_bits_minus_1 = (uint8_t)s->frame_height_bits_minus_1;
    o->hdr.max_frame_width_minus_1 = (uint16_t)s->max_frame_width_minus_1;
    o->hdr.max_frame_height_minus_1 = (uint16_t)s->max_frame_height_minus_1;
    o->hdr.delta_frame_id_length_minus_2 = (uint8_t)s->delta_frame_id_length_minus_2;
    o->hdr.additional_frame_id_length_minus_1 = (uint8_t)s->additional_frame_id_length_minus_1;
    o->hdr.order_hint_bits_minus_1 = (uint8_t)(s->order_hint_bits > 0 ? s->order_hint_bits - 1 : 0);
    o->hdr.seq_force_integer_mv = (uint8_t)s->seq_force_integer_mv;
    o->hdr.seq_force_screen_content_tools = (uint8_t)s->seq_force_screen_content_tools;
    o->hdr.pColorConfig = &o->color;
    o->hdr.pTimingInfo = s->timing_info_present ? &o->timing : 0;
}

/* log2 of a loop-restoration unit size minus 5, which is how Mesa's AMD and Intel drivers read LoopRestorationSize
   (64 -> 1, 128 -> 2, 256 -> 3); 0 when the plane has no restoration */
static inline uint16_t nmx_vk_lr_size_code(int size)
{
    uint16_t l = 0;

    while (size > 32 && l < 8) { size >>= 1; l++; }
    return l;
}

struct nmx_vk_av1_pic {
    StdVideoDecodeAV1PictureInfo std;
    StdVideoAV1TileInfo tile;
    StdVideoAV1Quantization quant;
    StdVideoAV1Segmentation seg;
    StdVideoAV1LoopFilter lf;
    StdVideoAV1CDEF cdef;
    StdVideoAV1LoopRestoration lr;
    StdVideoAV1GlobalMotion gm;
    StdVideoAV1FilmGrain fg;
    uint16_t mi_col_starts[65], mi_row_starts[65], width_in_sbs_m1[64], height_in_sbs_m1[64];
};

/* ref_frame_ids: the frame ids of the eight reference slots (Av1State.ref[i].frame_id), used for expectedFrameId */
static inline void nmx_vk_av1_picture(const Av1Seq *s, const Av1Frame *f, const int ref_frame_ids[8], struct nmx_vk_av1_pic *o)
{
    int i, j, sbmi = s->use_128x128_superblock ? 32 : 16;
    StdVideoDecodeAV1PictureInfoFlags *fl;

    memset(o, 0, sizeof(*o));
    fl = &o->std.flags;
    fl->error_resilient_mode = f->error_resilient_mode;
    fl->disable_cdf_update = f->disable_cdf_update;
    fl->use_superres = f->use_superres;
    fl->render_and_frame_size_different = (f->render_width != f->upscaled_width || f->render_height != f->frame_height);
    fl->allow_screen_content_tools = f->allow_screen_content_tools;
    fl->is_filter_switchable = (f->interpolation_filter == AV1_SWITCHABLE);
    fl->force_integer_mv = f->force_integer_mv;
    fl->frame_size_override_flag = f->frame_size_override_flag;
    fl->allow_intrabc = f->allow_intrabc;
    fl->frame_refs_short_signaling = f->frame_refs_short_signaling;
    fl->allow_high_precision_mv = f->allow_high_precision_mv;
    fl->is_motion_mode_switchable = f->is_motion_mode_switchable;
    fl->use_ref_frame_mvs = f->use_ref_frame_mvs;
    fl->disable_frame_end_update_cdf = f->disable_frame_end_update_cdf;
    fl->allow_warped_motion = f->allow_warped_motion;
    fl->reduced_tx_set = f->reduced_tx_set;
    fl->reference_select = f->reference_select;
    fl->skip_mode_present = f->skip_mode_present;
    fl->delta_q_present = f->delta_q_present;
    fl->delta_lf_present = f->delta_lf_present;
    fl->delta_lf_multi = f->delta_lf_multi;
    fl->segmentation_enabled = f->seg_enabled;
    fl->segmentation_update_map = f->seg_update_map;
    fl->segmentation_temporal_update = f->seg_temporal_update;
    fl->segmentation_update_data = f->seg_update_data;
    fl->UsesLr = f->uses_lr;
    fl->usesChromaLr = (f->lr_type[1] != AV1_RESTORE_NONE || f->lr_type[2] != AV1_RESTORE_NONE);
    fl->apply_grain = f->fg.apply_grain;
    o->std.frame_type = (StdVideoAV1FrameType)f->frame_type;
    o->std.current_frame_id = (uint32_t)f->current_frame_id;
    o->std.OrderHint = (uint8_t)f->order_hint;
    o->std.primary_ref_frame = (uint8_t)f->primary_ref_frame;
    o->std.refresh_frame_flags = (uint8_t)f->refresh_frame_flags;
    o->std.interpolation_filter = (StdVideoAV1InterpolationFilter)f->interpolation_filter;
    o->std.TxMode = (StdVideoAV1TxMode)f->tx_mode;
    o->std.delta_q_res = (uint8_t)f->delta_q_res;
    o->std.delta_lf_res = (uint8_t)f->delta_lf_res;
    for (i = 0; i < 2; i++)
        o->std.SkipModeFrame[i] = (uint8_t)f->skip_mode_frame[i];
    o->std.coded_denom = (uint8_t)(f->use_superres ? f->superres_denom - 9 : 0);
    for (i = 0; i < 8; i++)
        o->std.OrderHints[i] = (uint8_t)f->order_hints[i];
    for (i = 0; i < 7; i++)
        o->std.expectedFrameId[i] = ref_frame_ids ? (uint32_t)ref_frame_ids[f->ref_frame_idx[i] & 7] : 0;

    /* tiles: the superblock sizes follow from the start positions in mode-info units */
    o->tile.flags.uniform_tile_spacing_flag = f->uniform_tile_spacing;
    o->tile.TileCols = (uint8_t)f->tile_cols;
    o->tile.TileRows = (uint8_t)f->tile_rows;
    o->tile.context_update_tile_id = (uint16_t)f->context_update_tile_id;
    o->tile.tile_size_bytes_minus_1 = (uint8_t)(f->tile_size_bytes > 0 ? f->tile_size_bytes - 1 : 0);
    for (i = 0; i <= f->tile_cols && i < 65; i++)
        o->mi_col_starts[i] = (uint16_t)f->mi_col_starts[i];
    for (i = 0; i <= f->tile_rows && i < 65; i++)
        o->mi_row_starts[i] = (uint16_t)f->mi_row_starts[i];
    for (i = 0; i < f->tile_cols && i < 64; i++)
        o->width_in_sbs_m1[i] = (uint16_t)((f->mi_col_starts[i + 1] - f->mi_col_starts[i] + sbmi - 1) / sbmi - 1);
    for (i = 0; i < f->tile_rows && i < 64; i++)
        o->height_in_sbs_m1[i] = (uint16_t)((f->mi_row_starts[i + 1] - f->mi_row_starts[i] + sbmi - 1) / sbmi - 1);
    o->tile.pMiColStarts = o->mi_col_starts;
    o->tile.pMiRowStarts = o->mi_row_starts;
    o->tile.pWidthInSbsMinus1 = o->width_in_sbs_m1;
    o->tile.pHeightInSbsMinus1 = o->height_in_sbs_m1;

    o->quant.flags.using_qmatrix = f->using_qmatrix;
    o->quant.flags.diff_uv_delta = f->diff_uv_delta;
    o->quant.base_q_idx = (uint8_t)f->base_q_idx;
    o->quant.DeltaQYDc = (int8_t)f->delta_q_y_dc;
    o->quant.DeltaQUDc = (int8_t)f->delta_q_u_dc;
    o->quant.DeltaQUAc = (int8_t)f->delta_q_u_ac;
    o->quant.DeltaQVDc = (int8_t)f->delta_q_v_dc;
    o->quant.DeltaQVAc = (int8_t)f->delta_q_v_ac;
    o->quant.qm_y = (uint8_t)f->qm_y;
    o->quant.qm_u = (uint8_t)f->qm_u;
    o->quant.qm_v = (uint8_t)f->qm_v;

    for (i = 0; i < 8; i++) {
        for (j = 0; j < 8; j++) {
            if (f->seg_feature_enabled[i][j])
                o->seg.FeatureEnabled[i] |= (uint8_t)(1u << j);
            o->seg.FeatureData[i][j] = (int16_t)f->seg_feature_data[i][j];
        }
    }

    o->lf.flags.loop_filter_delta_enabled = f->lf_delta_enabled;
    o->lf.flags.loop_filter_delta_update = f->lf_delta_update;
    for (i = 0; i < 4; i++)
        o->lf.loop_filter_level[i] = (uint8_t)f->lf_level[i];
    o->lf.loop_filter_sharpness = (uint8_t)f->lf_sharpness;
    o->lf.update_ref_delta = f->lf_delta_update ? 0xff : 0;
    o->lf.update_mode_delta = f->lf_delta_update ? 0x03 : 0;
    for (i = 0; i < 8; i++)
        o->lf.loop_filter_ref_deltas[i] = (int8_t)f->lf_ref_deltas[i];
    for (i = 0; i < 2; i++)
        o->lf.loop_filter_mode_deltas[i] = (int8_t)f->lf_mode_deltas[i];

    o->cdef.cdef_damping_minus_3 = (uint8_t)(f->cdef_damping > 3 ? f->cdef_damping - 3 : 0);
    o->cdef.cdef_bits = (uint8_t)f->cdef_bits;
    for (i = 0; i < 8; i++) {
        o->cdef.cdef_y_pri_strength[i] = (uint8_t)f->cdef_y_pri[i];
        o->cdef.cdef_y_sec_strength[i] = (uint8_t)f->cdef_y_sec[i];
        o->cdef.cdef_uv_pri_strength[i] = (uint8_t)f->cdef_uv_pri[i];
        o->cdef.cdef_uv_sec_strength[i] = (uint8_t)f->cdef_uv_sec[i];
    }

    for (i = 0; i < 3; i++) {
        o->lr.FrameRestorationType[i] = (StdVideoAV1FrameRestorationType)f->lr_type[i];
        o->lr.LoopRestorationSize[i] = f->lr_type[i] != AV1_RESTORE_NONE ? nmx_vk_lr_size_code(f->lr_size[i]) : 0;
    }

    for (i = 0; i < 8; i++) {
        o->gm.GmType[i] = (uint8_t)f->gm_type[i];
        for (j = 0; j < 6; j++)
            o->gm.gm_params[i][j] = f->gm_params[i][j];
    }

    {
        const Av1FilmGrain *g = &f->fg;

        o->fg.flags.chroma_scaling_from_luma = g->chroma_scaling_from_luma;
        o->fg.flags.overlap_flag = g->overlap_flag;
        o->fg.flags.clip_to_restricted_range = g->clip_to_restricted_range;
        o->fg.flags.update_grain = g->update_grain;
        o->fg.grain_scaling_minus_8 = (uint8_t)g->grain_scaling_minus_8;
        o->fg.ar_coeff_lag = (uint8_t)g->ar_coeff_lag;
        o->fg.ar_coeff_shift_minus_6 = (uint8_t)g->ar_coeff_shift_minus_6;
        o->fg.grain_scale_shift = (uint8_t)g->grain_scale_shift;
        o->fg.grain_seed = (uint16_t)g->grain_seed;
        o->fg.film_grain_params_ref_idx = (uint8_t)g->film_grain_params_ref_idx;
        o->fg.num_y_points = (uint8_t)g->num_y_points;
        o->fg.num_cb_points = (uint8_t)g->num_cb_points;
        o->fg.num_cr_points = (uint8_t)g->num_cr_points;
        for (i = 0; i < 14; i++) {
            o->fg.point_y_value[i] = (uint8_t)g->point_y_value[i];
            o->fg.point_y_scaling[i] = (uint8_t)g->point_y_scaling[i];
        }
        for (i = 0; i < 10; i++) {
            o->fg.point_cb_value[i] = (uint8_t)g->point_cb_value[i];
            o->fg.point_cb_scaling[i] = (uint8_t)g->point_cb_scaling[i];
            o->fg.point_cr_value[i] = (uint8_t)g->point_cr_value[i];
            o->fg.point_cr_scaling[i] = (uint8_t)g->point_cr_scaling[i];
        }
        for (i = 0; i < 24; i++)
            o->fg.ar_coeffs_y_plus_128[i] = (int8_t)g->ar_coeffs_y_plus_128[i];
        for (i = 0; i < 25; i++) {
            o->fg.ar_coeffs_cb_plus_128[i] = (int8_t)g->ar_coeffs_cb_plus_128[i];
            o->fg.ar_coeffs_cr_plus_128[i] = (int8_t)g->ar_coeffs_cr_plus_128[i];
        }
        o->fg.cb_mult = (uint8_t)g->cb_mult;
        o->fg.cb_luma_mult = (uint8_t)g->cb_luma_mult;
        o->fg.cb_offset = (uint16_t)g->cb_offset;
        o->fg.cr_mult = (uint8_t)g->cr_mult;
        o->fg.cr_luma_mult = (uint8_t)g->cr_luma_mult;
        o->fg.cr_offset = (uint16_t)g->cr_offset;
    }

    o->std.pTileInfo = &o->tile;
    o->std.pQuantization = &o->quant;
    o->std.pSegmentation = &o->seg;
    o->std.pLoopFilter = &o->lf;
    o->std.pCDEF = &o->cdef;
    o->std.pLoopRestoration = &o->lr;
    o->std.pGlobalMotion = &o->gm;
    o->std.pFilmGrain = f->fg.apply_grain ? &o->fg : 0;
}

/* What a stored picture tells the decoder when later frames read it as a reference (StdVideoDecodeAV1ReferenceInfo).
   RefFrameSignBias is the bit mask of the sign biases the picture was decoded with (bit n for reference name n). */
static inline void nmx_vk_av1_reference(const Av1Frame *f, StdVideoDecodeAV1ReferenceInfo *r)
{
    int i;

    memset(r, 0, sizeof(*r));
    r->flags.disable_frame_end_update_cdf = f->disable_frame_end_update_cdf;
    r->flags.segmentation_enabled = f->seg_enabled;
    r->frame_type = (uint8_t)f->frame_type;
    r->OrderHint = (uint8_t)f->order_hint;
    for (i = 0; i < 8; i++) {
        r->SavedOrderHints[i] = (uint8_t)f->order_hints[i];
        if (f->ref_frame_sign_bias[i])
            r->RefFrameSignBias |= (uint8_t)(1u << i);
    }
}

/* Where each tile's data is in the buffer handed to the decoder: tg_payload_offset is where the tile group's payload starts
   in that buffer, the tiles are the ranges av1_parse_tile_group returned (relative to the payload). */
static inline void nmx_vk_av1_tiles(const Av1Tile *t, int n, uint32_t tg_payload_offset, uint32_t *off, uint32_t *size)
{
    int i;

    for (i = 0; i < n; i++) {
        off[i] = tg_payload_offset + (uint32_t)t[i].offset;
        size[i] = (uint32_t)t[i].size;
    }
}

/* ---- VP9 ---- */

struct nmx_vk_vp9_pic {
    StdVideoDecodeVP9PictureInfo std;
    StdVideoVP9ColorConfig color;
    StdVideoVP9LoopFilter lf;
    StdVideoVP9Segmentation seg;
};

/* The loop filter deltas and the segmentation tables live in the compressed part of the uncompressed header that
   nmx_vp9.h does not keep field by field; the caller passes what it read (lf_ref_deltas / lf_mode_deltas, the segmentation
   structure) or NULL for the defaults (ref deltas 1, 0, -1, -1; mode deltas 0, 0; no segmentation features). */
static inline void nmx_vk_vp9_picture(const struct nmx_vp9_hdr *h, const int8_t *lf_ref_deltas, const int8_t *lf_mode_deltas,
                                      const StdVideoVP9Segmentation *seg, struct nmx_vk_vp9_pic *o)
{
    static const int8_t dref[4] = { 1, 0, -1, -1 };
    int i;
    uint8_t bias = 0;

    memset(o, 0, sizeof(*o));
    o->std.flags.error_resilient_mode = h->error_resilient;
    o->std.flags.intra_only = h->intra_only;
    o->std.flags.allow_high_precision_mv = h->allow_high_precision_mv;
    o->std.flags.refresh_frame_context = h->refresh_frame_context;
    o->std.flags.frame_parallel_decoding_mode = h->frame_parallel_decoding_mode;
    o->std.flags.segmentation_enabled = h->segmentation_enabled;
    o->std.flags.show_frame = h->show_frame;
    o->std.profile = (StdVideoVP9Profile)h->profile;
    o->std.frame_type = h->frame_type ? STD_VIDEO_VP9_FRAME_TYPE_NON_KEY : STD_VIDEO_VP9_FRAME_TYPE_KEY;
    o->std.frame_context_idx = h->frame_context_idx;
    o->std.reset_frame_context = h->reset_frame_context;
    o->std.refresh_frame_flags = h->refresh_frame_flags;
    for (i = 0; i < 3; i++)
        if (h->sign_bias[i])
            bias |= (uint8_t)(1u << (i + 1));           /* LAST, GOLDEN, ALTREF are reference names 1 to 3 */
    o->std.ref_frame_sign_bias_mask = bias;
    o->std.interpolation_filter = (StdVideoVP9InterpolationFilter)h->interp_filter;
    o->std.base_q_idx = h->base_q_idx;
    o->std.delta_q_y_dc = h->delta_q_y_dc;
    o->std.delta_q_uv_dc = h->delta_q_uv_dc;
    o->std.delta_q_uv_ac = h->delta_q_uv_ac;
    o->std.tile_cols_log2 = h->tile_cols_log2;
    o->std.tile_rows_log2 = h->tile_rows_log2;

    o->color.flags.color_range = h->color_range;
    o->color.BitDepth = h->bit_depth;
    o->color.subsampling_x = h->subsampling_x;
    o->color.subsampling_y = h->subsampling_y;
    o->color.color_space = (StdVideoVP9ColorSpace)h->color_space;

    o->lf.loop_filter_level = h->loop_filter_level;
    o->lf.loop_filter_sharpness = h->loop_filter_sharpness;
    o->lf.flags.loop_filter_delta_enabled = 1;
    for (i = 0; i < 4; i++)
        o->lf.loop_filter_ref_deltas[i] = lf_ref_deltas ? lf_ref_deltas[i] : dref[i];
    for (i = 0; i < 2; i++)
        o->lf.loop_filter_mode_deltas[i] = lf_mode_deltas ? lf_mode_deltas[i] : 0;
    if (seg)
        o->seg = *seg;

    o->std.pColorConfig = &o->color;
    o->std.pLoopFilter = &o->lf;
    o->std.pSegmentation = h->segmentation_enabled ? &o->seg : 0;
}

/* ---- reference bookkeeping, both codecs ----
 * Eight reference slots (the bitstreams' own) point at pictures in a pool of NMX_DPB_POOL images. A new picture is written to
 * a pool image no reference slot uses; after it is decoded, every slot named by refresh_frame_flags points at it. The Vulkan
 * decoder reads each reference by pool index (the "DPB slot index"). */
#define NMX_DPB_POOL 9              /* eight reference slots and the picture being decoded */

struct nmx_dpb {
    int8_t ref[8];                  /* pool index of each reference slot, -1 = empty */
    uint8_t in_use[NMX_DPB_POOL];
    int8_t cur;                     /* pool index of the picture being decoded, -1 = none */
};

static inline void nmx_dpb_reset(struct nmx_dpb *d)
{
    memset(d->ref, -1, sizeof d->ref);
    memset(d->in_use, 0, sizeof d->in_use);
    d->cur = -1;
}

static inline void nmx_dpb_recount(struct nmx_dpb *d)
{
    int i;

    memset(d->in_use, 0, sizeof d->in_use);
    for (i = 0; i < 8; i++)
        if (d->ref[i] >= 0)
            d->in_use[d->ref[i]] = 1;
    if (d->cur >= 0)
        d->in_use[d->cur] = 1;
}

/* Picks the pool image the next picture is decoded into; -1 when none is free (cannot happen with eight slots and nine images) */
static inline int nmx_dpb_begin(struct nmx_dpb *d)
{
    int i;

    nmx_dpb_recount(d);
    d->cur = -1;
    for (i = 0; i < NMX_DPB_POOL; i++) {
        if (!d->in_use[i]) {
            d->cur = (int8_t)i;
            d->in_use[i] = 1;
            return i;
        }
    }
    return -1;
}

/* After a successful decode: the slots in refresh_flags now hold the new picture. Returns its pool index. */
static inline int nmx_dpb_finish(struct nmx_dpb *d, unsigned refresh_flags)
{
    int i, c = d->cur;

    if (c < 0)
        return -1;
    for (i = 0; i < 8; i++)
        if (refresh_flags & (1u << i))
            d->ref[i] = (int8_t)c;
    d->cur = -1;
    nmx_dpb_recount(d);
    return c;
}

/* A decode that failed leaves the references as they were */
static inline void nmx_dpb_abort(struct nmx_dpb *d)
{
    d->cur = -1;
    nmx_dpb_recount(d);
}

/* The AV1 reference name slot indices of a frame: for reference names LAST..ALTREF (index 0..6) the pool index of the picture
   in reference slot ref_frame_idx[i]; -1 for an empty slot, and for every name of an intra frame. Returns the number of
   distinct pictures referenced, or -1 when an inter frame names an empty slot (a broken stream: nothing is submitted). */
static inline int nmx_dpb_av1_names(const struct nmx_dpb *d, const Av1Frame *f, int32_t names[7], int out_distinct[NMX_DPB_POOL])
{
    int i, n = 0;

    memset(out_distinct, 0, NMX_DPB_POOL * sizeof(int));
    for (i = 0; i < 7; i++)
        names[i] = -1;
    if (f->frame_is_intra)
        return 0;
    for (i = 0; i < 7; i++) {
        int p = d->ref[f->ref_frame_idx[i] & 7];

        if (p < 0)
            return -1;
        names[i] = p;
        if (!out_distinct[p]) {
            out_distinct[p] = 1;
            n++;
        }
    }
    return n;
}

/* The VP9 reference name slot indices: LAST, GOLDEN, ALTREF through ref_frame_idx[0..2] */
static inline int nmx_dpb_vp9_names(const struct nmx_dpb *d, const struct nmx_vp9_hdr *h, int32_t names[3], int out_distinct[NMX_DPB_POOL])
{
    int i, n = 0;

    memset(out_distinct, 0, NMX_DPB_POOL * sizeof(int));
    for (i = 0; i < 3; i++)
        names[i] = -1;
    if (h->frame_type == 0 || h->intra_only)
        return 0;
    for (i = 0; i < 3; i++) {
        int p = d->ref[h->ref_frame_idx[i] & 7];

        if (p < 0)
            return -1;
        names[i] = p;
        if (!out_distinct[p]) {
            out_distinct[p] = 1;
            n++;
        }
    }
    return n;
}

#endif
