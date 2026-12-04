/*
 * rhashtable-types.h
 * RTW89 for macOS
 *
 * The types of the resizable hash table: rhash_head, rhlist_head, rhashtable_params, rhashtable, rhltable and the callback typedefs.\n * Only the members drivers set in rhashtable_params are meaningful here; the rest of struct rhashtable is the runtime's own.
 *
 * Written for this port from the public API (names, argument order, return values); no Linux source text is copied.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef LKPI_RHASHTABLE_TYPES_H
#define LKPI_RHASHTABLE_TYPES_H
#include <lkpi/lkpi.h>

struct rhash_head { struct rhash_head *next; };
struct rhlist_head { struct rhash_head rhead; struct rhlist_head *next; };
struct rhashtable;
struct rhashtable_compare_arg { struct rhashtable *ht; const void *key; };
typedef u32 (*rht_hashfn_t)(const void *data, u32 len, u32 seed);
typedef u32 (*rht_obj_hashfn_t)(const void *data, u32 len, u32 seed);
typedef int (*rht_obj_cmpfn_t)(struct rhashtable_compare_arg *arg, const void *obj);

struct rhashtable_params {
	u16 nelem_hint;
	u16 key_len;
	u16 key_offset;
	u16 head_offset;
	unsigned int max_size;
	u16 min_size;
	bool automatic_shrinking;
	rht_hashfn_t hashfn;
	rht_obj_hashfn_t obj_hashfn;
	rht_obj_cmpfn_t obj_cmpfn;
};
struct rhashtable {
	void *tbl;
	unsigned int key_len;
	unsigned int max_elems;
	struct rhashtable_params p;
	bool rhlist;
	struct mutex mutex;
	spinlock_t lock;
	atomic_t nelems;
};
struct rhltable { struct rhashtable ht; };
#endif
