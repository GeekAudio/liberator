/*
 * AV1 bitstream front end for hardware decode (AV1 bitstream specification, section 5): OBU framing, the sequence header,
 * the start of the frame header (up to refresh_frame_flags) and the eight reference slots. Pure C over byte buffers, shared
 * by the VideoToolbox decoder extension and the host tests (tools/test_video.py).
 *
 * Scope, stated plainly: this reads everything the driver needs to frame the stream, size the picture buffers and order the
 * output (which OBUs a temporal unit holds, the sequence parameters, whether a frame is shown, which slots it refreshes).
 * The rest of the frame header (quantisation, segmentation, loop filter, CDEF, loop restoration, global motion, film grain,
 * tiles) must reach the GPU in Vulkan's StdVideoDecodeAV1PictureInfo and is not parsed here yet; nmx_av1_frame_hdr.complete
 * stays 0 until it is. Streams that carry a decoder model (timing info with buffer removal times) are refused, not
 * misparsed.
 */
#ifndef NMX_AV1_H
#define NMX_AV1_H

#include <stdint.h>
#include <string.h>
#include "nmx_vp9.h"        /* struct nmx_bits, nmx_br */

enum { NMX_OBU_SEQUENCE = 1, NMX_OBU_TEMPORAL_DELIMITER = 2, NMX_OBU_FRAME_HEADER = 3, NMX_OBU_TILE_GROUP = 4,
       NMX_OBU_METADATA = 5, NMX_OBU_FRAME = 6, NMX_OBU_REDUNDANT_FRAME_HEADER = 7, NMX_OBU_TILE_LIST = 8, NMX_OBU_PADDING = 15 };
enum { NMX_AV1_OK = 0, NMX_AV1_EBITS = -1, NMX_AV1_EFORBIDDEN = -2, NMX_AV1_ETRUNC = -3, NMX_AV1_EUNSUPPORTED = -4,
       NMX_AV1_ENOSEQ = -5, NMX_AV1_EREF = -6 };
enum { NMX_AV1_KEY_FRAME = 0, NMX_AV1_INTER_FRAME = 1, NMX_AV1_INTRA_ONLY_FRAME = 2, NMX_AV1_SWITCH_FRAME = 3 };

struct nmx_obu {
    uint8_t type, has_extension, has_size, temporal_id, spatial_id;
    const uint8_t *payload;
    uint32_t payload_size, total_size;       /* total_size includes the header */
};

static inline int nmx_leb128(const uint8_t *p, uint32_t len, uint32_t *value, uint32_t *used)
{
    uint64_t v = 0;
    uint32_t i;

    for (i = 0; i < 8; i++) {
        if (i >= len)
            return NMX_AV1_ETRUNC;
        v |= (uint64_t)(p[i] & 0x7f) << (i * 7);
        if (!(p[i] & 0x80)) {
            if (v > 0xffffffffu)
                return NMX_AV1_EUNSUPPORTED;
            *value = (uint32_t)v;
            *used = i + 1;
            return NMX_AV1_OK;
        }
    }
    return NMX_AV1_EUNSUPPORTED;
}

/* One OBU at p. In a stream whose OBUs carry no size field (has_size 0) it runs to the end of the buffer. */
static inline int nmx_obu_next(const uint8_t *p, uint32_t len, struct nmx_obu *o)
{
    uint32_t hdr = 1, sz = 0, used = 0;

    memset(o, 0, sizeof(*o));
    if (len < 1)
        return NMX_AV1_ETRUNC;
    if (p[0] & 0x80)
        return NMX_AV1_EFORBIDDEN;
    o->type = (p[0] >> 3) & 0xf;
    o->has_extension = (p[0] >> 2) & 1;
    o->has_size = (p[0] >> 1) & 1;
    if (o->has_extension) {
        if (len < 2)
            return NMX_AV1_ETRUNC;
        o->temporal_id = p[1] >> 5;
        o->spatial_id = (p[1] >> 3) & 3;
        hdr = 2;
    }
    if (o->has_size) {
        int r = nmx_leb128(p + hdr, len - hdr, &sz, &used);

        if (r)
            return r;
        hdr += used;
    } else {
        sz = len - hdr;
    }
    if (sz > len - hdr)
        return NMX_AV1_ETRUNC;
    o->payload = p + hdr;
    o->payload_size = sz;
    o->total_size = hdr + sz;
    return NMX_AV1_OK;
}

