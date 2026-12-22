/*
 * lkpi_idr.c
 * RTW89 for macOS
 *
 * IDR: a flat table, grown by doubling. Ids are small (queue and peer slots), so the table stays short. No lock: the caller's, as on
 * Linux.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>

#include "lkpi_rt.h"

#define IDR_MAX_ID 0x7fffffff
#define IDR_TABLE_LIMIT (1u << 24)	/* 16M slots: a runaway end value must fail, not eat the heap */

void idr_init(struct idr *idr)
{
	memset(idr, 0, sizeof(*idr));
}

void idr_init_base(struct idr *idr, int base)
{
	idr_init(idr);
	idr->cursor = base > 0 ? (unsigned int)base : 0;
}

static int idr_grow(struct idr *idr, unsigned int need)
{
	unsigned int cap = idr->cap ? idr->cap : 8;
	void **p;
	unsigned char *u;

	if (need >= IDR_TABLE_LIMIT)
		return -ENOSPC;
	while (cap <= need)
		cap *= 2;
	if (cap == idr->cap)
		return 0;
	p = krealloc(idr->ptr, (size_t)cap * sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	idr->ptr = p;
	u = krealloc(idr->used, cap, GFP_KERNEL);
	if (!u)
		return -ENOMEM;
	idr->used = u;
	memset(idr->ptr + idr->cap, 0, (size_t)(cap - idr->cap) * sizeof(*p));
	memset(idr->used + idr->cap, 0, cap - idr->cap);
	idr->cap = cap;
	return 0;
}

static int idr_take(struct idr *idr, void *ptr, unsigned int id)
{
	int rc = idr_grow(idr, id);

	if (rc)
		return rc;
	idr->ptr[id] = ptr;
	idr->used[id] = 1;
	idr->count++;
	return (int)id;
}

int idr_alloc(struct idr *idr, void *ptr, int start, int end, gfp_t gfp)
{
	unsigned int id, last;

	(void)gfp;
	if (start < 0)
		return -EINVAL;
	last = (end <= 0 || end > IDR_MAX_ID) ? (unsigned int)IDR_MAX_ID : (unsigned int)end - 1;
	if ((unsigned int)start > last)
		return -ENOSPC;
	for (id = (unsigned int)start; id <= last; id++) {
		if (id >= idr->cap || !idr->used[id])
			return idr_take(idr, ptr, id);
	}
	return -ENOSPC;
}

int idr_alloc_cyclic(struct idr *idr, void *ptr, int start, int end, gfp_t gfp)
{
	int id, base = (idr->cursor > (unsigned int)start) ? (int)idr->cursor : start;

	id = idr_alloc(idr, ptr, base, end, gfp);
	if (id == -ENOSPC && base > start)
		id = idr_alloc(idr, ptr, start, base, gfp);
	if (id >= 0)
		idr->cursor = (unsigned int)id + 1;
	return id;
}

void *idr_find(const struct idr *idr, unsigned long id)
{
	return (id < idr->cap && idr->used[id]) ? idr->ptr[id] : NULL;
}

void *idr_remove(struct idr *idr, unsigned long id)
{
	void *p;

	if (id >= idr->cap || !idr->used[id])
		return NULL;
	p = idr->ptr[id];
	idr->ptr[id] = NULL;
	idr->used[id] = 0;
	idr->count--;
	return p;
}

void *idr_replace(struct idr *idr, void *ptr, unsigned long id)
{
	void *old;

	if (id >= idr->cap || !idr->used[id])
		return ERR_PTR(-ENOENT);
	old = idr->ptr[id];
	idr->ptr[id] = ptr;
	return old;
}

void *idr_get_next(struct idr *idr, int *nextid)
{
	unsigned int id;

	for (id = *nextid < 0 ? 0 : (unsigned int)*nextid; id < idr->cap; id++) {
		/* as on Linux, an id reserved with a NULL pointer is not returned: NULL means "no more" */
		if (idr->used[id] && idr->ptr[id]) {
			*nextid = (int)id;
			return idr->ptr[id];
		}
	}
	return NULL;
}

int idr_for_each(const struct idr *idr, int (*fn)(int id, void *p, void *data), void *data)
{
	unsigned int id;
	int rc;

	for (id = 0; id < idr->cap; id++) {
		if (!idr->used[id])
			continue;
		rc = fn((int)id, idr->ptr[id], data);
		if (rc)
			return rc;
	}
	return 0;
}

void idr_destroy(struct idr *idr)
{
	kfree(idr->ptr);
	kfree(idr->used);
	memset(idr, 0, sizeof(*idr));
}

bool idr_is_empty(const struct idr *idr)
{
	return idr->count == 0;
}
