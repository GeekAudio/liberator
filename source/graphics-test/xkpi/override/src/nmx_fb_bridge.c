/*
 * The display bridge, DRM side: lights the GPU's outputs with one scan-out buffer that macOS draws into.
 *
 * It is an in-kernel DRM client, the same mechanism Linux's fbdev emulation uses: probe the connectors, pick each
 * output's preferred mode, create one XRGB8888 buffer as large as the largest mode, point every lit CRTC at it and
 * commit. The buffer's CPU view is the GPU aperture (a CPU-visible, contiguous VRAM buffer read through the BAR), so
 * the kext publishes its physical range as the IOFramebuffer's VRAM and WindowServer draws straight into what the
 * display engine scans out. Smaller outputs show the top-left of the buffer (mirrored), as fbdev does.
 *
 * Any step that fails leaves no client behind and reports why; the kext then publishes no framebuffer.
 */
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/pci.h>
#include <linux/iosys-map.h>

#include <drm/drm_client.h>
#include <drm/drm_device.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_modes.h>
#include <drm/drm_crtc.h>
#include <drm/drm_connector.h>
#include <drm/drm_property.h>
#include <drm/drm_modeset_lock.h>
#include <drm/drm_atomic.h>

#include <sys/bus.h>

#include "nmx_xnu.h"
#include "nmx_port.h"

/* one lit output with its own scan-out buffer (independent displays, nmxfb_outputs=1) */
struct nmx_out {
    struct drm_client_buffer *buffer;
    struct iosys_map map;
    int mapped;
    struct nmx_fb_info info;
};

struct nmx_fb {
    struct drm_client_dev client;
    struct drm_client_buffer *buffer;
    struct iosys_map map;
    int mapped;
    struct nmx_fb_info info;
    void *tiled;                        /* nmx_i915_tiled_create: the Tile4 scan-out buffer, when nmxfb_tile=1 made one */
    int multi;                          /* several modes are offered and macOS may switch between them */
    int per_output;                     /* one buffer, and one framebuffer in macOS, per output: slots/outs below */
    struct nmx_slots slots;
    struct nmx_out outs[NMX_FB_MAXOUT];
    void (*notify)(void *arg);          /* told when a hotplug changed the table */
    void *notify_arg;
    /* guards info and the slot table (read by nmx_fb_refresh / nmx_fb_out_state while a hotplug rewrites them) and the
       notifier: once nmx_fb_set_notify(NULL) returns, no call to the old notifier is running or can start. It is a
       leaf: nothing that can sleep or take another lock is done while it is held. */
    struct mutex lock;
};

/* nmx_fb_options: the next nmx_fb_open offers every mode of the connected outputs */
static int g_multi_modes;
static int g_per_output;
static int g_hdr;
static int g_tile;                     /* nmx_fb_tile_options: a Tile4 scan-out buffer (Intel), filled from the linear one */
static int g_hidpi;                    /* nmx_fb_hidpi_options: scaled (HiDPI) modes beside the real ones */
/* the largest buffer the bridge allocates for several modes: 8K. Smaller outputs and failed allocations fall back. */
#define NMX_FB_MAX_W 7680
#define NMX_FB_MAX_H 4320

void nmx_fb_options(int modes)
{
    g_multi_modes = modes != 0;
}

void nmx_fb_tile_options(int on)
{
    g_tile = on != 0;
}

/* i915 provides these (override/i915/nmx_i915_tiled.c); the AMD kext does not, and weak references tell the two apart */
int nmx_i915_tiled_create(struct drm_device *drm, uint32_t w, uint32_t h, void **out) __attribute__((weak));
struct drm_framebuffer *nmx_i915_tiled_fb(void *t) __attribute__((weak));
uint32_t nmx_i915_tiled_sync(void *t, const void *linear, uint32_t pitch) __attribute__((weak));
void nmx_i915_tiled_destroy(void *t) __attribute__((weak));

/* what the CRTCs scan: the Tile4 buffer when there is one, else the linear buffer */
static struct drm_framebuffer *scanout_fb(struct nmx_fb *fb)
{
    return fb->tiled != NULL ? nmx_i915_tiled_fb(fb->tiled) : fb->buffer->fb;
}

void nmx_fb_hidpi_options(int on)
{
    g_hidpi = on != 0;
}

void nmx_fb_hdr_options(int on)
{
    g_hdr = on != 0;
}

/* the next nmx_fb_open_outputs gives every output its own buffer (extended desktop, not a mirror) */
void nmx_fb_output_options(int outputs)
{
    g_per_output = outputs != 0;
}

/* one bridge per PCI function the port drives */
#define MAX_FB 8
static struct { void *dev; struct nmx_fb *fb; } fbs[MAX_FB];

/*
 * amdgpu may put scan-out buffers in system memory on APUs (scatter-gather display); the bridge needs them in
 * contiguous VRAM so one physical range describes the whole frame. Set before the driver initialises its display.
 */
extern int amdgpu_sg_display;

void nmx_fb_before_attach(void)
{
    amdgpu_sg_display = 0;
}

/* the DRM device of the driver attached to the PCI function 'dev' (amdgpu keeps it as the PCI driver data) */
struct drm_device *nmx_drm_of(void *devp);
static struct drm_device *drm_of(device_t dev)
{
    device_t *kids = NULL;
    int n = 0;
    struct drm_device *drm = NULL;
    if (device_get_children(dev, &kids, &n) != 0)
        return NULL;
    for (int i = 0; i < n && drm == NULL; i++) {
        if (!device_is_attached(kids[i]))
            continue;
        struct pci_dev *pdev = device_get_softc(kids[i]);
        if (pdev != NULL)
            drm = pci_get_drvdata(pdev);
    }
    free(kids, M_TEMP);
    return drm;
}

static void mode_from_drm(struct nmx_fb_mode *m, const struct drm_display_mode *d, int preferred)
{
    memset(m, 0, sizeof(*m));
    m->width = d->hdisplay;
    m->height = d->vdisplay;
    m->pclk_khz = (uint32_t)d->clock;
    m->htotal = d->htotal;
    m->vtotal = d->vtotal;
    m->hsync_start = d->hsync_start;
    m->hsync_end = d->hsync_end;
    m->vsync_start = d->vsync_start;
    m->vsync_end = d->vsync_end;
    if (d->flags & DRM_MODE_FLAG_INTERLACE)
        m->flags |= NMX_FB_MODE_INTERLACED;
    if (d->flags & DRM_MODE_FLAG_DBLSCAN)
        m->flags |= NMX_FB_MODE_DOUBLESCAN;
    if (preferred)
        m->flags |= NMX_FB_MODE_PREFERRED;
    m->refresh_mhz = nmx_mode_refresh_mhz(m->pclk_khz, m->htotal, m->vtotal, m->flags, d->vscan);
}

/*
 * The modes of every connected output, the first connected output's EDID, and the count of connected outputs. Reads the
 * connectors' own mode lists under the mode-config lock, after a probe filled them. 'max_w'/'max_h' bound the table to
 * what the scan-out buffer holds.
 */
