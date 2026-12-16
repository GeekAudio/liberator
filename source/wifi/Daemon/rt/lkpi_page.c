/*
 * lkpi_page.c
 * RTW89 for macOS
 *
 * The page model and page pool declared in lkpi/page.h. Pages are PAGE_SIZE-aligned blocks from the DMA arena (device address known),
 * or ordinary memory when the arena cannot serve the size. A registry maps every PAGE_SIZE granule of a live page to its struct page,
 * which is what virt_to_head_page needs: the receive path hands back only the buffer pointer.
 *
 * A pool outlives its destroy call while pages are still held by skbs in flight; the last page to come home frees the pool.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>

#include "lkpi_rt.h"

#define REG_BUCKETS 1024u

struct reg_node {
	struct reg_node *next;
	unsigned long granule;
	struct page *page;
};

static struct reg_node *reg[REG_BUCKETS];
static DEFINE_SPINLOCK(reg_lock);
static unsigned int pages_live;

static unsigned int reg_hash(unsigned long granule) { return (unsigned int)((granule * 2654435761u) >> 7) % REG_BUCKETS; }

static bool reg_add(struct page *p)
{
	unsigned long first = (unsigned long)p->addr >> PAGE_SHIFT, n = 1ul << p->order, i;

	for (i = 0; i < n; i++) {
		struct reg_node *r = (struct reg_node *)kmalloc(sizeof(*r), GFP_ATOMIC);
		unsigned int h;

		if (!r) {
			unsigned long j;

			spin_lock(&reg_lock);
			for (j = 0; j < i; j++) {
				struct reg_node **pp = &reg[reg_hash(first + j)];

				while (*pp && ((*pp)->granule != first + j || (*pp)->page != p))
					pp = &(*pp)->next;
				if (*pp) {
					struct reg_node *d = *pp;
					*pp = d->next;
					kfree(d);
				}
			}
			spin_unlock(&reg_lock);
			return false;
		}
		r->granule = first + i;
		r->page = p;
		h = reg_hash(r->granule);
		spin_lock(&reg_lock);
		r->next = reg[h];
		reg[h] = r;
		spin_unlock(&reg_lock);
	}
	return true;
}

static void reg_remove(struct page *p)
{
	unsigned long first = (unsigned long)p->addr >> PAGE_SHIFT, n = 1ul << p->order, i;

	spin_lock(&reg_lock);
	for (i = 0; i < n; i++) {
		struct reg_node **pp = &reg[reg_hash(first + i)];

		while (*pp && ((*pp)->granule != first + i || (*pp)->page != p))
			pp = &(*pp)->next;
		if (*pp) {
			struct reg_node *d = *pp;
			*pp = d->next;
			kfree(d);
		}
	}
	spin_unlock(&reg_lock);
}

struct page *virt_to_head_page(const void *addr)
{
	unsigned long g = (unsigned long)addr >> PAGE_SHIFT;
	struct page *ret = NULL;
	struct reg_node *r;

	spin_lock(&reg_lock);
	for (r = reg[reg_hash(g)]; r; r = r->next)
		if (r->granule == g) {
			ret = r->page;
			break;
		}
	spin_unlock(&reg_lock);
	return ret;
}

unsigned int lkpi_page_live(void) { return __atomic_load_n(&pages_live, __ATOMIC_RELAXED); }

static struct page *page_new(unsigned int order)
{
	size_t bytes = (size_t)PAGE_SIZE << order;
	struct page *p = (struct page *)kzalloc(sizeof(*p), GFP_ATOMIC);
	u64 handle = 0;
	dma_addr_t iova = 0;
	void *va;

	if (!p)
		return NULL;
	va = lkpi_arena_alloc(bytes, &handle, &iova);
	if (va && ((unsigned long)va & (PAGE_SIZE - 1))) {
		lkpi_arena_free(handle);
		va = NULL;
	}
	if (va) {
		p->arena_handle = handle;
		p->dma = iova;
	} else {
		void *raw = kmalloc(bytes + PAGE_SIZE, GFP_ATOMIC);

		if (!raw) {
			kfree(p);
			return NULL;
		}
		p->raw = raw;
		va = (void *)ALIGN((unsigned long)raw, PAGE_SIZE);
		p->dma = 0;
	}
	p->addr = va;
	p->order = order;
	p->refcount = 1;
	if (!reg_add(p)) {
		if (p->arena_handle)
			lkpi_arena_free(p->arena_handle);
		else
			kfree(p->raw);
		kfree(p);
		return NULL;
	}
	__atomic_fetch_add(&pages_live, 1, __ATOMIC_RELAXED);
	return p;
}

static void page_destroy(struct page *p)
{
	reg_remove(p);
	if (p->arena_handle)
		lkpi_arena_free(p->arena_handle);
	else
		kfree(p->raw);
	__atomic_fetch_sub(&pages_live, 1, __ATOMIC_RELAXED);
	kfree(p);
}

/* ---- page pool ---- */

struct page_pool {
	struct page_pool_params p;
	spinlock_t lock;
	struct page *free;          /* pages ready for reuse, refcount 0 */
	unsigned int nfree;
	struct page *frag;          /* page the next fragments are carved from, pool holds one reference */
	unsigned int frag_off;
	unsigned int inflight;      /* pages taken from the allocator and not yet destroyed */
	bool dying;                 /* page_pool_destroy has started */
	bool released;              /* it has finished handing back everything it held: the pool may be freed once inflight is 0 */
};

