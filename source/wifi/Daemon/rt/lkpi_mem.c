/*
 * lkpi_mem.c
 * RTW89 for macOS
 *
 * The kmalloc family, string helpers, kmem_cache and MMIO tracing.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

static unsigned long alloc_live;
static unsigned long alloc_total;
static u64 alloc_live_bytes;

void lkpi_mem_stats(unsigned long *live, unsigned long *total, u64 *bytes)
{
	if (live)
		*live = __atomic_load_n(&alloc_live, __ATOMIC_RELAXED);
	if (total)
		*total = __atomic_load_n(&alloc_total, __ATOMIC_RELAXED);
	if (bytes)
		*bytes = __atomic_load_n(&alloc_live_bytes, __ATOMIC_RELAXED);
}

static void *track(void *p)
{
	if (!p)
		return NULL;
	__atomic_fetch_add(&alloc_live, 1, __ATOMIC_RELAXED);
	__atomic_fetch_add(&alloc_total, 1, __ATOMIC_RELAXED);
	__atomic_fetch_add(&alloc_live_bytes, (u64)lkpi_host_usable_size(p), __ATOMIC_RELAXED);
	return p;
}

void *kmalloc(size_t size, gfp_t flags)
{
	return track(lkpi_host_alloc(size, (flags & __GFP_ZERO) ? 1 : 0));
}

void *kzalloc(size_t size, gfp_t flags)
{
	(void)flags;
	return track(lkpi_host_alloc(size, 1));
}

void *krealloc(const void *p, size_t size, gfp_t flags)
{
	void *n;
	size_t old = p ? lkpi_host_usable_size(p) : 0;

	(void)flags;
	n = lkpi_host_realloc((void *)p, size);
	if (!n)
		return NULL;
	if (!p) {
		return track(n);
	}

	__atomic_fetch_add(&alloc_live_bytes, (u64)lkpi_host_usable_size(n), __ATOMIC_RELAXED);
	__atomic_fetch_sub(&alloc_live_bytes, (u64)old, __ATOMIC_RELAXED);
	return n;
}

void kfree(const void *p)
{
	if (!p)
		return;
	__atomic_fetch_sub(&alloc_live, 1, __ATOMIC_RELAXED);
	__atomic_fetch_sub(&alloc_live_bytes, (u64)lkpi_host_usable_size(p), __ATOMIC_RELAXED);
	lkpi_host_free((void *)p);
}

void kfree_sensitive(const void *p)
{
	if (!p)
		return;

	memset((void *)p, 0, lkpi_host_usable_size(p));
	kfree(p);
}

size_t ksize(const void *p)
{
	return lkpi_host_usable_size(p);
}

void *kmemdup(const void *src, size_t len, gfp_t gfp)
{
	void *p;

	if (!src)
		return NULL;
	p = kmalloc(len, gfp);
	if (!p)
		return NULL;
	memcpy(p, src, len);
	return p;
}

char *kstrdup(const char *s, gfp_t gfp)
{
	size_t n;
	char *p;

	if (!s)
		return NULL;
	n = strlen(s) + 1;
	p = (char *)kmalloc(n, gfp);
	if (p)
		memcpy(p, s, n);
	return p;
}

char *kstrndup(const char *s, size_t max, gfp_t gfp)
{
	size_t n;
	char *p;

	if (!s)
		return NULL;
	n = strnlen(s, max);
	p = (char *)kmalloc(n + 1, gfp);
	if (p) {
		memcpy(p, s, n);
		p[n] = '\0';
	}
	return p;
}

char *kasprintf(gfp_t gfp, const char *fmt, ...)
{
	va_list ap;
	int n;
	char *p;

	va_start(ap, fmt);
	n = lkpi_vsnprintf(NULL, 0, fmt, ap);
	va_end(ap);
	if (n < 0)
		return NULL;
	p = (char *)kmalloc((size_t)n + 1, gfp);
	if (!p)
		return NULL;
	va_start(ap, fmt);
	lkpi_vsnprintf(p, (size_t)n + 1, fmt, ap);
	va_end(ap);
	return p;
}

/* freed with the daemon, not with the device: the daemon owns one device for its whole life */
char *devm_kasprintf(struct device *dev, gfp_t gfp, const char *fmt, ...)
{
	va_list ap;
	int n;
	char *p;

	(void)dev;
	va_start(ap, fmt);
	n = lkpi_vsnprintf(NULL, 0, fmt, ap);
	va_end(ap);
	if (n < 0)
		return NULL;
	p = (char *)kmalloc((size_t)n + 1, gfp);
	if (!p)
		return NULL;
	va_start(ap, fmt);
	lkpi_vsnprintf(p, (size_t)n + 1, fmt, ap);
	va_end(ap);
	return p;
}

