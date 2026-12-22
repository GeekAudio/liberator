/*
 * lkpi_skb.c
 * RTW89 for macOS
 *
 * sk_buff allocation, copying, freeing and the locked queue operations.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

static unsigned long skb_live;
static unsigned long skb_total;
static unsigned long skb_dropped;
static unsigned long skb_heap_data;

void lkpi_skb_stats(unsigned long *live, unsigned long *total, unsigned long *dropped, unsigned long *heap)
{
	if (live)
		*live = __atomic_load_n(&skb_live, __ATOMIC_RELAXED);
	if (total)
		*total = __atomic_load_n(&skb_total, __ATOMIC_RELAXED);
	if (dropped)
		*dropped = __atomic_load_n(&skb_dropped, __ATOMIC_RELAXED);
	if (heap)
		*heap = __atomic_load_n(&skb_heap_data, __ATOMIC_RELAXED);
}

void lkpi_skb_over_panic(struct sk_buff *s, unsigned int n, const char *what)
{

	printk(KERN_EMERG "skb: %s over/underflow: put %u, len %u, headroom %u, tailroom %d, head %p data %p tail %p "
	       "end %p\n", what ? what : "?", n, s->len, skb_headroom(s), skb_tailroom(s), (void *)s->head,
	       (void *)s->data, (void *)s->tail, (void *)s->end);
	lkpi_bug(__FILE__, __LINE__, what ? what : "skb over panic");
}

static unsigned char *skb_data_alloc(unsigned int size, u64 *handle, dma_addr_t *iova)
{
	unsigned char *p = (unsigned char *)lkpi_arena_alloc(size, handle, iova);

	if (p)
		return p;
	*handle = 0;
	*iova = 0;
	__atomic_fetch_add(&skb_heap_data, 1, __ATOMIC_RELAXED);
	return (unsigned char *)kmalloc(size, GFP_KERNEL);
}

static void skb_data_free(unsigned char *head, u64 handle)
{
	if (handle)
		lkpi_arena_free(handle);
	else
		kfree(head);
}

struct sk_buff *alloc_skb(unsigned int size, gfp_t gfp)
{
	struct sk_buff *s;
	unsigned char *buf;
	u64 handle = 0;
	dma_addr_t iova = 0;
	unsigned int want = (unsigned int)SKB_DATA_ALIGN(size ? size : 1);

	s = (struct sk_buff *)kzalloc(sizeof(*s), gfp);
	if (!s)
		return NULL;
	buf = skb_data_alloc(want, &handle, &iova);
	if (!buf) {
		kfree(s);
		return NULL;
	}
	s->head = buf;
	s->data = buf;
	s->tail = buf;
	s->end = buf + want;
	s->len = 0;
	s->data_len = 0;
	s->truesize = want + (unsigned int)sizeof(*s);
	s->lkpi_dma_handle = handle;
	s->lkpi_iova = iova;
	refcount_set(&s->users, 1);
	__atomic_fetch_add(&skb_live, 1, __ATOMIC_RELAXED);
	__atomic_fetch_add(&skb_total, 1, __ATOMIC_RELAXED);
	return s;
}

struct sk_buff *__dev_alloc_skb(unsigned int len, gfp_t gfp)
{

	struct sk_buff *s = alloc_skb(len + NET_SKB_PAD, gfp);

	if (s)
		skb_reserve(s, NET_SKB_PAD);
	return s;
}

static void skb_release_frags(struct sk_buff *s)
{
	for (unsigned int i = 0; i < s->shinfo.nr_frags; i++) {
		put_page(s->shinfo.frags[i].page);
		s->shinfo.frags[i].page = NULL;
	}
	s->shinfo.nr_frags = 0;
}

static void skb_release(struct sk_buff *s)
{
	if (s->destructor)
		s->destructor(s);
	skb_release_frags(s);
	if (s->lkpi_head_page)
		put_page(virt_to_head_page(s->head));
	else
		skb_data_free(s->head, s->lkpi_dma_handle);
	__atomic_fetch_sub(&skb_live, 1, __ATOMIC_RELAXED);
	kfree(s);
}

void kfree_skb(struct sk_buff *s)
{
	if (!s)
		return;
	__atomic_fetch_add(&skb_dropped, 1, __ATOMIC_RELAXED);
	if (!refcount_dec_and_test(&s->users))
		return;
	skb_release(s);
}

void consume_skb(struct sk_buff *s)
{
	if (!s)
		return;

	if (!refcount_dec_and_test(&s->users))
		return;
	skb_release(s);
}

static void skb_copy_meta(struct sk_buff *d, const struct sk_buff *s)
{
	memcpy(d->cb, s->cb, sizeof(d->cb));
	d->dev = s->dev;
	d->sk = s->sk;
	d->tstamp = s->tstamp;
	d->mac_len = s->mac_len;
	d->hdr_len = s->hdr_len;
	d->queue_mapping = s->queue_mapping;
	d->ip_summed = s->ip_summed;
	d->pkt_type = s->pkt_type;
	d->priority = s->priority;
	d->mark = s->mark;
	d->hash = s->hash;
	d->protocol = s->protocol;
	d->vlan_proto = s->vlan_proto;
	d->vlan_tci = s->vlan_tci;
	d->transport_header = s->transport_header;
	d->network_header = s->network_header;
	d->mac_header = s->mac_header;
	d->shinfo = s->shinfo;
	d->shinfo.nr_frags = 0;     /* the copy is linear: it never shares the original's fragment pages */
	memset(d->shinfo.frags, 0, sizeof(d->shinfo.frags));
}

