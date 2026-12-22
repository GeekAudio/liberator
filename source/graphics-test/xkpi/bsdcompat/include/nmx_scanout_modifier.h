/*
 * Which framebuffer modifier a scan-out buffer should use, chosen from what the primary plane advertises. Pure functions
 * over plain types (the DRM modifier codes are written out so the header needs no DRM headers), shared by the bridge and the
 * host test (tools/test_scanout_modifier.py).
 *
 * The bridge allocates its scan-out buffer linear. A tiled buffer (Intel's Tile4 from Xe-LPD / DG2 on, Y-tiled before) is
 * read by the display engine with less memory traffic, and a render-compressed one (CCS) less still, but only a producer
 * that writes the same layout can use it: the CPU view WindowServer draws into is linear. So the choice is made only when
 * the caller says its producer writes tiled (`producer_tiled`) and the user opted in (nmxfb_tile=1, plus nmxfb_ccs=1 for
 * compression); otherwise the answer is always LINEAR. A modifier is only ever picked from the plane's own list.
 * Tile4 and CCS scan-out for Arrow Lake are described by Mountainatic/ArrowWhatever; this is our own selection logic, and
 * the allocation that would use it (a GEM object with this modifier behind a framebuffer) is not part of this change.
 */
#ifndef NMX_SCANOUT_MODIFIER_H
#define NMX_SCANOUT_MODIFIER_H

#include <stdint.h>

#define NMX_MOD_INTEL(v) ((1ull << 56) | (v))
#define NMX_MOD_LINEAR 0ull
#define NMX_MOD_X_TILED NMX_MOD_INTEL(1)
#define NMX_MOD_Y_TILED NMX_MOD_INTEL(2)
#define NMX_MOD_Y_TILED_CCS NMX_MOD_INTEL(4)
#define NMX_MOD_Y_TILED_GEN12_RC_CCS NMX_MOD_INTEL(6)
#define NMX_MOD_4_TILED NMX_MOD_INTEL(9)
#define NMX_MOD_4_TILED_DG2_RC_CCS NMX_MOD_INTEL(10)
#define NMX_MOD_4_TILED_MTL_RC_CCS NMX_MOD_INTEL(15)

static inline int nmx_mod_is_ccs(uint64_t m)
{
    return m == NMX_MOD_Y_TILED_CCS || m == NMX_MOD_Y_TILED_GEN12_RC_CCS || m == NMX_MOD_4_TILED_DG2_RC_CCS ||
           m == NMX_MOD_4_TILED_MTL_RC_CCS;
}

static inline int nmx_mod_listed(const uint64_t *list, unsigned n, uint64_t m)
{
    unsigned i;

    for (i = 0; i < n; i++)
        if (list[i] == m)
            return 1;
    return 0;
}

/*
 * Preference, best first: compressed Tile4, Tile4, compressed Y, Y, X, linear. Compression needs 8 bits per colour
 * (`bpc` 8: a 10-bit render-compressed surface needs a clear-colour plane this bridge does not allocate), at least
 * 1280 pixels across (below that the aux surface costs more than it saves), and the user's nmxfb_ccs.
 */
static inline uint64_t nmx_scanout_modifier(const uint64_t *plane_mods, unsigned n, int producer_tiled, int allow_tiled,
                                            int allow_ccs, unsigned bpc, uint32_t width)
{
    static const uint64_t order[] = { NMX_MOD_4_TILED_MTL_RC_CCS, NMX_MOD_4_TILED_DG2_RC_CCS, NMX_MOD_4_TILED,
                                      NMX_MOD_Y_TILED_GEN12_RC_CCS, NMX_MOD_Y_TILED_CCS, NMX_MOD_Y_TILED, NMX_MOD_X_TILED };
    unsigned i;

    if (!producer_tiled || !allow_tiled || plane_mods == 0 || n == 0)
        return NMX_MOD_LINEAR;
    for (i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
        if (nmx_mod_is_ccs(order[i]) && (!allow_ccs || bpc != 8 || width < 1280))
            continue;
        if (nmx_mod_listed(plane_mods, n, order[i]))
            return order[i];
    }
    return NMX_MOD_LINEAR;
}

#endif
