/*
 * The display bridge's mode table: the modes macOS is offered for a GPU's lit outputs. Pure functions over plain
 * types (no kernel, no DRM), shared by the DRM side (override/src/nmx_fb_bridge.c), the IOKit side (xnu/nmx_fb.cpp)
 * and the host test (tools/test_fb_modes.py).
 *
 * The table lists every mode the connected outputs can show that fits the one scan-out buffer, largest first, with the
 * output's preferred mode marked. Mode ids are 1-based positions in the table; they are only valid for one table
 * generation (a hotplug that changes the table bumps the generation and the IOKit side tells macOS to ask again).
 */
#ifndef NMX_FB_MODES_H
#define NMX_FB_MODES_H

#include <stdint.h>

#define NMX_FB_MAXMODES 48
#define NMX_FB_MODE_PREFERRED 1u
#define NMX_FB_MODE_INTERLACED 2u
#define NMX_FB_MODE_DOUBLESCAN 4u
#define NMX_FB_MODE_SCALED 8u           /* HiDPI: width x height is the backing buffer; target_* is the output's real mode size */

struct nmx_fb_mode {
    uint32_t width, height;
    uint32_t refresh_mhz;               /* frame rate in milli-Hz */
    uint32_t pclk_khz;
    uint32_t htotal, vtotal, hsync_start, hsync_end, vsync_start, vsync_end;
    uint32_t flags;
    uint32_t target_w, target_h;        /* NMX_FB_MODE_SCALED only: the output mode the buffer is scaled to (0 otherwise) */
};

struct nmx_fb_modes {
    uint32_t n;
    struct nmx_fb_mode m[NMX_FB_MAXMODES];
};

/* frame rate in milli-Hz as drm_mode_vrefresh computes it: interlaced parts show two fields per frame in DRM's
   count of the field rate, double-scan halves it, and vscan repeats lines */
static inline uint32_t nmx_mode_refresh_mhz(uint32_t pclk_khz, uint32_t htotal, uint32_t vtotal, uint32_t flags,
                                            uint32_t vscan)
{
    uint64_t den = (uint64_t)htotal * vtotal;
    uint64_t mhz;

    if (den == 0 || pclk_khz == 0)
        return 0;
    if (vscan > 1)
        den *= vscan;
    mhz = ((uint64_t)pclk_khz * 1000000ull + den / 2) / den;
    if (flags & NMX_FB_MODE_INTERLACED)
        mhz *= 2;
    if (flags & NMX_FB_MODE_DOUBLESCAN)
        mhz /= 2;
    return (uint32_t)mhz;
}

/*
 * Offers one mode to the table. Not taken: an empty or interlaced mode (IOFramebuffer shows progressive modes), a mode
 * larger than the scan-out buffer, a frame rate outside 20-500 Hz, a full table. A second mode of the same size and a
 * frame rate within half a hertz is a duplicate; the one with the lower pixel clock (reduced blanking) stays, and a
 * preferred mark is never lost. Returns 1 when the table changed.
 */
static inline int nmx_modes_add(struct nmx_fb_modes *t, const struct nmx_fb_mode *in, uint32_t max_w, uint32_t max_h)
{
    uint32_t i;

    if (in->width == 0 || in->height == 0 || in->width > max_w || in->height > max_h)
        return 0;
    if (in->flags & NMX_FB_MODE_INTERLACED)
        return 0;
    if (in->refresh_mhz < 20000 || in->refresh_mhz > 500000)
        return 0;
    for (i = 0; i < t->n; i++) {
        struct nmx_fb_mode *o = &t->m[i];
        uint32_t d = o->refresh_mhz > in->refresh_mhz ? o->refresh_mhz - in->refresh_mhz : in->refresh_mhz - o->refresh_mhz;

        if (o->width != in->width || o->height != in->height || d > 500)
            continue;
        if (in->pclk_khz < o->pclk_khz) {
            uint32_t keep = o->flags & NMX_FB_MODE_PREFERRED;
            *o = *in;
            o->flags |= keep;
            return 1;
        }
        if ((in->flags & NMX_FB_MODE_PREFERRED) && !(o->flags & NMX_FB_MODE_PREFERRED)) {
            o->flags |= NMX_FB_MODE_PREFERRED;
            return 1;
        }
        return 0;
    }
    if (t->n >= NMX_FB_MAXMODES)
        return 0;
    t->m[t->n++] = *in;
    return 1;
}

/*
 * HiDPI ("looks like") modes. macOS draws a scaled desktop into a buffer of twice the logical size and the display engine
 * scales that buffer to the output's real mode, so a 4K panel can show a 2560x1440 or 1920x1080 looking desktop with sharp
 * text. For the output's native mode (target) this offers backing sizes at fixed shares of the native size, each with the
 * native aspect ratio: 80, 90, 120 and 133 percent (looks-like sizes of 0.4, 0.45, 0.6 and 0.67 of native, beside the native
 * mode's own 50 percent). A backing size is taken only when it fits the buffer (max_w x max_h), is at least 640 pixels
 * wide, and is not already in the table at the same frame rate (a real mode of that size is better than a scaled one).
 * The scaled entry keeps the target's timing, so the output's own mode is what the display is set to; `native` must not
 * itself be scaled. Returns how many were added.
 */
