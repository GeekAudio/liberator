/*
 * skb.h
 * RTW89 for macOS
 *
 * struct sk_buff and its queues (linear buffers only).
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_SKB_H
#define LKPI_SKB_H
#include <lkpi/types.h>
#include <lkpi/sync.h>
#include <lkpi/mem.h>
#include <lkpi/printk.h>

struct net_device;
struct sock;
#define NET_SKB_PAD 64
#define NET_IP_ALIGN 0
#define SKB_DATA_ALIGN(x) ALIGN(x, SMP_CACHE_BYTES)
#define CHECKSUM_NONE 0
#define CHECKSUM_UNNECESSARY 1
#define CHECKSUM_COMPLETE 2
#define CHECKSUM_PARTIAL 3
#define PACKET_HOST 0
#define PACKET_OTHERHOST 3
#define MAX_SKB_FRAGS 17

struct page;
typedef struct skb_frag { struct page *page; unsigned int offset; unsigned int size; } skb_frag_t;

struct skb_shared_info { u8 nr_frags; u8 tx_flags; unsigned short gso_size; unsigned short gso_segs;
	unsigned int gso_type; struct sk_buff *frag_list; skb_frag_t frags[MAX_SKB_FRAGS]; };

struct sk_buff {
	union {
		struct { struct sk_buff *next, *prev; };
		struct list_head list;
	};
	struct net_device *dev;
	struct sock *sk;
	ktime_t tstamp;

	char cb[64] __aligned(8);
	unsigned int len, data_len;
	u16 mac_len, hdr_len, queue_mapping;
	u8 ip_summed, pkt_type, cloned, peeked;
	u32 priority, mark, hash;
	__be16 protocol, vlan_proto;
	u16 vlan_tci;
	u16 transport_header, network_header, mac_header;
	unsigned char *head, *data, *tail, *end;
	unsigned int truesize;
	refcount_t users;
	struct skb_shared_info shinfo;
	void (*destructor)(struct sk_buff *);

	u64 lkpi_dma_handle;
	dma_addr_t lkpi_iova;
	u8 lkpi_head_page;   /* head is a page (page pool) buffer, returned with put_page, not freed as skb data */
	u8 lkpi_pp_recycle;  /* skb_mark_for_recycle() */
};
struct sk_buff_head {
	struct sk_buff *next, *prev;
	u32 qlen;
	spinlock_t lock;
};
#define skb_shinfo(skb) (&(skb)->shinfo)

/* Linux reserves sizeof(struct skb_shared_info) = 320 at the end of a data buffer; the page pool and the DMA lengths mt76 computes
 * use this arithmetic, so keep the number even though this skb keeps its shared info inside struct sk_buff. */
#define LKPI_SKB_SHINFO_SIZE 320
#define SKB_WITH_OVERHEAD(x) ((x) - SKB_DATA_ALIGN(LKPI_SKB_SHINFO_SIZE))
#define skb_walk_frags(skb, iter) for (iter = skb_shinfo(skb)->frag_list; iter; iter = iter->next)

struct sk_buff *alloc_skb(unsigned int size, gfp_t gfp);
/* a buffer from a page pool (data + SKB_WITH_OVERHEAD(frag_size) bytes usable) wrapped in an skb */
struct sk_buff *napi_build_skb(void *data, unsigned int frag_size);
static inline void skb_mark_for_recycle(struct sk_buff *s) { s->lkpi_pp_recycle = 1; }
void skb_add_rx_frag(struct sk_buff *skb, int i, struct page *page, int off, int size, unsigned int truesize);
int skb_pad(struct sk_buff *skb, int pad);
static inline struct page *skb_frag_page(const skb_frag_t *f) { return f->page; }
static inline unsigned int skb_frag_size(const skb_frag_t *f) { return f->size; }
struct sk_buff *__dev_alloc_skb(unsigned int len, gfp_t gfp);
#define dev_alloc_skb(len) __dev_alloc_skb((len), GFP_ATOMIC)
#define netdev_alloc_skb(dev, len) __dev_alloc_skb((len), GFP_ATOMIC)
#define __netdev_alloc_skb(dev, len, gfp) __dev_alloc_skb((len), (gfp))
#define napi_alloc_skb(napi, len) __dev_alloc_skb((len), GFP_ATOMIC)
void kfree_skb(struct sk_buff *skb);
void consume_skb(struct sk_buff *skb);
#define dev_kfree_skb(s) consume_skb(s)
#define dev_kfree_skb_any(s) consume_skb(s)
#define dev_kfree_skb_irq(s) consume_skb(s)
#define dev_consume_skb_any(s) consume_skb(s)
#define kfree_skb_reason(s, r) kfree_skb(s)
struct sk_buff *skb_copy(const struct sk_buff *skb, gfp_t gfp);
struct sk_buff *skb_copy_expand(const struct sk_buff *skb, int newhead, int newtail, gfp_t gfp);
struct sk_buff *skb_clone(struct sk_buff *skb, gfp_t gfp);
int pskb_expand_head(struct sk_buff *skb, int nhead, int ntail, gfp_t gfp);
static inline struct sk_buff *skb_get(struct sk_buff *skb) { refcount_inc(&skb->users); return skb; }

