/*
 * idr.h
 * RTW89 for macOS
 *
 * <linux/idr.h>: integer id to pointer map. Like Linux's, it takes no lock of its own: the caller serializes. A NULL pointer is a
 * valid entry (the id stays taken). Written for the daemon: a flat table that grows by doubling, ids from the lowest free one at or
 * above the start, or cyclic.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_IDR_H
#define LKPI_IDR_H

struct idr {
	void **ptr;
	unsigned char *used;
	unsigned int cap;
	unsigned int count;
	unsigned int cursor;
};

#define IDR_INIT(name) { 0 }
#define DEFINE_IDR(name) struct idr name = IDR_INIT(name)
void idr_init(struct idr *idr);
void idr_init_base(struct idr *idr, int base);
int idr_alloc(struct idr *idr, void *ptr, int start, int end, gfp_t gfp);
int idr_alloc_cyclic(struct idr *idr, void *ptr, int start, int end, gfp_t gfp);
void *idr_find(const struct idr *idr, unsigned long id);
void *idr_remove(struct idr *idr, unsigned long id);
void *idr_replace(struct idr *idr, void *ptr, unsigned long id);
void *idr_get_next(struct idr *idr, int *nextid);
int idr_for_each(const struct idr *idr, int (*fn)(int id, void *p, void *data), void *data);
void idr_destroy(struct idr *idr);
bool idr_is_empty(const struct idr *idr);
#define idr_preload(gfp) do { } while (0)
#define idr_preload_end() do { } while (0)
#define idr_for_each_entry(idr, entry, id) \
	for ((id) = 0; ((entry) = idr_get_next((idr), &(id))) != NULL; (id) += 1)
#endif
