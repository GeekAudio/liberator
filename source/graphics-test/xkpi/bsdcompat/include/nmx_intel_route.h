/* SPDX-License-Identifier: MIT */
/*
 * Which Intel driver of this kext takes a Meteor Lake / Arrow Lake iGPU, and which xe attaches run render-only.
 *
 * i915 and xe from Linux 6.14 both list the Meteor Lake and Arrow Lake ids (i915_pci.c and xe_pci.c, INTEL_MTL_IDS /
 * INTEL_ARL_IDS). Until now i915 took them only because it registers before xe and the first driver whose table
 * matches wins (nmx_bus.c device_probe_and_attach). That rule is now explicit: i915 keeps them by default, exactly as
 * before, and the boot argument nmxintelxe=1 gives them to xe instead. Lunar Lake was already xe's alone.
 *
 * The ids are Linux 6.14 include/drm/intel/pciids.h INTEL_MTL_IDS, INTEL_ARL_IDS and INTEL_LNL_IDS;
 * tools/test_intel_route.py checks this list, the xe force_probe string and pciids.h against each other.
 */
#ifndef NMX_INTEL_ROUTE_H
#define NMX_INTEL_ROUTE_H

/* Meteor Lake (7D40 7D45 7D55 7D60 7DD5) and Arrow Lake H/U/S (7D51 7DD1 7D41 7D67 B640): Xe_LPG, GMD_ID 12.70-12.74 */
static inline int nmx_intel_is_mtl_arl(unsigned int dev)
{
	switch (dev) {
	case 0x7D40: case 0x7D45: case 0x7D55: case 0x7D60: case 0x7DD5:
	case 0x7D51: case 0x7DD1: case 0x7D41: case 0x7D67: case 0xB640:
		return 1;
	default:
		return 0;
	}
}

/* Lunar Lake (6420 64A0 64B0): Xe2_LPG, GMD_ID 20.04 */
static inline int nmx_intel_is_lnl(unsigned int dev)
{
	return dev == 0x6420 || dev == 0x64A0 || dev == 0x64B0;
}

#ifdef __cplusplus
extern "C" {
#endif
/*
 * 1: Meteor/Arrow Lake go to xe. Defined in linux_pci.c (0, i915 keeps them); NMXGPU's nmx_kext.cpp sets it from the
 * boot argument nmxintelxe before each attach. NMXNPU links linux_pci.c without nmx_kext.cpp, so it stays 0 there.
 */
extern int nmx_intel_xe_mtl;
/* linux_pci.c: the next pci_driver registered is xe's (set around xe_register_pci_driver by nmx_xe_module.c) */
void nmx_pci_mark_next_driver_xe(int on);
/* linux_pci.c: the next xe attach starts with its display code off and keeps the firmware's scanout mapped. It calls
   the hook xe sets as it registers (nmx_xe_module.c), since xe's folded object exports nothing. */
void nmx_xe_next_attach_render_only(int on);
extern void (*nmx_xe_render_only_hook)(int on);
#ifdef __cplusplus
}
#endif

#endif /* NMX_INTEL_ROUTE_H */
