/*
 * lkpi_dma.c
 * RTW89 for macOS
 *
 * The DMA arena and the dma_* API.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

#define CHUNK_BYTES (1u << 20)

#define MAX_CHUNKS 32
#define MAX_COHERENT 128
#define MAX_BOUNCE 1024

static const u32 class_bytes[] = { 256, 512, 1024, 2048, 4096, 8192, 16384 };
#define NCLASSES ((unsigned)(sizeof(class_bytes) / sizeof(class_bytes[0])))

struct chunk {
	u64 bridge_handle;
	dma_addr_t iova;
	unsigned char *va;
	u32 len;
	u32 slot_bytes;
	u32 nslots;
	u32 *freelist;
	u32 nfree;
	unsigned cls;
	int used;
};

static struct chunk chunks[MAX_CHUNKS];
static unsigned chunk_count;
static const unsigned char *arena_lo, *arena_hi;
static struct lkpi_lock arena_lock;
static int arena_ready;
static u64 arena_bytes;
static unsigned arena_blocks;
static unsigned arena_bounces;
static unsigned arena_full_refusals;

struct coherent {
	void *va;
	dma_addr_t iova;
	size_t size;
	u64 bridge_handle;
};
static struct coherent coherents[MAX_COHERENT];

struct bounce {
	dma_addr_t iova;
	void *orig;
	void *shadow;
	u64 arena_handle;
	size_t size;
	int dir;
};
static struct bounce bounces[MAX_BOUNCE];

static void arena_ensure(void)
{
	if (__atomic_load_n(&arena_ready, __ATOMIC_ACQUIRE))
		return;
	arena_lock.name = "dma_arena";
	__atomic_store_n(&arena_ready, 1, __ATOMIC_RELEASE);
}

#define H_MAKE(cls, ci, slot) (((u64)(cls) << 48) | ((u64)(ci) << 24) | (u64)(slot))
#define H_CLASS(h) ((unsigned)((h) >> 48))
#define H_CHUNK(h) ((unsigned)(((h) >> 24) & 0xffffffu))
#define H_SLOT(h) ((u32)((h) & 0xffffffu))

static int chunk_new(unsigned cls)
{
	u64 handle = 0, got = 0;
	dma_addr_t iova = 0;
	void *va = NULL;
	int32_t kr;
	struct chunk *c;
	unsigned ci;

	if (chunk_count >= MAX_CHUNKS) {
		arena_full_refusals++;
		return -1;
	}
	ci = chunk_count;
	kr = lkpi_host_dma_alloc(CHUNK_BYTES, &handle, &iova, &va, &got);
	if (kr != 0 || !va || got < class_bytes[cls]) {

		printk(KERN_ERR "dma: arena chunk %u (class %u) refused by the bridge: %s\n", ci, cls,
		       lkpi_host_kr_str(kr));
		arena_full_refusals++;
		return -1;
	}
	c = &chunks[ci];
	c->bridge_handle = handle;
	c->iova = (dma_addr_t)iova;
	c->va = (unsigned char *)va;
	c->len = (u32)(got < CHUNK_BYTES ? got : CHUNK_BYTES);
	c->slot_bytes = class_bytes[cls];
	c->nslots = c->len / c->slot_bytes;
	c->cls = cls;
	c->freelist = (u32 *)kmalloc(sizeof(u32) * c->nslots, GFP_KERNEL);
	if (!c->freelist) {
		lkpi_host_dma_free(handle);
		memset(c, 0, sizeof(*c));
		return -1;
	}
	for (u32 i = 0; i < c->nslots; i++)
		c->freelist[i] = c->nslots - 1 - i;
	c->nfree = c->nslots;
	c->used = 1;
	chunk_count = ci + 1;
	arena_bytes += c->len;
	if (!arena_lo || c->va < arena_lo)
		arena_lo = c->va;
	if (!arena_hi || c->va + c->len > arena_hi)
		arena_hi = c->va + c->len;
	printk(KERN_DEBUG "dma: arena chunk %u class %u (%u B slots, %u slots) iova 0x%llx\n", ci, cls, c->slot_bytes,
	       c->nslots, (unsigned long long)c->iova);
	return (int)ci;
}

void *lkpi_arena_alloc(size_t n, u64 *handle, dma_addr_t *iova)
{
	unsigned cls;
	void *ret = NULL;

	if (n == 0 || n > class_bytes[NCLASSES - 1])
		return NULL;
	for (cls = 0; cls < NCLASSES; cls++)
		if (n <= class_bytes[cls])
			break;
	arena_ensure();
	lkpi_lock(&arena_lock);
	for (unsigned ci = 0; ci < chunk_count; ci++) {
		struct chunk *c = &chunks[ci];

		if (!c->used || c->cls != cls || c->nfree == 0)
			continue;
		{
			u32 slot = c->freelist[--c->nfree];

			ret = c->va + (size_t)slot * c->slot_bytes;
			if (handle)
				*handle = H_MAKE(cls, ci, slot);
			if (iova)
				*iova = c->iova + (dma_addr_t)slot * c->slot_bytes;
			arena_blocks++;
		}
		break;
	}
	if (!ret) {
		int ci = chunk_new(cls);

		if (ci >= 0) {
			struct chunk *c = &chunks[ci];
			u32 slot = c->freelist[--c->nfree];

			ret = c->va + (size_t)slot * c->slot_bytes;
			if (handle)
				*handle = H_MAKE(cls, (unsigned)ci, slot);
			if (iova)
				*iova = c->iova + (dma_addr_t)slot * c->slot_bytes;
			arena_blocks++;
		}
	}
	lkpi_unlock(&arena_lock);
	return ret;
}

void lkpi_arena_free(u64 handle)
{
	unsigned cls = H_CLASS(handle), ci = H_CHUNK(handle);
	u32 slot = H_SLOT(handle);

	arena_ensure();
	lkpi_lock(&arena_lock);
	if (ci >= chunk_count || !chunks[ci].used || chunks[ci].cls != cls || slot >= chunks[ci].nslots) {
		lkpi_unlock(&arena_lock);

		lkpi_warn(__FILE__, __LINE__, "lkpi_arena_free with a bad handle",
			  "handle 0x%llx (class %u chunk %u slot %u)", (unsigned long long)handle, cls, ci, slot);
		return;
	}
	{
		struct chunk *c = &chunks[ci];

		if (c->nfree >= c->nslots) {
			lkpi_unlock(&arena_lock);
			lkpi_warn(__FILE__, __LINE__, "lkpi_arena_free double free",
				  "chunk %u already fully free", ci);
			return;
		}
		c->freelist[c->nfree++] = slot;
		arena_blocks--;
	}
	lkpi_unlock(&arena_lock);
}

bool lkpi_arena_lookup(const void *va, size_t n, dma_addr_t *iova)
{
	const unsigned char *p = (const unsigned char *)va;
	bool found = false;

	if (!p || p < arena_lo || p + n > arena_hi)
		return false;
	arena_ensure();
	lkpi_lock(&arena_lock);
	for (unsigned ci = 0; ci < chunk_count; ci++) {
		struct chunk *c = &chunks[ci];

		if (!c->used || p < c->va || p + n > c->va + c->len)
			continue;

		if (iova)
			*iova = c->iova + (dma_addr_t)(p - c->va);
		found = true;
		break;
	}
	lkpi_unlock(&arena_lock);
	return found;
}

void lkpi_arena_stats(unsigned *blocks, u64 *bytes, unsigned *bounces_out)
{
	arena_ensure();
	lkpi_lock(&arena_lock);
	if (blocks)
		*blocks = arena_blocks;
	if (bytes)
		*bytes = arena_bytes;
	if (bounces_out)
		*bounces_out = arena_bounces;
	lkpi_unlock(&arena_lock);
}

void lkpi_arena_teardown(void)
{
	arena_ensure();
	lkpi_lock(&arena_lock);
	if (arena_blocks)
		printk(KERN_WARNING "dma: arena teardown with %u blocks still out\n", arena_blocks);
	for (unsigned ci = 0; ci < chunk_count; ci++) {
		struct chunk *c = &chunks[ci];

		if (!c->used)
			continue;
		kfree(c->freelist);
		lkpi_host_dma_free(c->bridge_handle);
		memset(c, 0, sizeof(*c));
	}
	chunk_count = 0;
	arena_bytes = 0;
	arena_blocks = 0;
	arena_lo = arena_hi = NULL;
	lkpi_unlock(&arena_lock);
}

void *dma_alloc_coherent(struct device *dev, size_t size, dma_addr_t *iova, gfp_t gfp)
{
	u64 handle = 0, got = 0, biova = 0;
	void *va = NULL;
	int32_t kr;

	(void)dev;
	(void)gfp;
	if (iova)
		*iova = 0;
	if (size == 0 || size > LKPI_HOST_DMA_MAX_BYTES) {
		printk(KERN_ERR "dma: coherent request of %zu bytes is outside the bridge's 1..%llu range\n", size,
		       (unsigned long long)LKPI_HOST_DMA_MAX_BYTES);
		return NULL;
	}
	arena_ensure();
	kr = lkpi_host_dma_alloc((u64)size, &handle, &biova, &va, &got);
	if (kr != 0 || !va) {
		printk(KERN_ERR "dma: coherent %zu bytes refused by the bridge: %s\n", size, lkpi_host_kr_str(kr));
		return NULL;
	}

	lkpi_lock(&arena_lock);
	{
		int slot = -1;

		for (int i = 0; i < MAX_COHERENT; i++)
			if (!coherents[i].va) {
				slot = i;
				break;
			}
		if (slot < 0) {
			lkpi_unlock(&arena_lock);
			lkpi_host_dma_free(handle);

			printk(KERN_ERR "dma: more than %d coherent allocations — refused\n", MAX_COHERENT);
			return NULL;
		}
		coherents[slot].va = va;
		coherents[slot].iova = (dma_addr_t)biova;
		coherents[slot].size = size;
		coherents[slot].bridge_handle = handle;
	}
	lkpi_unlock(&arena_lock);
	if (iova)
		*iova = (dma_addr_t)biova;
	return va;
}

void dma_free_coherent(struct device *dev, size_t size, void *va, dma_addr_t iova)
{
	u64 handle = 0;
	bool found = false;

	(void)dev;
	(void)size;
	if (!va)
		return;
	arena_ensure();
	lkpi_lock(&arena_lock);
	for (int i = 0; i < MAX_COHERENT; i++)
		if (coherents[i].va == va) {

			if (iova && coherents[i].iova != iova)
				lkpi_warn(__FILE__, __LINE__, "dma_free_coherent iova mismatch",
					  "va %p recorded 0x%llx, caller says 0x%llx", va,
					  (unsigned long long)coherents[i].iova, (unsigned long long)iova);
			handle = coherents[i].bridge_handle;
			memset(&coherents[i], 0, sizeof(coherents[i]));
			found = true;
			break;
		}
	lkpi_unlock(&arena_lock);
	if (!found) {
		lkpi_warn(__FILE__, __LINE__, "dma_free_coherent of an unrecorded buffer", "va %p iova 0x%llx", va,
			  (unsigned long long)iova);
		return;
	}
	lkpi_host_dma_free(handle);
}

static struct bounce *bounce_find(dma_addr_t iova)
{
	for (int i = 0; i < MAX_BOUNCE; i++)
		if (bounces[i].iova == iova)
			return &bounces[i];
	return NULL;
}

dma_addr_t dma_map_single(struct device *dev, void *va, size_t size, enum dma_data_direction dir)
{
	dma_addr_t iova = 0;
	void *shadow;
	u64 h = 0;

	(void)dev;
	if (!va || size == 0)
		return DMA_MAPPING_ERROR;
	arena_ensure();

	if (lkpi_arena_lookup(va, size, &iova))
		return iova;

	shadow = lkpi_arena_alloc(size, &h, &iova);
	if (!shadow) {
		printk(KERN_ERR "dma: cannot map %zu bytes — the arena has no block that size (max %u)\n", size,
		       class_bytes[NCLASSES - 1]);
		return DMA_MAPPING_ERROR;
	}
	lkpi_lock(&arena_lock);
	{
		struct bounce *b = bounce_find(0);

		if (!b) {
			lkpi_unlock(&arena_lock);
			lkpi_arena_free(h);
			printk(KERN_ERR "dma: more than %d live bounce mappings — refused\n", MAX_BOUNCE);
			return DMA_MAPPING_ERROR;
		}
		b->iova = iova;
		b->orig = va;
		b->shadow = shadow;
		b->arena_handle = h;
		b->size = size;
		b->dir = (int)dir;
		arena_bounces++;
	}
	lkpi_unlock(&arena_lock);

	if (dir == DMA_TO_DEVICE || dir == DMA_BIDIRECTIONAL)
		memcpy(shadow, va, size);
	return iova;
}

void dma_unmap_single(struct device *dev, dma_addr_t iova, size_t size, enum dma_data_direction dir)
{
	void *orig = NULL, *shadow = NULL;
	u64 h = 0;
	size_t n = 0;

	(void)dev;
	if (!iova)
		return;
	arena_ensure();
	lkpi_lock(&arena_lock);
	{
		struct bounce *b = bounce_find(iova);

		if (b) {
			orig = b->orig;
			shadow = b->shadow;
			h = b->arena_handle;
			n = b->size;
			memset(b, 0, sizeof(*b));
		}
	}
	lkpi_unlock(&arena_lock);
	if (!orig)
		return;
	if (size && size < n)
		n = size;
	if (dir == DMA_FROM_DEVICE || dir == DMA_BIDIRECTIONAL)
		memcpy(orig, shadow, n);
	lkpi_arena_free(h);
}

void dma_sync_single_for_cpu(struct device *dev, dma_addr_t iova, size_t size, enum dma_data_direction dir)
{
	void *orig = NULL, *shadow = NULL;
	size_t n = 0;

	(void)dev;
	if (!iova || (dir != DMA_FROM_DEVICE && dir != DMA_BIDIRECTIONAL))
		return;
	arena_ensure();
	lkpi_lock(&arena_lock);
	{
		struct bounce *b = bounce_find(iova);

		if (b) {
			orig = b->orig;
			shadow = b->shadow;
			n = size && size < b->size ? size : b->size;
		}
	}
	if (orig)
		memcpy(orig, shadow, n);
	lkpi_unlock(&arena_lock);
}

void dma_sync_single_for_device(struct device *dev, dma_addr_t iova, size_t size, enum dma_data_direction dir)
{
	void *orig = NULL, *shadow = NULL;
	size_t n = 0;

	(void)dev;
	if (!iova || (dir != DMA_TO_DEVICE && dir != DMA_BIDIRECTIONAL))
		return;
	arena_ensure();
	lkpi_lock(&arena_lock);
	{
		struct bounce *b = bounce_find(iova);

		if (b) {
			orig = b->orig;
			shadow = b->shadow;
			n = size && size < b->size ? size : b->size;
		}
	}
	if (orig)
		memcpy(shadow, orig, n);
	lkpi_unlock(&arena_lock);
}

static u64 mask_store = DMA_BIT_MASK(32);

int dma_set_mask(struct device *dev, u64 mask)
{

	if (mask < DMA_BIT_MASK(LKPI_HOST_DMA_ADDR_BITS)) {
		printk(KERN_ERR "dma: refusing a %llu-bit mask; bridge IOVAs are %u-bit\n",
		       (unsigned long long)mask, (unsigned)LKPI_HOST_DMA_ADDR_BITS);
		return -EIO;
	}
	mask_store = mask;
	if (dev && dev->dma_mask)
		*dev->dma_mask = mask;
	return 0;
}

int dma_set_coherent_mask(struct device *dev, u64 mask)
{
	int rc = dma_set_mask(dev, mask);

	if (rc == 0 && dev)
		dev->coherent_dma_mask = mask;
	return rc;
}

int dma_set_mask_and_coherent(struct device *dev, u64 mask)
{
	int rc = dma_set_mask(dev, mask);

	if (rc)
		return rc;
	return dma_set_coherent_mask(dev, mask);
}

u64 dma_get_mask(struct device *dev)
{
	if (dev && dev->dma_mask)
		return *dev->dma_mask;
	return mask_store;
}