static inline unsigned int skb_headlen(const struct sk_buff *s) { return s->len - s->data_len; }
static inline bool skb_is_nonlinear(const struct sk_buff *s) { return s->data_len != 0; }
static inline unsigned int skb_headroom(const struct sk_buff *s) { return (unsigned int)(s->data - s->head); }
static inline int skb_tailroom(const struct sk_buff *s) { return (int)(s->end - s->tail); }
static inline unsigned char *skb_tail_pointer(const struct sk_buff *s) { return s->tail; }
static inline unsigned char *skb_end_pointer(const struct sk_buff *s) { return s->end; }
static inline void skb_reset_tail_pointer(struct sk_buff *s) { s->tail = s->data; }
static inline void skb_set_tail_pointer(struct sk_buff *s, int off) { s->tail = s->data + off; }
void lkpi_skb_over_panic(struct sk_buff *s, unsigned int n, const char *what) __noreturn;
static inline void skb_reserve(struct sk_buff *s, int n) { s->data += n; s->tail += n; }
static inline void *__skb_put(struct sk_buff *s, unsigned int n) { void *t = s->tail; s->tail += n; s->len += n; return t; }

static inline void *skb_put(struct sk_buff *s, unsigned int n)
{ if (unlikely(s->tail + n > s->end)) lkpi_skb_over_panic(s, n, "skb_put"); return __skb_put(s, n); }
static inline void *__skb_put_zero(struct sk_buff *s, unsigned int n) { void *t = __skb_put(s, n); memset(t, 0, n); return t; }
static inline void *skb_put_zero(struct sk_buff *s, unsigned int n) { void *t = skb_put(s, n); memset(t, 0, n); return t; }
static inline void *skb_put_data(struct sk_buff *s, const void *d, unsigned int n) { void *t = skb_put(s, n); memcpy(t, d, n); return t; }
static inline void skb_put_u8(struct sk_buff *s, u8 v) { *(u8 *)skb_put(s, 1) = v; }
static inline void *__skb_push(struct sk_buff *s, unsigned int n) { s->data -= n; s->len += n; return s->data; }
static inline void *skb_push(struct sk_buff *s, unsigned int n)
{ if (unlikely(s->data - n < s->head)) lkpi_skb_over_panic(s, n, "skb_push"); return __skb_push(s, n); }
static inline void *__skb_pull(struct sk_buff *s, unsigned int n) { s->len -= n; return s->data += n; }
static inline void *skb_pull(struct sk_buff *s, unsigned int n) { return unlikely(n > s->len) ? NULL : __skb_pull(s, n); }
int skb_linearize(struct sk_buff *s);
static inline bool pskb_may_pull(struct sk_buff *s, unsigned int n)
{ return n <= skb_headlen(s) || (n <= s->len && skb_linearize(s) == 0); }
static inline void *pskb_pull(struct sk_buff *s, unsigned int n) { return skb_pull(s, n); }
static inline void __skb_trim(struct sk_buff *s, unsigned int len) { s->len = len; s->tail = s->data + len; }
static inline void skb_trim(struct sk_buff *s, unsigned int len) { if (s->len > len) __skb_trim(s, len); }
static inline int pskb_trim(struct sk_buff *s, unsigned int len) { skb_trim(s, len); return 0; }
static inline int skb_cow_head(struct sk_buff *s, unsigned int headroom)
{ int d = (int)headroom - (int)skb_headroom(s); return d > 0 ? pskb_expand_head(s, ALIGN(d, NET_SKB_PAD), 0, GFP_ATOMIC) : 0; }
static inline void skb_orphan(struct sk_buff *s) { if (s->destructor) s->destructor(s); s->destructor = NULL; s->sk = NULL; }
static inline u16 skb_get_queue_mapping(const struct sk_buff *s) { return s->queue_mapping; }
static inline void skb_set_queue_mapping(struct sk_buff *s, u16 q) { s->queue_mapping = q; }
static inline void skb_checksum_none_assert(const struct sk_buff *s) { (void)s; }
static inline unsigned char *skb_mac_header(const struct sk_buff *s) { return s->head + s->mac_header; }
static inline unsigned char *skb_network_header(const struct sk_buff *s) { return s->head + s->network_header; }
static inline unsigned char *skb_transport_header(const struct sk_buff *s) { return s->head + s->transport_header; }
static inline void skb_reset_mac_header(struct sk_buff *s) { s->mac_header = (u16)(s->data - s->head); }
static inline void skb_reset_network_header(struct sk_buff *s) { s->network_header = (u16)(s->data - s->head); }
static inline void skb_reset_transport_header(struct sk_buff *s) { s->transport_header = (u16)(s->data - s->head); }
static inline void skb_set_mac_header(struct sk_buff *s, int o) { s->mac_header = (u16)(s->data - s->head + o); }
static inline void skb_set_network_header(struct sk_buff *s, int o) { s->network_header = (u16)(s->data - s->head + o); }
static inline void skb_set_transport_header(struct sk_buff *s, int o) { s->transport_header = (u16)(s->data - s->head + o); }
static inline int skb_network_offset(const struct sk_buff *s) { return (int)(skb_network_header(s) - s->data); }
static inline int skb_transport_offset(const struct sk_buff *s) { return (int)(skb_transport_header(s) - s->data); }
static inline void skb_copy_from_linear_data(const struct sk_buff *s, void *to, unsigned int n) { memcpy(to, s->data, n); }
static inline void skb_copy_to_linear_data(struct sk_buff *s, const void *f, unsigned int n) { memcpy(s->data, f, n); }
static inline int skb_copy_bits(const struct sk_buff *s, int off, void *to, int n)
{ if (off < 0 || (unsigned)(off + n) > s->len) return -14; memcpy(to, s->data + off, (size_t)n); return 0; }
static inline void *skb_header_pointer(const struct sk_buff *s, int off, int n, void *buf)
{ (void)buf; return (unsigned)(off + n) <= s->len ? s->data + off : NULL; }
static inline bool skb_cloned(const struct sk_buff *s) { return s->cloned; }
static inline ktime_t skb_get_ktime(const struct sk_buff *s) { return s->tstamp; }
static inline void skb_mark_not_on_list(struct sk_buff *s) { s->next = NULL; }
static inline void skb_list_del_init(struct sk_buff *s) { __list_del_entry(&s->list); skb_mark_not_on_list(s); }
void napi_consume_skb(struct sk_buff *skb, int budget);

