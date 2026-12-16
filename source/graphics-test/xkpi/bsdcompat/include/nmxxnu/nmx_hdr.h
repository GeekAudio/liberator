/*
 * HDR static metadata from macOS (IOFBHDRMetaDataV1, kIOFBHDRMetaDataAttribute) to what a connector's
 * HDR_OUTPUT_METADATA property carries (CTA-861.3 static metadata type 1, struct hdr_output_metadata). The two use the
 * same units: primaries and white point in 0.00002 steps, maximum luminance in whole nits, minimum in 0.0001 nit, light
 * levels in nits. Pure functions shared with the host test (tools/test_hdr_meta.py).
 */
#ifndef NMX_HDR_H
#define NMX_HDR_H

#include <stdint.h>
#include "nmx_fb_modes.h"

#define NMX_HDR_EOTF_PQ 2           /* HDMI_EOTF_SMPTE_ST2084 */

struct nmx_hdr_meta {
    uint16_t prim[3][2];            /* red, green, blue: x, y */
    uint16_t white[2];
    uint16_t max_lum, min_lum;
    uint16_t cll_max, cll_avg;      /* max content light level, max frame-average light level */
    uint8_t eotf;
};

/* v[12] in macOS order: R x,y  G x,y  B x,y  white x,y  max lum, min lum, avg light level, max light level.
   Returns 0 and fills *m, 1 when the metadata is all zero (HDR off), -1 when it cannot be right. */
static inline int nmx_hdr_from_mac(const uint16_t *v, struct nmx_hdr_meta *m)
{
    uint32_t i, any = 0;

    for (i = 0; i < 12; i++)
        any |= v[i];
    if (!any)
        return 1;
    for (i = 0; i < 8; i++)
        if (v[i] > 50000)           /* chromaticity coordinates are below 1.0 = 50000 */
            return -1;
    if (v[8] != 0 && v[9] != 0 && (uint32_t)v[9] > (uint32_t)v[8] * 10000u)     /* minimum above maximum */
        return -1;
    m->prim[0][0] = v[0]; m->prim[0][1] = v[1];
    m->prim[1][0] = v[2]; m->prim[1][1] = v[3];
    m->prim[2][0] = v[4]; m->prim[2][1] = v[5];
    m->white[0] = v[6];   m->white[1] = v[7];
    m->max_lum = v[8];
    m->min_lum = v[9];
    m->cll_avg = v[10];
    m->cll_max = v[11];
    m->eotf = NMX_HDR_EOTF_PQ;
    return 0;
}

/* the scan-out format an output needs for HDR: 10 bits per colour when the display lists PQ or HLG, else 8 */
static inline int nmx_hdr_wants_10bit(uint32_t hdr_eotf_mask)
{
    return (hdr_eotf_mask & (0x04 | 0x08)) != 0;      /* NMX_EOTF_PQ | NMX_EOTF_HLG (nmx_edid.h) */
}

/*
 * What a display mode's timing description says about colour, so macOS knows it may ask for HDR. The values are those of
 * IOGraphicsTypes.h (kIOPixelEncodingRGB444, kIOBitsPerColorComponent*, kIOColorimetry*, kIODynamicRange*); nmx_fb.cpp
 * asserts they match the SDK. HDR10 is advertised only when HDR was asked for, the buffer is 10 bits per colour and the
 * display lists PQ; BT.2020 only when the display lists it. Without HDR the description is plain 8-bit sRGB SDR.
 */
#define NMX_ENC_RGB444 0x0001u
#define NMX_BITS_8 0x0002u
#define NMX_BITS_10 0x0004u
#define NMX_COLORIMETRY_SRGB 0x0002u
#define NMX_COLORIMETRY_BT2020 0x0100u
#define NMX_RANGE_SDR 0x0001u
#define NMX_RANGE_HDR10 0x0002u

struct nmx_mode_color {
    uint16_t encoding, bits, colorimetry, dynamic_range;
};

static inline struct nmx_mode_color nmx_hdr_mode_color(int hdr_on, uint32_t format, uint32_t eotf_mask, uint32_t bt2020)
{
    struct nmx_mode_color c = { NMX_ENC_RGB444, NMX_BITS_8, NMX_COLORIMETRY_SRGB, NMX_RANGE_SDR };

    if (!hdr_on || format == 0)
        return c;
    c.bits = NMX_BITS_10;
    if (bt2020)
        c.colorimetry |= NMX_COLORIMETRY_BT2020;
    if (eotf_mask & 0x04)                           /* PQ */
        c.dynamic_range |= NMX_RANGE_HDR10;
    return c;
}


/*
 * The framebuffer's timing range (IODisplayTimingRange, published as kIOFBTimingRangeKey): the limits macOS may program
 * detailed timings within, and the colour descriptions it may choose. supportedDynamicRangeModes is what makes
 * WindowServer offer HDR for the display; it lists SDR always and HDR10 only under the same rule as a mode's own
 * description (nmx_hdr_mode_color). The range values equal the mode values for the bits used here (asserted against
 * IOGraphicsTypes.h in nmx_fb.cpp).
 */
struct nmx_range {
    uint64_t min_pclk_hz, max_pclk_hz;
    uint32_t min_fps, max_fps, max_htotal, max_vtotal;
    uint16_t pixel_encoding, bits, colorimetry, dynamic_range;
};

static inline struct nmx_range nmx_timing_range(const struct nmx_fb_modes *tab, int hdr_on, uint32_t format,
                                                uint32_t eotf_mask, uint32_t bt2020)
{
    struct nmx_range r = { 0, 0, 0, 0, 0, 0, NMX_ENC_RGB444, NMX_BITS_8, NMX_COLORIMETRY_SRGB, NMX_RANGE_SDR };
    struct nmx_mode_color c = nmx_hdr_mode_color(hdr_on, format, eotf_mask, bt2020);
    uint32_t i;

    r.bits |= c.bits;                               /* 8 bits always; 10 as well when the buffer carries them */
    r.colorimetry |= c.colorimetry;
    r.dynamic_range |= c.dynamic_range;
    for (i = 0; tab && i < tab->n && i < NMX_FB_MAXMODES; i++) {
        const struct nmx_fb_mode *m = &tab->m[i];
        uint64_t clk_hz = (uint64_t)m->pclk_khz * 1000;
        uint32_t fps = (m->refresh_mhz + 500) / 1000;

        if (!m->pclk_khz || !m->htotal || !m->vtotal)
            continue;
        if (!r.max_pclk_hz) {
            r.min_pclk_hz = r.max_pclk_hz = clk_hz;
            r.min_fps = r.max_fps = fps;
        }
        if (clk_hz < r.min_pclk_hz) r.min_pclk_hz = clk_hz;
        if (clk_hz > r.max_pclk_hz) r.max_pclk_hz = clk_hz;
        if (fps < r.min_fps) r.min_fps = fps;
        if (fps > r.max_fps) r.max_fps = fps;
        if (m->htotal > r.max_htotal) r.max_htotal = m->htotal;
        if (m->vtotal > r.max_vtotal) r.max_vtotal = m->vtotal;
    }
    return r;
}

#endif
