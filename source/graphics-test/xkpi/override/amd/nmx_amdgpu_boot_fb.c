/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * The boot framebuffer and the AMD driver's video memory.
 *
 * On a PC the firmware's framebuffer (GOP) sits at the start of the GPU's VRAM aperture, and on macOS it stays in
 * use after this driver attaches: the boot display (IONDRVFramebuffer) scans it out and WindowServer and the
 * verbose console write into it until the port's display bridge lights the outputs. Linux never meets this because
 * it evicts the firmware framebuffer driver before amdgpu starts. The driver reserves that region as the "pre-OS
 * buffer" from a size each chip's display registers report; gfx12 reports 0, so the GART table and the PSP's
 * command and fence buffers were placed at VRAM offset 0, under the console, and the text drawn there overwrote
 * them: PSP firmware loads failed with MMHUB page faults from the PSP, and the response buffer read back as pixels.
 *
 * The kext records the console framebuffer before the attach (nmx_boot_fb_note); this file turns it into the pre-OS
 * buffer size when the console lies inside this device's VRAM aperture, and keeps that reservation.
 */
#include "amdgpu.h"
#include "nmx_port.h"
#include "nmx_amdgpu.h"

/* the end of the boot framebuffer as a VRAM offset of this device, 1 MiB aligned; 0 when it is not in its aperture */
static uint64_t boot_fb_end(struct amdgpu_device *adev, uint64_t *start, uint64_t *size)
{
	uint64_t phys = 0, bar, len, end;

	*start = *size = 0;
	if (!nmx_boot_fb_range(&phys, size))
		return 0;
	bar = pci_resource_start(adev->pdev, 0);
	len = pci_resource_len(adev->pdev, 0);
	if (len == 0 || phys < bar || phys >= bar + len)
		return 0;
	*start = phys - bar;
	end = round_up(*start + *size, SZ_1M);
	return end > len ? len : end;
}

unsigned int nmx_amdgpu_boot_fb_size(struct amdgpu_device *adev, unsigned int hw_size)
{
	uint64_t start, size, end = boot_fb_end(adev, &start, &size);

	if (end == 0) {
		if (size)
			dev_info(adev->dev, "boot framebuffer is not in this device's VRAM aperture\n");
		return hw_size;
	}
	dev_info(adev->dev, "boot framebuffer at VRAM offset 0x%llx-0x%llx: the first %llu MiB of VRAM stay reserved for it\n",
		 start, start + size, end >> 20);
	return end > hw_size ? (unsigned int)end : hw_size;
}

void nmx_amdgpu_boot_fb_keep(struct amdgpu_device *adev)
{
	uint64_t start, size;

	if (boot_fb_end(adev, &start, &size) == 0 || adev->mman.stolen_vga_size == 0)
		return;
	adev->mman.keep_stolen_vga_memory = true;
	dev_info(adev->dev, "pre-OS buffer: %u + %u bytes at VRAM offset 0, kept\n",
		 (unsigned int)adev->mman.stolen_vga_size, (unsigned int)adev->mman.stolen_extended_size);   /* as printed before: the low 32 bits */
}
