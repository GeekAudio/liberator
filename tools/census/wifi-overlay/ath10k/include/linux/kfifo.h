/*
 * kfifo.h
 * RTW89 for macOS
 *
 * The typed pointer-style FIFO the Wi-Fi drivers use: DECLARE_KFIFO_PTR, kfifo_alloc, kfifo_free, kfifo_put, kfifo_get, kfifo_in,
 * kfifo_out, kfifo_len, kfifo_is_empty, kfifo_is_full, kfifo_avail, kfifo_size, kfifo_reset. Power-of-two ring indexed by free-running
 * in / out counters. Not thread-safe by itself, like the originals: callers serialise (single producer, single consumer).
 *
 * Written for this port from the public API (names, argument order, return values); no Linux source text is copied.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef NMX_KFIFO_H
#define NMX_KFIFO_H
#include <lkpi/lkpi.h>
#include <linux/kernel.h>

#define DECLARE_KFIFO_PTR(fifo, type) struct { unsigned int in, out, mask; type *data; } fifo

static inline unsigned int nmx_kfifo_pow2(unsigned int n) { unsigned int p = 1; while (p < n) p <<= 1; return p; }

#define kfifo_initialized(fifo) ((fifo)->mask != 0)
#define kfifo_size(fifo) ((fifo)->mask + 1)
#define kfifo_len(fifo) ((unsigned int)((fifo)->in - (fifo)->out))
#define kfifo_is_empty(fifo) ((fifo)->in == (fifo)->out)
#define kfifo_is_full(fifo) (kfifo_len(fifo) > (fifo)->mask)
#define kfifo_avail(fifo) (kfifo_size(fifo) - kfifo_len(fifo))
#define kfifo_reset(fifo) ((fifo)->in = (fifo)->out = 0)
#define kfifo_alloc(fifo, size, gfp_mask) ({ \
	unsigned int __n = nmx_kfifo_pow2(size); \
	(fifo)->in = (fifo)->out = 0; \
	(fifo)->data = kcalloc(__n, sizeof(*(fifo)->data), gfp_mask); \
	(fifo)->mask = (fifo)->data ? __n - 1 : 0; \
	(fifo)->data ? 0 : -ENOMEM; })
#define kfifo_free(fifo) ({ kfree((fifo)->data); (fifo)->data = NULL; (fifo)->in = (fifo)->out = (fifo)->mask = 0; })
#define kfifo_put(fifo, val) ({ \
	unsigned int __ok = !kfifo_is_full(fifo); \
	if (__ok) (fifo)->data[(fifo)->in++ & (fifo)->mask] = (val); \
	__ok; })
#define kfifo_get(fifo, valp) ({ \
	unsigned int __ok = !kfifo_is_empty(fifo); \
	if (__ok) *(valp) = (fifo)->data[(fifo)->out++ & (fifo)->mask]; \
	__ok; })
#define kfifo_in(fifo, buf, n) ({ \
	unsigned int __i = 0, __n = (n); \
	while (__i < __n && !kfifo_is_full(fifo)) { (fifo)->data[(fifo)->in++ & (fifo)->mask] = (buf)[__i]; __i++; } \
	__i; })
#define kfifo_out(fifo, buf, n) ({ \
	unsigned int __i = 0, __n = (n); \
	while (__i < __n && !kfifo_is_empty(fifo)) { (buf)[__i] = (fifo)->data[(fifo)->out++ & (fifo)->mask]; __i++; } \
	__i; })
#endif
