/*
 * VideoToolbox session plumbing for the AV1 and VP9 decoder extension: what a session needs to know from the format
 * description it is created with (the 'av1C' and 'vpcC' codec configuration boxes), which pixel format it answers in, and
 * which decoded frames it hands back. Pure C, shared with the host tests (tools/test_video.py). The calls into VideoToolbox
 * and Vulkan video are the thin layer on top of this and are not in this file.
 */
#ifndef NMX_VTSESSION_H
#define NMX_VTSESSION_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "nmx_av1.h"
#include "nmx_h264.h"
#include "nmx_hevc.h"

/* CoreVideo pixel formats a decoder may answer in (CVPixelBuffer.h): 4:2:0 two-plane, 8 and 10 bit, video and full range */
#define NMX_CV_420V 0x34323076u     /* '420v' */
#define NMX_CV_420F 0x34323066u     /* '420f' */
#define NMX_CV_X420 0x78343230u     /* 'x420' */
#define NMX_CV_XF20 0x78663230u     /* 'xf20' */

#define NMX_VT_AV1 0x61763031u      /* 'av01' */
#define NMX_VT_VP9 0x76703039u      /* 'vp09' */
#define NMX_VT_H264 0x61766331u     /* 'avc1' */
#define NMX_VT_HEVC 0x68766331u     /* 'hvc1' */

struct nmx_vt_config {
    uint32_t codec;
    uint8_t profile, level, bit_depth, subsampling_x, subsampling_y, mono, full_range;
    uint32_t pixel_format;          /* 0 = this decoder cannot decode it: VideoToolbox must use another */
    const char *why;                /* when pixel_format is 0 */
    uint8_t have_sequence;          /* AV1: the configuration carried a sequence header OBU */
    struct nmx_av1_seq seq;
    uint32_t width, height;         /* H.264: the coded size from the sequence parameter set */
};

static inline void nmx_vt_pick_format(struct nmx_vt_config *c)
{
    c->pixel_format = 0;
    if (c->mono) { c->why = "monochrome is not decoded in hardware here"; return; }
    if (!(c->subsampling_x == 1 && c->subsampling_y == 1)) { c->why = "only 4:2:0 is decoded in hardware"; return; }
    if (c->bit_depth == 8)
        c->pixel_format = c->full_range ? NMX_CV_420F : NMX_CV_420V;
    else if (c->bit_depth == 10)
        c->pixel_format = c->full_range ? NMX_CV_XF20 : NMX_CV_X420;
    else { c->why = "only 8 and 10 bit are decoded in hardware"; return; }
    c->why = 0;
}

/* The 'av1C' box payload (AV1 Codec ISO Media File Format Binding, 2.3.3): 4 bytes, then configOBUs. */
static inline int nmx_vt_from_av1c(const uint8_t *p, uint32_t len, struct nmx_vt_config *c)
{
    memset(c, 0, sizeof(*c));
    c->codec = NMX_VT_AV1;
    if (len < 4 || p[0] != 0x81)                                  /* marker 1, version 1 */
        return -1;
    c->profile = p[1] >> 5;
    c->level = p[1] & 0x1f;
    c->bit_depth = (p[2] & 0x40) ? ((p[2] & 0x20) ? 12 : 10) : 8;
    c->mono = (p[2] >> 4) & 1;
    c->subsampling_x = (p[2] >> 3) & 1;
    c->subsampling_y = (p[2] >> 2) & 1;
    c->full_range = 0;
    if (len > 4) {
        struct nmx_obu o;

        if (nmx_obu_next(p + 4, len - 4, &o) == 0 && o.type == NMX_OBU_SEQUENCE &&
            nmx_av1_parse_sequence(o.payload, o.payload_size, &c->seq) == 0) {
            c->have_sequence = 1;
            c->full_range = c->seq.color_range;
            /* the sequence header is the authority when the two disagree */
            c->bit_depth = c->seq.bit_depth;
            c->subsampling_x = c->seq.subsampling_x;
            c->subsampling_y = c->seq.subsampling_y;
            c->mono = c->seq.mono_chrome;
        }
    }
    nmx_vt_pick_format(c);
    return 0;
}

