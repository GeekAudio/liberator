/*
 * host_pci.c
 * RTW89 for macOS
 *
 * The macOS half of the bus: librtwb over RTW89Bridge.kext.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <rtwb.h>
#include <lkpi/host.h>

_Static_assert(LKPI_HOST_INFO_N == RTWB_INFO_N, "LKPI_HOST_INFO_N != RTWB_INFO_N");
_Static_assert(LKPI_HOST_INFO_ABI == RTWB_INFO_ABI, "info index ABI drifted");
_Static_assert(LKPI_HOST_INFO_CONFIG_ID == RTWB_INFO_CONFIG_ID, "info index CONFIG_ID drifted");
_Static_assert(LKPI_HOST_INFO_BAR2_LEN == RTWB_INFO_BAR2_LEN, "info index BAR2_LEN drifted");
_Static_assert(LKPI_HOST_INFO_MAPPER == RTWB_INFO_MAPPER, "info index MAPPER drifted");
_Static_assert(LKPI_HOST_INFO_BUS_LEAD == RTWB_INFO_BUS_LEAD, "info index BUS_LEAD drifted");
_Static_assert(LKPI_HOST_INFO_IRQ_ARMED == RTWB_INFO_IRQ_ARMED, "info index IRQ_ARMED drifted");
_Static_assert(LKPI_HOST_INFO_IRQ_COUNT == RTWB_INFO_IRQ_COUNT, "info index IRQ_COUNT drifted");
_Static_assert(LKPI_HOST_INFO_MSI_INDEX == RTWB_INFO_MSI_INDEX, "info index MSI_INDEX drifted");
_Static_assert(LKPI_HOST_INFO_DMA_BUFS == RTWB_INFO_DMA_BUFS, "info index DMA_BUFS drifted");
_Static_assert(LKPI_HOST_INFO_DMA_BYTES == RTWB_INFO_DMA_BYTES, "info index DMA_BYTES drifted");
_Static_assert(LKPI_HOST_ABI_VERSION == RTWB_ABI_VERSION, "ABI version drifted");
_Static_assert(LKPI_HOST_ABI_VERSION_BAR0 == RTWB_ABI_VERSION_BAR0, "ABI 3 version drifted");
_Static_assert(LKPI_HOST_INFO2_F_BAR2_ABSENT == RTWB_INFO2_F_BAR2_ABSENT, "ABI 3 BAR2-absent flag drifted");
_Static_assert(LKPI_HOST_PCI_ID == RTWB_PCI_ID, "PCI id drifted");
_Static_assert(LKPI_HOST_DMA_MAX_BYTES == RTWB_DMA_MAX_BYTES, "DMA max bytes drifted");
_Static_assert(LKPI_HOST_DMA_ADDR_BITS == RTWB_DMA_ADDR_BITS, "DMA address bits drifted");
_Static_assert(LKPI_HOST_IRQ_WAIT_MAX_MS == RTWB_IRQ_WAIT_MAX_MS, "IRQ wait bound drifted");
_Static_assert(LKPI_HOST_CFG_LIMIT == RTWB_CFG_LIMIT, "config space limit drifted");

static rtwb_t g_b;
static int g_open;

static uint64_t g_lock[LKPI_HOST_MUTEX_WORDS];
static int g_lock_ready;

static rtwb_dma_t *g_dma;

static void lock(void)
{
	if (!g_lock_ready) {
		lkpi_host_global_lock();
		if (!g_lock_ready) {
			lkpi_host_mutex_init(g_lock);
			g_lock_ready = 1;
		}
		lkpi_host_global_unlock();
	}
	lkpi_host_mutex_lock(g_lock);
}

static void unlock(void)
{
	lkpi_host_mutex_unlock(g_lock);
}

const char *lkpi_host_kr_str(int32_t kr)
{
	return rtwb_err((kern_return_t)kr);
}

int32_t lkpi_host_bridge_open(void)
{
	kern_return_t kr;

	lock();
	if (g_open) {
		unlock();

		return kIOReturnExclusiveAccess;
	}
	kr = rtwb_open(&g_b);
	if (kr == KERN_SUCCESS)
		g_open = 1;
	unlock();
	return (int32_t)kr;
}

void lkpi_host_bridge_close(void)
{
	lock();
	if (g_open) {
		rtwb_close(&g_b);
		g_open = 0;
	}
	free(g_dma);
	g_dma = NULL;
	unlock();
}

bool lkpi_host_bridge_is_open(void)
{
	return g_open != 0;
}

int lkpi_host_bridge_publish_mac(const uint8_t mac[6])
{
    kern_return_t kr;
    lock();
    kr = g_open ? rtwb_publish_mac(&g_b, mac) : kIOReturnNotOpen;
    unlock();
    if (kr == KERN_SUCCESS) return 0;
    if (kr == kIOReturnUnsupported) return 1;
    return kr == kIOReturnBadArgument ? -EINVAL : -EIO;
}

int32_t lkpi_host_bridge_info(uint64_t *out, unsigned n)
{
	kern_return_t kr;

	if (!out || n != RTWB_INFO_N)
		return kIOReturnBadArgument;
	lock();
	kr = g_open ? rtwb_info(&g_b, out) : kIOReturnNotOpen;
	unlock();
	return (int32_t)kr;
}

void *lkpi_host_bridge_bar0(uint64_t *len)
{
	void *p;

	lock();
	p = g_open ? (void *)g_b.bar0 : NULL;
	if (len)
		*len = g_open ? g_b.bar0_len : 0;
	unlock();
	return p;
}

int lkpi_host_bridge_abi3(uint64_t *flags)
{
	int v;

	lock();
	v = g_open ? g_b.abi3 : 0;
	if (flags)
		*flags = g_open ? g_b.abi3_flags : 0;
	unlock();
	return v;
}

void *lkpi_host_bridge_bar2(uint64_t *len)
{
	void *p;

	lock();
	p = g_open ? (void *)g_b.bar2 : NULL;
	if (len)
		*len = g_open ? g_b.bar2_len : 0;
	unlock();
	return p;
}

int32_t lkpi_host_cfg_read(uint32_t off, unsigned width, uint32_t *val)
{
	kern_return_t kr;

	if (!val)
		return kIOReturnBadArgument;
	*val = 0;
	lock();
	kr = g_open ? rtwb_cfg_read(&g_b, off, width, val) : kIOReturnNotOpen;
	unlock();
	return (int32_t)kr;
}

int32_t lkpi_host_cfg_write(uint32_t off, unsigned width, uint32_t val)
{
	kern_return_t kr;

	lock();
	kr = g_open ? rtwb_cfg_write(&g_b, off, width, val) : kIOReturnNotOpen;
	unlock();
	return (int32_t)kr;
}

int32_t lkpi_host_bus_lead(int on)
{
	kern_return_t kr;

	lock();
	kr = g_open ? rtwb_bus_lead(&g_b, on) : kIOReturnNotOpen;
	unlock();
	return (int32_t)kr;
}

int32_t lkpi_host_dma_alloc(uint64_t size, uint64_t *handle, uint64_t *iova, void **va, uint64_t *got)
{
	rtwb_dma_t d;
	kern_return_t kr;

	if (!handle || !iova || !va)
		return kIOReturnBadArgument;
	*handle = 0;
	*iova = 0;
	*va = NULL;
	if (got)
		*got = 0;
	lock();
	if (!g_open) {
		unlock();
		return kIOReturnNotOpen;
	}
	if (!g_dma) {
		g_dma = (rtwb_dma_t *)calloc(RTWB_DMA_MAX_BUFS, sizeof(*g_dma));
		if (!g_dma) {
			unlock();
			return kIOReturnNoMemory;
		}
	}
	/* macOS 27 refuses a shared DMA buffer of exactly one page (the bridge's allocation returns
	   kIOReturnMessageTooLarge for 4 KiB, while 8 KiB and larger succeed), so nothing smaller than two pages is
	   asked for. The caller still uses only the bytes it asked for; the rest of the buffer stays unused. */
	kr = rtwb_dma_alloc(&g_b, size < 8192 ? 8192 : size, &d);
	if (kr != KERN_SUCCESS) {
		unlock();
		return (int32_t)kr;
	}
	if (d.handle >= RTWB_DMA_MAX_BUFS) {

		rtwb_dma_free(&g_b, &d);
		unlock();
		return kIOReturnNoSpace;
	}
	g_dma[d.handle] = d;
	*handle = d.handle;
	*iova = d.iova;
	*va = d.va;
	if (got)
		*got = d.size;
	unlock();
	return (int32_t)KERN_SUCCESS;
}

int32_t lkpi_host_dma_free(uint64_t handle)
{
	kern_return_t kr;

	lock();
	if (!g_open || !g_dma || handle >= RTWB_DMA_MAX_BUFS || g_dma[handle].size == 0) {
		unlock();
		return kIOReturnBadArgument;
	}
	kr = rtwb_dma_free(&g_b, &g_dma[handle]);
	if (kr == KERN_SUCCESS)
		memset(&g_dma[handle], 0, sizeof(g_dma[handle]));
	unlock();
	return (int32_t)kr;
}

int32_t lkpi_host_irq_arm(int on)
{
	kern_return_t kr;

	lock();
	kr = g_open ? rtwb_irq_arm(&g_b, on) : kIOReturnNotOpen;
	unlock();
	return (int32_t)kr;
}

int32_t lkpi_host_irq_wait(uint64_t last, uint32_t ms, uint64_t *count)
{
	if (!count)
		return kIOReturnBadArgument;
	*count = last;
	if (!g_open)
		return kIOReturnNotOpen;
	if (ms > RTWB_IRQ_WAIT_MAX_MS)
		ms = RTWB_IRQ_WAIT_MAX_MS;

	return (int32_t)rtwb_irq_wait(&g_b, last, ms, count);
}
