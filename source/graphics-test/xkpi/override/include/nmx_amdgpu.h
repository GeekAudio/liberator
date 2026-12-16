/* The port's additions to the AMD driver (override/amd/nmx_amdgpu_boot_fb.c), used by the forked amdgpu sources. */
#ifndef NMX_AMDGPU_H
#define NMX_AMDGPU_H

struct amdgpu_device;

/*
 * The pre-OS framebuffer size for a chip whose display registers do not report it: the end of the boot framebuffer
 * in this device's VRAM aperture, rounded up to 1 MiB, when the kext found the console there; otherwise hw_size.
 * Called from the chip's get_vbios_fb_size, inside amdgpu_gmc_get_vbios_allocations.
 */
unsigned int nmx_amdgpu_boot_fb_size(struct amdgpu_device *adev, unsigned int hw_size);

/* after amdgpu_gmc_get_vbios_allocations: the reservation made for the boot framebuffer is kept for the device's life */
void nmx_amdgpu_boot_fb_keep(struct amdgpu_device *adev);

#endif