static inline void __skb_queue_head_init(struct sk_buff_head *l)
{ l->prev = l->next = (struct sk_buff *)l; l->qlen = 0; }
static inline void skb_queue_head_init(struct sk_buff_head *l) { spin_lock_init(&l->lock); __skb_queue_head_init(l); }
#define skb_queue_head_init_class(l, k) skb_queue_head_init(l)
static inline u32 skb_queue_len(const struct sk_buff_head *l) { return READ_ONCE(l->qlen); }
#define skb_queue_len_lockless skb_queue_len
static inline bool skb_queue_empty(const struct sk_buff_head *l) { return l->next == (const struct sk_buff *)l; }
#define skb_queue_empty_lockless skb_queue_empty
static inline bool skb_queue_is_last(const struct sk_buff_head *l, const struct sk_buff *s)
{ return s->next == (const struct sk_buff *)l; }
static inline bool skb_queue_is_first(const struct sk_buff_head *l, const struct sk_buff *s)
{ return s->prev == (const struct sk_buff *)l; }
static inline struct sk_buff *skb_peek(const struct sk_buff_head *l)
{ struct sk_buff *s = l->next; return s == (const struct sk_buff *)l ? NULL : s; }
static inline struct sk_buff *skb_peek_tail(const struct sk_buff_head *l)
{ struct sk_buff *s = l->prev; return s == (const struct sk_buff *)l ? NULL : s; }
static inline struct sk_buff *skb_peek_next(struct sk_buff *s, const struct sk_buff_head *l)
{ struct sk_buff *n = s->next; return n == (const struct sk_buff *)l ? NULL : n; }
static inline void __skb_insert(struct sk_buff *n, struct sk_buff *prev, struct sk_buff *next, struct sk_buff_head *l)
{ n->next = next; n->prev = prev; next->prev = n; prev->next = n; l->qlen++; }
static inline void __skb_queue_after(struct sk_buff_head *l, struct sk_buff *prev, struct sk_buff *n)
{ __skb_insert(n, prev, prev->next, l); }
static inline void __skb_queue_before(struct sk_buff_head *l, struct sk_buff *next, struct sk_buff *n)
{ __skb_insert(n, next->prev, next, l); }
static inline void __skb_queue_head(struct sk_buff_head *l, struct sk_buff *n) { __skb_queue_after(l, (struct sk_buff *)l, n); }
static inline void __skb_queue_tail(struct sk_buff_head *l, struct sk_buff *n) { __skb_queue_before(l, (struct sk_buff *)l, n); }
static inline void __skb_unlink(struct sk_buff *s, struct sk_buff_head *l)
{ struct sk_buff *n = s->next, *p = s->prev; l->qlen--; s->next = s->prev = NULL; n->prev = p; p->next = n; }
static inline struct sk_buff *__skb_dequeue(struct sk_buff_head *l)
{ struct sk_buff *s = skb_peek(l); if (s) __skb_unlink(s, l); return s; }
static inline struct sk_buff *__skb_dequeue_tail(struct sk_buff_head *l)
{ struct sk_buff *s = skb_peek_tail(l); if (s) __skb_unlink(s, l); return s; }
static inline void __skb_queue_splice(const struct sk_buff_head *list, struct sk_buff *prev, struct sk_buff *next)
{ struct sk_buff *f = list->next, *la = list->prev; f->prev = prev; prev->next = f; la->next = next; next->prev = la; }
static inline void skb_queue_splice(const struct sk_buff_head *list, struct sk_buff_head *h)
{ if (!skb_queue_empty(list)) { __skb_queue_splice(list, (struct sk_buff *)h, h->next); h->qlen += list->qlen; } }
static inline void skb_queue_splice_init(struct sk_buff_head *list, struct sk_buff_head *h)
{ if (!skb_queue_empty(list)) { __skb_queue_splice(list, (struct sk_buff *)h, h->next); h->qlen += list->qlen; __skb_queue_head_init(list); } }
static inline void skb_queue_splice_tail(const struct sk_buff_head *list, struct sk_buff_head *h)
{ if (!skb_queue_empty(list)) { __skb_queue_splice(list, h->prev, (struct sk_buff *)h); h->qlen += list->qlen; } }
static inline void skb_queue_splice_tail_init(struct sk_buff_head *list, struct sk_buff_head *h)
{ if (!skb_queue_empty(list)) { __skb_queue_splice(list, h->prev, (struct sk_buff *)h); h->qlen += list->qlen; __skb_queue_head_init(list); } }
void skb_queue_head(struct sk_buff_head *l, struct sk_buff *n);
void skb_queue_tail(struct sk_buff_head *l, struct sk_buff *n);
struct sk_buff *skb_dequeue(struct sk_buff_head *l);
struct sk_buff *skb_dequeue_tail(struct sk_buff_head *l);
void skb_unlink(struct sk_buff *s, struct sk_buff_head *l);
void skb_queue_purge(struct sk_buff_head *l);
#define __skb_queue_purge skb_queue_purge
#define skb_queue_walk(q, s) for ((s) = (q)->next; (s) != (struct sk_buff *)(q); (s) = (s)->next)
#define skb_queue_walk_safe(q, s, t) \
	for ((s) = (q)->next, (t) = (s)->next; (s) != (struct sk_buff *)(q); (s) = (t), (t) = (s)->next)
#define skb_queue_reverse_walk(q, s) for ((s) = (q)->prev; (s) != (struct sk_buff *)(q); (s) = (s)->prev)
#define skb_queue_walk_from_safe(q, s, t) for ((t) = (s)->next; (s) != (struct sk_buff *)(q); (s) = (t), (t) = (s)->next)
#define skb_list_walk_safe(first, s, n) for ((s) = (first), (n) = (s) ? (s)->next : NULL; (s); (s) = (n), (n) = (s) ? (s)->next : NULL)
#endif
