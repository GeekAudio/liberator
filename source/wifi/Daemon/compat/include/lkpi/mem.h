/*
 * mem.h
 * RTW89 for macOS
 *
 * kmalloc family, DMA API and MMIO accessors.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_MEM_H
#define LKPI_MEM_H
#include <lkpi/types.h>
#include <lkpi/errno.h>
#include <lkpi/sync.h>

void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
void *memchr(const void *, int, size_t);
size_t strlen(const char *);
size_t strnlen(const char *, size_t);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
int strcasecmp(const char *, const char *);
int strncasecmp(const char *, const char *, size_t);
char *strchr(const char *, int);
char *strrchr(const char *, int);
char *strstr(const char *, const char *);
char *strcpy(char *, const char *);
char *strncpy(char *, const char *, size_t);
char *strcat(char *, const char *);
char *strsep(char **, const char *);
size_t strlcpy(char *, const char *, size_t);
size_t strlcat(char *, const char *, size_t);
void *memchr_inv(const void *s, int c, size_t n);
static inline bool mem_is_zero(const void *s, size_t n) { return !memchr_inv(s, 0, n); }
ssize_t strscpy(char *dst, const char *src, size_t size);
/* Linux 7.x allows strscpy(dst, src) with the size taken from the destination array; the three-argument form is the function above */
#define LKPI_STRSCPY_SEL(_1, _2, _3, name, ...) name
#define LKPI_STRSCPY3(d, s, n) strscpy((d), (s), (n))
#define LKPI_STRSCPY2(d, s) strscpy((d), (s), sizeof(d))
#define strscpy(...) LKPI_STRSCPY_SEL(__VA_ARGS__, LKPI_STRSCPY3, LKPI_STRSCPY2)(__VA_ARGS__)
ssize_t strscpy_pad(char *dst, const char *src, size_t size);
char *strim(char *s);
char *skip_spaces(const char *s);
#define strstrip strim
static inline bool str_has_prefix(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }
static inline const char *str_yes_no(bool v) { return v ? "yes" : "no"; }
static inline const char *str_on_off(bool v) { return v ? "on" : "off"; }
static inline const char *str_enable_disable(bool v) { return v ? "enable" : "disable"; }
static inline const char *str_enabled_disabled(bool v) { return v ? "enabled" : "disabled"; }
static inline const char *str_true_false(bool v) { return v ? "true" : "false"; }
static inline const char *str_read_write(bool v) { return v ? "read" : "write"; }
static inline const char *str_up_down(bool v) { return v ? "up" : "down"; }
static inline const char *str_high_low(bool v) { return v ? "high" : "low"; }
static inline const char *str_plural(size_t n) { return n == 1 ? "" : "s"; }
#define memcpy_and_pad(d, dl, s, sl, p) do { size_t _mp_n = min_t(size_t, (sl), (dl)); memcpy((d), (s), _mp_n); \
	memset((u8 *)(d) + _mp_n, (p), (dl) - _mp_n); } while (0)
#define memset_after(obj, v, member) memset((u8 *)(obj) + offsetofend(__typeof__(*(obj)), member), (v), \
	sizeof(*(obj)) - offsetofend(__typeof__(*(obj)), member))
#define memset_startat(obj, v, member) memset((u8 *)(obj) + offsetof(__typeof__(*(obj)), member), (v), \
	sizeof(*(obj)) - offsetof(__typeof__(*(obj)), member))
#define unsafe_memcpy(d, s, n, justification) memcpy((d), (s), (n))