struct page_pool *page_pool_create(const struct page_pool_params *params)
{
	struct page_pool *pool;

	if (!params || params->order > 2)       /* the arena serves up to 16 KiB; larger orders are not needed */
		return ERR_PTR(-EINVAL);
	pool = (struct page_pool *)kzalloc(sizeof(*pool), GFP_KERNEL);
	if (!pool)
		return ERR_PTR(-ENOMEM);
	pool->p = *params;
	spin_lock_init(&pool->lock);
	return pool;
}

enum dma_data_direction page_pool_get_dma_dir(const struct page_pool *pool) { return pool->p.dma_dir; }

bool page_pool_get_stats(const struct page_pool *pool, struct page_pool_stats *stats)
{
	(void)pool;
	(void)stats;
	return false;
}

unsigned int lkpi_page_pool_inflight(const struct page_pool *pool) { return pool->inflight; }

/* a page's last reference is gone: keep it for reuse, or free it (and the pool, if it was the last one out) */
static void pool_recycle(struct page_pool *pool, struct page *p)
{
	bool free_pool = false;

	spin_lock(&pool->lock);
	if (!pool->dying && pool->nfree < pool->p.pool_size) {
		p->next_free = pool->free;
		pool->free = p;
		pool->nfree++;
		spin_unlock(&pool->lock);
		return;
	}
	pool->inflight--;
	free_pool = pool->released && pool->inflight == 0;
	spin_unlock(&pool->lock);
	page_destroy(p);
	if (free_pool)
		kfree(pool);
}

static struct page *pool_get_page(struct page_pool *pool)
{
	struct page *p;

	spin_lock(&pool->lock);
	p = pool->free;
	if (p) {
		pool->free = p->next_free;
		pool->nfree--;
		p->next_free = NULL;
		spin_unlock(&pool->lock);
		__atomic_store_n(&p->refcount, 1, __ATOMIC_RELEASE);
		return p;
	}
	pool->inflight++;
	spin_unlock(&pool->lock);
	p = page_new(pool->p.order);
	if (!p) {
		spin_lock(&pool->lock);
		pool->inflight--;
		spin_unlock(&pool->lock);
		return NULL;
	}
	p->pp = pool;
	return p;
}

struct page *page_pool_dev_alloc_pages(struct page_pool *pool) { return pool_get_page(pool); }

struct page *page_pool_dev_alloc_frag(struct page_pool *pool, unsigned int *offset, unsigned int size)
{
	unsigned int psize = (unsigned int)(PAGE_SIZE << pool->p.order);
	unsigned int step = ALIGN(size, L1_CACHE_BYTES);
	struct page *p, *old;

	if (size == 0 || step > psize)
		return NULL;
	spin_lock(&pool->lock);
	p = pool->frag;
	if (p && pool->frag_off + step <= psize) {
		*offset = pool->frag_off;
		pool->frag_off += step;
		__atomic_fetch_add(&p->refcount, 1, __ATOMIC_RELAXED);
		spin_unlock(&pool->lock);
		return p;
	}
	old = pool->frag;
	pool->frag = NULL;
	spin_unlock(&pool->lock);
	if (old)
		put_page(old);                       /* the pool's own reference on the page it is done carving */
	p = pool_get_page(pool);
	if (!p)
		return NULL;
	/* refcount 1 is the pool's hold while it carves; one more for this fragment */
	__atomic_fetch_add(&p->refcount, 1, __ATOMIC_RELAXED);
	spin_lock(&pool->lock);
	pool->frag = p;
	pool->frag_off = step;
	spin_unlock(&pool->lock);
	*offset = 0;
	return p;
}

void page_pool_put_full_page(struct page_pool *pool, struct page *page, bool allow_direct)
{
	(void)pool;
	(void)allow_direct;
	put_page(page);
}

void page_pool_destroy(struct page_pool *pool)
{
	struct page *p, *next, *frag;
	bool free_pool;

	if (!pool)
		return;
	spin_lock(&pool->lock);
	pool->dying = true;
	frag = pool->frag;
	pool->frag = NULL;
	p = pool->free;
	pool->free = NULL;
	pool->nfree = 0;
	spin_unlock(&pool->lock);
	for (; p; p = next) {
		next = p->next_free;
		spin_lock(&pool->lock);
		pool->inflight--;
		spin_unlock(&pool->lock);
		page_destroy(p);
	}
	if (frag)
		put_page(frag);
	spin_lock(&pool->lock);
	pool->released = true;
	free_pool = pool->inflight == 0;
	spin_unlock(&pool->lock);
	if (free_pool)
		kfree(pool);
}

/* ---- plain pages ---- */

struct page *alloc_pages(gfp_t gfp, unsigned int order)
{
	(void)gfp;
	return order > 2 ? NULL : page_new(order);
}

void get_page(struct page *page) { __atomic_fetch_add(&page->refcount, 1, __ATOMIC_RELAXED); }

void put_page(struct page *page)
{
	if (!page || __atomic_fetch_sub(&page->refcount, 1, __ATOMIC_ACQ_REL) != 1)
		return;
	if (page->pp)
		pool_recycle(page->pp, page);
	else
		page_destroy(page);
}
