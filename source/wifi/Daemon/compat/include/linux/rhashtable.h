/*
 * rhashtable.h
 * RTW89 for macOS
 *
 * Declarations of the resizable hash table calls the ath11k / ath12k drivers make: rhashtable_init, rhashtable_destroy,
 * rhashtable_free_and_destroy and the *_fast lookup, remove, insert and lookup_get_insert forms. The *_fast forms take the parameter
 * block by value, as in the Linux API. All are declared only; the runtime defines what it needs.
 *
 * Written for this port from the public API; no Linux source text is copied.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef NMX_RHASHTABLE_H
#define NMX_RHASHTABLE_H
#include <linux/rhashtable-types.h>

int rhashtable_init(struct rhashtable *ht, const struct rhashtable_params *params);
void rhashtable_destroy(struct rhashtable *ht);
void rhashtable_free_and_destroy(struct rhashtable *ht, void (*free_fn)(void *ptr, void *arg), void *arg);
void *rhashtable_lookup_fast(struct rhashtable *ht, const void *key, const struct rhashtable_params params);
int rhashtable_remove_fast(struct rhashtable *ht, struct rhash_head *obj, const struct rhashtable_params params);
int rhashtable_insert_fast(struct rhashtable *ht, struct rhash_head *obj, const struct rhashtable_params params);
void *rhashtable_lookup_get_insert_fast(struct rhashtable *ht, struct rhash_head *obj, const struct rhashtable_params params);
#endif