static void collect_filtered(struct drm_device *drm, uint32_t only_id, struct nmx_fb_modes *modes, uint8_t *edid,
                             uint32_t *edid_len, uint32_t *outputs, uint32_t max_w, uint32_t max_h)
{
    struct drm_connector_list_iter iter;
    struct drm_connector *c;
    struct drm_display_mode *d;

    modes->n = 0;
    *edid_len = 0;
    *outputs = 0;
    mutex_lock(&drm->mode_config.mutex);
    drm_connector_list_iter_begin(drm, &iter);
    drm_client_for_each_connector_iter(c, &iter) {
        if (c->status != connector_status_connected || (only_id != 0 && c->base.id != only_id))
            continue;
        (*outputs)++;
        if (*edid_len == 0 && c->edid_blob_ptr != NULL && c->edid_blob_ptr->data != NULL &&
            c->edid_blob_ptr->length >= 128) {
            size_t n = c->edid_blob_ptr->length < 512 ? c->edid_blob_ptr->length : 512;
            memcpy(edid, c->edid_blob_ptr->data, n);
            *edid_len = (uint32_t)(n & ~(size_t)127);
        }
        list_for_each_entry(d, &c->modes, head) {
            struct nmx_fb_mode m;
            mode_from_drm(&m, d, (d->type & DRM_MODE_TYPE_PREFERRED) != 0);
            nmx_modes_add(modes, &m, max_w, max_h);
        }
    }
    drm_connector_list_iter_end(&iter);
    mutex_unlock(&drm->mode_config.mutex);
    nmx_modes_sort(modes);
}

static void collect_outputs(struct drm_device *drm, struct nmx_fb_modes *modes, uint8_t *edid, uint32_t *edid_len,
                            uint32_t *outputs, uint32_t max_w, uint32_t max_h)
{
    collect_filtered(drm, 0, modes, edid, edid_len, outputs, max_w, max_h);
    if (g_hidpi) {
        /* the preferred real mode of the first output gets its scaled siblings (nmx_modes_add_hidpi) */
        uint32_t i;

        for (i = 0; i < modes->n; i++)
            if ((modes->m[i].flags & NMX_FB_MODE_PREFERRED) && !(modes->m[i].flags & NMX_FB_MODE_SCALED)) {
                struct nmx_fb_mode native = modes->m[i];

                if (nmx_modes_add_hidpi(modes, &native, max_w, max_h))
                    nmx_modes_sort(modes);
                break;
            }
    }
}

/* the mode the committed configuration shows: the largest lit output's. Also refreshes the flat timing fields. */
static void current_of(struct nmx_fb *fb)
{
    struct drm_mode_set *ms;
    const struct drm_display_mode *best = NULL;
    struct nmx_fb_mode cur;
    uint32_t id = 0;

    mutex_lock(&fb->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &fb->client)
        if (ms->mode != NULL && (best == NULL ||
            (u64)ms->mode->hdisplay * ms->mode->vdisplay > (u64)best->hdisplay * best->vdisplay))
            best = ms->mode;
    if (best != NULL)
        mode_from_drm(&cur, best, 0);
    mutex_unlock(&fb->client.modeset_mutex);
    mutex_lock(&fb->lock);
    if (best != NULL)
        id = nmx_modes_find(&fb->info.modes, cur.width, cur.height, cur.refresh_mhz);
    if (id == 0)
        id = nmx_modes_default_id(&fb->info.modes);
    fb->info.cur_mode = id;
    if (id != 0) {
        const struct nmx_fb_mode *m = &fb->info.modes.m[id - 1];
        fb->info.pclk_khz = m->pclk_khz;
        fb->info.htotal = m->htotal;
        fb->info.vtotal = m->vtotal;
        fb->info.hsync_start = m->hsync_start;
        fb->info.hsync_end = m->hsync_end;
        fb->info.vsync_start = m->vsync_start;
        fb->info.vsync_end = m->vsync_end;
    }
    mutex_unlock(&fb->lock);
}

struct drm_device *nmx_drm_of(void *devp)
{
    return drm_of(devp);
}

/* a monitor plugged or unplugged: probe again and light what is there now with the same buffer */
static int relight(struct nmx_fb *fb)
{
    struct drm_client_dev *client = &fb->client;
    struct drm_mode_set *ms;

    if (fb->buffer == NULL)
        return ENODEV;
    if (drm_client_modeset_probe(client, fb->info.width, fb->info.height) != 0)
        return EIO;
    mutex_lock(&client->modeset_mutex);
    drm_client_for_each_modeset(ms, client)
        if (ms->mode != NULL)
            ms->fb = scanout_fb(fb);
    mutex_unlock(&client->modeset_mutex);
    return -drm_client_modeset_commit(client);
}

static void outputs_hotplug(struct nmx_fb *fb);

static int bridge_hotplug(struct drm_client_dev *client)
{
    struct nmx_fb *fb = container_of(client, struct nmx_fb, client);

    if (fb->per_output) {
        outputs_hotplug(fb);
        return 0;
    }
    if (relight(fb) == ENODEV || fb->buffer == NULL)
        return 0;
    if (fb->multi) {
        struct nmx_fb_modes fresh;
        uint8_t edid[512] = { 0 };      /* zeroed: only edid_len bytes are ever copied, but nothing of the stack may leak */
        uint32_t edid_len, outputs;

        int changed;

        collect_outputs(client->dev, &fresh, edid, &edid_len, &outputs, fb->info.width, fb->info.height);
        mutex_lock(&fb->lock);
        changed = fresh.n > 0 && (nmx_modes_differ(&fresh, &fb->info.modes) || outputs != fb->info.outputs);
        if (changed) {
            fb->info.modes = fresh;
            fb->info.outputs = outputs;
            fb->info.edid_len = edid_len;
            memset(fb->info.edid, 0, sizeof(fb->info.edid));
            memcpy(fb->info.edid, edid, edid_len <= sizeof(edid) ? edid_len : sizeof(edid));
            nmx_edid_caps(fb->info.edid, fb->info.edid_len, &fb->info.caps);
            fb->info.generation++;
        }
        mutex_unlock(&fb->lock);
        if (changed) {
            current_of(fb);
            mutex_lock(&fb->lock);
            if (fb->notify != NULL)
                fb->notify(fb->notify_arg);
            mutex_unlock(&fb->lock);
        }
    }
    return 0;
}

static void bridge_free(struct nmx_fb *fb);

/* a userland KMS client (a DRM master) closed: put our scan-out back on the outputs */
static int bridge_restore(struct drm_client_dev *client)
{
    return drm_client_modeset_commit(client);
}

/*
 * The DRM device is going away (driver detach): the DRM core has taken the client off its list and hands it back
 * here to free. Once registered, this is the only place a bridge is freed.
 */
static void bridge_unregister(struct drm_client_dev *client)
{
    struct nmx_fb *fb = container_of(client, struct nmx_fb, client);
    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].fb == fb) {
            fbs[i].dev = NULL;
            fbs[i].fb = NULL;
        }
    bridge_free(fb);
}

static const struct drm_client_funcs bridge_funcs = {
    .owner = NULL,
    .unregister = bridge_unregister,
    .restore = bridge_restore,
    .hotplug = bridge_hotplug,
};

static void out_free(struct nmx_out *o)
{
    if (o->mapped)
        drm_client_buffer_vunmap(o->buffer);
    if (o->buffer != NULL)
        drm_client_framebuffer_delete(o->buffer);
    memset(o, 0, sizeof(*o));
}

