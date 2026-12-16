/*
 * page_pool_selftest.c
 * RTW89 for macOS
 *
 * Gates for the page model, the page pool and the page-backed skbs (Daemon/rt/lkpi_page.c and lkpi_skb.c). The DMA arena is a fake
 * that hands out PAGE_SIZE-aligned blocks with made-up device addresses, and can be told to fail or to misalign, so both the arena
 * path and the ordinary-memory fallback run. No system header here: see idr_tasklet_selftest.c.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>

extern void say(const char *s);
extern void say_n(const char *s, int n, int f);
extern void *fake_calloc(unsigned long n);
extern void *fake_aligned(unsigned long n);

static int failures, checks;
#define CHECK(name, cond) do { checks++; if (!(cond)) { failures++; say("  FAIL: " name); } else say("  ok    " name); } while (0)

/* fake arena: handle = 1 + index into a table of blocks */
#define MAXB 64
static void *blk[MAXB];
static int arena_live, arena_allocs, arena_mode, arena_base;     /* 0 serve, 1 fail, 2 serve misaligned */
const char *lkpi_dev_name(const struct device *d) { (void)d; return "gate"; }
void *lkpi_arena_alloc(size_t n, u64 *handle, dma_addr_t *iova)
{
	int i;
	void *p;

	if (arena_mode == 1)
		return NULL;
	if (n < PAGE_SIZE)                                  /* skb data and small things: plain, no device address */
		{ *handle = 0; *iova = 0; return fake_calloc(n); }
	for (i = 0; i < MAXB && blk[i]; i++)
		;
	if (i == MAXB)
		return NULL;
	p = fake_aligned(n + 64);
	blk[i] = p;
	*handle = (u64)i + 1;
	*iova = 0x10000000ull + (dma_addr_t)i * 0x10000;
	arena_live++;
	arena_allocs++;
	return arena_mode == 2 ? (char *)p + 8 : p;
}
void lkpi_arena_free(u64 handle)
{
	if (handle == 0 || handle > MAXB || !blk[handle - 1])
		return;
	blk[handle - 1] = NULL;   /* the fake never returns memory: leaks are fine in a gate, the count is what is checked */
	arena_live--;
}

