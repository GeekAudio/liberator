/*
 * Which Intel integrated GPUs macOS drives itself. Apple ships a graphics driver and Metal for Skylake-era through
 * Ice Lake parts (Kaby Lake, Coffee Lake, Comet Lake, Ice Lake); NMXGPU leaves those to it, as it does Apple's AMD cards:
 * the display, Metal and power management already work there, and two drivers on one device is how a working GPU stops
 * working. Everything newer (Tiger Lake on) has no Apple driver and is NMXGPU's when the user opted in.
 */
#ifndef NMX_INTEL_NATIVE_H
#define NMX_INTEL_NATIVE_H

#ifdef _KERNEL
#include <linux/types.h>
#else
#include <stdbool.h>
#include <stdint.h>
#endif

enum nmx_intel_owner {
    NMX_INTEL_OURS = 0,         /* no Apple driver matches this GPU: NMXGPU may take it */
    NMX_INTEL_APPLE,            /* the GPU's own id is one Apple's driver matches: leave it */
    NMX_INTEL_SPOOFED,          /* the bootloader reports an Apple id for silicon Apple has no driver for */
};

#ifdef __cplusplus
extern "C" {
#endif
bool nmx_intel_apple_native(uint16_t device);
/* config_id: the id read from PCI config space; registry_id: the "device-id" property (0 when absent or unchanged) */
enum nmx_intel_owner nmx_intel_who(uint16_t config_id, uint16_t registry_id);
/* what probe() does with an opted-in Intel GPU: 0 take it, 1 leave it to Apple's driver, 2 take it and warn that the
   bootloader's device-id override lets Apple's driver match too. force_native is the boot argument nmxintel_native. */
int nmx_intel_probe_action(uint16_t config_id, uint16_t registry_id, int force_native);
#ifdef __cplusplus
}
#endif

#endif