struct nmx_av1_seq {
    uint8_t profile, still_picture, reduced_still_picture_header, timing_info_present, decoder_model_info_present;
    uint8_t operating_points, frame_width_bits, frame_height_bits, frame_id_numbers_present, delta_frame_id_length;
    uint8_t additional_frame_id_length, use_128x128, enable_order_hint, order_hint_bits, seq_force_screen_content_tools;
    uint8_t seq_force_integer_mv, enable_superres, enable_cdef, enable_restoration, film_grain_params_present;
    uint8_t bit_depth, mono_chrome, subsampling_x, subsampling_y, color_primaries, transfer, matrix, color_range;
    uint8_t equal_picture_interval;
    uint16_t operating_point_idc;
    uint32_t max_frame_width, max_frame_height;
    uint8_t valid;
};

static inline int nmx_av1_color_config(struct nmx_bits *b, struct nmx_av1_seq *s)
{
    uint32_t high_bitdepth = nmx_br(b, 1), twelve = 0, cdesc;

    if (s->profile == 2 && high_bitdepth)
        twelve = nmx_br(b, 1);
    s->bit_depth = s->profile == 2 && high_bitdepth ? (twelve ? 12 : 10) : (high_bitdepth ? 10 : 8);
    s->mono_chrome = s->profile == 1 ? 0 : nmx_br(b, 1);
    cdesc = nmx_br(b, 1);
    if (cdesc) {
        s->color_primaries = nmx_br(b, 8);
        s->transfer = nmx_br(b, 8);
        s->matrix = nmx_br(b, 8);
    } else {
        s->color_primaries = s->transfer = s->matrix = 2;           /* unspecified */
    }
    if (s->mono_chrome) {
        s->color_range = nmx_br(b, 1);
        s->subsampling_x = s->subsampling_y = 1;
        return b->err ? NMX_AV1_EBITS : 0;
    }
    if (s->color_primaries == 1 && s->transfer == 13 && s->matrix == 0) {      /* sRGB */
        s->color_range = 1;
        s->subsampling_x = s->subsampling_y = 0;
    } else {
        s->color_range = nmx_br(b, 1);
        if (s->profile == 0) {
            s->subsampling_x = s->subsampling_y = 1;
        } else if (s->profile == 1) {
            s->subsampling_x = s->subsampling_y = 0;
        } else if (s->bit_depth == 12) {
            s->subsampling_x = nmx_br(b, 1);
            s->subsampling_y = s->subsampling_x ? nmx_br(b, 1) : 0;
        } else {
            s->subsampling_x = 1;
            s->subsampling_y = 0;
        }
        if (s->subsampling_x && s->subsampling_y)
            nmx_br(b, 2);                                           /* chroma_sample_position */
    }
    nmx_br(b, 1);                                                   /* separate_uv_delta_q */
    return b->err ? NMX_AV1_EBITS : 0;
}