static void bridge_free(struct nmx_fb *fb)
{
    for (int i = 0; i < NMX_FB_MAXOUT; i++)
        out_free(&fb->outs[i]);
    if (fb->tiled != NULL && nmx_i915_tiled_destroy != NULL)
        nmx_i915_tiled_destroy(fb->tiled);      /* before the linear buffer: it is what the CRTCs scan */
    fb->tiled = NULL;
    if (fb->mapped)
        drm_client_buffer_vunmap(fb->buffer);
    if (fb->buffer != NULL)
        drm_client_framebuffer_delete(fb->buffer);
    drm_client_release(&fb->client);
    mutex_destroy(&fb->lock);
    kfree(fb);
}

int nmx_fb_open(void *devp, struct nmx_fb_info *out)
{
    device_t dev = devp;
    struct drm_device *drm = drm_of(dev);
    struct drm_mode_set *ms;
    const struct drm_display_mode *best = NULL;
    struct nmx_fb_mode bestm;
    int slot = -1, err;

    memset(&bestm, 0, sizeof(bestm));
    memset(out, 0, sizeof(*out));
    if (drm == NULL)
        return ENODEV;
    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].dev == NULL) { slot = i; break; }
    if (slot < 0)
        return ENOSPC;

    struct nmx_fb *fb = kzalloc(sizeof(*fb), GFP_KERNEL);
    if (fb == NULL)
        return ENOMEM;
    mutex_init(&fb->lock);
    err = -drm_client_init(drm, &fb->client, "nmxfb", &bridge_funcs);
    if (err) {
        printf("NullMoth display: DRM client refused (%d)\n", err);
        kfree(fb);
        return err;
    }
    err = -drm_client_modeset_probe(&fb->client, 0, 0);
    if (err) {
        printf("NullMoth display: probing the outputs failed (%d)\n", err);
        goto fail;
    }
    /* the buffer is as large as the largest mode any connected output asked for */
    mutex_lock(&fb->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &fb->client)
        if (ms->mode != NULL && (best == NULL ||
            (u64)ms->mode->hdisplay * ms->mode->vdisplay > (u64)best->hdisplay * best->vdisplay))
            best = ms->mode;
    if (best != NULL) {
        out->width = best->hdisplay;
        out->height = best->vdisplay;
        out->pclk_khz = (uint32_t)best->clock;
        out->htotal = best->htotal;
        out->vtotal = best->vtotal;
        out->hsync_start = best->hsync_start;
        out->hsync_end = best->hsync_end;
        out->vsync_start = best->vsync_start;
        out->vsync_end = best->vsync_end;
        mode_from_drm(&bestm, best, 1);
    }
    mutex_unlock(&fb->client.modeset_mutex);
    if (best == NULL) {
        printf("NullMoth display: no output is connected\n");
        err = ENXIO;
        goto fail;
    }
    /* several modes: the buffer holds the largest width and the largest height any connected output offers */
    fb->multi = g_multi_modes;
    if (fb->multi) {
        struct nmx_fb_modes all;
        uint8_t e[512];
        uint32_t el, no;

        collect_outputs(drm, &all, e, &el, &no, NMX_FB_MAX_W, NMX_FB_MAX_H);
        for (uint32_t i = 0; i < all.n; i++) {
            if (all.m[i].width > out->width)
                out->width = all.m[i].width;
            if (all.m[i].height > out->height)
                out->height = all.m[i].height;
        }
    }

    /* HDR asked for and the first connected output lists PQ or HLG: the shared buffer is 10 bits per colour */
    if (g_hdr) {
        struct nmx_fb_modes tt;
        uint8_t ee[512] = { 0 };
        uint32_t eel, nno;
        struct nmx_edid_caps cc;

        collect_outputs(drm, &tt, ee, &eel, &nno, NMX_FB_MAX_W, NMX_FB_MAX_H);
        nmx_edid_caps(ee, eel, &cc);
        out->format = cc.valid && nmx_hdr_wants_10bit(cc.hdr_eotf);
    }
    fb->buffer = drm_client_framebuffer_create(&fb->client, out->width, out->height,
                                               out->format ? DRM_FORMAT_XRGB2101010 : DRM_FORMAT_XRGB8888);
    if (IS_ERR(fb->buffer) && fb->multi && (out->width != bestm.width || out->height != bestm.height)) {
        /* the large buffer did not fit (video memory, or a contiguous run): fall back to the one mode */
        printf("NullMoth display: no %ux%u buffer for several modes; showing %ux%u only\n", out->width, out->height,
               bestm.width, bestm.height);
        fb->multi = 0;
        out->width = bestm.width;
        out->height = bestm.height;
        out->format = 0;
        fb->buffer = drm_client_framebuffer_create(&fb->client, out->width, out->height, DRM_FORMAT_XRGB8888);
    }
    if (IS_ERR(fb->buffer)) {
        err = (int)-PTR_ERR(fb->buffer);
        fb->buffer = NULL;
        printf("NullMoth display: no %ux%u scan-out buffer (%d)\n", out->width, out->height, err);
        goto fail;
    }
    out->pitch = fb->buffer->fb->pitches[0];

    err = -drm_client_buffer_vmap(fb->buffer, &fb->map);
    if (err) {
        printf("NullMoth display: the scan-out buffer would not map (%d)\n", err);
        goto fail;
    }
    fb->mapped = 1;

    /* the published range must be one physical run: check every page of the CPU view */
    const char *va = fb->map.is_iomem ? (const char *)fb->map.vaddr_iomem : (const char *)fb->map.vaddr;
    uint64_t size = (uint64_t)out->pitch * out->height;
    uint64_t base = nmx_xnu_kva_to_phys(va);
    for (uint64_t off = PAGE_SIZE; off < size; off += PAGE_SIZE)
        if (nmx_xnu_kva_to_phys(va + off) != base + off) {
            printf("NullMoth display: the scan-out buffer is not physically contiguous (page %llu)\n",
                   (unsigned long long)(off / PAGE_SIZE));
            err = EFAULT;
            goto fail;
        }
    if (base == 0) {
        err = EFAULT;
        goto fail;
    }
    out->phys = base;
    out->size = round_page(size);
    out->kva = (uint64_t)(uintptr_t)va;
    memset(__DECONST(char *, va), 0, size);       /* black until WindowServer draws */

    mutex_lock(&fb->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &fb->client)
        if (ms->mode != NULL)
            ms->fb = fb->buffer->fb;
    mutex_unlock(&fb->client.modeset_mutex);
    err = -drm_client_modeset_commit(&fb->client);
    if (err) {
        printf("NullMoth display: the mode set failed (%d)\n", err);
        goto fail;
    }
    /* nmxfb_tile=1 on Intel: scan out a Tile4 copy of the linear buffer; any failure leaves the linear scan-out as it was */
    if (g_tile && nmx_i915_tiled_create != NULL && !fb->per_output) {
        void *t = NULL;
        int terr = nmx_i915_tiled_create(drm, out->width, out->height, &t);

        if (terr == 0) {
            fb->tiled = t;
            nmx_i915_tiled_sync(t, va, out->pitch);
            mutex_lock(&fb->client.modeset_mutex);
            drm_client_for_each_modeset(ms, &fb->client)
                if (ms->mode != NULL)
                    ms->fb = nmx_i915_tiled_fb(t);
            mutex_unlock(&fb->client.modeset_mutex);
            terr = -drm_client_modeset_commit(&fb->client);
            if (terr) {
                printf("NullMoth display: the Tile4 scan-out was refused (%d); staying linear\n", terr);
                fb->tiled = NULL;
                mutex_lock(&fb->client.modeset_mutex);
                drm_client_for_each_modeset(ms, &fb->client)
                    if (ms->mode != NULL)
                        ms->fb = fb->buffer->fb;
                mutex_unlock(&fb->client.modeset_mutex);
                nmx_i915_tiled_destroy(t);
                err = -drm_client_modeset_commit(&fb->client);
                if (err) {
                    printf("NullMoth display: the mode set failed (%d)\n", err);
                    goto fail;
                }
            } else {
                printf("NullMoth display: scanning out a Tile4 buffer\n");
            }
        } else {
            printf("NullMoth display: no Tile4 buffer (%d); staying linear\n", terr);
        }
    }
    /* the table macOS is offered: every mode of the connected outputs that fits, or just the one that is lit */
    fb->info = *out;
    collect_outputs(drm, &fb->info.modes, fb->info.edid, &fb->info.edid_len, &fb->info.outputs, out->width, out->height);
    if (!fb->multi) {
        /* one mode only: the lit one, taken from the collected table by its size so its timing agrees with the output's */
        uint32_t id = nmx_modes_find(&fb->info.modes, bestm.width, bestm.height, bestm.refresh_mhz);
        struct nmx_fb_mode lit = id ? fb->info.modes.m[id - 1] : bestm;

        fb->info.modes.n = 0;
        nmx_modes_add(&fb->info.modes, &lit, out->width, out->height);
    }
    if (fb->info.modes.n == 0)
        nmx_modes_add(&fb->info.modes, &bestm, out->width, out->height);
    nmx_edid_caps(fb->info.edid, fb->info.edid_len, &fb->info.caps);
    fb->info.generation = 1;
    current_of(fb);
    fb->info.ok = 1;
    *out = fb->info;
    drm_client_register(&fb->client);       /* from here on hotplug reaches bridge_hotplug */

    fbs[slot].dev = dev;
    fbs[slot].fb = fb;
    out->ok = 1;
    printf("NullMoth display: %ux%u, pitch %u, phys 0x%llx, %u kHz pixel clock\n", out->width, out->height,
           out->pitch, (unsigned long long)out->phys, out->pclk_khz);
    return 0;

