/*
 * VP9 bitstream front end for hardware decode: the uncompressed frame header (VP9 bitstream specification 6.2), the
 * eight reference slots, and the output conversion. Pure C over a byte buffer, shared by the VideoToolbox decoder
 * extension and the host tests (tools/test_video.py). It decodes no pixels: the compressed data goes to the GPU through
 * Vulkan video decode; this is what the driver must know to describe each frame to it.
 */
#ifndef NMX_VP9_H
#define NMX_VP9_H

#include <stdint.h>
#include <string.h>

struct nmx_bits {
    const uint8_t *p;
    uint32_t len, pos;      /* pos in bits */
    int err;
};

static inline uint32_t nmx_br(struct nmx_bits *b, uint32_t n)
{
    uint32_t v = 0;

    while (n--) {
        uint32_t byte = b->pos >> 3;

        if (byte >= b->len) {
            b->err = 1;
            return 0;
        }
        v = (v << 1) | ((b->p[byte] >> (7 - (b->pos & 7))) & 1);
        b->pos++;
    }
    return v;
}

#define NMX_VP9_REFS 8
#define NMX_VP9_KEY_FRAME 0

struct nmx_vp9_ref {
    uint32_t width, height;
    uint8_t bit_depth, subsampling_x, subsampling_y;
    uint8_t valid;
};

struct nmx_vp9_hdr {
    uint8_t profile, show_existing_frame, frame_to_show, frame_type, show_frame, error_resilient;
    uint8_t intra_only, reset_frame_context, bit_depth, color_space, color_range, subsampling_x, subsampling_y;
    uint8_t refresh_frame_flags, ref_frame_idx[3], sign_bias[3], allow_high_precision_mv, interp_filter;
    uint8_t refresh_frame_context, frame_parallel_decoding_mode, frame_context_idx;
    uint8_t loop_filter_level, loop_filter_sharpness, base_q_idx;
    int8_t delta_q_y_dc, delta_q_uv_dc, delta_q_uv_ac;
    uint8_t segmentation_enabled, tile_cols_log2, tile_rows_log2;
    uint32_t width, height, render_width, render_height;
    uint32_t header_size_in_bytes;      /* the compressed header's size */
    uint32_t uncompressed_bytes;        /* size of the uncompressed header, byte aligned */
    uint8_t lossless;
};

enum { NMX_VP9_OK = 0, NMX_VP9_EBITS = -1, NMX_VP9_EMARKER = -2, NMX_VP9_ESYNC = -3, NMX_VP9_EPROFILE = -4,
       NMX_VP9_EREF = -5, NMX_VP9_ESIZE = -6, NMX_VP9_ERESERVED = -7 };

static inline int nmx_vp9_color_config(struct nmx_bits *b, struct nmx_vp9_hdr *h)
{
    if (h->profile >= 2)
        h->bit_depth = nmx_br(b, 1) ? 12 : 10;
    else
        h->bit_depth = 8;
    h->color_space = nmx_br(b, 3);
    if (h->color_space != 7) {                          /* not CS_RGB */
        h->color_range = nmx_br(b, 1);
        if (h->profile == 1 || h->profile == 3) {
            h->subsampling_x = nmx_br(b, 1);
            h->subsampling_y = nmx_br(b, 1);
            if (nmx_br(b, 1))
                return NMX_VP9_ERESERVED;
        } else {
            h->subsampling_x = h->subsampling_y = 1;
        }
    } else {
        h->color_range = 1;
        if (h->profile == 1 || h->profile == 3) {
            h->subsampling_x = h->subsampling_y = 0;
            if (nmx_br(b, 1))
                return NMX_VP9_ERESERVED;
        } else {
            return NMX_VP9_EPROFILE;                    /* RGB needs profile 1 or 3 */
        }
    }
    return b->err ? NMX_VP9_EBITS : 0;
}

static inline void nmx_vp9_frame_size(struct nmx_bits *b, struct nmx_vp9_hdr *h)
{
    h->width = nmx_br(b, 16) + 1;
    h->height = nmx_br(b, 16) + 1;
}

static inline void nmx_vp9_render_size(struct nmx_bits *b, struct nmx_vp9_hdr *h)
{
    if (nmx_br(b, 1)) {
        h->render_width = nmx_br(b, 16) + 1;
        h->render_height = nmx_br(b, 16) + 1;
    } else {
        h->render_width = h->width;
        h->render_height = h->height;
    }
}