#define GFP_KERNEL 0x1u
#define GFP_ATOMIC 0x2u
#define GFP_NOWAIT 0x4u
#define GFP_DMA 0x8u
#define GFP_DMA32 0x10u
#define __GFP_ZERO 0x100u
#define __GFP_NOWARN 0x200u
#define __GFP_RETRY_MAYFAIL 0x400u
#define __GFP_NOFAIL 0x800u
#define __GFP_COMP 0x1000u
#define GFP_NOIO GFP_KERNEL
#define GFP_NOFS GFP_KERNEL
void *kmalloc(size_t size, gfp_t flags);
void *kzalloc(size_t size, gfp_t flags);
void *krealloc(const void *p, size_t size, gfp_t flags);
void kfree(const void *p);
void kfree_sensitive(const void *p);
size_t ksize(const void *p);
void *kmemdup(const void *src, size_t len, gfp_t gfp);
char *kstrdup(const char *s, gfp_t gfp);
char *kstrndup(const char *s, size_t n, gfp_t gfp);
char *kasprintf(gfp_t gfp, const char *fmt, ...) __printf(2, 3);
#define kmalloc_array(n, s, f) ({ size_t _ka_b; __builtin_mul_overflow((size_t)(n), (size_t)(s), &_ka_b) ? NULL : kmalloc(_ka_b, (f)); })
#define kcalloc(n, s, f) ({ size_t _kc_b; __builtin_mul_overflow((size_t)(n), (size_t)(s), &_kc_b) ? NULL : kzalloc(_kc_b, (f)); })
#define krealloc_array(p, n, s, f) krealloc((p), (size_t)(n) * (s), (f))
#define kmalloc_node(s, f, n) kmalloc((s), (f))
#define kzalloc_node(s, f, n) kzalloc((s), (f))
#define kvmalloc(s, f) kmalloc((s), (f))
#define kvzalloc(s, f) kzalloc((s), (f))
#define kvcalloc(n, s, f) kcalloc((n), (s), (f))
#define kvmalloc_array(n, s, f) kmalloc_array((n), (s), (f))
#define kvfree(p) kfree(p)
#define kvfree_sensitive(p, n) kfree_sensitive(p)
#define kvmemdup(s, l, g) kmemdup((s), (l), (g))
#define vmalloc(s) kmalloc((s), GFP_KERNEL)
#define vzalloc(s) kzalloc((s), GFP_KERNEL)
#define vmalloc_array(n, s) kmalloc_array((n), (s), GFP_KERNEL)
#define vcalloc(n, s) kcalloc((n), (s), GFP_KERNEL)
#define vfree(p) kfree(p)
#define devm_kzalloc(dev, s, f) kzalloc((s), (f))
#define devm_kmalloc(dev, s, f) kmalloc((s), (f))
#define devm_kfree(dev, p) kfree(p)

#define __lkpi_gfp_or_kernel(...) __lkpi_gfp_pick(__VA_ARGS__ __VA_OPT__(,) GFP_KERNEL, GFP_KERNEL)
#define __lkpi_gfp_pick(g, ...) (g)
#define kmalloc_obj(obj, ...) ((__typeof__(obj) *)kmalloc(sizeof(obj), __lkpi_gfp_or_kernel(__VA_ARGS__)))
#define kzalloc_obj(obj, ...) ((__typeof__(obj) *)kzalloc(sizeof(obj), __lkpi_gfp_or_kernel(__VA_ARGS__)))
#define kmalloc_objs(obj, n, ...) ((__typeof__(obj) *)kmalloc_array((n), sizeof(obj), __lkpi_gfp_or_kernel(__VA_ARGS__)))
#define kzalloc_objs(obj, n, ...) ((__typeof__(obj) *)kcalloc((n), sizeof(obj), __lkpi_gfp_or_kernel(__VA_ARGS__)))
#define kzalloc_flex(obj, member, n, ...) ((__typeof__(obj) *)kzalloc(sizeof(obj) + \
	sizeof((obj).member[0]) * (size_t)(n), __lkpi_gfp_or_kernel(__VA_ARGS__)))
#define kmalloc_flex(obj, member, n, ...) ((__typeof__(obj) *)kmalloc(sizeof(obj) + \
	sizeof((obj).member[0]) * (size_t)(n), __lkpi_gfp_or_kernel(__VA_ARGS__)))
DEFINE_FREE(kfree, void *, if (!IS_ERR_OR_NULL(_T)) kfree(_T))
DEFINE_FREE(kvfree, void *, if (!IS_ERR_OR_NULL(_T)) kvfree(_T))

struct kmem_cache;
struct kmem_cache *kmem_cache_create(const char *name, unsigned int size, unsigned int align, unsigned long flags, void *ctor);
void kmem_cache_destroy(struct kmem_cache *c);
void *kmem_cache_alloc(struct kmem_cache *c, gfp_t f);
void *kmem_cache_zalloc(struct kmem_cache *c, gfp_t f);
void kmem_cache_free(struct kmem_cache *c, void *p);