fail:
    bridge_free(fb);
    memset(out, 0, sizeof(*out));
    return err ? err : EIO;
}

/*
 * The framebuffer is gone from macOS: blank the outputs. The client itself is freed by the DRM core when the driver
 * detaches (bridge_unregister), which the kext does right after.
 */
void nmx_fb_close(void *dev)
{
    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].dev == dev && fbs[i].fb != NULL)
            drm_client_modeset_dpms(&fbs[i].fb->client, DRM_MODE_DPMS_OFF);
}

/* display sleep and wake from macOS (IOFramebuffer power) */
int nmx_fb_power(void *dev, int on)
{
    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].dev == dev)
            return -drm_client_modeset_dpms(&fbs[i].fb->client, on ? DRM_MODE_DPMS_ON : DRM_MODE_DPMS_OFF);
    return ENODEV;
}

int nmx_fb_refresh(void *dev, struct nmx_fb_info *out)
{
    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].dev == dev && fbs[i].fb != NULL) {
            mutex_lock(&fbs[i].fb->lock);
            *out = fbs[i].fb->info;
            mutex_unlock(&fbs[i].fb->lock);
            return 0;
        }
    return ENODEV;
}

void nmx_fb_set_notify(void *dev, void (*fn)(void *arg), void *arg)
{
    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].dev == dev && fbs[i].fb != NULL) {
            mutex_lock(&fbs[i].fb->lock);
            fbs[i].fb->notify_arg = arg;
            fbs[i].fb->notify = fn;
            mutex_unlock(&fbs[i].fb->lock);
        }
}

/*
 * macOS asked for another mode. Every lit output that offers a mode of that size (the closest frame rate) is switched to
 * it; an output that does not keeps showing its own mode in the top-left of the buffer, as it does at start. The buffer
 * and its pitch never change, so the physical range macOS draws into stays valid.
 */
/*
 * Points every lit output that has a mode of want's size (the closest frame rate) at it; conn_only limits that to one
 * connector. Returns 1 when something changed. An output without the size keeps its own mode.
 */
static int apply_mode(struct nmx_fb *fb, const struct nmx_fb_mode *want, uint32_t conn_only)
{
    struct drm_device *drm = fb->client.dev;
    struct drm_mode_set *ms;
    int changed = 0;

    mutex_lock(&fb->client.modeset_mutex);
    mutex_lock(&drm->mode_config.mutex);
    drm_client_for_each_modeset(ms, &fb->client) {
        struct drm_display_mode *d, *pick = NULL;
        uint32_t bestd = 0xffffffffu;

        if (ms->num_connectors < 1 || (conn_only != 0 && ms->connectors[0]->base.id != conn_only))
            continue;
        list_for_each_entry(d, &ms->connectors[0]->modes, head) {
            struct nmx_fb_mode m;
            uint32_t dist;

            mode_from_drm(&m, d, 0);
            /* a scaled mode is displayed with the output's real mode of the target size; the plane scales the buffer to it */
            if (m.width != ((want->flags & NMX_FB_MODE_SCALED) ? want->target_w : want->width) ||
                m.height != ((want->flags & NMX_FB_MODE_SCALED) ? want->target_h : want->height) ||
                (m.flags & NMX_FB_MODE_INTERLACED))
                continue;
            dist = m.refresh_mhz > want->refresh_mhz ? m.refresh_mhz - want->refresh_mhz : want->refresh_mhz - m.refresh_mhz;
            if (dist < bestd) {
                bestd = dist;
                pick = d;
            }
        }
        if (pick != NULL) {
            struct drm_display_mode *dup = drm_mode_duplicate(drm, pick);

            if (dup != NULL) {
                if (ms->mode != NULL)
                    drm_mode_destroy(drm, ms->mode);
                ms->mode = dup;
                changed = 1;
            }
        }
    }
    mutex_unlock(&drm->mode_config.mutex);
    mutex_unlock(&fb->client.modeset_mutex);
    return changed;
}

static int scale_primary(struct nmx_fb *fb, uint32_t src_w, uint32_t src_h);

int nmx_fb_set_mode(void *devp, uint32_t id)
{
    struct nmx_fb *fb = NULL;
    struct nmx_fb_mode want;
    int err;

    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].dev == devp)
            fb = fbs[i].fb;
    if (fb == NULL)
        return ENODEV;
    if (!fb->multi)
        return ENOTSUP;
    mutex_lock(&fb->lock);
    if (id == 0 || id > fb->info.modes.n) {
        mutex_unlock(&fb->lock);
        return ENOENT;
    }
    want = fb->info.modes.m[id - 1];
    mutex_unlock(&fb->lock);

    if (!apply_mode(fb, &want, 0))
        return ENOENT;
    err = -drm_client_modeset_commit(&fb->client);
    if (!err && (want.flags & NMX_FB_MODE_SCALED))
        err = scale_primary(fb, want.width, want.height);
    if (err) {
        printf("NullMoth display: switching to %ux%u failed (%d); back to each output's own mode\n", want.width,
               want.height, err);
        (void)relight(fb);
        current_of(fb);
        return err;
    }
    current_of(fb);
    return 0;
}

