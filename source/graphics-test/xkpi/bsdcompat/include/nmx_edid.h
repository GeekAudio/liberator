/*
 * What an EDID says about HDR and variable refresh. Pure functions over a byte buffer (128-byte blocks), shared by the
 * DRM side, the IOKit side and the host test (tools/test_edid_caps.py). Formats: VESA EDID 1.4 (monitor range limits
 * descriptor, tag 0xFD) and CTA-861 (the HDR static metadata data block, extended tag 6, and the colorimetry block, extended
 * tag 5). Nothing here switches anything on: it tells the log and the registry what the display could do.
 */
#ifndef NMX_EDID_H
#define NMX_EDID_H

#include <stdint.h>

#define NMX_EOTF_SDR 0x01
#define NMX_EOTF_HDR_TRADITIONAL 0x02
#define NMX_EOTF_PQ 0x04            /* SMPTE ST 2084 (HDR10) */
#define NMX_EOTF_HLG 0x08

struct nmx_edid_caps {
    uint32_t valid;                 /* 1 when the base block is a well-formed EDID */
    uint32_t hdr_eotf;              /* NMX_EOTF_* bits from the HDR static metadata block, 0 when there is none */
    uint32_t bt2020;                /* the colorimetry block lists BT.2020 (cYCC, YCC or RGB) */
    uint32_t max_nits;              /* desired content max luminance, 0 when not given */
    uint32_t min_nits_x10000;       /* desired content min luminance in 0.0001 nit units, 0 when not given */
    uint32_t vrr_min_hz, vrr_max_hz;/* vertical range of the monitor range limits descriptor; 0 when absent */
    uint32_t vrr_capable;           /* a continuous range wider than a few hertz: adaptive sync can be used */
};

static inline int nmx_edid_block_ok(const uint8_t *b)
{
    uint32_t i, sum = 0;

    for (i = 0; i < 128; i++)
        sum += b[i];
    return (sum & 0xff) == 0;
}

/* 50 * 2^(cv/32), the CTA-861 luminance code, by integer steps: exact at multiples of 32, interpolated between */
static inline uint32_t nmx_cta_max_nits(uint32_t cv)
{
    static const uint16_t frac[32] = {
        1000, 1022, 1044, 1067, 1091, 1114, 1139, 1164, 1189, 1215, 1242, 1269, 1297, 1325,
        1354, 1384, 1414, 1445, 1477, 1509, 1542, 1576, 1610, 1646, 1682, 1719, 1756, 1795,
        1834, 1874, 1915, 1957,
    };
    uint32_t e = cv >> 5;

    return (uint32_t)(((uint64_t)50 * frac[cv & 31] << e) / 1000);
}

static inline void nmx_edid_caps(const uint8_t *edid, uint32_t len, struct nmx_edid_caps *c)
{
    static const uint8_t hdr[8] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
    uint32_t i, blk, nblk;

    *c = (struct nmx_edid_caps){ 0 };
    if (len < 128 || !edid)
        return;
    for (i = 0; i < 8; i++)
        if (edid[i] != hdr[i])
            return;
    if (!nmx_edid_block_ok(edid))
        return;
    c->valid = 1;
    /* four 18-byte descriptors at 54, 72, 90, 108; a display descriptor starts 00 00 00 <tag> 00 */
    for (i = 54; i <= 108; i += 18) {
        const uint8_t *d = edid + i;

        if (d[0] || d[1] || d[2] || d[3] != 0xfd)
            continue;
        /* bytes 5 and 6 are the vertical minimum and maximum; byte 4 (EDID 1.4) adds 255 to the maximum (value 2) or to
           both (value 3) for monitors that go above 255 Hz */
        c->vrr_min_hz = d[5] + ((d[4] & 3) == 3 ? 255u : 0u);
        c->vrr_max_hz = d[6] + ((d[4] & 2) ? 255u : 0u);
        /* d[10]: 0x00 default GTF, 0x01 range limits only, 0x02 secondary GTF, 0x04 CVT: all are continuous ranges */
        c->vrr_capable = c->vrr_max_hz > c->vrr_min_hz && c->vrr_max_hz - c->vrr_min_hz >= 20 && c->vrr_min_hz >= 20;
    }
    nblk = len / 128;
    if (edid[126] + 1u < nblk)
        nblk = edid[126] + 1u;
    for (blk = 1; blk < nblk; blk++) {
        const uint8_t *b = edid + blk * 128;
        uint32_t dtd, p;

        if (b[0] != 0x02 || !nmx_edid_block_ok(b))
            continue;
        dtd = b[2];
        if (dtd < 4 || dtd > 127)
            continue;
        for (p = 4; p < dtd;) {
            uint32_t tag = b[p] >> 5, n = b[p] & 0x1f;

            if (p + 1 + n > dtd)
                break;
            if (tag == 7 && n >= 2) {
                uint32_t ext = b[p + 1];

                if (ext == 6) {                 /* HDR static metadata */
                    c->hdr_eotf = b[p + 2] & 0x0f;
                    if (n >= 4)
                        c->max_nits = nmx_cta_max_nits(b[p + 4]);
                    if (n >= 6) {
                        /* min = max * (cv/255)^2 / 100 in nits */
                        uint64_t mx = c->max_nits ? c->max_nits : 0;
                        uint64_t cv = b[p + 6];

                        c->min_nits_x10000 = (uint32_t)(mx * cv * cv * 10000 / (255 * 255 * 100));
                    }
                } else if (ext == 5) {          /* colorimetry */
                    c->bt2020 = (b[p + 2] & 0xe0) ? 1 : 0;      /* bits 5-7: BT.2020 cYCC, YCC, RGB */
                }
            }
            p += 1 + n;
        }
    }
}

#endif
