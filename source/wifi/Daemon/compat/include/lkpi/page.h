/*
 * page.h
 * RTW89 for macOS
 *
 * A malloc-backed page model and the page pool on top of it, for the receive paths of drivers that carve skb buffers out of pool
 * pages (MediaTek mt76). A struct page here is a bookkeeping record for PAGE_SIZE << order bytes the daemon owns; there are no
 * physical frames. Pages come from the DMA arena (so page_pool_get_dma_addr is the device address, zero copy) and fall back to
 * ordinary memory (dma address 0) when the arena cannot serve them.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef LKPI_PAGE_H
#define LKPI_PAGE_H

#include <lkpi/types.h>
#include <lkpi/mem.h>
#include <lkpi/sync.h>

struct device;
struct napi_struct;
struct page_pool;

/* The 7.x page_pool model: a pool page carries a netmem_desc and drivers reach their pool through pp_page_to_nmdesc(page)->pp. Here the
 * descriptor is the first word of the page record and page->pp is the same storage, so the old and the new spelling agree. */
struct netmem_desc {
	struct page_pool *pp;
};

struct page {
	void *addr;                 /* start of the PAGE_SIZE << order bytes */
	int refcount;               /* atomic (__atomic builtins) */
	unsigned int order;
	union {
		struct netmem_desc nmdesc;
		struct page_pool *pp;   /* owning pool, or NULL for a plain page */
	};
	dma_addr_t dma;             /* device address of addr, 0 when not DMA-able */
	/* runtime-private */
	u64 arena_handle;
	void *raw;                  /* what to kfree when the page came from ordinary memory */
	struct page *next_free;
};

static inline void *page_address(const struct page *p) { return p->addr; }

/* plain pages */
struct page *alloc_pages(gfp_t gfp, unsigned int order);
#define dev_alloc_pages(order) alloc_pages(GFP_ATOMIC | __GFP_NOWARN, (order))
#define alloc_page(gfp) alloc_pages((gfp), 0)
void get_page(struct page *page);
void put_page(struct page *page);               /* the last reference frees the page, or returns it to its pool */
#define __free_page(p) put_page(p)
#define __free_pages(p, o) put_page(p)

/* the page that holds this address, or NULL if it is not inside any page this runtime handed out */
struct page *virt_to_head_page(const void *addr);
#define virt_to_page(a) virt_to_head_page(a)

/* page pool */
#define PP_FLAG_DMA_MAP       1UL
#define PP_FLAG_DMA_SYNC_DEV  2UL
#define PP_FLAG_PAGE_FRAG     4UL

struct page_pool_params {
	unsigned int flags;
	unsigned int order;
	unsigned int pool_size;     /* free pages kept for reuse */
	int nid;
	struct device *dev;
	struct napi_struct *napi;
	enum dma_data_direction dma_dir;
	unsigned int max_len;
	unsigned int offset;
};

struct page_pool_stats { unsigned long long unused; };

struct page_pool *page_pool_create(const struct page_pool_params *params);   /* ERR_PTR on failure */
void page_pool_destroy(struct page_pool *pool);
struct page *page_pool_dev_alloc_pages(struct page_pool *pool);
struct page *page_pool_dev_alloc_frag(struct page_pool *pool, unsigned int *offset, unsigned int size);
/* 7.x names: the gfp argument is ignored (the runtime allocates for DMA itself) */
static inline struct netmem_desc *pp_page_to_nmdesc(struct page *page) { return &page->nmdesc; }
static inline struct page *page_pool_alloc_frag(struct page_pool *pool, unsigned int *offset, unsigned int size, gfp_t gfp)
{
	(void)gfp;
	return page_pool_dev_alloc_frag(pool, offset, size);
}
static inline struct page *page_pool_alloc_pages(struct page_pool *pool, gfp_t gfp) { (void)gfp; return page_pool_dev_alloc_pages(pool); }
void page_pool_put_full_page(struct page_pool *pool, struct page *page, bool allow_direct);
static inline dma_addr_t page_pool_get_dma_addr(const struct page *page) { return page->dma; }
enum dma_data_direction page_pool_get_dma_dir(const struct page_pool *pool);

/* No counters are kept: the stats calls report that, and the ethtool helpers add no rows. */
bool page_pool_get_stats(const struct page_pool *pool, struct page_pool_stats *stats);
static inline int page_pool_ethtool_stats_get_count(void) { return 0; }
static inline u8 *page_pool_ethtool_stats_get_strings(u8 *data) { return data; }
static inline u64 *page_pool_ethtool_stats_get(u64 *data, const void *stats) { (void)stats; return data; }

/* diagnostics for the runtime and the selftest */
unsigned int lkpi_page_pool_inflight(const struct page_pool *pool);
unsigned int lkpi_page_live(void);

#endif