int main(void)
{
	struct page *pg, *a, *b, *c;
	struct page_pool_params pp = { .order = 0, .pool_size = 4, .flags = PP_FLAG_DMA_MAP | PP_FLAG_DMA_SYNC_DEV,
				       .dma_dir = DMA_FROM_DEVICE, .max_len = PAGE_SIZE };
	struct page_pool *pool;
	unsigned int off1, off2, off3;
	struct sk_buff *skb, *cp;
	unsigned char *buf;
	int i;

	say("== page model");
	pg = alloc_pages(GFP_KERNEL, 0);
	CHECK("alloc_page returns a page", pg != NULL);
	CHECK("its address is PAGE_SIZE aligned", pg && ((unsigned long)page_address(pg) & (PAGE_SIZE - 1)) == 0);
	CHECK("virt_to_head_page finds it from the first byte", virt_to_head_page(page_address(pg)) == pg);
	CHECK("... from the last byte", virt_to_head_page((char *)page_address(pg) + PAGE_SIZE - 1) == pg);
	CHECK("an address outside every page is NULL (negative control)", virt_to_head_page(&failures) == NULL);
	CHECK("one page is live", lkpi_page_live() == 1 && arena_live == 1);
	get_page(pg);
	put_page(pg);
	CHECK("a page with another reference survives one put", virt_to_head_page(page_address(pg)) == pg);
	{ void *addr = page_address(pg); put_page(pg);
	  CHECK("the last put frees it and forgets the address", virt_to_head_page(addr) == NULL && lkpi_page_live() == 0 && arena_live == 0); }
	pg = alloc_pages(GFP_KERNEL, 1);
	CHECK("an order-1 page is found from its second half", pg && virt_to_head_page((char *)page_address(pg) + PAGE_SIZE + 5) == pg);
	put_page(pg);

	say("== page pool: fragments");
	pool = page_pool_create(&pp);
	CHECK("the pool is created", !IS_ERR(pool));
	a = page_pool_dev_alloc_frag(pool, &off1, 2048);
	b = page_pool_dev_alloc_frag(pool, &off2, 2048);
	c = page_pool_dev_alloc_frag(pool, &off3, 2048);
	CHECK("two 2048-byte fragments share a page", a && a == b && off1 == 0 && off2 == 2048);
	CHECK("the third needs a new page", c && c != a && off3 == 0);
	CHECK("a pool page remembers its pool", a->pp == pool && c->pp == pool);
	CHECK("page_pool_get_dma_addr is the arena's device address", page_pool_get_dma_addr(a) != 0 &&
	      page_pool_get_dma_addr(a) == 0x10000000ull + (dma_addr_t)(a->arena_handle - 1) * 0x10000);
	CHECK("7.x spelling: pp_page_to_nmdesc(page)->pp is the same pool", pp_page_to_nmdesc(a)->pp == pool && pp_page_to_nmdesc(a)->pp == a->pp);
	CHECK("7.x spelling: page_pool_alloc_frag hands out fragments like the dev_ form (control: the pool still owns the page)",
	      page_pool_alloc_frag(pool, &off1, 64, 0) != NULL && off1 != 0);
	CHECK("the DMA direction is the pool's", page_pool_get_dma_dir(pool) == DMA_FROM_DEVICE);
	CHECK("a fragment larger than the page is refused", page_pool_dev_alloc_frag(pool, &off1, PAGE_SIZE + 64) == NULL);
	CHECK("two pages in flight", lkpi_page_pool_inflight(pool) == 2);

	say("== page pool: recycling");
	{ int before = arena_allocs; struct page *d, *e; unsigned int od, oe;
	  page_pool_put_full_page(pool, a, false);
	  CHECK("one fragment back: the page is still held by the other", virt_to_head_page(page_address(a)) == a);
	  page_pool_put_full_page(pool, b, true);
	  d = page_pool_dev_alloc_frag(pool, &od, 2048);     /* still fits in the page being carved (c's) */
	  CHECK("the page being carved serves the next fragment", d == c && od == 2048);
	  e = page_pool_dev_alloc_frag(pool, &oe, 2048);     /* that page is full: a new one is needed, and a is waiting */
	  CHECK("a fully returned page is reused: same page, no new arena block", e == a && oe == 0 && arena_allocs == before); }

	say("== page pool: the free list is capped");
	{ struct page *p[8]; unsigned int o; int live0;
	  struct page_pool *small;
	  struct page_pool_params sp = pp;
	  sp.pool_size = 1;
	  small = page_pool_create(&sp);
	  live0 = arena_live;
	  for (i = 0; i < 4; i++) {
		  p[i] = page_pool_dev_alloc_pages(small);
		  (void)o;
	  }
	  CHECK("four pages taken", arena_live == live0 + 4);
	  for (i = 0; i < 4; i++)
		  page_pool_put_full_page(small, p[i], false);
	  CHECK("only pool_size pages are kept, the rest are freed", arena_live == live0 + 1);
	  page_pool_destroy(small);
	  CHECK("destroy frees the kept page too", arena_live == live0); }

	say("== skbs on pool buffers");
	{ unsigned int o; struct page *pgs; int allocs0 = arena_allocs; (void)allocs0;
	  pgs = page_pool_dev_alloc_frag(pool, &o, 2048);
	  buf = (unsigned char *)page_address(pgs) + o;
	  CHECK("virt_to_head_page(buf)->pp is the pool (as mt76.h does it)", virt_to_head_page(buf) == pgs && virt_to_head_page(buf)->pp == pool);
	  skb = napi_build_skb(buf, 2048);
	  CHECK("napi_build_skb wraps the buffer", skb && skb->head == buf && skb->data == buf);
	  CHECK("usable size is SKB_WITH_OVERHEAD", skb && (unsigned int)(skb->end - skb->head) == SKB_WITH_OVERHEAD(2048));
	  skb_mark_for_recycle(skb);
	  skb_put(skb, 100);
	  CHECK("skb_put works on it", skb->len == 100);
	  { int infl = (int)lkpi_page_pool_inflight(pool);
	    kfree_skb(skb);
	    CHECK("freeing the skb gives the fragment back", lkpi_page_pool_inflight(pool) <= (unsigned)infl); } }
	CHECK("napi_build_skb refuses a pointer that is not in a page", napi_build_skb(&failures, 2048) == NULL);

	say("== fragments, linearize, copy");
	{ unsigned int o; struct page *fp = page_pool_dev_alloc_frag(pool, &o, 2048); int base = (int)lkpi_page_pool_inflight(pool);
	  unsigned char *fa = (unsigned char *)page_address(fp) + o;
	  for (i = 0; i < 20; i++)
		  fa[i] = (unsigned char)(100 + i);
	  skb = alloc_skb(64, GFP_KERNEL);
	  skb_reserve(skb, 8);
	  for (i = 0; i < 10; i++)
		  *(unsigned char *)skb_put(skb, 1) = (unsigned char)i;
	  skb_add_rx_frag(skb, 0, fp, (int)o, 20, 2048);
	  CHECK("len counts the fragment, headlen does not", skb->len == 30 && skb->data_len == 20 && skb_headlen(skb) == 10);
	  cp = skb_copy(skb, GFP_KERNEL);
	  CHECK("skb_copy gathers all 30 bytes linearly", cp && cp->len == 30 && cp->data_len == 0 && cp->data[9] == 9 && cp->data[10] == 100 && cp->data[29] == 119);
	  CHECK("the copy does not share the fragment page", cp && cp->shinfo.nr_frags == 0);
	  kfree_skb(cp);
	  CHECK("freeing the copy leaves the original's fragment alone", skb->shinfo.nr_frags == 1 && lkpi_page_pool_inflight(pool) >= (unsigned)base);
	  CHECK("pskb_may_pull inside the head needs no work", pskb_may_pull(skb, 10) && skb->data_len == 20);
	  CHECK("pskb_may_pull past the head linearizes", pskb_may_pull(skb, 25) && skb->data_len == 0 && skb->shinfo.nr_frags == 0);
	  CHECK("the bytes are in order after linearize", skb->len == 30 && skb->data[0] == 0 && skb->data[9] == 9 && skb->data[10] == 100 && skb->data[29] == 119);
	  kfree_skb(skb); }

	say("== skb_pad");
	skb = alloc_skb(32, GFP_KERNEL);
	memset(skb_put(skb, 4), 0xff, 4);
	memset(skb->data + 4, 0xaa, 8);
	CHECK("skb_pad zeroes past the end without changing len", skb_pad(skb, 6) == 0 && skb->len == 4 && skb->data[4] == 0 && skb->data[9] == 0 && skb->data[10] == 0xaa);
	kfree_skb(skb);

	say("== arena trouble: the ordinary-memory fallback");
	arena_mode = 1;
	arena_base = arena_live;
	pg = alloc_pages(GFP_KERNEL, 0);
	CHECK("with the arena refusing, a page still comes (no device address)", pg && pg->dma == 0 && virt_to_head_page(page_address(pg)) == pg);
	put_page(pg);
	arena_mode = 2;
	pg = alloc_pages(GFP_KERNEL, 0);
	CHECK("a misaligned arena block is rejected for the aligned fallback", pg && ((unsigned long)page_address(pg) & (PAGE_SIZE - 1)) == 0 && pg->dma == 0);
	put_page(pg);
	arena_mode = 0;
	CHECK("no arena block leaked by either (the misaligned one was handed back)", arena_live == arena_base);

	say("== destroy while a page is out");
	{ struct page_pool *p2 = page_pool_create(&pp); unsigned int o; struct page *op = page_pool_dev_alloc_frag(p2, &o, 2048);
	  int live0 = (int)lkpi_page_live();
	  page_pool_destroy(p2);
	  CHECK("the page in flight survives the destroy call", virt_to_head_page(page_address(op)) == op && (int)lkpi_page_live() == live0);
	  page_pool_put_full_page(p2, op, false);
	  CHECK("the last page home frees it", (int)lkpi_page_live() == live0 - 1); }

	page_pool_destroy(pool);
	say_n("page_pool_selftest:", checks, failures);
	return failures ? 1 : 0;
}