static inline int32_t nmx_vp9_delta_q(struct nmx_bits *b)
{
    if (!nmx_br(b, 1))
        return 0;
    {
        int32_t v = (int32_t)nmx_br(b, 4);

        return nmx_br(b, 1) ? -v : v;
    }
}

/* Parses one frame's uncompressed header. 'refs' is the decoder's reference state: read for inter frames (sizes and
   formats are inherited from it), and not modified here (nmx_vp9_update_refs does that after a successful decode). */
static inline int nmx_vp9_parse(const uint8_t *data, uint32_t len, const struct nmx_vp9_ref refs[NMX_VP9_REFS],
                                struct nmx_vp9_hdr *h)
{
    struct nmx_bits b = { data, len, 0, 0 };
    uint32_t i;

    memset(h, 0, sizeof(*h));
    if (nmx_br(&b, 2) != 2)
        return NMX_VP9_EMARKER;
    h->profile = nmx_br(&b, 1);
    h->profile |= nmx_br(&b, 1) << 1;
    if (h->profile == 3 && nmx_br(&b, 1))
        return NMX_VP9_EPROFILE;
    h->show_existing_frame = nmx_br(&b, 1);
    if (h->show_existing_frame) {
        h->frame_to_show = nmx_br(&b, 3);
        if (b.err)
            return NMX_VP9_EBITS;
        if (!refs[h->frame_to_show].valid)
            return NMX_VP9_EREF;
        h->width = refs[h->frame_to_show].width;
        h->height = refs[h->frame_to_show].height;
        h->show_frame = 1;
        h->uncompressed_bytes = (b.pos + 7) >> 3;
        return NMX_VP9_OK;
    }
    h->frame_type = nmx_br(&b, 1);
    h->show_frame = nmx_br(&b, 1);
    h->error_resilient = nmx_br(&b, 1);
    if (h->frame_type == NMX_VP9_KEY_FRAME) {
        int r;

        if (nmx_br(&b, 8) != 0x49 || nmx_br(&b, 8) != 0x83 || nmx_br(&b, 8) != 0x42)
            return NMX_VP9_ESYNC;
        if ((r = nmx_vp9_color_config(&b, h)) != 0)
            return r;
        nmx_vp9_frame_size(&b, h);
        nmx_vp9_render_size(&b, h);
        h->refresh_frame_flags = 0xff;
    } else {
        h->intra_only = h->show_frame ? 0 : nmx_br(&b, 1);
        h->reset_frame_context = h->error_resilient ? 0 : nmx_br(&b, 2);
        if (h->intra_only) {
            int r;

            if (nmx_br(&b, 8) != 0x49 || nmx_br(&b, 8) != 0x83 || nmx_br(&b, 8) != 0x42)
                return NMX_VP9_ESYNC;
            if (h->profile > 0) {
                if ((r = nmx_vp9_color_config(&b, h)) != 0)
                    return r;
            } else {
                h->color_space = 2;             /* CS_BT_601 */
                h->subsampling_x = h->subsampling_y = 1;
                h->bit_depth = 8;
            }
            h->refresh_frame_flags = nmx_br(&b, 8);
            nmx_vp9_frame_size(&b, h);
            nmx_vp9_render_size(&b, h);
        } else {
            int found = 0;

            h->refresh_frame_flags = nmx_br(&b, 8);
            for (i = 0; i < 3; i++) {
                h->ref_frame_idx[i] = nmx_br(&b, 3);
                h->sign_bias[i] = nmx_br(&b, 1);
                if (!refs[h->ref_frame_idx[i]].valid && !b.err)
                    return NMX_VP9_EREF;
            }
            /* frame_size_with_refs: the size of the first reference that says "same size", else explicit */
            for (i = 0; i < 3 && !found; i++) {
                if (nmx_br(&b, 1)) {
                    const struct nmx_vp9_ref *r = &refs[h->ref_frame_idx[i]];

                    h->width = r->width;
                    h->height = r->height;
                    found = 1;
                }
            }
            if (!found)
                nmx_vp9_frame_size(&b, h);
            nmx_vp9_render_size(&b, h);
            h->bit_depth = refs[h->ref_frame_idx[0]].bit_depth;
            h->subsampling_x = refs[h->ref_frame_idx[0]].subsampling_x;
            h->subsampling_y = refs[h->ref_frame_idx[0]].subsampling_y;
            h->allow_high_precision_mv = nmx_br(&b, 1);
            h->interp_filter = nmx_br(&b, 1) ? 4 : nmx_br(&b, 2);       /* 4 = switchable */
        }
    }
    if (!h->error_resilient) {
        h->refresh_frame_context = nmx_br(&b, 1);
        h->frame_parallel_decoding_mode = nmx_br(&b, 1);
    } else {
        h->frame_parallel_decoding_mode = 1;
    }
    h->frame_context_idx = nmx_br(&b, 2);
    /* loop filter */
    h->loop_filter_level = nmx_br(&b, 6);
    h->loop_filter_sharpness = nmx_br(&b, 3);
    if (nmx_br(&b, 1)) {                                    /* mode_ref_delta_enabled */
        if (nmx_br(&b, 1)) {                                /* mode_ref_delta_update */
            for (i = 0; i < 4; i++)
                if (nmx_br(&b, 1)) { nmx_br(&b, 6); nmx_br(&b, 1); }
            for (i = 0; i < 2; i++)
                if (nmx_br(&b, 1)) { nmx_br(&b, 6); nmx_br(&b, 1); }
        }
    }
    /* quantization */
    h->base_q_idx = nmx_br(&b, 8);
    h->delta_q_y_dc = (int8_t)nmx_vp9_delta_q(&b);
    h->delta_q_uv_dc = (int8_t)nmx_vp9_delta_q(&b);
    h->delta_q_uv_ac = (int8_t)nmx_vp9_delta_q(&b);
    h->lossless = h->base_q_idx == 0 && !h->delta_q_y_dc && !h->delta_q_uv_dc && !h->delta_q_uv_ac;
    /* segmentation */
    h->segmentation_enabled = nmx_br(&b, 1);
    if (h->segmentation_enabled) {
        if (nmx_br(&b, 1)) {                                /* update_map */
            for (i = 0; i < 7; i++)
                if (nmx_br(&b, 1)) nmx_br(&b, 8);
            if (nmx_br(&b, 1))                              /* temporal_update */
                for (i = 0; i < 3; i++)
                    if (nmx_br(&b, 1)) nmx_br(&b, 8);
        }
        if (nmx_br(&b, 1)) {                                /* update_data */
            static const uint8_t bits[4] = { 8, 6, 2, 0 }, sgn[4] = { 1, 1, 0, 0 };
            uint32_t s, f;

            nmx_br(&b, 1);                                  /* abs_or_delta_update */
            for (s = 0; s < 8; s++)
                for (f = 0; f < 4; f++)
                    if (nmx_br(&b, 1)) {
                        nmx_br(&b, bits[f]);
                        if (sgn[f])
                            nmx_br(&b, 1);
                    }
        }
    }
    /* tile info */
    {
        uint32_t sb64_cols = (((h->width + 7) >> 3) + 7) >> 3, min_log2 = 0, max_log2 = 1;

        while ((64u << min_log2) < sb64_cols && min_log2 < 6)
            min_log2++;
        while ((sb64_cols >> max_log2) >= 4)
            max_log2++;
        max_log2--;
        h->tile_cols_log2 = min_log2;
        while (h->tile_cols_log2 < max_log2) {
            if (nmx_br(&b, 1))
                h->tile_cols_log2++;
            else
                break;
        }
        h->tile_rows_log2 = nmx_br(&b, 1);
        if (h->tile_rows_log2)
            h->tile_rows_log2 += nmx_br(&b, 1);
    }
    h->header_size_in_bytes = nmx_br(&b, 16);
    if (b.err)
        return NMX_VP9_EBITS;
    if (h->width == 0 || h->height == 0 || h->width > 65536 || h->height > 65536)
        return NMX_VP9_ESIZE;
    h->uncompressed_bytes = (b.pos + 7) >> 3;
    return NMX_VP9_OK;
}

/* After a frame decoded: the slots named by refresh_frame_flags take this frame. show_existing_frame refreshes none. */
static inline void nmx_vp9_update_refs(struct nmx_vp9_ref refs[NMX_VP9_REFS], const struct nmx_vp9_hdr *h)
{
    uint32_t i;

    if (h->show_existing_frame)
        return;
    for (i = 0; i < NMX_VP9_REFS; i++)
        if (h->refresh_frame_flags & (1u << i)) {
            refs[i].width = h->width;
            refs[i].height = h->height;
            refs[i].bit_depth = h->bit_depth;
            refs[i].subsampling_x = h->subsampling_x;
            refs[i].subsampling_y = h->subsampling_y;
            refs[i].valid = 1;
        }
}

#endif
