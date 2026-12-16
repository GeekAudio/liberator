/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * A Tile4 scan-out buffer for the display bridge: a system-memory GEM object behind a framebuffer that carries the Tile4
 * modifier, made with i915's own object and framebuffer code (so the plane's modifier list decides whether it is accepted),
 * and a CPU copy into it from the linear buffer WindowServer draws into (nmx_tile4.h). The display engine then reads tiled
 * memory, which costs less memory bandwidth than a linear scan-out; the copy costs CPU time, so this is opt-in
 * (nmxfb_tile=1) and falls back to the linear buffer if anything here fails.
 */
#include <linux/types.h>
#include <linux/errno.h>
#include <linux/slab.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_mode.h>
#include "i915_drv.h"
#include "gem/i915_gem_object.h"
#include "display/intel_fb.h"
#include "nmx_tile4.h"

struct nmx_tiled {
    struct drm_i915_gem_object *obj;
    struct drm_framebuffer *fb;
    uint8_t *map;
    uint32_t width_bytes, w, h;
    uint64_t *hash;                 /* one hash per 32-row band of the linear buffer at the last copy (nmx_tile4_copy_changed) */
    uint8_t *known;
};

int nmx_i915_tiled_create(struct drm_device *drm, uint32_t w, uint32_t h, void **out)
{
    struct drm_i915_private *i915 = to_i915(drm);
    struct drm_mode_fb_cmd2 cmd;
    struct nmx_tiled *t;
    void *map;
    int err;

    if (w == 0 || h == 0 || (w & 3) != 0)
        return -EINVAL;
    t = kzalloc(sizeof(*t), GFP_KERNEL);
    if (t == NULL)
        return -ENOMEM;
    t->w = w;
    t->h = h;
    t->width_bytes = w * 4;
    t->obj = i915_gem_object_create_shmem(i915, nmx_tile4_size(t->width_bytes, h));
    if (IS_ERR(t->obj)) {
        err = (int)PTR_ERR(t->obj);
        kfree(t);
        return err;
    }
    memset(&cmd, 0, sizeof(cmd));
    cmd.width = w;
    cmd.height = h;
    cmd.pixel_format = DRM_FORMAT_XRGB8888;
    cmd.flags = DRM_MODE_FB_MODIFIERS;
    cmd.pitches[0] = nmx_tile4_tiles_per_row(t->width_bytes) * NMX_TILE4_W;
    cmd.modifier[0] = I915_FORMAT_MOD_4_TILED;
    t->fb = intel_framebuffer_create(&t->obj->base, &cmd);
    if (IS_ERR(t->fb)) {                    /* this plane or this part does not take Tile4 */
        err = (int)PTR_ERR(t->fb);
        i915_gem_object_put(t->obj);
        kfree(t);
        return err;
    }
    map = i915_gem_object_pin_map_unlocked(t->obj, I915_MAP_WC);
    if (IS_ERR(map)) {
        err = (int)PTR_ERR(map);
        drm_framebuffer_remove(t->fb);
        i915_gem_object_put(t->obj);
        kfree(t);
        return err;
    }
    t->hash = kcalloc(nmx_tile4_bands(h), sizeof(*t->hash), GFP_KERNEL);
    t->known = kzalloc(nmx_tile4_bands(h), GFP_KERNEL);
    if (t->hash == NULL || t->known == NULL) {
        i915_gem_object_unpin_map(t->obj);
        drm_framebuffer_remove(t->fb);
        i915_gem_object_put(t->obj);
        kfree(t->hash);
        kfree(t->known);
        kfree(t);
        return -ENOMEM;
    }
    t->map = map;
    memset(t->map, 0, nmx_tile4_size(t->width_bytes, h));
    *out = t;
    return 0;
}

struct drm_framebuffer *nmx_i915_tiled_fb(void *tp)
{
    return ((struct nmx_tiled *)tp)->fb;
}

/* copy the bands of the linear buffer (pitch bytes per row) that changed since the last copy into the tiled one and make
   them visible to the display; returns how many 32-row bands were copied */
uint32_t nmx_i915_tiled_sync(void *tp, const void *linear, uint32_t pitch)
{
    struct nmx_tiled *t = tp;
    uint32_t n = nmx_tile4_copy_changed(t->map, linear, pitch, t->width_bytes, t->h, t->hash, t->known);

    if (n)
        wmb();
    return n;
}

void nmx_i915_tiled_destroy(void *tp)
{
    struct nmx_tiled *t = tp;

    if (t == NULL)
        return;
    drm_framebuffer_remove(t->fb);          /* takes the framebuffer off any plane that still shows it */
    i915_gem_object_unpin_map(t->obj);
    i915_gem_object_put(t->obj);
    kfree(t->hash);
    kfree(t->known);
    kfree(t);
}