static inline int nmx_av1_parse_sequence(const uint8_t *p, uint32_t len, struct nmx_av1_seq *s)
{
    struct nmx_bits b = { p, len, 0, 0 };
    uint32_t i;

    memset(s, 0, sizeof(*s));
    s->profile = nmx_br(&b, 3);
    s->still_picture = nmx_br(&b, 1);
    s->reduced_still_picture_header = nmx_br(&b, 1);
    if (s->reduced_still_picture_header) {
        nmx_br(&b, 5);                                              /* seq_level_idx[0] */
        s->operating_points = 1;
    } else {
        s->timing_info_present = nmx_br(&b, 1);
        if (s->timing_info_present) {
            nmx_br(&b, 32); nmx_br(&b, 32);                         /* num_units_in_display_tick, time_scale */
            s->equal_picture_interval = nmx_br(&b, 1);
            if (s->equal_picture_interval) {
                /* num_ticks_per_picture_minus_1: uvlc */
                uint32_t zeros = 0;
                while (!b.err && !nmx_br(&b, 1) && zeros < 32) zeros++;
                if (zeros < 32) nmx_br(&b, zeros);
            }
            s->decoder_model_info_present = nmx_br(&b, 1);
            if (s->decoder_model_info_present)
                return NMX_AV1_EUNSUPPORTED;                        /* buffer removal times are not parsed */
        }
        {
            uint32_t initial_display_delay_present = nmx_br(&b, 1);

            s->operating_points = nmx_br(&b, 5) + 1;
            for (i = 0; i < s->operating_points; i++) {
                uint32_t idc = nmx_br(&b, 12), level = nmx_br(&b, 5);

                if (i == 0)
                    s->operating_point_idc = idc;
                if (level > 7)
                    nmx_br(&b, 1);                                  /* seq_tier */
                if (initial_display_delay_present && nmx_br(&b, 1))
                    nmx_br(&b, 4);
            }
        }
    }
    s->frame_width_bits = nmx_br(&b, 4) + 1;
    s->frame_height_bits = nmx_br(&b, 4) + 1;
    s->max_frame_width = nmx_br(&b, s->frame_width_bits) + 1;
    s->max_frame_height = nmx_br(&b, s->frame_height_bits) + 1;
    if (!s->reduced_still_picture_header) {
        s->frame_id_numbers_present = nmx_br(&b, 1);
        if (s->frame_id_numbers_present) {
            s->delta_frame_id_length = nmx_br(&b, 4) + 2;
            s->additional_frame_id_length = nmx_br(&b, 3) + 1;
        }
    }
    s->use_128x128 = nmx_br(&b, 1);
    nmx_br(&b, 1);                                                  /* enable_filter_intra */
    nmx_br(&b, 1);                                                  /* enable_intra_edge_filter */
    s->seq_force_screen_content_tools = 2;                          /* SELECT */
    s->seq_force_integer_mv = 2;
    if (!s->reduced_still_picture_header) {
        uint32_t jnt;

        nmx_br(&b, 4);                                              /* interintra, masked, warped motion, dual filter */
        s->enable_order_hint = 0;
        jnt = nmx_br(&b, 1);                                        /* enable_order_hint */
        s->enable_order_hint = jnt;
        if (s->enable_order_hint)
            nmx_br(&b, 2);                                          /* enable_jnt_comp, enable_ref_frame_mvs */
        if (nmx_br(&b, 1))                                          /* seq_choose_screen_content_tools */
            s->seq_force_screen_content_tools = 2;
        else
            s->seq_force_screen_content_tools = nmx_br(&b, 1);
        if (s->seq_force_screen_content_tools > 0) {
            if (nmx_br(&b, 1))                                      /* seq_choose_integer_mv */
                s->seq_force_integer_mv = 2;
            else
                s->seq_force_integer_mv = nmx_br(&b, 1);
        } else {
            s->seq_force_integer_mv = 2;
        }
        if (s->enable_order_hint)
            s->order_hint_bits = nmx_br(&b, 3) + 1;
    }
    s->enable_superres = nmx_br(&b, 1);
    s->enable_cdef = nmx_br(&b, 1);
    s->enable_restoration = nmx_br(&b, 1);
    {
        int r = nmx_av1_color_config(&b, s);

        if (r)
            return r;
    }
    s->film_grain_params_present = nmx_br(&b, 1);
    if (b.err)
        return NMX_AV1_EBITS;
    s->valid = 1;
    return NMX_AV1_OK;
}

#define NMX_AV1_REFS 8

struct nmx_av1_ref {
    uint32_t width, height;
    uint8_t frame_type, valid;
};

struct nmx_av1_frame_hdr {
    uint8_t show_existing_frame, frame_to_show, frame_type, show_frame, showable_frame, error_resilient;
    uint8_t refresh_frame_flags, is_intra;
    uint8_t complete;                   /* 0: the header after refresh_frame_flags is not parsed */
};