/*
 * macOS set a gamma table. Every lit CRTC that has a gamma LUT gets the ramps stretched to its LUT size
 * (nmx_fb_gamma.h); a CRTC without one is skipped. Uses the legacy gamma_set entry, which atomic drivers implement
 * through their GAMMA_LUT property, under the modeset locks.
 */
static int gamma_apply(struct nmx_fb *fb, uint32_t conn_only, const void *data, uint32_t channels, uint32_t count,
                       uint32_t width)
{
    struct drm_mode_set *ms;
    uint16_t *lut;
    int err = ENOTSUP, applied = 0;

    /* validated once here, so a bad table is EINVAL however many CRTCs there are */
    lut = kmalloc(sizeof(uint16_t) * 3 * NMX_GAMMA_MAX, GFP_KERNEL);
    if (lut == NULL)
        return ENOMEM;
    if (nmx_gamma_expand(data, channels, count, width, lut, lut + NMX_GAMMA_MAX, lut + 2 * NMX_GAMMA_MAX, 2) != 0) {
        kfree(lut);
        return EINVAL;
    }
    mutex_lock(&fb->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &fb->client) {
        struct drm_crtc *crtc = ms->crtc;
        uint32_t size;
        struct drm_modeset_acquire_ctx ctx;
        int ret;

        if (conn_only != 0 && (ms->num_connectors < 1 || ms->connectors[0]->base.id != conn_only))
            continue;
        if (crtc == NULL || ms->mode == NULL || crtc->gamma_size < 2 || crtc->funcs->gamma_set == NULL ||
            crtc->gamma_size > NMX_GAMMA_MAX)
            continue;
        size = crtc->gamma_size;
        nmx_gamma_expand(data, channels, count, width, lut, lut + NMX_GAMMA_MAX, lut + 2 * NMX_GAMMA_MAX, size);
        drm_modeset_acquire_init(&ctx, 0);
retry:
        ret = drm_modeset_lock_all_ctx(crtc->dev, &ctx);
        if (ret == 0)
            ret = crtc->funcs->gamma_set(crtc, lut, lut + NMX_GAMMA_MAX, lut + 2 * NMX_GAMMA_MAX, size, &ctx);
        if (ret == -EDEADLK) {
            drm_modeset_backoff(&ctx);
            goto retry;
        }
        drm_modeset_drop_locks(&ctx);
        drm_modeset_acquire_fini(&ctx);
        if (ret == 0)
            applied++;
        else
            err = -ret;
    }
    mutex_unlock(&fb->client.modeset_mutex);
    kfree(lut);
    return applied ? 0 : err;
}

/* i915 provides this (override/i915/nmx_i915_floor.c); the AMD kext does not, and a weak reference tells the two apart */
int nmx_i915_gpu_floor(struct drm_device *drm, int raise, unsigned int percent) __attribute__((weak));
int nmx_fb_gpu_floor(void *devp, int raise, unsigned int percent)
{
    struct drm_device *drm;

    if (nmx_i915_gpu_floor == NULL)
        return ENOTSUP;
    drm = drm_of((device_t)devp);
    if (drm == NULL)
        return ENODEV;
    return -nmx_i915_gpu_floor(drm, raise, percent);
}

/* copy the bands of the linear buffer WindowServer draws that changed into the Tile4 scan-out buffer (*bands = how many of
   32 rows); ENOTSUP when this display has none */
int nmx_fb_tile_sync(void *devp, uint32_t *bands)
{
    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].dev == devp && fbs[i].fb != NULL) {
            struct nmx_fb *fb = fbs[i].fb;
            const char *va;
            uint32_t n;

            if (fb->tiled == NULL || !fb->mapped || nmx_i915_tiled_sync == NULL)
                return ENOTSUP;
            va = fb->map.is_iomem ? (const char *)fb->map.vaddr_iomem : (const char *)fb->map.vaddr;
            n = nmx_i915_tiled_sync(fb->tiled, va, fb->info.pitch);
            if (bands != NULL)
                *bands = n;
            return 0;
        }
    return ENODEV;
}

int nmx_fb_set_gamma(void *devp, const void *data, uint32_t channels, uint32_t count, uint32_t width)
{
    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].dev == devp && fbs[i].fb != NULL)
            return gamma_apply(fbs[i].fb, 0, data, channels, count, width);
    return ENODEV;
}

/* ---- independent displays: one buffer, one slot, one framebuffer per output ----------------------------------------- */

/* 1 when this connector's display lists PQ or HLG and HDR was asked for: its buffer is then 10 bits per colour */
static uint32_t hdr_format_for(struct drm_device *drm, uint32_t conn)
{
    struct nmx_fb_modes t;
    uint8_t e[512] = { 0 };
    uint32_t el, no;
    struct nmx_edid_caps caps;

    if (!g_hdr)
        return 0;
    collect_filtered(drm, conn, &t, e, &el, &no, NMX_FB_MAX_W, NMX_FB_MAX_H);
    nmx_edid_caps(e, el, &caps);
    return caps.valid && nmx_hdr_wants_10bit(caps.hdr_eotf);
}

/* a buffer of w x h for one output: same checks as nmx_fb_open (mapped, one physical run), info filled with its address */
static int out_alloc(struct nmx_fb *fb, struct nmx_out *o, uint32_t w, uint32_t h, uint32_t format)
{
    const char *va;
    uint64_t size, base;
    int err;

    memset(o, 0, sizeof(*o));
    o->buffer = drm_client_framebuffer_create(&fb->client, w, h, format ? DRM_FORMAT_XRGB2101010 : DRM_FORMAT_XRGB8888);
    if (IS_ERR(o->buffer)) {
        err = (int)PTR_ERR(o->buffer);
        err = -err;
        o->buffer = NULL;
        printf("NullMoth display: no %ux%u buffer for an output (%d)\n", w, h, err);
        return err ? err : ENOMEM;
    }
    err = -drm_client_buffer_vmap(o->buffer, &o->map);
    if (err) {
        out_free(o);
        return err;
    }
    o->mapped = 1;
    va = o->map.is_iomem ? (const char *)o->map.vaddr_iomem : (const char *)o->map.vaddr;
    o->info.width = w;
    o->info.height = h;
    o->info.format = format;
    o->info.pitch = o->buffer->fb->pitches[0];
    size = (uint64_t)o->info.pitch * h;
    base = nmx_xnu_kva_to_phys(va);
    for (uint64_t off = PAGE_SIZE; base != 0 && off < size; off += PAGE_SIZE)
        if (nmx_xnu_kva_to_phys(va + off) != base + off)
            base = 0;
    if (base == 0) {
        printf("NullMoth display: an output's buffer is not one physical run\n");
        out_free(o);
        return EFAULT;
    }
    o->info.phys = base;
    o->info.size = round_page((uintptr_t)size);
    o->info.kva = (uint64_t)(uintptr_t)va;
    memset(__DECONST(char *, va), 0, size);
    return 0;
}