/* all s->len bytes, linear part then fragments, into dst */
static void skb_gather(const struct sk_buff *s, unsigned char *dst)
{
	unsigned int hl = skb_headlen(s), off = hl;

	memcpy(dst, s->data, hl);
	for (unsigned int i = 0; i < s->shinfo.nr_frags; i++) {
		const skb_frag_t *f = &s->shinfo.frags[i];

		memcpy(dst + off, (unsigned char *)page_address(f->page) + f->offset, f->size);
		off += f->size;
	}
}

struct sk_buff *skb_copy(const struct sk_buff *s, gfp_t gfp)
{
	unsigned int head = skb_headroom(s);
	unsigned int size = (unsigned int)(s->end - s->head);
	struct sk_buff *d;

	if (!s)
		return NULL;
	d = alloc_skb(size, gfp);
	if (!d)
		return NULL;
	skb_reserve(d, (int)head);
	skb_gather(s, d->data);
	d->tail = d->data + s->len;
	d->len = s->len;
	skb_copy_meta(d, s);
	return d;
}

struct sk_buff *skb_copy_expand(const struct sk_buff *s, int newhead, int newtail, gfp_t gfp)
{
	unsigned int head = skb_headroom(s);
	unsigned int tail = (unsigned int)skb_tailroom(s);
	struct sk_buff *d;
	unsigned int nh, nt;

	if (!s)
		return NULL;

	nh = newhead >= 0 ? (unsigned int)newhead : head;
	nt = newtail >= 0 ? (unsigned int)newtail : tail;
	d = alloc_skb(nh + s->len + nt, gfp);
	if (!d)
		return NULL;
	skb_reserve(d, (int)nh);
	skb_gather(s, d->data);
	d->tail = d->data + s->len;
	d->len = s->len;
	skb_copy_meta(d, s);
	return d;
}

struct sk_buff *skb_clone(struct sk_buff *s, gfp_t gfp)
{
	struct sk_buff *d;

	d = skb_copy(s, gfp);
	if (d)
		d->cloned = 1;
	return d;
}

int pskb_expand_head(struct sk_buff *s, int nhead, int ntail, gfp_t gfp)
{
	unsigned int head = skb_headroom(s);
	unsigned int size;
	unsigned char *buf;
	u64 handle = 0;
	dma_addr_t iova = 0;
	unsigned int newhead;

	if (nhead < 0 || ntail < 0)
		return -EINVAL;
	newhead = head + (unsigned int)nhead;
	size = (unsigned int)SKB_DATA_ALIGN(newhead + s->len + (unsigned int)skb_tailroom(s) + (unsigned int)ntail);
	buf = skb_data_alloc(size, &handle, &iova);
	if (!buf)
		return -ENOMEM;
	memcpy(buf + newhead, s->data, skb_headlen(s));

	if (s->lkpi_head_page) {
		put_page(virt_to_head_page(s->head));
		s->lkpi_head_page = 0;
	} else {
		skb_data_free(s->head, s->lkpi_dma_handle);
	}
	s->head = buf;
	s->data = buf + newhead;
	s->tail = s->data + skb_headlen(s);
	s->end = buf + size;
	s->truesize = size + (unsigned int)sizeof(*s);
	s->lkpi_dma_handle = handle;
	s->lkpi_iova = iova;
	(void)gfp;
	return 0;
}