/* The 'avcC' box payload (ISO 14496-15, 5.3.3.1): version 1, profile, compatibility, level, lengthSizeMinusOne, the sequence parameter sets, the picture
   parameter sets. The first sequence parameter set is parsed to decide what this decoder can do with the stream. */
struct nmx_vt_avcc {
    unsigned nal_len;
    unsigned nsps, npps;
    const uint8_t *sps[32], *pps[256];
    uint32_t sps_len[32], pps_len[256];
};

static inline int nmx_vt_from_avcc(const uint8_t *p, uint32_t len, struct nmx_vt_config *c, struct nmx_vt_avcc *a)
{
    uint32_t pos = 6, i, n;
    struct nmx_h264_sps sps;
    uint8_t rb[512];

    memset(c, 0, sizeof(*c));
    memset(a, 0, sizeof(*a));
    c->codec = NMX_VT_H264;
    if (len < 7 || p[0] != 1)
        return -1;
    c->profile = p[1];
    c->level = p[3];
    a->nal_len = (p[4] & 3) + 1u;
    n = p[5] & 31;
    for (i = 0; i < n; i++) {
        uint32_t l;

        if (pos + 2 > len) return -1;
        l = (uint32_t)p[pos] << 8 | p[pos + 1];
        pos += 2;
        if (pos + l > len || a->nsps >= 32) return -1;
        a->sps[a->nsps] = p + pos; a->sps_len[a->nsps++] = l;
        pos += l;
    }
    if (pos + 1 > len) return -1;
    n = p[pos++];
    for (i = 0; i < n; i++) {
        uint32_t l;

        if (pos + 2 > len) return -1;
        l = (uint32_t)p[pos] << 8 | p[pos + 1];
        pos += 2;
        if (pos + l > len || a->npps >= 256) return -1;
        a->pps[a->npps] = p + pos; a->pps_len[a->npps++] = l;
        pos += l;
    }
    if (!a->nsps || a->sps_len[0] < 5 || a->sps_len[0] > sizeof(rb))
        return -1;
    {
        uint32_t m = nmx_nal_unescape(a->sps[0] + 1, a->sps_len[0] - 1, rb);

        if (nmx_h264_parse_sps(rb, m, &sps, 0, 0))
            return -1;
    }
    c->bit_depth = (uint8_t)(sps.bit_depth_luma_minus8 + 8);
    c->subsampling_x = c->subsampling_y = sps.chroma_format_idc == 1;
    c->mono = sps.chroma_format_idc == 0;
    c->width = (sps.width_mbs_minus1 + 1) * 16;
    c->height = (sps.height_map_units_minus1 + 1) * 16 * (2u - sps.frame_mbs_only);
    nmx_vt_pick_format(c);
    if (c->pixel_format && (!sps.frame_mbs_only || sps.separate_colour_plane || sps.bit_depth_chroma_minus8 != sps.bit_depth_luma_minus8)) {
        c->pixel_format = 0;
        c->why = !sps.frame_mbs_only ? "interlaced coding is not decoded in hardware here" : "separate colour planes are not decoded in hardware here";
    }
    return 0;
}

/* The 'hvcC' box payload (ISO 14496-15, 8.3.3.1): 22 fixed bytes (profile, tier, level, chroma format, bit depths, length size), then arrays of NAL units by
   type. The video, sequence and picture parameter sets are kept for feeding first; the first sequence parameter set is parsed to decide what this decoder can do
   with the stream (Main and Main 10, 4:2:0, 8 or 10 bit). */
struct nmx_vt_hvcc {
    unsigned nal_len;
    unsigned n;                                 /* parameter set NAL units, in box order */
    const uint8_t *nal[96];
    uint32_t len[96];
    unsigned nvps, nsps, npps;
};

