/*
 * list.h
 * RTW89 for macOS
 *
 * Linux's intrusive doubly linked list, hlist, and the RCU list walkers (the RCU flavour is the plain.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_LIST_H
#define LKPI_LIST_H
#include <lkpi/types.h>

struct list_head { struct list_head *next, *prev; };
struct hlist_head { struct hlist_node *first; };
struct hlist_node { struct hlist_node *next, **pprev; };

#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)
#define LIST_POISON1 ((void *)0x100)
#define LIST_POISON2 ((void *)0x122)
static inline void INIT_LIST_HEAD(struct list_head *l) { WRITE_ONCE(l->next, l); l->prev = l; }
static inline void __list_add(struct list_head *n, struct list_head *prev, struct list_head *next)
{ next->prev = n; n->next = next; n->prev = prev; WRITE_ONCE(prev->next, n); }
static inline void list_add(struct list_head *n, struct list_head *h) { __list_add(n, h, h->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *h) { __list_add(n, h->prev, h); }
static inline void __list_del(struct list_head *prev, struct list_head *next) { next->prev = prev; WRITE_ONCE(prev->next, next); }
static inline void __list_del_entry(struct list_head *e) { __list_del(e->prev, e->next); }

static inline void list_del(struct list_head *e) { __list_del_entry(e); e->next = LIST_POISON1; e->prev = LIST_POISON2; }
static inline void list_del_init(struct list_head *e) { __list_del_entry(e); INIT_LIST_HEAD(e); }
static inline void list_replace(struct list_head *o, struct list_head *n)
{ n->next = o->next; n->next->prev = n; n->prev = o->prev; n->prev->next = n; }
static inline void list_move(struct list_head *e, struct list_head *h) { __list_del_entry(e); list_add(e, h); }
static inline void list_move_tail(struct list_head *e, struct list_head *h) { __list_del_entry(e); list_add_tail(e, h); }
static inline bool list_empty(const struct list_head *h) { return READ_ONCE(h->next) == h; }
static inline bool list_empty_careful(const struct list_head *h) { return h->next == h && h->prev == h; }
static inline bool list_is_last(const struct list_head *e, const struct list_head *h) { return e->next == h; }
static inline bool list_is_first(const struct list_head *e, const struct list_head *h) { return e->prev == h; }
static inline bool list_is_singular(const struct list_head *h) { return !list_empty(h) && h->next == h->prev; }
static inline bool list_is_head(const struct list_head *e, const struct list_head *h) { return e == h; }
static inline size_t list_count_nodes(const struct list_head *h)
{ size_t n = 0; for (const struct list_head *p = h->next; p != h; p = p->next) n++; return n; }
static inline void __list_splice(const struct list_head *l, struct list_head *prev, struct list_head *next)
{ struct list_head *f = l->next, *la = l->prev; f->prev = prev; prev->next = f; la->next = next; next->prev = la; }
static inline void list_splice(const struct list_head *l, struct list_head *h) { if (!list_empty(l)) __list_splice(l, h, h->next); }
static inline void list_splice_tail(struct list_head *l, struct list_head *h) { if (!list_empty(l)) __list_splice(l, h->prev, h); }
static inline void list_splice_init(struct list_head *l, struct list_head *h)
{ if (!list_empty(l)) { __list_splice(l, h, h->next); INIT_LIST_HEAD(l); } }
static inline void list_splice_tail_init(struct list_head *l, struct list_head *h)
{ if (!list_empty(l)) { __list_splice(l, h->prev, h); INIT_LIST_HEAD(l); } }
static inline void list_cut_position(struct list_head *l, struct list_head *h, struct list_head *e)
{
	if (list_empty(h) || (list_is_singular(h) && h->next != e && h != e))
		return;
	if (e == h) { INIT_LIST_HEAD(l); return; }
	struct list_head *nf = e->next;
	l->next = h->next; l->next->prev = l; l->prev = e; e->next = l; h->next = nf; nf->prev = h;
}

#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(h, type, member) list_entry((h)->next, type, member)
#define list_last_entry(h, type, member) list_entry((h)->prev, type, member)
#define list_first_entry_or_null(h, type, member) ({ struct list_head *_lf_h = (h), *_lf_p = READ_ONCE(_lf_h->next); \
	_lf_p != _lf_h ? list_entry(_lf_p, type, member) : NULL; })
#define list_next_entry(pos, member) list_entry((pos)->member.next, __typeof__(*(pos)), member)
#define list_prev_entry(pos, member) list_entry((pos)->member.prev, __typeof__(*(pos)), member)
#define list_entry_is_head(pos, h, member) (&(pos)->member == (h))
#define list_for_each(pos, h) for ((pos) = (h)->next; (pos) != (h); (pos) = (pos)->next)
#define list_for_each_safe(pos, n, h) for ((pos) = (h)->next, (n) = (pos)->next; (pos) != (h); (pos) = (n), (n) = (pos)->next)
#define list_for_each_entry(pos, h, member) \
	for ((pos) = list_first_entry(h, __typeof__(*(pos)), member); !list_entry_is_head(pos, h, member); \
	     (pos) = list_next_entry(pos, member))
#define list_for_each_entry_reverse(pos, h, member) \
	for ((pos) = list_last_entry(h, __typeof__(*(pos)), member); !list_entry_is_head(pos, h, member); \
	     (pos) = list_prev_entry(pos, member))
#define list_for_each_entry_safe(pos, n, h, member) \
	for ((pos) = list_first_entry(h, __typeof__(*(pos)), member), (n) = list_next_entry(pos, member); \
	     !list_entry_is_head(pos, h, member); (pos) = (n), (n) = list_next_entry(n, member))
#define list_for_each_entry_safe_reverse(pos, n, h, member) \
	for ((pos) = list_last_entry(h, __typeof__(*(pos)), member), (n) = list_prev_entry(pos, member); \
	     !list_entry_is_head(pos, h, member); (pos) = (n), (n) = list_prev_entry(n, member))
#define list_for_each_entry_continue(pos, h, member) \
	for ((pos) = list_next_entry(pos, member); !list_entry_is_head(pos, h, member); (pos) = list_next_entry(pos, member))
#define list_for_each_entry_from(pos, h, member) \
	for (; !list_entry_is_head(pos, h, member); (pos) = list_next_entry(pos, member))
#define list_prepare_entry(pos, h, member) ((pos) ? : list_entry(h, __typeof__(*(pos)), member))

#define list_add_rcu list_add
#define list_add_tail_rcu list_add_tail
#define list_del_rcu(e) __list_del_entry(e)
#define list_replace_rcu list_replace
#define list_entry_rcu(ptr, type, member) container_of(READ_ONCE(ptr), type, member)
#define list_first_or_null_rcu list_first_entry_or_null
#define list_for_each_entry_rcu(pos, h, member, ...) list_for_each_entry(pos, h, member)

#define HLIST_HEAD_INIT { .first = NULL }
#define HLIST_HEAD(name) struct hlist_head name = { .first = NULL }
#define INIT_HLIST_HEAD(p) ((p)->first = NULL)
static inline void INIT_HLIST_NODE(struct hlist_node *h) { h->next = NULL; h->pprev = NULL; }
static inline bool hlist_unhashed(const struct hlist_node *h) { return !h->pprev; }
static inline bool hlist_empty(const struct hlist_head *h) { return !READ_ONCE(h->first); }
static inline void __hlist_del(struct hlist_node *n)
{ struct hlist_node *next = n->next, **pprev = n->pprev; WRITE_ONCE(*pprev, next); if (next) next->pprev = pprev; }
static inline void hlist_del(struct hlist_node *n) { __hlist_del(n); n->next = LIST_POISON1; n->pprev = LIST_POISON2; }
static inline void hlist_del_init(struct hlist_node *n) { if (!hlist_unhashed(n)) { __hlist_del(n); INIT_HLIST_NODE(n); } }
static inline void hlist_add_head(struct hlist_node *n, struct hlist_head *h)
{ struct hlist_node *f = h->first; n->next = f; if (f) f->pprev = &n->next; WRITE_ONCE(h->first, n); n->pprev = &h->first; }
#define hlist_entry(ptr, type, member) container_of(ptr, type, member)
#define hlist_entry_safe(ptr, type, member) ({ __typeof__(ptr) _he_p = (ptr); _he_p ? hlist_entry(_he_p, type, member) : NULL; })
#define hlist_for_each_entry(pos, h, member) \
	for ((pos) = hlist_entry_safe((h)->first, __typeof__(*(pos)), member); pos; \
	     (pos) = hlist_entry_safe((pos)->member.next, __typeof__(*(pos)), member))
#define hlist_for_each_entry_safe(pos, n, h, member) \
	for ((pos) = hlist_entry_safe((h)->first, __typeof__(*(pos)), member); \
	     (pos) && ({ (n) = (pos)->member.next; 1; }); (pos) = hlist_entry_safe(n, __typeof__(*(pos)), member))
#define hlist_add_head_rcu hlist_add_head
#define hlist_del_rcu __hlist_del
#define hlist_for_each_entry_rcu(pos, h, member, ...) hlist_for_each_entry(pos, h, member)
#endif
