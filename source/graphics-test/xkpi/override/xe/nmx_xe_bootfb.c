// SPDX-License-Identifier: MIT
/*
 * The firmware's screen through a render-only xe attach (nmx_xe_next_attach_render_only, Meteor/Arrow/Lunar Lake below
 * the deliberate handover). Written for the port.
 *
 * With its display code off, xe has nothing that reserves the GGTT range the firmware's plane is scanning out of, and
 * xe_ggtt_init() then points every unreserved GGTT entry at its scratch page (6.14 xe_ggtt.c, xe_ggtt_initial_clear:
 * "Display may have allocated inside ggtt, so be careful with clearing here"). The plane keeps scanning the same GGTT
 * addresses, which now read the scratch page: the screen the firmware lit would go to the scratch page's contents.
 * With display on, xe's initial-plane code reserves that range itself; this file does the same with display off.
 *
 * Before that clear (fork_xe_mtl.py places the call), each enabled plane 1 of pipes A-D has its surface reserved as a
 * balloon node, so its GGTT entries stay exactly as the firmware wrote them. Nothing is written to the display engine.
 * Register layout as NMIntelFB (display 12-20): plane 1 of pipe P at 0x70180 + P*0x1000 (PLANE_CTL, enable bit 31),
 * +0x08 PLANE_STRIDE (64-byte units for a linear surface), +0x10 PLANE_SIZE (height-1 in 31:16), +0x1C PLANE_SURF
 * (GGTT offset, 4 KiB aligned) - Linux i915 display skl_universal_plane_regs.h (MIT).
 */
#include <linux/sizes.h>

#include "xe_bo.h"		/* XE_PAGE_SIZE */
#include "xe_device.h"
#include "xe_ggtt.h"
#include "xe_mmio.h"
#include "xe_wopcm.h"

int nmx_xe_keep_boot_scanout;	/* set around one attach by nmx_xe_set_render_only (nmx_xe_module.c) */

#define NMX_PLANE_CTL(p)	XE_REG(0x70180 + (p) * 0x1000)
#define NMX_PLANE_STRIDE(p)	XE_REG(0x70188 + (p) * 0x1000)
#define NMX_PLANE_SIZE(p)	XE_REG(0x70190 + (p) * 0x1000)
#define NMX_PLANE_SURF(p)	XE_REG(0x7019C + (p) * 0x1000)
#define NMX_PLANE_ENABLE	BIT(31)
#define NMX_PIPES		4	/* display 14 and 20 have pipes A-D */
/* the largest plane the firmware is expected to light: 8K at 4 bytes a pixel; a larger reading is not a surface */
#define NMX_MAX_SCANOUT		((u64)7680 * 4320 * 4)

void nmx_xe_reserve_boot_scanout(struct xe_ggtt *ggtt)
{
	struct xe_tile *tile = ggtt->tile;
	struct xe_device *xe = tile_to_xe(tile);
	const u64 mm_start = xe_wopcm_size(xe);	/* GGTT below this is outside xe's allocator and never cleared */
	int p;

	if (!nmx_xe_keep_boot_scanout || IS_DGFX(xe) || tile->id != 0)
		return;

	for (p = 0; p < NMX_PIPES; p++) {
		u32 ctl = xe_mmio_read32(&tile->mmio, NMX_PLANE_CTL(p));
		u32 stride, size, surf;
		u64 start, end, len;
		struct xe_ggtt_node *node;

		if (!(ctl & NMX_PLANE_ENABLE))
			continue;
		stride = (xe_mmio_read32(&tile->mmio, NMX_PLANE_STRIDE(p)) & 0x7ff) * 64;
		size = xe_mmio_read32(&tile->mmio, NMX_PLANE_SIZE(p));
		surf = xe_mmio_read32(&tile->mmio, NMX_PLANE_SURF(p)) & ~0xfffu;
		len = (u64)stride * (((size >> 16) & 0xffff) + 1);
		if (len == 0 || len > NMX_MAX_SCANOUT) {
			drm_info(&xe->drm, "nmx: pipe %c plane is on but reads %llu bytes (ctl %#x stride %u size %#x); "
				 "not reserved, its screen may not survive\n", 'A' + p, len, ctl, stride, size);
			continue;
		}
		start = max_t(u64, surf, mm_start);
		end = ALIGN((u64)surf + len, (u64)XE_PAGE_SIZE);
		if (end <= start)
			continue;	/* wholly below the allocator: xe never touches it */
		if (end > ggtt->size) {
			drm_info(&xe->drm, "nmx: pipe %c surface %#x+%llu runs past the GGTT (%llu); not reserved\n",
				 'A' + p, surf, len, ggtt->size);
			continue;
		}
		node = xe_ggtt_node_init(ggtt);
		if (IS_ERR(node)) {
			drm_info(&xe->drm, "nmx: pipe %c: no GGTT node (%ld); the firmware's screen may not survive\n",
				 'A' + p, PTR_ERR(node));
			continue;
		}
		if (xe_ggtt_node_insert_balloon(node, start, end)) {
			xe_ggtt_node_fini(node);
			continue;	/* xe_ggtt_node_insert_balloon has already warned with the range */
		}
		/* never released: the firmware's surface stays mapped until the next boot or a level-3 handover */
		drm_info(&xe->drm, "nmx: kept the firmware's scanout on pipe %c mapped: GGTT %#llx-%#llx\n",
			 'A' + p, start, end);
	}
}