/* Frame header up to refresh_frame_flags. */
static inline int nmx_av1_parse_frame_header(const uint8_t *p, uint32_t len, const struct nmx_av1_seq *s,
                                             const struct nmx_av1_ref refs[NMX_AV1_REFS], struct nmx_av1_frame_hdr *h)
{
    struct nmx_bits b = { p, len, 0, 0 };

    memset(h, 0, sizeof(*h));
    if (!s->valid)
        return NMX_AV1_ENOSEQ;
    if (s->reduced_still_picture_header) {
        h->frame_type = NMX_AV1_KEY_FRAME;
        h->is_intra = 1;
        h->show_frame = 1;
        h->error_resilient = 1;
        h->refresh_frame_flags = 0xff;
        return NMX_AV1_OK;
    }
    h->show_existing_frame = nmx_br(&b, 1);
    if (h->show_existing_frame) {
        h->frame_to_show = nmx_br(&b, 3);
        if (b.err)
            return NMX_AV1_EBITS;
        if (!refs[h->frame_to_show].valid)
            return NMX_AV1_EREF;
        h->show_frame = 1;
        h->frame_type = refs[h->frame_to_show].frame_type;
        h->refresh_frame_flags = h->frame_type == NMX_AV1_KEY_FRAME ? 0xff : 0;
        h->complete = 1;
        return NMX_AV1_OK;
    }
    h->frame_type = nmx_br(&b, 2);
    h->is_intra = h->frame_type == NMX_AV1_KEY_FRAME || h->frame_type == NMX_AV1_INTRA_ONLY_FRAME;
    h->show_frame = nmx_br(&b, 1);
    h->showable_frame = h->show_frame ? h->frame_type != NMX_AV1_KEY_FRAME : nmx_br(&b, 1);
    if (h->frame_type == NMX_AV1_SWITCH_FRAME || (h->frame_type == NMX_AV1_KEY_FRAME && h->show_frame))
        h->error_resilient = 1;
    else
        h->error_resilient = nmx_br(&b, 1);
    if (b.err)
        return NMX_AV1_EBITS;
    /* between here and refresh_frame_flags: disable_cdf_update, allow_screen_content_tools, force_integer_mv, current_frame_id,
       frame_size_override_flag, order_hint, primary_ref_frame (all depend on the sequence flags) */
    nmx_br(&b, 1);                                                  /* disable_cdf_update */
    {
        uint32_t allow_sct = s->seq_force_screen_content_tools == 2 ? nmx_br(&b, 1) : s->seq_force_screen_content_tools;

        if (allow_sct && s->seq_force_integer_mv == 2)
            nmx_br(&b, 1);                                          /* force_integer_mv */
    }
    if (s->frame_id_numbers_present)
        nmx_br(&b, s->additional_frame_id_length + s->delta_frame_id_length);
    if (h->frame_type != NMX_AV1_SWITCH_FRAME)
        nmx_br(&b, 1);                                              /* frame_size_override_flag (implied 1 for a switch frame) */
    if (s->order_hint_bits)
        nmx_br(&b, s->order_hint_bits);
    if (!(h->is_intra || h->error_resilient))
        nmx_br(&b, 3);                                              /* primary_ref_frame */
    if (h->frame_type == NMX_AV1_SWITCH_FRAME || (h->frame_type == NMX_AV1_KEY_FRAME && h->show_frame))
        h->refresh_frame_flags = 0xff;
    else
        h->refresh_frame_flags = nmx_br(&b, 8);
    if (b.err)
        return NMX_AV1_EBITS;
    h->complete = 0;
    return NMX_AV1_OK;
}

static inline void nmx_av1_update_refs(struct nmx_av1_ref refs[NMX_AV1_REFS], const struct nmx_av1_frame_hdr *h,
                                       uint32_t width, uint32_t height)
{
    uint32_t i;

    if (h->show_existing_frame && h->frame_type != NMX_AV1_KEY_FRAME)
        return;
    for (i = 0; i < NMX_AV1_REFS; i++)
        if (h->refresh_frame_flags & (1u << i)) {
            refs[i].width = width;
            refs[i].height = height;
            refs[i].frame_type = h->frame_type;
            refs[i].valid = 1;
        }
}

#endif
