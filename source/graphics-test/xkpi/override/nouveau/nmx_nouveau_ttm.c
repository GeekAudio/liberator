// SPDX-License-Identifier: MIT
/*
 * Copyright (c) NullMoth Systems
 *
 * Port-own TTM glue for the nouveau objects: it replaces nouveau_ttm.c (which carries a GPL-2.0 OR MIT identifier; the build refuses any
 * GPL-marked file) and supplies nouveau_ttm_init() and nouveau_ttm_fini().
 *
 * Written against the interfaces it connects, not copied: TTM's resource-manager and device calls (drm/ttm), the nouveau_mem.h allocator
 * entry points, and the field names of struct nouveau_drm (nouveau_drv.h). What it has to do is fixed by those interfaces: choose the
 * memory types the MMU offers for host memory and VRAM, bring up the TTM device, register a manager for VRAM and one for the GPU
 * address space ("GART", TTM_PL_TT), and undo it all in reverse order.
 *
 * Behaviour kept from the shared contract: Tesla and newer (every chip this port targets) use nouveau's own managers backed by
 * nouveau_mem; older chips use TTM's range manager; AGP is honoured if the PCI layer reports a bridge (none on this port).
 */
#include <linux/limits.h>

#include <drm/ttm/ttm_range_manager.h>
#include <drm/drm_cache.h>

/* nvkm/core/option.h (upstream, reached through nouveau_drv.h) narrows a size_t to int in a static inline */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wshorten-64-to-32"
#include "nouveau_drv.h"
#include "nouveau_gem.h"
#include "nouveau_mem.h"
#include "nouveau_ttm.h"
#pragma clang diagnostic pop

/* ---- the three resource managers: allocation goes through nouveau_mem, the common ops are shared ---- */

static void nmx_man_free(struct ttm_resource_manager *man, struct ttm_resource *res)
{
	nouveau_mem_del(man, res);
}

static bool nmx_man_intersects(struct ttm_resource_manager *man, struct ttm_resource *res,
			       const struct ttm_place *place, size_t size)
{
	return nouveau_mem_intersects(res, place, size);
}

static bool nmx_man_compatible(struct ttm_resource_manager *man, struct ttm_resource *res,
			       const struct ttm_place *place, size_t size)
{
	return nouveau_mem_compatible(res, place, size);
}

/* a nouveau_mem for this buffer's kind and compression, initialised as a TTM resource at `place` */
static int nmx_man_new_mem(struct ttm_buffer_object *bo, const struct ttm_place *place, struct ttm_resource **res)
{
	struct nouveau_bo *nvbo = nouveau_bo(bo);
	struct nouveau_drm *drm = nouveau_bdev(bo->bdev);
	int ret = nouveau_mem_new(drm, nvbo->kind, nvbo->comp, res);

	if (ret == 0)
		ttm_resource_init(bo, place, *res);
	return ret;
}

static int nmx_vram_alloc(struct ttm_resource_manager *man, struct ttm_buffer_object *bo,
			  const struct ttm_place *place, struct ttm_resource **res)
{
	struct nouveau_bo *nvbo = nouveau_bo(bo);
	struct nouveau_drm *drm = nouveau_bdev(bo->bdev);
	int ret;

	if (drm->client.device.info.ram_size == 0)
		return -ENOMEM;
	ret = nmx_man_new_mem(bo, place, res);
	if (ret)
		return ret;
	ret = nouveau_mem_vram(*res, nvbo->contig, nvbo->page);
	if (ret)
		nouveau_mem_del(man, *res);
	return ret;
}

/* Tesla and newer: the GPU address space is managed by the VMM, TTM only needs a placeholder start */
static int nmx_gart_alloc(struct ttm_resource_manager *man, struct ttm_buffer_object *bo,
			  const struct ttm_place *place, struct ttm_resource **res)
{
	int ret = nmx_man_new_mem(bo, place, res);

	if (ret == 0)
		(*res)->start = 0;
	return ret;
}

