/*
 * Gamma tables from macOS to a CRTC's gamma LUT. Pure functions over plain types, shared by the DRM side
 * (override/src/nmx_fb_bridge.c), the IOKit side (xnu/nmx_fb.cpp) and the host test (tools/test_fb_gamma.py).
 *
 * IOFramebuffer::setGammaTable hands over channelCount (1 = one ramp for all three colours, 3 = red, green, blue one
 * after the other) ramps of dataCount entries, each dataWidth bits wide (8 or 16 are what WindowServer sends; wider
 * entries are read as 16 bits). A CRTC's LUT has its own size (256 on most display engines, 1024 on some) and 16-bit
 * entries. The ramp is stretched or shrunk to the LUT's size by linear interpolation, so the first and last entries
 * stay exactly what macOS sent (a ramp that ends at 0xFFFF must still end there, or white is no longer white).
 */
#ifndef NMX_FB_GAMMA_H
#define NMX_FB_GAMMA_H

#include <stdint.h>

#define NMX_GAMMA_MAX 4096      /* largest LUT or source ramp taken */

/* entry i of ramp 'ch' as a 16-bit value; 8-bit entries are widened by replication (0xAB -> 0xABAB) */
static inline uint32_t nmx_gamma_entry(const void *data, uint32_t ch, uint32_t count, uint32_t width, uint32_t i)
{
    uint32_t idx = ch * count + i;

    if (width <= 8)
        return ((const uint8_t *)data)[idx] * 0x101u;
    return ((const uint16_t *)data)[idx];
}

/* returns 0 on success, -1 when the table cannot be used (nothing is written to r, g, b then) */
static inline int nmx_gamma_expand(const void *data, uint32_t channels, uint32_t count, uint32_t width,
                                   uint16_t *r, uint16_t *g, uint16_t *b, uint32_t size)
{
    uint32_t i, c;
    uint16_t *dst[3];

    if (!data || (channels != 1 && channels != 3) || count < 2 || count > NMX_GAMMA_MAX || size < 2 ||
        size > NMX_GAMMA_MAX || (width != 8 && width != 16 && width != 32))
        return -1;
    if (width == 32)
        width = 16;         /* the high half of each entry would be taken by a 32-bit read; keep the contract narrow */
    dst[0] = r;
    dst[1] = g;
    dst[2] = b;
    for (c = 0; c < 3; c++) {
        uint32_t ch = channels == 1 ? 0 : c;

        for (i = 0; i < size; i++) {
            /* position in the source, in 1/65536ths of an entry */
            uint64_t pos = (uint64_t)i * (count - 1) * 65536u / (size - 1);
            uint32_t lo = (uint32_t)(pos >> 16), frac = (uint32_t)(pos & 0xffff);
            uint32_t a = nmx_gamma_entry(data, ch, count, width, lo);
            uint32_t z = lo + 1 < count ? nmx_gamma_entry(data, ch, count, width, lo + 1) : a;

            dst[c][i] = (uint16_t)((a * (65536u - frac) + z * (uint64_t)frac + 32768u) >> 16);
        }
    }
    return 0;
}

#endif