struct device;
enum dma_data_direction { DMA_BIDIRECTIONAL = 0, DMA_TO_DEVICE = 1, DMA_FROM_DEVICE = 2, DMA_NONE = 3 };
#define DMA_BIT_MASK(n) (((n) == 64) ? ~0ULL : ((1ULL << (n)) - 1))
#define DMA_MAPPING_ERROR (~(dma_addr_t)0)
void *dma_alloc_coherent(struct device *dev, size_t size, dma_addr_t *iova, gfp_t gfp);
void dma_free_coherent(struct device *dev, size_t size, void *va, dma_addr_t iova);
#define dmam_alloc_coherent dma_alloc_coherent
dma_addr_t dma_map_single(struct device *dev, void *va, size_t size, enum dma_data_direction dir);
void dma_unmap_single(struct device *dev, dma_addr_t iova, size_t size, enum dma_data_direction dir);
void dma_sync_single_for_cpu(struct device *dev, dma_addr_t iova, size_t size, enum dma_data_direction dir);
void dma_sync_single_for_device(struct device *dev, dma_addr_t iova, size_t size, enum dma_data_direction dir);
static inline int dma_mapping_error(struct device *dev, dma_addr_t a) { (void)dev; return a == DMA_MAPPING_ERROR ? -12 : 0; }
int dma_set_mask(struct device *dev, u64 mask);
int dma_set_coherent_mask(struct device *dev, u64 mask);
int dma_set_mask_and_coherent(struct device *dev, u64 mask);
u64 dma_get_mask(struct device *dev);
#define DEFINE_DMA_UNMAP_ADDR(n) dma_addr_t n
#define DEFINE_DMA_UNMAP_LEN(n) u32 n
#define dma_unmap_addr(p, n) ((p)->n)
#define dma_unmap_addr_set(p, n, v) (((p)->n) = (v))
#define dma_unmap_len(p, n) ((p)->n)
#define dma_unmap_len_set(p, n, v) (((p)->n) = (v))

extern int lkpi_mmio_trace_on;
void lkpi_mmio_trace(int write, unsigned width, const volatile void __iomem *addr, u64 val);
#define __LKPI_MMIO(sfx, T, W)                                                                                       \
	static inline T read##sfx(const volatile void __iomem *a)                                                  \
	{ T v = *(const volatile T *)a; if (unlikely(lkpi_mmio_trace_on)) lkpi_mmio_trace(0, W, a, v); return v; } \
	static inline void write##sfx(T v, volatile void __iomem *a)                                               \
	{ if (unlikely(lkpi_mmio_trace_on)) lkpi_mmio_trace(1, W, a, v); *(volatile T *)a = v; }
__LKPI_MMIO(b, u8, 1)
__LKPI_MMIO(w, u16, 2)
__LKPI_MMIO(l, u32, 4)
__LKPI_MMIO(q, u64, 8)
#define ioread8 readb
#define ioread16 readw
#define ioread32 readl
#define iowrite8 writeb
#define iowrite16 writew
#define iowrite32 writel
#define readb_relaxed readb
#define readw_relaxed readw
#define readl_relaxed readl
#define writeb_relaxed writeb
#define writew_relaxed writew
#define writel_relaxed writel
static inline void memcpy_fromio(void *d, const volatile void __iomem *s, size_t n)
{ for (size_t i = 0; i < n; i++) ((u8 *)d)[i] = ((const volatile u8 *)s)[i]; }
static inline void memcpy_toio(volatile void __iomem *d, const void *s, size_t n)
{ for (size_t i = 0; i < n; i++) ((volatile u8 *)d)[i] = ((const u8 *)s)[i]; }
static inline void memset_io(volatile void __iomem *d, int c, size_t n)
{ for (size_t i = 0; i < n; i++) ((volatile u8 *)d)[i] = (u8)c; }

struct page;

/* mmio copy helpers and a few small memory helpers mt76 uses */
static inline void __ioread32_copy(void *to, const void __iomem *from, unsigned long count)
{
	u32 *t = (u32 *)to;
	const u32 *f = (const u32 *)from;

	while (count--)
		*t++ = readl_relaxed(f++);
}
static inline void __iowrite32_copy(void __iomem *to, const void *from, unsigned long count)
{
	u32 *t = (u32 *)to;
	const u32 *f = (const u32 *)from;

	while (count--)
		writel_relaxed(*f++, t++);
}
/* zero and make sure the compiler does not drop the store as dead */
static inline void memzero_explicit(void *p, size_t n)
{
	memset(p, 0, n);
	__asm__ __volatile__("" : : "r"(p) : "memory");
}
/* allocation order for a size: smallest n with (1 << n) pages >= size */
static inline int get_order(unsigned long size)
{
	int order = 0;

	size = (size - 1) >> 12;	/* PAGE_SHIFT */
	while (size) {
		order++;
		size >>= 1;
	}
	return order;
}
struct device;
char *devm_kasprintf(struct device *dev, gfp_t gfp, const char *fmt, ...) __printf(3, 4);
#endif