void skb_queue_head(struct sk_buff_head *l, struct sk_buff *n)
{
	spin_lock_bh(&l->lock);
	__skb_queue_head(l, n);
	spin_unlock_bh(&l->lock);
}

void skb_queue_tail(struct sk_buff_head *l, struct sk_buff *n)
{
	spin_lock_bh(&l->lock);
	__skb_queue_tail(l, n);
	spin_unlock_bh(&l->lock);
}

struct sk_buff *skb_dequeue(struct sk_buff_head *l)
{
	struct sk_buff *s;

	spin_lock_bh(&l->lock);
	s = __skb_dequeue(l);
	spin_unlock_bh(&l->lock);
	return s;
}

struct sk_buff *skb_dequeue_tail(struct sk_buff_head *l)
{
	struct sk_buff *s;

	spin_lock_bh(&l->lock);
	s = __skb_dequeue_tail(l);
	spin_unlock_bh(&l->lock);
	return s;
}

void skb_unlink(struct sk_buff *s, struct sk_buff_head *l)
{
	spin_lock_bh(&l->lock);
	__skb_unlink(s, l);
	spin_unlock_bh(&l->lock);
}

void skb_queue_purge(struct sk_buff_head *l)
{
	struct sk_buff *s;

	for (;;) {
		spin_lock_bh(&l->lock);
		s = __skb_dequeue(l);
		spin_unlock_bh(&l->lock);
		if (!s)
			return;
		kfree_skb(s);
	}
}

/* ---- page-backed skbs (page pool receive buffers) ---- */

struct sk_buff *napi_build_skb(void *data, unsigned int frag_size)
{
	struct sk_buff *s;

	if (!data || !virt_to_head_page(data))
		return NULL;
	s = (struct sk_buff *)kzalloc(sizeof(*s), GFP_ATOMIC);
	if (!s)
		return NULL;
	s->head = s->data = s->tail = (unsigned char *)data;
	s->end = s->head + SKB_WITH_OVERHEAD(frag_size);
	s->truesize = frag_size;
	s->lkpi_head_page = 1;
	refcount_set(&s->users, 1);
	__atomic_fetch_add(&skb_live, 1, __ATOMIC_RELAXED);
	__atomic_fetch_add(&skb_total, 1, __ATOMIC_RELAXED);
	return s;
}

void skb_add_rx_frag(struct sk_buff *skb, int i, struct page *page, int off, int size, unsigned int truesize)
{
	skb_frag_t *f;

	if (i < 0 || i >= MAX_SKB_FRAGS || i != skb->shinfo.nr_frags) {
		lkpi_warn(__FILE__, __LINE__, "skb_add_rx_frag index", "frag %d with %u in place", i, skb->shinfo.nr_frags);
		return;
	}
	f = &skb->shinfo.frags[i];
	f->page = page;
	f->offset = (unsigned int)off;
	f->size = (unsigned int)size;
	skb->shinfo.nr_frags = (u8)(i + 1);
	skb->len += (unsigned int)size;
	skb->data_len += (unsigned int)size;
	skb->truesize += truesize;
}

/* gathers the fragments into the linear area; the fragment pages go back to their pool */
int skb_linearize(struct sk_buff *s)
{
	unsigned int need = s->data_len, off = 0;

	if (!s->shinfo.nr_frags && !need)
		return 0;
	if ((unsigned int)skb_tailroom(s) < need && pskb_expand_head(s, 0, (int)need, GFP_ATOMIC))
		return -ENOMEM;
	for (unsigned int i = 0; i < s->shinfo.nr_frags; i++) {
		skb_frag_t *f = &s->shinfo.frags[i];

		memcpy(s->tail + off, (unsigned char *)page_address(f->page) + f->offset, f->size);
		off += f->size;
	}
	s->tail += need;
	s->data_len = 0;
	skb_release_frags(s);
	return 0;
}

int skb_pad(struct sk_buff *s, int pad)
{
	if (pad <= 0)
		return 0;
	if (skb_tailroom(s) >= pad && !s->cloned) {
		memset(s->data + s->len, 0, (size_t)pad);
		return 0;
	}
	if (pskb_expand_head(s, 0, pad, GFP_ATOMIC)) {
		kfree_skb(s);
		return -ENOMEM;
	}
	memset(s->data + s->len, 0, (size_t)pad);
	return 0;
}

void napi_consume_skb(struct sk_buff *s, int budget)
{
	(void)budget;
	consume_skb(s);
}
