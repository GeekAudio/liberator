/*
 * hashtable.h
 * RTW89 for macOS
 *
 * Fixed-size hash tables over the hlist the port already has: DEFINE_HASHTABLE, DECLARE_HASHTABLE, hash_init, hash_add, hash_del,
 * hash_empty, hash_for_each, hash_for_each_safe, hash_for_each_possible, hash_for_each_possible_safe, hash_min, HASH_SIZE, HASH_BITS.
 * The bucket is chosen by a multiplicative hash (the 32-bit Fibonacci constant), so entries land in different buckets from Linux; nothing
 * depends on the bucket order.
 *
 * Written for this port from the public API (names, argument order, return values); no Linux source text is copied.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef LKPI_HASHTABLE_H
#define LKPI_HASHTABLE_H
#include <lkpi/lkpi.h>

#ifndef hash_32
static inline u32 hash_32(u32 val, unsigned int bits) { return (u32)(val * 0x9e3779b1u) >> (32 - bits); }
static inline u32 hash_64(u64 val, unsigned int bits) { return (u32)((val * 0x9e3779b97f4a7c15ull) >> (64 - bits)); }
#define hash_long(val, bits) hash_64((u64)(val), bits)
#endif
#ifndef __read_mostly
#define __read_mostly
#endif

#define DEFINE_HASHTABLE(name, bits) struct hlist_head name[1 << (bits)] = { [0 ... ((1 << (bits)) - 1)] = HLIST_HEAD_INIT }
#define DECLARE_HASHTABLE(name, bits) struct hlist_head name[1 << (bits)]
#define HASH_SIZE(name) ((unsigned int)ARRAY_SIZE(name))
#define HASH_BITS(name) ((unsigned int)ilog2(HASH_SIZE(name)))
#define hash_min(val, bits) (sizeof(val) <= 4 ? hash_32((u32)(val), bits) : hash_long(val, bits))

static inline void __hash_init(struct hlist_head *ht, unsigned int size)
{
	unsigned int i;
	for (i = 0; i < size; i++)
		INIT_HLIST_HEAD(&ht[i]);
}
#define hash_init(ht) __hash_init(ht, HASH_SIZE(ht))
#define hash_add(ht, node, key) hlist_add_head(node, &(ht)[hash_min(key, HASH_BITS(ht))])
static inline bool hash_hashed(struct hlist_node *node) { return !hlist_unhashed(node); }
static inline bool __hash_empty(struct hlist_head *ht, unsigned int size)
{
	unsigned int i;
	for (i = 0; i < size; i++)
		if (!hlist_empty(&ht[i]))
			return false;
	return true;
}
#define hash_empty(ht) __hash_empty(ht, HASH_SIZE(ht))
static inline void hash_del(struct hlist_node *node) { hlist_del_init(node); }

#define hash_for_each(ht, bkt, obj, member) \
	for ((bkt) = 0; (bkt) < HASH_SIZE(ht); (bkt)++) hlist_for_each_entry(obj, &(ht)[bkt], member)
#define hash_for_each_safe(ht, bkt, tmp, obj, member) \
	for ((bkt) = 0; (bkt) < HASH_SIZE(ht); (bkt)++) hlist_for_each_entry_safe(obj, tmp, &(ht)[bkt], member)
#define hash_for_each_possible(ht, obj, member, key) \
	hlist_for_each_entry(obj, &(ht)[hash_min(key, HASH_BITS(ht))], member)
#define hash_for_each_possible_safe(ht, obj, tmp, member, key) \
	hlist_for_each_entry_safe(obj, tmp, &(ht)[hash_min(key, HASH_BITS(ht))], member)
/* RCU forms: the port has no RCU, so they are the plain forms */
#define hash_add_rcu hash_add
#define hash_del_rcu hash_del
#define hash_for_each_rcu hash_for_each
#define hash_for_each_possible_rcu(ht, obj, member, key, ...) hash_for_each_possible(ht, obj, member, key)
#endif