/* the mode table, EDID and current mode of one output, limited to its buffer */
static void out_describe(struct nmx_fb *fb, struct nmx_fb_info *info, uint32_t conn, const struct nmx_fb_mode *lit)
{
    struct nmx_fb_modes t;

    collect_filtered(fb->client.dev, conn, &t, info->edid, &info->edid_len, &info->outputs, info->width,
                     info->height);
    if (!fb->multi) {
        uint32_t id = nmx_modes_find(&t, lit->width, lit->height, lit->refresh_mhz);
        struct nmx_fb_mode one = id ? t.m[id - 1] : *lit;

        t.n = 0;
        nmx_modes_add(&t, &one, info->width, info->height);
    }
    if (t.n == 0)
        nmx_modes_add(&t, lit, info->width, info->height);
    info->modes = t;
    nmx_edid_caps(info->edid, info->edid_len, &info->caps);
    info->outputs = 1;
    info->ok = 1;
    info->cur_mode = nmx_modes_find(&t, lit->width, lit->height, lit->refresh_mhz);
    if (info->cur_mode == 0)
        info->cur_mode = nmx_modes_default_id(&t);
    if (info->cur_mode != 0) {
        const struct nmx_fb_mode *m = &t.m[info->cur_mode - 1];

        info->pclk_khz = m->pclk_khz;
        info->htotal = m->htotal;
        info->vtotal = m->vtotal;
        info->hsync_start = m->hsync_start;
        info->hsync_end = m->hsync_end;
        info->vsync_start = m->vsync_start;
        info->vsync_end = m->vsync_end;
    }
}

/*
 * After a probe: give every lit connector a slot and a buffer, drain the slots of connectors that went, point each
 * CRTC at its own buffer and commit. Returns the changed-slot mask (added | removed | table changed), or a negative errno.
 */
static int outputs_light(struct nmx_fb *fb, uint32_t *changed_mask)
{
    struct drm_device *drm = fb->client.dev;
    struct drm_mode_set *ms;
    uint32_t now[NMX_FB_MAXOUT * 4], added, removed, regrown = 0, n = 0, i;
    struct nmx_fb_mode lit[NMX_FB_MAXOUT * 4];
    uint32_t wmax[NMX_FB_MAXOUT * 4], hmax[NMX_FB_MAXOUT * 4];
    int assign[NMX_FB_MAXOUT * 4];
    struct nmx_fb_info tmp;
    struct nmx_fb_modes before;
    int err;

    *changed_mask = 0;
    mutex_lock(&fb->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &fb->client)
        if (ms->mode != NULL && ms->num_connectors >= 1 && n < NMX_FB_MAXOUT * 4) {
            now[n] = ms->connectors[0]->base.id;
            mode_from_drm(&lit[n], ms->mode, 1);
            wmax[n] = lit[n].width;
            hmax[n] = lit[n].height;
            n++;
        }
    mutex_unlock(&fb->client.modeset_mutex);
    if (fb->multi) {
        for (i = 0; i < n; i++) {
            struct nmx_fb_modes t;
            uint8_t e[512] = { 0 };
            uint32_t el, no;

            collect_filtered(drm, now[i], &t, e, &el, &no, NMX_FB_MAX_W, NMX_FB_MAX_H);
            for (uint32_t k = 0; k < t.n; k++) {
                if (t.m[k].width > wmax[i])
                    wmax[i] = t.m[k].width;
                if (t.m[k].height > hmax[i])
                    hmax[i] = t.m[k].height;
            }
        }
    }
    /* a different monitor on a connector that keeps its id may need a bigger buffer than its slot has */
    mutex_lock(&fb->lock);
    for (i = 0; i < n; i++)
        for (int sl = 0; sl < NMX_FB_MAXOUT; sl++)
            if (fb->slots.state[sl] == NMX_SLOT_ACTIVE && fb->slots.conn[sl] == now[i] && fb->outs[sl].info.ok &&
                nmx_slot_regrow(&fb->slots, sl, fb->outs[sl].info.width, fb->outs[sl].info.height, wmax[i], hmax[i]))
                regrown |= 1u << sl;
    nmx_slots_reconcile(&fb->slots, now, n, assign, &added, &removed);
    removed |= regrown;
    mutex_unlock(&fb->lock);

    for (i = 0; i < n; i++) {
        int sl = assign[i];
        struct nmx_out *o;

        if (sl < 0 || !(added & (1u << sl)))
            continue;
        o = &fb->outs[sl];
        err = out_alloc(fb, o, wmax[i], hmax[i], hdr_format_for(drm, now[i]));
        if (err) {
            mutex_lock(&fb->lock);
            fb->slots.state[sl] = NMX_SLOT_EMPTY;
            mutex_unlock(&fb->lock);
            added &= ~(1u << sl);
            assign[i] = -1;
            continue;
        }
        tmp = o->info;
        out_describe(fb, &tmp, now[i], &lit[i]);
        tmp.generation = 1;
        mutex_lock(&fb->lock);
        o->info = tmp;
        mutex_unlock(&fb->lock);
    }
    /* an output that stayed: its table may have changed (a monitor swapped on the same connector) */
    for (i = 0; i < n; i++) {
        int sl = assign[i];

        if (sl >= 0 && !(added & (1u << sl))) {
            struct nmx_out *o = &fb->outs[sl];
            int differs;

            mutex_lock(&fb->lock);
            tmp = o->info;
            mutex_unlock(&fb->lock);
            before = tmp.modes;
            out_describe(fb, &tmp, now[i], &lit[i]);
            differs = nmx_modes_differ(&before, &tmp.modes);
            if (differs)
                tmp.generation++;
            else
                tmp.modes = before;
            mutex_lock(&fb->lock);
            o->info = tmp;
            mutex_unlock(&fb->lock);
            if (differs)
                *changed_mask |= 1u << sl;
        }
    }
    /* each CRTC scans out its own output's buffer; a connector with no slot is switched off */
    mutex_lock(&fb->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &fb->client) {
        int sl = -1;

        if (ms->mode != NULL && ms->num_connectors >= 1)
            for (i = 0; i < n; i++)
                if (now[i] == ms->connectors[0]->base.id)
                    sl = assign[i];
        if (sl >= 0 && fb->outs[sl].buffer != NULL) {
            ms->fb = fb->outs[sl].buffer->fb;
        } else if (ms->mode != NULL) {
            drm_mode_destroy(drm, ms->mode);
            ms->mode = NULL;
            ms->fb = NULL;
        }
    }
    mutex_unlock(&fb->client.modeset_mutex);
    err = -drm_client_modeset_commit(&fb->client);
    *changed_mask |= added | removed;
    return err ? -err : 0;
}

static void outputs_hotplug(struct nmx_fb *fb)
{
    uint32_t changed;

    if (drm_client_modeset_probe(&fb->client, 0, 0) != 0)
        return;
    (void)outputs_light(fb, &changed);
    if (changed) {
        mutex_lock(&fb->lock);
        if (fb->notify != NULL)
            fb->notify(fb->notify_arg);
        mutex_unlock(&fb->lock);
    }
}

