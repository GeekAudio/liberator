/* The kext's interface to the port (implemented in src/nmx_port.c); plain types only, shared with the C++ side. */
#ifndef NMX_PORT_H
#define NMX_PORT_H
#include <stdint.h>
#include "nmx_fb_modes.h"
#include "nmx_fb_gamma.h"
#include "nmx_fb_slots.h"
#include "nmx_edid.h"
#include "nmx_sensors.h"
#include "nmx_hdr.h"
#ifdef __cplusplus
extern "C" {
#endif
int nmx_port_start(void);
void nmx_port_stop(void);
/* device-node opens still outstanding: the kext must not stop while this is nonzero */
int nmx_port_busy(void);
void *nmx_port_attach(void *iopci);
void *nmx_port_attach_pci(void *iopci);
void nmx_port_detach(void *dev);
int nmx_port_power(void *dev, int on);
int nmx_port_shutdown(void *dev);

/*
 * The framebuffer the Mac booted on (the firmware's, which the boot display and the verbose console keep writing
 * into until a driver here lights the outputs). The kext records it before the first attach; a driver whose video
 * memory contains it keeps that range out of its allocator. size 0 = none known. The query returns 1 when one is
 * recorded (either pointer may be NULL).
 */
void nmx_boot_fb_note(uint64_t phys, uint64_t size);
int nmx_boot_fb_range(uint64_t *phys, uint64_t *size);

/* the display bridge (override/src/nmx_fb_bridge.c): one scan-out buffer on every lit output of the device */
struct nmx_fb_info {
    int ok;
    uint32_t width, height, pitch;      /* the buffer: XRGB8888, 'pitch' bytes per row */
    uint64_t phys, size;                /* its physical range (contiguous, through the GPU aperture) */
    uint64_t kva;                       /* its kernel mapping */
    uint32_t pclk_khz;                  /* timing of the largest output's mode */
    uint32_t htotal, vtotal, hsync_start, hsync_end, vsync_start, vsync_end;
    /* what macOS is offered (nmx_fb_modes.h): always at least the current mode; with several modes enabled, every mode
       the connected outputs can show that fits the buffer. cur_mode and the ids are 1-based positions in this table
       and only valid for this generation. */
    struct nmx_fb_modes modes;
    uint32_t generation;                /* bumped whenever a hotplug changes the table */
    uint32_t cur_mode;
    uint32_t outputs;                   /* connected outputs */
    uint32_t edid_len;                  /* the EDID of the first connected output, 0 when none was readable */
    uint8_t edid[512];
    struct nmx_edid_caps caps;          /* HDR and variable-refresh capability read from the EDID */
    uint32_t format;                    /* scan-out format: 0 = XRGB8888, 1 = XRGB2101010 (nmxfb_hdr=1 and a PQ/HLG display) */
    uint32_t hdr_on, vrr_on;            /* what is switched on at the connector now */
};
/* before the driver attaches: settings the bridge needs from the driver (scan-out buffers in contiguous VRAM) */
void nmx_fb_before_attach(void);
/* modes != 0: offer every mode of the connected outputs and let macOS switch between them; 0: the one preferred mode.
   Applies to the next nmx_fb_open. */
void nmx_fb_options(int modes);
int nmx_fb_open(void *dev, struct nmx_fb_info *out);
void nmx_fb_close(void *dev);
int nmx_fb_power(void *dev, int on);
/* gamma ramps from macOS to every lit CRTC's gamma LUT (nmx_fb_gamma.h expands them to the LUT's size). channels: 1 or 3
   ramps of 'count' entries of 'width' bits. ENOTSUP when a CRTC has no gamma LUT, EINVAL for an unusable table. */
int nmx_fb_set_gamma(void *dev, const void *data, uint32_t channels, uint32_t count, uint32_t width);
/* raise (1) or put back (0) the integrated GPU's minimum clock, `percent` of the way up its range; ENOTSUP where the
   driver has no such control (every GPU but Intel's i915) */
int nmx_fb_gpu_floor(void *dev, int raise, unsigned int percent);
/*
 * Independent displays (nmxfb_outputs=1): every lit output has its own scan-out buffer, described by its own nmx_fb_info
 * (modes, EDID and buffer of that output only), in a slot (nmx_fb_slots.h). nmx_fb_open_outputs lights the outputs and
 * returns how many slots are active (or a negative errno). When a hotplug adds an output its slot becomes ACTIVE; when one
 * goes away its slot becomes DRAINING and stays so, with its buffer, until the framebuffer is out of macOS and
 * nmx_fb_out_release frees it. The notifier (nmx_fb_set_notify) tells the kext to look again.
 */
void nmx_fb_output_options(int outputs);
int nmx_fb_open_outputs(void *dev);
/* NMX_SLOT_EMPTY / ACTIVE / DRAINING; fills *out for an active or draining slot */
int nmx_fb_out_state(void *dev, int slot, struct nmx_fb_info *out);
int nmx_fb_out_set_mode(void *dev, int slot, uint32_t id);
int nmx_fb_out_set_gamma(void *dev, int slot, const void *data, uint32_t channels, uint32_t count, uint32_t width);
int nmx_fb_out_release(void *dev, int slot);
/* temperature, load, clocks, voltage, power and fan of an AMD GPU, read through amdgpu's power management (no hwmon: the
   port has none). ENOTSUP for a GPU that is not driven by amdgpu or whose power management is not running. */
int nmx_telemetry(void *dev, struct nmx_sensors *out);
/*
 * HDR and variable refresh, by atomic commit (the DRM client's modeset path cannot set properties). nmx_fb_hdr_options(1)
 * makes the next open allocate XRGB2101010 buffers for displays that list PQ or HLG. slot < 0 addresses the shared buffer's
 * outputs. meta == NULL turns HDR metadata off. ENOTSUP when the connector has no such property or the format is 8 bit.
 */
void nmx_fb_hdr_options(int on);
/* HiDPI: with several modes (nmx_fb_options), offer scaled modes beside the real ones; the display engine scales the buffer */
void nmx_fb_hidpi_options(int on);
/* Intel: scan out a Tile4 copy of the linear buffer (nmxfb_tile=1); nmx_fb_tile_sync copies the linear buffer into it,
   ENOTSUP when this display has no tiled buffer */
void nmx_fb_tile_options(int on);
int nmx_fb_tile_sync(void *dev, uint32_t *bands);   /* copies only the 32-row bands that changed; *bands = how many */
int nmx_fb_set_hdr(void *dev, int slot, const struct nmx_hdr_meta *meta);
int nmx_fb_set_vrr(void *dev, int slot, int on);
/* the current state of an open bridge (after a hotplug); 0 on success */
int nmx_fb_refresh(void *dev, struct nmx_fb_info *out);
/* shows mode 'id' (of the current table generation) on every output that has it; ENOENT when the id is stale or out of
   range, ENOTSUP when several modes are not enabled */
int nmx_fb_set_mode(void *dev, uint32_t id);
/* fn(arg) runs when a hotplug changed the table or the connected outputs; fn must not block (it may run with locks held) */
void nmx_fb_set_notify(void *dev, void (*fn)(void *arg), void *arg);
#ifdef __cplusplus
}
#endif
#endif