static inline int nmx_modes_add_hidpi(struct nmx_fb_modes *t, const struct nmx_fb_mode *native, uint32_t max_w, uint32_t max_h)
{
    static const uint32_t pct[4] = { 80, 90, 120, 133 };
    int added = 0;
    uint32_t k;

    if (native->flags & NMX_FB_MODE_SCALED || native->width == 0 || native->height == 0)
        return 0;
    for (k = 0; k < 4; k++) {
        struct nmx_fb_mode s = *native;
        uint32_t w = (uint32_t)(((uint64_t)native->width * pct[k] / 100u) & ~1ull);
        uint32_t h = (uint32_t)((((uint64_t)w * native->height + native->width / 2) / native->width) & ~1ull);   /* the native aspect */
        uint32_t i;
        int dup = 0;

        if (w < 640 || h < 360 || w > max_w || h > max_h)
            continue;
        for (i = 0; i < t->n; i++) {
            uint32_t a = t->m[i].refresh_mhz, b = native->refresh_mhz, d = a > b ? a - b : b - a;

            if (t->m[i].width == w && t->m[i].height == h && d <= 500)
                dup = 1;
        }
        if (dup || t->n >= NMX_FB_MAXMODES)
            continue;
        s.width = w;
        s.height = h;
        s.flags = (native->flags & ~NMX_FB_MODE_PREFERRED) | NMX_FB_MODE_SCALED;
        s.target_w = native->width;
        s.target_h = native->height;
        t->m[t->n++] = s;
        added++;
    }
    return added;
}

/* the largest backing buffer the scaled modes of a native mode need: 133 percent of it */
static inline void nmx_hidpi_buffer(uint32_t native_w, uint32_t native_h, uint32_t *w, uint32_t *h)
{
    *w = (uint32_t)((uint64_t)native_w * 133u / 100u);
    *h = (uint32_t)((uint64_t)native_h * 133u / 100u);
}

/* largest area first, then the higher frame rate; stable ids need a total order, so ties fall back to the timing */
static inline int nmx_mode_before(const struct nmx_fb_mode *a, const struct nmx_fb_mode *b)
{
    uint64_t aa = (uint64_t)a->width * a->height, ba = (uint64_t)b->width * b->height;

    if (aa != ba)
        return aa > ba;
    if (a->width != b->width)
        return a->width > b->width;
    if (a->refresh_mhz != b->refresh_mhz)
        return a->refresh_mhz > b->refresh_mhz;
    return a->pclk_khz < b->pclk_khz;
}

static inline void nmx_modes_sort(struct nmx_fb_modes *t)
{
    uint32_t i, j;

    for (i = 1; i < t->n; i++) {
        struct nmx_fb_mode x = t->m[i];

        for (j = i; j > 0 && nmx_mode_before(&x, &t->m[j - 1]); j--)
            t->m[j] = t->m[j - 1];
        t->m[j] = x;
    }
}

/* 1-based id of the mode macOS starts in: the marked preferred one, else the largest */
static inline uint32_t nmx_modes_default_id(const struct nmx_fb_modes *t)
{
    uint32_t i;

    for (i = 0; i < t->n; i++)
        if (t->m[i].flags & NMX_FB_MODE_PREFERRED)
            return i + 1;
    return t->n ? 1 : 0;
}

/* 1 when the two tables would show macOS a different set of modes (the timing of a mode does not matter to it) */
static inline int nmx_modes_differ(const struct nmx_fb_modes *a, const struct nmx_fb_modes *b)
{
    uint32_t i;

    if (a->n != b->n)
        return 1;
    for (i = 0; i < a->n; i++)
        if (a->m[i].width != b->m[i].width || a->m[i].height != b->m[i].height ||
            a->m[i].refresh_mhz != b->m[i].refresh_mhz)
            return 1;
    return nmx_modes_default_id(a) != nmx_modes_default_id(b);
}

/* the id (1-based) of the table's mode closest to width x height at refresh_mhz (0 = any); 0 when none has that size */
static inline uint32_t nmx_modes_find(const struct nmx_fb_modes *t, uint32_t width, uint32_t height, uint32_t refresh_mhz)
{
    uint32_t i, best = 0, bestd = 0xffffffffu;

    for (i = 0; i < t->n; i++) {
        uint32_t d;

        if (t->m[i].width != width || t->m[i].height != height)
            continue;
        d = refresh_mhz == 0 ? 0 : (t->m[i].refresh_mhz > refresh_mhz ? t->m[i].refresh_mhz - refresh_mhz
                                                                      : refresh_mhz - t->m[i].refresh_mhz);
        if (d < bestd) {
            bestd = d;
            best = i + 1;
        }
    }
    return best;
}

#endif