static inline int nmx_vt_from_hvcc(const uint8_t *p, uint32_t len, struct nmx_vt_config *c, struct nmx_vt_hvcc *a)
{
    uint32_t pos = 23, arrays, i, j, first_sps = 0;
    struct nmx_hevc_sps *sps;
    uint8_t *rb;
    int rc = -1;

    memset(c, 0, sizeof(*c));
    memset(a, 0, sizeof(*a));
    c->codec = NMX_VT_HEVC;
    if (len < 23 || p[0] != 1)
        return -1;
    c->profile = p[1] & 31;
    c->level = p[12];
    a->nal_len = (p[21] & 3) + 1u;
    arrays = p[22];
    for (i = 0; i < arrays; i++) {
        uint8_t type;
        uint32_t cnt;

        if (pos + 3 > len) return -1;
        type = p[pos] & 63;
        cnt = (uint32_t)p[pos + 1] << 8 | p[pos + 2];
        pos += 3;
        for (j = 0; j < cnt; j++) {
            uint32_t l;

            if (pos + 2 > len) return -1;
            l = (uint32_t)p[pos] << 8 | p[pos + 1];
            pos += 2;
            if (pos + l > len) return -1;
            if ((type == NMX_HEVC_VPS || type == NMX_HEVC_SPS || type == NMX_HEVC_PPS) && l >= 3) {
                if (a->n >= 96) return -1;
                if (type == NMX_HEVC_SPS && !a->nsps) first_sps = a->n;
                a->nal[a->n] = p + pos; a->len[a->n++] = l;
                if (type == NMX_HEVC_VPS) a->nvps++;
                else if (type == NMX_HEVC_SPS) a->nsps++;
                else a->npps++;
            }
            pos += l;
        }
    }
    if (!a->nsps)
        return -1;
    sps = malloc(sizeof(*sps));
    rb = malloc(a->len[first_sps] + 4);
    if (!sps || !rb) {
        free(sps); free(rb);
        return -1;
    }
    {
        uint32_t m = nmx_nal_unescape(a->nal[first_sps] + 2, a->len[first_sps] - 2, rb);

        if (nmx_hevc_parse_sps(rb, m, sps, 0, 0) == 0) {
            c->bit_depth = (uint8_t)(sps->bit_depth_luma_minus8 + 8);
            c->subsampling_x = c->subsampling_y = sps->chroma_format_idc == 1;
            c->mono = sps->chroma_format_idc == 0;
            c->width = sps->width;
            c->height = sps->height;
            c->profile = sps->ptl.profile_idc;
            nmx_vt_pick_format(c);
            if (c->pixel_format && (sps->ptl.profile_idc != 1 && sps->ptl.profile_idc != 2)) {
                c->pixel_format = 0;
                c->why = "only the Main and Main 10 profiles are decoded in hardware here";
            } else if (c->pixel_format && (sps->separate_colour_plane || sps->bit_depth_chroma_minus8 != sps->bit_depth_luma_minus8)) {
                c->pixel_format = 0;
                c->why = "separate colour planes and unequal bit depths are not decoded in hardware here";
            }
            rc = 0;
        }
    }
    free(sps); free(rb);
    return rc;
}

/* The 'vpcC' box payload (VP Codec ISO Media File Format Binding, 2.2): version 1, 3 flag bytes, then the fields. */
static inline int nmx_vt_from_vpcc(const uint8_t *p, uint32_t len, struct nmx_vt_config *c)
{
    memset(c, 0, sizeof(*c));
    c->codec = NMX_VT_VP9;
    if (len < 12 || p[0] != 1)
        return -1;
    c->profile = p[4];
    c->level = p[5];
    c->bit_depth = p[6] >> 4;
    {
        uint8_t chroma = (p[6] >> 1) & 7;       /* 0,1: 4:2:0 vertical / colocated, 2: 4:2:2, 3: 4:4:4 */

        c->subsampling_x = chroma <= 2;
        c->subsampling_y = chroma <= 1;
    }
    c->full_range = p[6] & 1;
    nmx_vt_pick_format(c);
    return 0;
}

/* Does the decoded frame go back to VideoToolbox now? A frame that is not shown is kept as a reference only; a
   show_existing_frame shows an earlier one again. */
static inline int nmx_vt_output_now(int show_frame, int show_existing_frame)
{
    return show_frame || show_existing_frame;
}

/* The picture buffers a session needs: the DPB the stream's references can fill, plus one frame being decoded, plus one
   frame handed to VideoToolbox and not yet returned. */
static inline uint32_t nmx_vt_surfaces(uint32_t reference_slots)
{
    return reference_slots + 2;
}

#endif
