/*
 * Intel integrated GPUs Apple's own drivers match. See nmx_intel_native.h.
 */
#include "nmx_intel_native.h"

/*
 * macOS 26.7.1, /System/Library/Extensions: the IOPCIPrimaryMatch ids of AppleIntelKBLGraphics(Framebuffer),
 * AppleIntelCFLGraphicsFramebuffer, AppleIntelICLGraphics and AppleIntelICLLPGraphicsFramebuffer. The placeholder
 * ids 0xFF02 and 0xFF05 those lists carry are not real devices and are left out.
 */
static const uint16_t apple_intel_ids[] = {
    /* Kaby Lake, Amber Lake, Whiskey Lake (AppleIntelKBLGraphics) */
    0x5912, 0x5916, 0x591B, 0x591C, 0x591E, 0x5923, 0x5926, 0x5927, 0x87C0,
    /* Coffee Lake and Comet Lake (AppleIntelCFLGraphicsFramebuffer, also listed by the KBL driver) */
    0x3E91, 0x3E92, 0x3E98, 0x3E9B, 0x3EA5, 0x3EA6, 0x9B41, 0x9BC4, 0x9BC5, 0x9BC8, 0x9BCA, 0x9BCC,
    /* Ice Lake (AppleIntelICLGraphics, AppleIntelICLLPGraphicsFramebuffer) */
    0x8A50, 0x8A51, 0x8A52, 0x8A53, 0x8A5A, 0x8A5B, 0x8A5C, 0x8A5D, 0x8A70, 0x8A71,
};

bool nmx_intel_apple_native(uint16_t device)
{
    unsigned i;

    for (i = 0; i < sizeof(apple_intel_ids) / sizeof(apple_intel_ids[0]); i++)
        if (apple_intel_ids[i] == device)
            return true;
    return false;
}

/*
 * A GPU whose own id Apple matches is Apple's. A GPU whose own id Apple does not match but whose registry id it does
 * has been spoofed by the bootloader (a Tiger Lake or Alder Lake part shown as Ice Lake to borrow its framebuffer):
 * Apple's accelerator then matches silicon it has no SKU for and panics ("Failed to map Device ID to GPU SKU"), so
 * that case is reported separately, and NMXGPU does not step aside for a driver that cannot run.
 */
enum nmx_intel_owner nmx_intel_who(uint16_t config_id, uint16_t registry_id)
{
    if (nmx_intel_apple_native(config_id))
        return NMX_INTEL_APPLE;
    if (registry_id != 0 && registry_id != config_id && nmx_intel_apple_native(registry_id))
        return NMX_INTEL_SPOOFED;
    return NMX_INTEL_OURS;
}

int nmx_intel_probe_action(uint16_t config_id, uint16_t registry_id, int force_native)
{
    switch (nmx_intel_who(config_id, registry_id)) {
    case NMX_INTEL_APPLE:
        return force_native ? 0 : 1;
    case NMX_INTEL_SPOOFED:
        return 2;
    default:
        return 0;
    }
}