int nmx_fb_open_outputs(void *devp)
{
    device_t dev = devp;
    struct drm_device *drm = drm_of(dev);
    struct nmx_fb *fb;
    uint32_t changed;
    int slot = -1, err, active = 0;

    if (drm == NULL)
        return -ENODEV;
    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].dev == NULL) { slot = i; break; }
    if (slot < 0)
        return -ENOSPC;
    fb = kzalloc(sizeof(*fb), GFP_KERNEL);
    if (fb == NULL)
        return -ENOMEM;
    mutex_init(&fb->lock);
    fb->per_output = 1;
    fb->multi = g_multi_modes;
    err = -drm_client_init(drm, &fb->client, "nmxfb", &bridge_funcs);
    if (err) {
        printf("NullMoth display: DRM client refused (%d)\n", err);
        mutex_destroy(&fb->lock);
        kfree(fb);
        return -err;
    }
    err = -drm_client_modeset_probe(&fb->client, 0, 0);
    if (err) {
        printf("NullMoth display: probing the outputs failed (%d)\n", err);
        goto fail;
    }
    err = outputs_light(fb, &changed);
    for (int i = 0; i < NMX_FB_MAXOUT; i++)
        active += fb->slots.state[i] == NMX_SLOT_ACTIVE;
    if (err || active == 0) {
        printf("NullMoth display: no output could be lit (%d)\n", err);
        err = err ? -err : ENXIO;
        goto fail;
    }
    drm_client_register(&fb->client);
    fbs[slot].dev = dev;
    fbs[slot].fb = fb;
    printf("NullMoth display: %d independent output%s\n", active, active == 1 ? "" : "s");
    return active;
fail:
    bridge_free(fb);
    return -err;
}

static struct nmx_fb *fb_of(void *dev)
{
    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].dev == dev && fbs[i].fb != NULL && fbs[i].fb->per_output)
            return fbs[i].fb;
    return NULL;
}

int nmx_fb_out_state(void *dev, int slot, struct nmx_fb_info *out)
{
    struct nmx_fb *fb = fb_of(dev);
    int st;

    if (fb == NULL || slot < 0 || slot >= NMX_FB_MAXOUT)
        return NMX_SLOT_EMPTY;
    mutex_lock(&fb->lock);
    st = fb->slots.state[slot];
    if (st != NMX_SLOT_EMPTY && out != NULL)
        *out = fb->outs[slot].info;
    /* a slot that is active but whose buffer is still being made is not there yet */
    if (st == NMX_SLOT_ACTIVE && !fb->outs[slot].info.ok)
        st = NMX_SLOT_EMPTY;
    mutex_unlock(&fb->lock);
    return st;
}

int nmx_fb_out_set_mode(void *dev, int slot, uint32_t id)
{
    struct nmx_fb *fb = fb_of(dev);
    struct nmx_fb_mode want;
    uint32_t conn;
    int err;

    if (fb == NULL || slot < 0 || slot >= NMX_FB_MAXOUT)
        return ENODEV;
    if (!fb->multi)
        return ENOTSUP;
    mutex_lock(&fb->lock);
    if (fb->slots.state[slot] != NMX_SLOT_ACTIVE || id == 0 || id > fb->outs[slot].info.modes.n) {
        mutex_unlock(&fb->lock);
        return ENOENT;
    }
    want = fb->outs[slot].info.modes.m[id - 1];
    conn = fb->slots.conn[slot];
    mutex_unlock(&fb->lock);
    if (!apply_mode(fb, &want, conn))
        return ENOENT;
    err = -drm_client_modeset_commit(&fb->client);
    if (err) {
        printf("NullMoth display: switching an output to %ux%u failed (%d)\n", want.width, want.height, err);
        outputs_hotplug(fb);        /* every output back to its own preferred mode */
        return err;
    }
    mutex_lock(&fb->lock);
    fb->outs[slot].info.cur_mode = id;
    fb->outs[slot].info.pclk_khz = want.pclk_khz;
    fb->outs[slot].info.htotal = want.htotal;
    fb->outs[slot].info.vtotal = want.vtotal;
    fb->outs[slot].info.hsync_start = want.hsync_start;
    fb->outs[slot].info.hsync_end = want.hsync_end;
    fb->outs[slot].info.vsync_start = want.vsync_start;
    fb->outs[slot].info.vsync_end = want.vsync_end;
    mutex_unlock(&fb->lock);
    return 0;
}

int nmx_fb_out_set_gamma(void *dev, int slot, const void *data, uint32_t channels, uint32_t count, uint32_t width)
{
    struct nmx_fb *fb = fb_of(dev);
    uint32_t conn;

    if (fb == NULL || slot < 0 || slot >= NMX_FB_MAXOUT)
        return ENODEV;
    mutex_lock(&fb->lock);
    conn = fb->slots.state[slot] == NMX_SLOT_ACTIVE ? fb->slots.conn[slot] : 0;
    mutex_unlock(&fb->lock);
    if (conn == 0)
        return ENOENT;
    return gamma_apply(fb, conn, data, channels, count, width);
}

int nmx_fb_out_release(void *dev, int slot)
{
    struct nmx_fb *fb = fb_of(dev);

    if (fb == NULL || slot < 0 || slot >= NMX_FB_MAXOUT)
        return ENODEV;
    mutex_lock(&fb->lock);
    if (fb->slots.state[slot] != NMX_SLOT_DRAINING) {
        mutex_unlock(&fb->lock);
        return EBUSY;
    }
    mutex_unlock(&fb->lock);
    /* the slot stays DRAINING while its buffer is freed, so a hotplug cannot hand it to a new output half way through */
    out_free(&fb->outs[slot]);
    mutex_lock(&fb->lock);
    fb->slots.state[slot] = NMX_SLOT_EMPTY;
    mutex_unlock(&fb->lock);
    return 0;
}

/* ---- HDR and variable refresh by atomic commit --------------------------------------------------------------------- */

/*
 * One atomic commit that sets, on the connector with id 'conn' (and the CRTC it feeds): the HDR metadata blob and the
 * BT.2020 colorspace (set_hdr: meta or NULL for off) and/or the CRTC's vrr_enabled (vrr: -1 leave, 0 off, 1 on).
 * Retries on a deadlock the way a modeset ioctl does. Both properties must exist on the objects: the driver attaches them
 * only for displays that can take them, which is the check.
 */