/* before Tesla, without AGP: the GPU's page tables are filled from a VMM range taken here */
static int nmx_nv04_gart_alloc(struct ttm_resource_manager *man, struct ttm_buffer_object *bo,
			       const struct ttm_place *place, struct ttm_resource **res)
{
	struct nouveau_drm *drm = nouveau_bdev(bo->bdev);
	struct nouveau_mem *mem;
	int ret = nmx_man_new_mem(bo, place, res);

	if (ret)
		return ret;
	mem = nouveau_mem(*res);
	ret = nvif_vmm_get(&drm->client.vmm.vmm, PTES, false, 12, 0, (u64)(*res)->size, &mem->vma[0]);
	if (ret) {
		nouveau_mem_del(man, *res);
		return ret;
	}
	(*res)->start = mem->vma[0].addr >> PAGE_SHIFT;
	return 0;
}

#define NMX_MANAGER(name, alloc_fn)					\
	const struct ttm_resource_manager_func name = {			\
		.alloc = alloc_fn,					\
		.free = nmx_man_free,					\
		.intersects = nmx_man_intersects,			\
		.compatible = nmx_man_compatible,			\
	}
NMX_MANAGER(nouveau_vram_manager, nmx_vram_alloc);
NMX_MANAGER(nouveau_gart_manager, nmx_gart_alloc);
NMX_MANAGER(nv04_gart_manager, nmx_nv04_gart_alloc);

/* ---- setup and teardown of one memory region ---- */

static bool nmx_tesla_or_newer(struct nouveau_drm *drm)
{
	return drm->client.device.info.family >= NV_DEVICE_INFO_V0_TESLA;
}

/* register a nouveau-backed manager for `place` covering `pages` pages */
static int nmx_man_register(struct nouveau_drm *drm, unsigned int place, const struct ttm_resource_manager_func *func,
			    bool use_tt, unsigned long pages)
{
	struct ttm_resource_manager *man = kzalloc(sizeof(*man), GFP_KERNEL);

	if (!man)
		return -ENOMEM;
	man->func = func;
	man->use_tt = use_tt;
	ttm_resource_manager_init(man, &drm->ttm.bdev, pages);
	ttm_set_driver_manager(&drm->ttm.bdev, (int)place, man);
	ttm_resource_manager_set_used(man, true);
	return 0;
}

/* the reverse: stop using it, evict what is in it, drop it */
static void nmx_man_unregister(struct nouveau_drm *drm, unsigned int place)
{
	struct ttm_resource_manager *man = ttm_manager_type(&drm->ttm.bdev, (int)place);

	ttm_resource_manager_set_used(man, false);
	ttm_resource_manager_evict_all(&drm->ttm.bdev, man);
	ttm_resource_manager_cleanup(man);
	ttm_set_driver_manager(&drm->ttm.bdev, (int)place, NULL);
	kfree(man);
}

/* the MMU memory types for host memory, coherent and not, plain or with a kind; stored by the `kind` slot */
static int nmx_pick_host_types(struct nouveau_drm *drm, u8 kind)
{
	struct nvif_mmu *mmu = &drm->client.mmu;
	int coherent = nvif_mmu_type(mmu, NVIF_MEM_HOST | NVIF_MEM_MAPPABLE | kind | NVIF_MEM_COHERENT);
	int plain;

	if (coherent < 0)
		return -ENOSYS;
	plain = nvif_mmu_type(mmu, NVIF_MEM_HOST | NVIF_MEM_MAPPABLE | kind);
	if (plain < 0)
		return -ENOSYS;
	drm->ttm.type_host[!!kind] = coherent;
	drm->ttm.type_ncoh[!!kind] = plain;
	return 0;
}

static int nmx_vram_up(struct nouveau_drm *drm)
{
	unsigned long pages = drm->gem.vram_available >> PAGE_SHIFT;

	if (nmx_tesla_or_newer(drm))
		return nmx_man_register(drm, TTM_PL_VRAM, &nouveau_vram_manager, false, pages);
	return ttm_range_man_init(&drm->ttm.bdev, TTM_PL_VRAM, false, pages);
}

static void nmx_vram_down(struct nouveau_drm *drm)
{
	if (nmx_tesla_or_newer(drm))
		nmx_man_unregister(drm, TTM_PL_VRAM);
	else
		ttm_range_man_fini(&drm->ttm.bdev, TTM_PL_VRAM);
}

