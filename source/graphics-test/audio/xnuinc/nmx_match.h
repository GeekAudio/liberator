/*
 * Which HD Audio controllers NMXAudio takes, as a pure function so the kext and a host test run the same code
 * (tests/test_nmx_match.c).
 *
 * macOS 26 has no HD Audio driver, so NMXAudio is the only driver for a controller nothing else drives. But the
 * personality matches every PCI audio function, and a machine whose internal audio already works through a codec stack
 * of its own (a patched AppleALC with SimpleHDA, an I2C smart-amplifier driver) lost its speakers when NMXAudio took
 * the controller too: the NVIDIA HDMI and DisplayPort function is the one NMXAudio exists for, and an onboard controller
 * is left alone when the user has switched another codec stack on (alcid or alcverbs on the boot line) or said so for
 * that controller (nmx-audio=0). A layout-id alone does not decline: with AppleHDA gone, nothing else reads it.
 */
#ifndef NMX_MATCH_H
#define NMX_MATCH_H

#define NMX_PCI_VENDOR_NVIDIA 0x10de

typedef struct {
    unsigned vendor;          /* PCI vendor of the controller */
    int has_layout_id;        /* the controller carries layout-id or alc-layout-id; informational: on macOS 26 nothing else reads it */
    int has_alc_bootarg;      /* alcid= or alcverbs= is on the boot line: the same stacks' own switches */
    int bootarg_mode;         /* nmxaudio= : -1 absent, 0 off, 1 every controller, 2 NVIDIA HDMI/DP only */
    int property_mode;        /* the controller's own nmx-audio property: -1 absent, 0 leave it alone, 1 take it */
} nmx_match_in;

/* 1 to take the controller. *why names the reason either way, for the log. */
static inline int nmx_match_decide(const nmx_match_in *in, const char **why)
{
    const char *dummy;
    if (why == (const char **)0)
        why = &dummy;
    if (in->bootarg_mode == 0) { *why = "nmxaudio=0"; return 0; }
    if (in->property_mode == 0) { *why = "this controller has nmx-audio=0"; return 0; }
    if (in->property_mode == 1) { *why = "this controller has nmx-audio=1"; return 1; }
    if (in->vendor == NMX_PCI_VENDOR_NVIDIA) { *why = "NVIDIA HDMI/DP audio"; return 1; }
    if (in->bootarg_mode == 1) { *why = "nmxaudio=1"; return 1; }
    if (in->bootarg_mode == 2) { *why = "nmxaudio=2 (NVIDIA HDMI/DP only)"; return 0; }
    if (in->has_alc_bootarg) { *why = "another codec stack is switched on (alcid/alcverbs)"; return 0; }
    *why = "onboard controller no other stack is switched on for";
    return 1;
}

#endif