static int atomic_props(struct nmx_fb *fb, uint32_t conn, int set_hdr, const struct nmx_hdr_meta *meta, int vrr)
{
    struct drm_device *drm = fb->client.dev;
    struct drm_modeset_acquire_ctx ctx;
    struct drm_atomic_state *state;
    struct drm_connector *c;
    uint64_t pv;
    int ret = 0;

    c = drm_connector_lookup(drm, NULL, conn);
    if (c == NULL)
        return ENOENT;
    if (set_hdr && (drm->mode_config.hdr_output_metadata_property == NULL ||
                    drm_object_property_get_value(&c->base, drm->mode_config.hdr_output_metadata_property, &pv) != 0)) {
        drm_connector_put(c);
        return ENOTSUP;
    }
    drm_modeset_acquire_init(&ctx, 0);
    state = drm_atomic_state_alloc(drm);
    if (state == NULL) {
        drm_modeset_acquire_fini(&ctx);
        drm_connector_put(c);
        return ENOMEM;
    }
    state->acquire_ctx = &ctx;
retry:
    {
        struct drm_connector_state *cs = drm_atomic_get_connector_state(state, c);

        if (IS_ERR(cs)) {
            ret = (int)PTR_ERR(cs);
        } else if (cs->crtc == NULL) {
            ret = -ENOENT;              /* not lit */
        } else {
            if (set_hdr) {
                struct drm_property_blob *blob = NULL;

                if (meta != NULL) {
                    struct hdr_output_metadata md;

                    memset(&md, 0, sizeof(md));
                    md.metadata_type = 0;       /* HDMI_STATIC_METADATA_TYPE1 */
                    md.hdmi_metadata_type1.eotf = meta->eotf;
                    md.hdmi_metadata_type1.metadata_type = 0;
                    for (int k = 0; k < 3; k++) {
                        md.hdmi_metadata_type1.display_primaries[k].x = meta->prim[k][0];
                        md.hdmi_metadata_type1.display_primaries[k].y = meta->prim[k][1];
                    }
                    md.hdmi_metadata_type1.white_point.x = meta->white[0];
                    md.hdmi_metadata_type1.white_point.y = meta->white[1];
                    md.hdmi_metadata_type1.max_display_mastering_luminance = meta->max_lum;
                    md.hdmi_metadata_type1.min_display_mastering_luminance = meta->min_lum;
                    md.hdmi_metadata_type1.max_cll = meta->cll_max;
                    md.hdmi_metadata_type1.max_fall = meta->cll_avg;
                    blob = drm_property_create_blob(drm, sizeof(md), &md);
                    if (IS_ERR(blob)) {
                        ret = (int)PTR_ERR(blob);
                        blob = NULL;
                    }
                }
                if (ret == 0) {
                    drm_property_blob_put(cs->hdr_output_metadata);
                    cs->hdr_output_metadata = blob;
                    cs->colorspace = meta != NULL ? DRM_MODE_COLORIMETRY_BT2020_RGB : DRM_MODE_COLORIMETRY_DEFAULT;
                }
            }
            if (ret == 0 && vrr >= 0) {
                struct drm_crtc_state *crs = drm_atomic_get_crtc_state(state, cs->crtc);

                if (IS_ERR(crs))
                    ret = (int)PTR_ERR(crs);
                else
                    crs->vrr_enabled = vrr != 0;
            }
            if (ret == 0)
                ret = drm_atomic_commit(state);
        }
    }
    if (ret == -EDEADLK) {
        drm_atomic_state_clear(state);
        ret = drm_modeset_backoff(&ctx);
        if (ret == 0)
            goto retry;
    }
    drm_atomic_state_put(state);
    drm_modeset_drop_locks(&ctx);
    drm_modeset_acquire_fini(&ctx);
    drm_connector_put(c);
    return ret == 0 ? 0 : -ret;
}

/*
 * After the output was set to the real mode of a scaled entry: one atomic commit that reads the first `src_w` x `src_h`
 * pixels of the buffer into the primary plane and scales them to the whole mode (the plane's source rectangle is larger than
 * its destination, or the other way round). The driver's own check decides whether its scaler can do it (Intel's scaler
 * takes up to 3x down), and a refusal is returned so the caller puts the real mode back.
 */
static int scale_primary(struct nmx_fb *fb, uint32_t src_w, uint32_t src_h)
{
    struct drm_device *drm = fb->client.dev;
    struct drm_modeset_acquire_ctx ctx;
    struct drm_atomic_state *state;
    struct drm_mode_set *ms;
    int ret = 0, done = 0;

    drm_modeset_acquire_init(&ctx, 0);
    state = drm_atomic_state_alloc(drm);
    if (state == NULL) {
        drm_modeset_acquire_fini(&ctx);
        return ENOMEM;
    }
    state->acquire_ctx = &ctx;
retry:
    mutex_lock(&fb->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &fb->client) {
        struct drm_plane_state *ps;

        if (ms->crtc == NULL || ms->mode == NULL || ms->crtc->primary == NULL)
            continue;
        if (ms->mode->hdisplay == src_w && ms->mode->vdisplay == src_h)
            continue;                   /* an output that kept its own mode: nothing to scale */
        ps = drm_atomic_get_plane_state(state, ms->crtc->primary);
        if (IS_ERR(ps)) {
            ret = (int)PTR_ERR(ps);
            break;
        }
        ps->src_x = 0;
        ps->src_y = 0;
        ps->src_w = src_w << 16;
        ps->src_h = src_h << 16;
        ps->crtc_x = 0;
        ps->crtc_y = 0;
        ps->crtc_w = ms->mode->hdisplay;
        ps->crtc_h = ms->mode->vdisplay;
        done++;
    }
    mutex_unlock(&fb->client.modeset_mutex);
    if (ret == 0 && done)
        ret = drm_atomic_commit(state);
    if (ret == -EDEADLK) {
        drm_atomic_state_clear(state);
        ret = drm_modeset_backoff(&ctx);
        done = 0;
        if (ret == 0)
            goto retry;
    }
    drm_atomic_state_put(state);
    drm_modeset_drop_locks(&ctx);
    drm_modeset_acquire_fini(&ctx);
    return ret == 0 ? (done ? 0 : ENOENT) : -ret;
}

static int hdr_target(void *devp, int slot, uint32_t *conn, struct nmx_fb **fbp)
{
    struct nmx_fb *fb = NULL;
    struct drm_mode_set *ms;

    for (int i = 0; i < MAX_FB; i++)
        if (fbs[i].dev == devp)
            fb = fbs[i].fb;
    if (fb == NULL)
        return ENODEV;
    *fbp = fb;
    *conn = 0;
    if (slot >= 0) {
        int ok;

        if (!fb->per_output || slot >= NMX_FB_MAXOUT)
            return ENODEV;
        mutex_lock(&fb->lock);
        ok = fb->slots.state[slot] == NMX_SLOT_ACTIVE;
        *conn = fb->slots.conn[slot];
        mutex_unlock(&fb->lock);
        return ok ? 0 : ENOENT;
    }
    mutex_lock(&fb->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &fb->client)
        if (*conn == 0 && ms->mode != NULL && ms->num_connectors >= 1)
            *conn = ms->connectors[0]->base.id;
    mutex_unlock(&fb->client.modeset_mutex);
    return *conn ? 0 : ENOENT;
}

int nmx_fb_set_hdr(void *devp, int slot, const struct nmx_hdr_meta *meta)
{
    struct nmx_fb *fb;
    uint32_t conn;
    int err = hdr_target(devp, slot, &conn, &fb);

    if (err)
        return err;
    /* HDR metadata on an 8 bit buffer would label SDR pixels as PQ */
    if (meta != NULL && ((slot >= 0 ? fb->outs[slot].info.format : fb->info.format) == 0))
        return ENOTSUP;
    err = atomic_props(fb, conn, 1, meta, -1);
    if (err == 0) {
        mutex_lock(&fb->lock);
        if (slot >= 0)
            fb->outs[slot].info.hdr_on = meta != NULL;
        else
            fb->info.hdr_on = meta != NULL;
        mutex_unlock(&fb->lock);
    }
    return err;
}

int nmx_fb_set_vrr(void *devp, int slot, int on)
{
    struct nmx_fb *fb;
    uint32_t conn;
    int err = hdr_target(devp, slot, &conn, &fb);

    if (err)
        return err;
    err = atomic_props(fb, conn, 0, NULL, on != 0);
    if (err == 0) {
        mutex_lock(&fb->lock);
        if (slot >= 0)
            fb->outs[slot].info.vrr_on = on != 0;
        else
            fb->info.vrr_on = on != 0;
        mutex_unlock(&fb->lock);
    }
    return err;
}