static int nmx_gart_up(struct nouveau_drm *drm)
{
	unsigned long pages = drm->gem.gart_available >> PAGE_SHIFT;

	if (nmx_tesla_or_newer(drm))
		return nmx_man_register(drm, TTM_PL_TT, &nouveau_gart_manager, true, pages);
	if (drm->agp.bridge)
		return ttm_range_man_init(&drm->ttm.bdev, TTM_PL_TT, true, pages);
	return nmx_man_register(drm, TTM_PL_TT, &nv04_gart_manager, true, pages);
}

static void nmx_gart_down(struct nouveau_drm *drm)
{
	if (!nmx_tesla_or_newer(drm) && drm->agp.bridge)
		ttm_range_man_fini(&drm->ttm.bdev, TTM_PL_TT);
	else
		nmx_man_unregister(drm, TTM_PL_TT);
}

/* ---- the two entry points nouveau_drm.c calls ---- */

int nouveau_ttm_init(struct nouveau_drm *drm)
{
	struct nvkm_device *device = nvxx_device(drm);
	struct nvkm_pci *pci = device->pci;
	struct drm_device *dev = drm->dev;
	const bool tesla = nmx_tesla_or_newer(drm);
	int ret;

	ret = nmx_pick_host_types(drm, 0);
	if (ret)
		return ret;
	/* tiled ("kind") host types exist from Tesla on, except on the NV50 itself */
	if (tesla && drm->client.device.info.chipset != 0x50) {
		ret = nmx_pick_host_types(drm, NVIF_MEM_KIND);
		if (ret)
			return ret;
	}
	drm->ttm.type_vram = -1;
	if (tesla && drm->client.device.info.platform != NV_DEVICE_INFO_V0_SOC) {
		int t = nvif_mmu_type(&drm->client.mmu, NVIF_MEM_VRAM | NVIF_MEM_MAPPABLE | NVIF_MEM_KIND | NVIF_MEM_COMP | NVIF_MEM_DISP);

		if (t < 0)
			return -ENOSYS;
		drm->ttm.type_vram = t;
	}

	if (pci && pci->agp.bridge) {
		drm->agp.bridge = pci->agp.bridge;
		drm->agp.base = (u32)pci->agp.base;   /* an AGP aperture is 32-bit */
		drm->agp.size = (u32)pci->agp.size;
		drm->agp.cma = pci->agp.cma;
	}

	/* the address-space argument is NULL on this layer (no anonymous inode), as the drm-kmod ports of the other drivers pass it */
	ret = ttm_device_init(&drm->ttm.bdev, &nouveau_bo_driver, dev->dev, NULL, dev->vma_offset_manager,
			      drm_need_swiotlb(drm->client.mmu.dmabits), drm->client.mmu.dmabits <= 32);
	if (ret) {
		NV_ERROR(drm, "error initialising bo driver, %d\n", ret);
		return ret;
	}

	drm->gem.vram_available = drm->client.device.info.ram_user;
	arch_io_reserve_memtype_wc(device->func->resource_addr(device, 1), device->func->resource_size(device, 1));
	ret = nmx_vram_up(drm);
	if (ret) {
		NV_ERROR(drm, "VRAM mm init failed, %d\n", ret);
		return ret;
	}
	drm->ttm.mtrr = arch_phys_wc_add(device->func->resource_addr(device, 1), device->func->resource_size(device, 1));

	drm->gem.gart_available = drm->agp.bridge ? drm->agp.size : drm->client.vmm.vmm.limit;
	ret = nmx_gart_up(drm);
	if (ret) {
		NV_ERROR(drm, "GART mm init failed, %d\n", ret);
		return ret;
	}

	mutex_init(&drm->ttm.io_reserve_mutex);
	INIT_LIST_HEAD(&drm->ttm.io_reserve_lru);
	NV_INFO(drm, "VRAM: %d MiB\n", (u32)(drm->gem.vram_available >> 20));
	NV_INFO(drm, "GART: %d MiB\n", (u32)(drm->gem.gart_available >> 20));
	return 0;
}

void nouveau_ttm_fini(struct nouveau_drm *drm)
{
	struct nvkm_device *device = nvxx_device(drm);

	nmx_vram_down(drm);
	nmx_gart_down(drm);
	ttm_device_fini(&drm->ttm.bdev);
	arch_phys_wc_del(drm->ttm.mtrr);
	drm->ttm.mtrr = 0;
	arch_io_free_memtype_wc(device->func->resource_addr(device, 1), device->func->resource_size(device, 1));
}