void *memchr_inv(const void *s, int c, size_t n)
{
	const unsigned char *p = (const unsigned char *)s;
	unsigned char v = (unsigned char)c;

	while (n--) {
		if (*p != v)
			return (void *)p;
		p++;
	}
	return NULL;
}

ssize_t (strscpy)(char *dst, const char *src, size_t size)
{
	size_t i;

	if (size == 0)
		return -E2BIG;
	for (i = 0; i < size - 1 && src[i]; i++)
		dst[i] = src[i];
	dst[i] = '\0';

	return src[i] ? -E2BIG : (ssize_t)i;
}

ssize_t strscpy_pad(char *dst, const char *src, size_t size)
{
	ssize_t r = strscpy(dst, src, size);
	size_t written = r < 0 ? (size ? size - 1 : 0) : (size_t)r;

	if (size > written + 1)
		memset(dst + written + 1, 0, size - written - 1);
	return r;
}

char *skip_spaces(const char *s)
{
	while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\f' || *s == '\v')
		s++;
	return (char *)s;
}

char *strim(char *s)
{
	char *e;

	s = skip_spaces(s);
	e = s + strlen(s);
	while (e > s) {
		char c = e[-1];

		if (c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\f' && c != '\v')
			break;
		e--;
	}
	*e = '\0';
	return s;
}

struct kmem_cache {
	char name[32];
	unsigned int size;
	unsigned int align;
	unsigned long flags;
	void (*ctor)(void *);
	unsigned long live;
};

struct kmem_cache *kmem_cache_create(const char *name, unsigned int size, unsigned int align, unsigned long flags,
				     void *ctor)
{
	struct kmem_cache *c = (struct kmem_cache *)kzalloc(sizeof(*c), GFP_KERNEL);

	if (!c)
		return NULL;
	lkpi_snprintf(c->name, sizeof(c->name), "%s", name ? name : "cache");
	c->size = size;
	c->align = align;
	c->flags = flags;
	c->ctor = (void (*)(void *))ctor;
	return c;
}

void kmem_cache_destroy(struct kmem_cache *c)
{
	if (!c)
		return;

	if (c->live)
		lkpi_warn(__FILE__, __LINE__, "kmem_cache_destroy with live objects", "cache %s has %lu live",
			  c->name, c->live);
	kfree(c);
}

void *kmem_cache_alloc(struct kmem_cache *c, gfp_t f)
{
	void *p;

	if (!c)
		return NULL;
	p = kmalloc(c->size, f);
	if (!p)
		return NULL;
	__atomic_fetch_add(&c->live, 1, __ATOMIC_RELAXED);
	if (c->ctor)
		c->ctor(p);
	return p;
}

void *kmem_cache_zalloc(struct kmem_cache *c, gfp_t f)
{
	void *p;

	if (!c)
		return NULL;
	p = kzalloc(c->size, f);
	if (!p)
		return NULL;
	__atomic_fetch_add(&c->live, 1, __ATOMIC_RELAXED);

	return p;
}

void kmem_cache_free(struct kmem_cache *c, void *p)
{
	if (!p)
		return;
	if (c)
		__atomic_fetch_sub(&c->live, 1, __ATOMIC_RELAXED);
	kfree(p);
}

int lkpi_mmio_trace_on;

static const volatile void *mmio_base;
static size_t mmio_len;

void lkpi_mmio_set_base(const volatile void *base, size_t len)
{
	mmio_base = base;
	mmio_len = len;
	{
		const char *e = lkpi_host_getenv("LKPI_MMIO_TRACE");

		if (e && *e && *e != '0')
			lkpi_mmio_trace_on = 1;
	}
}

void lkpi_mmio_trace(int write, unsigned width, const volatile void __iomem *addr, u64 val)
{
	const char *w = write ? "W" : "R";

	if (mmio_base && (const volatile char *)addr >= (const volatile char *)mmio_base &&
	    (const volatile char *)addr < (const volatile char *)mmio_base + mmio_len) {
		printk(KERN_DEBUG "mmio %s%u bar2+0x%05zx 0x%0*llx\n", w, width * 8,
		       (size_t)((const volatile char *)addr - (const volatile char *)mmio_base),
		       (int)(width * 2), (unsigned long long)val);
		return;
	}

	printk(KERN_DEBUG "mmio %s%u %p 0x%0*llx  (outside bar2)\n", w, width * 8, (void *)(uintptr_t)addr,
	       (int)(width * 2), (unsigned long long)val);
}
