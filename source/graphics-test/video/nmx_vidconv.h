/*
 * Decoded frame to CoreVideo: Vulkan video decodes into a two-plane 4:2:0 image (G8_B8R8_2PLANE_420 for 8-bit,
 * G10X6_B10X6R10X6_2PLANE_420 for 10-bit, the sample in the high ten bits of each 16-bit word). CoreVideo's '420v'
 * (8-bit) and 'x420' (10-bit) are the same layouts, so conversion is a repack of rows into the destination's pitch, with the
 * decoded size cropped from the coded size. Pure functions over byte buffers (tools/test_video.py).
 */
#ifndef NMX_VIDCONV_H
#define NMX_VIDCONV_H

#include <stdint.h>
#include <string.h>

/* bytes per sample for a bit depth: 8 -> 1, 10/12 -> 2 */
static inline uint32_t nmx_vc_bps(uint32_t depth) { return depth > 8 ? 2 : 1; }

/* copies a w x h luma plane and a ceil(w/2) x ceil(h/2) interleaved chroma plane. src planes have their own pitches (the
   GPU's row alignment), the destination planes theirs. Returns 0, or -1 when a pitch is too small for the row. */
static inline int nmx_vc_repack_nv12(uint32_t w, uint32_t h, uint32_t depth, const uint8_t *src_y, uint32_t src_y_pitch,
                                     const uint8_t *src_c, uint32_t src_c_pitch, uint8_t *dst_y, uint32_t dst_y_pitch,
                                     uint8_t *dst_c, uint32_t dst_c_pitch)
{
    uint32_t bps = nmx_vc_bps(depth), row_y = w * bps, cw = (w + 1) / 2, ch = (h + 1) / 2, row_c = cw * 2 * bps, y;

    if (src_y_pitch < row_y || dst_y_pitch < row_y || src_c_pitch < row_c || dst_c_pitch < row_c)
        return -1;
    for (y = 0; y < h; y++)
        memcpy(dst_y + (size_t)y * dst_y_pitch, src_y + (size_t)y * src_y_pitch, row_y);
    for (y = 0; y < ch; y++)
        memcpy(dst_c + (size_t)y * dst_c_pitch, src_c + (size_t)y * src_c_pitch, row_c);
    return 0;
}

#endif
