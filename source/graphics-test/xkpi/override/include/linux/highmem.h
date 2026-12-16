/*
 * macOS port: LinuxKPI's highmem.h with one addition. Ending a kernel view of a page (kunmap, kunmap_atomic,
 * kunmap_local, and the page copy helpers that end one) writes the page's cache lines out when the page is not
 * write-back, see nmx_flush_view_if_not_wb in bsdcompat/src/nmx_page.c. The originals are used unchanged and the
 * wrappers take their names afterwards.
 */
#ifndef _NMX_LINUX_HIGHMEM_H_
#define _NMX_LINUX_HIGHMEM_H_

#include_next <linux/highmem.h>

void nmx_flush_view_if_not_wb(const void *va);

static inline void nmx_kunmap_flushing(struct page *page)
{
	nmx_flush_view_if_not_wb(page_address(page));
	kunmap(page);
}

static inline void nmx_kunmap_atomic_flushing(void *vaddr)
{
	nmx_flush_view_if_not_wb(vaddr);
	kunmap_atomic(vaddr);
}

static inline void nmx_memcpy_from_page_flushing(char *to, struct page *page, size_t offset, size_t len)
{
	memcpy_from_page(to, page, offset, len);
	nmx_flush_view_if_not_wb(page_address(page));
}

static inline void nmx_memcpy_to_page_flushing(struct page *page, size_t offset, const char *from, size_t len)
{
	memcpy_to_page(page, offset, from, len);
	nmx_flush_view_if_not_wb(page_address(page));
}

#define kunmap(page)				nmx_kunmap_flushing(page)
#define kunmap_atomic(vaddr)			nmx_kunmap_atomic_flushing(vaddr)
#define kunmap_local(vaddr)			nmx_kunmap_atomic_flushing(vaddr)
#define memcpy_from_page(to, page, off, len)	nmx_memcpy_from_page_flushing(to, page, off, len)
#define memcpy_to_page(page, off, from, len)	nmx_memcpy_to_page_flushing(page, off, from, len)

#endif
