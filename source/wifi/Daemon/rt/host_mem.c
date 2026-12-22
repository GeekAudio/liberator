/*
 * host_mem.c
 * RTW89 for macOS
 *
 * The macOS half of the allocator.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdlib.h>
#include <string.h>
#include <malloc/malloc.h>

#include <lkpi/host.h>

void *lkpi_host_alloc(size_t n, int zero)
{

	if (n == 0)
		n = 1;
	void *p = NULL;
	if (posix_memalign(&p, LKPI_HOST_ALLOC_ALIGNMENT, n) != 0)
		return NULL;
	if (zero)
		memset(p, 0, n);
	return p;
}

void *lkpi_host_realloc(void *p, size_t n)
{
	void *fresh;
	size_t old;
	if (n == 0)
		n = 1;
	if (p == NULL)
		return lkpi_host_alloc(n, 0);
	old = malloc_size(p);
	fresh = lkpi_host_alloc(n, 0);
	if (fresh == NULL)
		return NULL;
	memcpy(fresh, p, old < n ? old : n);
	free(p);
	return fresh;
}

void lkpi_host_free(void *p)
{
	free(p);
}

size_t lkpi_host_usable_size(const void *p)
{
	if (!p)
		return 0;
	return malloc_size(p);
}
