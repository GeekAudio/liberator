# NMXGPU display path

What the AMD and Intel kernel driver gives macOS for the screen, and the interfaces other components (the hybrid-laptop
present path, the app's diagnostics) may rely on. Sources: `xkpi/override/src/nmx_fb_bridge.c` (DRM side),
`xkpi/xnu/nmx_fb.cpp` (IOKit side), `xkpi/bsdcompat/include/nmx_port.h` and `nmx_fb_modes.h` (the shared types).

## How a screen is lit

1. The GPU's driver attaches (amdgpu, i915 or xe) and probes its connectors.
2. The bridge opens an in-kernel DRM client, the mechanism Linux's own framebuffer console uses. It picks each connected
   output's preferred mode, allocates **one XRGB8888 scan-out buffer** in contiguous GPU-visible memory, points every lit
   CRTC at it and commits. Smaller outputs show the top-left of the buffer (mirrored), as fbdev does.
3. The kext publishes `NMXGPUFB`, an `IOFramebuffer` whose VRAM is exactly that buffer. WindowServer draws into it and
   the display engine scans it out: there is no copy.
4. Display sleep and wake (`kIOPowerAttribute`) turn the outputs off and on with the same buffer. Unloading blanks them.

## Modes, EDID, hotplug (opt-in: boot argument `nmxfb_modes=1`, or the GPU property `nullmoth-fb-modes`)

Off (the default) macOS is offered the one lit mode, as before. On:

- the buffer holds the largest width and height any connected output offers (up to 7680x4320; if that allocation fails the
  bridge says so and falls back to the one mode);
- macOS is offered every progressive mode of the connected outputs that fits the buffer, largest first, de-duplicated by
  size and frame rate (reduced blanking wins), at most 48; the output's preferred mode is the default (`nmx_fb_modes.h`);
- `setDisplayMode` switches every output that has a mode of that size; an output without it keeps its own mode;
- the first connected output's EDID is served through `getDDCBlock` (blocks numbered from one) so macOS can name the
  display and find its colour profile;
- a hotplug re-probes, re-lights the outputs, and, if the set of modes or the default changed, bumps the table
  generation and fires the framebuffer's connect interrupt so WindowServer asks for the modes again.

Backlight is separate: the kext exposes the driver's backlight device through the GPU's properties
(`nullmoth-backlight-probe`, `nullmoth-backlight-level`, `nullmoth-backlight-max`), which the app sets.

## Independent outputs, gamma (opt-in: `nmxfb_outputs=1`, `nmxfb_gamma=1`)

With independent outputs the bridge gives every lit output its own buffer in a slot (`nmx_fb_slots.h`, up to four). A
monitor that stays plugged in keeps its slot; a new one takes the lowest empty slot; an unplugged one's slot drains and its
buffer is freed only when the kext calls `nmx_fb_out_release`, after the output's framebuffer has been terminated. The
kext's manager (`xnu/nmx_fb.cpp`) keeps one `NMXGPUFB` per active slot. Each framebuffer's mode table, EDID and gamma are
its own output's. Gamma ramps from macOS are stretched to the CRTC LUT size (`nmx_fb_gamma.h`).

```c
void nmx_fb_output_options(int outputs);
int  nmx_fb_open_outputs(void *dev);                  /* active slots, or a negative errno */
int  nmx_fb_out_state(void *dev, int slot, struct nmx_fb_info *out);   /* NMX_SLOT_EMPTY / ACTIVE / DRAINING */
int  nmx_fb_out_set_mode(void *dev, int slot, uint32_t id);
int  nmx_fb_out_set_gamma(void *dev, int slot, const void *data, uint32_t channels, uint32_t count, uint32_t width);
int  nmx_fb_out_release(void *dev, int slot);
int  nmx_fb_set_gamma(void *dev, const void *data, uint32_t channels, uint32_t count, uint32_t width);   /* shared buffer */
```

For the hybrid present path this is the better target: one buffer per panel, each with its own EDID and mode list.

## The interface (C, `nmx_port.h`)

```c
struct nmx_fb_info {
    int ok;
    uint32_t width, height, pitch;   /* the BUFFER: XRGB8888, 'pitch' bytes per row */
    uint64_t phys, size;             /* its physical range: one contiguous run, through the GPU aperture */
    uint64_t kva;                    /* its kernel mapping (the CPU view of the GPU aperture) */
    uint32_t pclk_khz, htotal, vtotal, hsync_start, hsync_end, vsync_start, vsync_end;   /* the current mode's timing */
    struct nmx_fb_modes modes;       /* the table (nmx_fb_modes.h); ids are 1-based positions */
    uint32_t generation;             /* bumped when a hotplug changes the table */
    uint32_t cur_mode;               /* id of the mode on the outputs */
    uint32_t outputs;                /* connected outputs */
    uint32_t edid_len;               /* 0, or 128 per block; edid[] holds the first connected output's */
    uint8_t edid[512];
};
void nmx_fb_before_attach(void);                      /* before the driver attaches */
void nmx_fb_options(int modes);                       /* several modes on/off, for the next open */
int  nmx_fb_open(void *dev, struct nmx_fb_info *out); /* lights the outputs; 0 or an errno, the reason is logged */
int  nmx_fb_refresh(void *dev, struct nmx_fb_info *out);
int  nmx_fb_set_mode(void *dev, uint32_t id);         /* ENOENT: stale id; ENOTSUP: several modes are off */
void nmx_fb_set_notify(void *dev, void (*fn)(void *), void *arg);   /* fn must not block */
int  nmx_fb_power(void *dev, int on);
void nmx_fb_close(void *dev);
```

`dev` is the handle `nmx_port_attach` returned for the PCI function. From IOKit, `nmx_fb_publish(gpu, dev)` /
`nmx_fb_unpublish(...)` (nmx_fb.cpp) wrap open and close and register the framebuffer under the GPU's service.

### Presenting frames rendered elsewhere (hybrid laptops)

The scan-out buffer is the only surface the iGPU shows. A component that renders on another GPU presents on the panel by
writing XRGB8888 rows into `kva` (or `phys`, with a DMA engine) at `pitch` bytes per row, over `modes.m[cur_mode - 1]`'s
width and height, and must not resize it: the range is fixed for the framebuffer's lifetime. If it owns the frames, it
should not also let WindowServer draw into `NMXGPUFB` (publish the framebuffer only on the GPU WindowServer composes on,
or keep it as the present target and nothing else). The mode table and EDID give it the panel's native size and timing;
`nmx_fb_set_notify` tells it when they change.

## What is proven offline, and what needs a screen

Proven on the host (`tools/test_fb_modes.py`): the mode table (refresh rate, de-duplication, order, default, change
detection), the DRM-side collection run against stub connectors (disconnected outputs, EDID choice, interlaced and
oversized modes, vscan and doublescan), and the IOKit answers checked in source; the DRM and IOKit files compile against
the macOS 15 kernel headers. Not provable without a screen: that WindowServer accepts the table, that a mode switch
commits on a given panel, and that the connect interrupt re-reads the modes. Those stay behind the switch above.
