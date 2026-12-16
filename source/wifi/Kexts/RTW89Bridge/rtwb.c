/*
 * rtwb.c
 * RTW89 for macOS
 *
 * librtwb: the userspace client of RTW89Bridge.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mach/mach.h>

#include "rtwb.h"

void rtwb_oob(const rtwb_t *b, uint32_t off, unsigned width)
{
	fprintf(stderr, "rtwb: MMIO %u-byte access at %#x outside BAR2 (%#llx B) or misaligned — aborting\n", width, off,
	        (unsigned long long)b->bar2_len);
	abort();
}

const char *rtwb_err(kern_return_t kr)
{
	switch (kr) {
	case KERN_SUCCESS:              return "success";
	case kIOReturnBadArgument:      return "bad argument (refused by bridge_policy)";
	case kIOReturnNoSpace:          return "no space (a DMA limit)";
	case kIOReturnNoMemory:         return "no memory";
	case kIOReturnUnsupported:      return "unsupported (no MSI, or a second client)";
	case kIOReturnBusy:             return "busy (free refused while bus lead is on)";
	case kIOReturnExclusiveAccess:  return "exclusive access (another client has the bridge)";
	case kIOReturnNotPrivileged:    return "not privileged (root only)";
	case kIOReturnNotAligned:       return "not aligned (DMA segment refused)";
	case kIOReturnNotAttached:      return "not attached";
	case kIOReturnOffline:          return "offline (the bridge is stopping)";
	case kIOReturnNotFound:         return "not found (RTW89Bridge is not loaded or not matched)";
	}
	return "other";
}

static kern_return_t call(rtwb_t *b, uint32_t sel, const uint64_t *in, uint32_t nin, uint64_t *out, uint32_t nout);

kern_return_t rtwb_open(rtwb_t *b)
{
	uint64_t i2[RTWB_INFO2_N] = { 0 };
	io_service_t svc;
	mach_vm_address_t addr = 0;
	mach_vm_size_t size = 0;
	kern_return_t kr;

	memset(b, 0, sizeof(*b));
	svc = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(RTWB_SERVICE_CLASS));
	if (!svc)
		return kIOReturnNotFound;
	kr = IOServiceOpen(svc, mach_task_self(), 0, &b->conn);
	IOObjectRelease(svc);
	if (kr != KERN_SUCCESS)
		return kr;
	/* ABI 3 is asked first and is optional: a kext that predates it answers "bad argument" and abi3 stays 0. */
	if (call(b, RTWB_SEL_INFO2, NULL, 0, i2, RTWB_INFO2_N) == KERN_SUCCESS && i2[RTWB_INFO2_ABI] == RTWB_ABI_VERSION_BAR0) {
		b->abi3 = 1;
		b->abi3_flags = i2[RTWB_INFO2_FLAGS];
	}
	kr = IOConnectMapMemory64(b->conn, RTWB_MEM_BAR2, mach_task_self(), &addr, &size,
	                          kIOMapAnywhere | kIOMapInhibitCache);
	if (kr != KERN_SUCCESS && !(b->abi3 && (b->abi3_flags & RTWB_INFO2_F_BAR2_ABSENT))) {
		IOServiceClose(b->conn);
		b->conn = 0;
		return kr;
	}
	if (kr == KERN_SUCCESS) {
		b->bar2 = (volatile uint8_t *)(uintptr_t)addr;
		b->bar2_len = size;
	}
	if (b->abi3 && i2[RTWB_INFO2_BAR0_LEN]) {
		addr = 0;
		size = 0;
		kr = IOConnectMapMemory64(b->conn, RTWB_MEM_BAR0, mach_task_self(), &addr, &size,
		                          kIOMapAnywhere | kIOMapInhibitCache);
		if (kr != KERN_SUCCESS) {
			rtwb_close(b);
			return kr;
		}
		b->bar0 = (volatile uint8_t *)(uintptr_t)addr;
		b->bar0_len = size;
	}
	return KERN_SUCCESS;
}

void rtwb_close(rtwb_t *b)
{
	if (b->bar2)
		IOConnectUnmapMemory64(b->conn, RTWB_MEM_BAR2, mach_task_self(), (mach_vm_address_t)(uintptr_t)b->bar2);
	if (b->bar0)
		IOConnectUnmapMemory64(b->conn, RTWB_MEM_BAR0, mach_task_self(), (mach_vm_address_t)(uintptr_t)b->bar0);
	if (b->conn)
		IOServiceClose(b->conn);
	memset(b, 0, sizeof(*b));
}

static kern_return_t call(rtwb_t *b, uint32_t sel, const uint64_t *in, uint32_t nin, uint64_t *out, uint32_t nout)
{
	uint32_t n = nout;
	kern_return_t kr = IOConnectCallScalarMethod(b->conn, sel, in, nin, out, out ? &n : NULL);

	if (kr == KERN_SUCCESS && n != nout)
		return kIOReturnBadArgument;
	return kr;
}

kern_return_t rtwb_publish_mac(rtwb_t *b, const uint8_t mac[6])
{
    uint64_t info[2] = { 0, 0 }, in[6];
    if (!b || !b->conn || !rtwb_metadata_mac_valid(mac))
        return kIOReturnBadArgument;
    uint32_t n = 2;
    kern_return_t kr = IOConnectCallScalarMethod(b->conn, RTWB_META_INFO,
                                                 NULL, 0, info, &n);

    if (kr == kIOReturnBadArgument || kr == kIOReturnUnsupported)
        return kIOReturnUnsupported;
    if (kr != KERN_SUCCESS) return kr;
    if (n != 2) return kIOReturnBadArgument;
    if (info[0] != RTWB_META_ABI || !(info[1] & RTWB_META_FEAT_MAC))
        return kIOReturnUnsupported;
    for (unsigned i = 0; i != 6; ++i) in[i] = mac[i];
    return call(b, RTWB_META_PUBLISH_MAC, in, 6, NULL, 0);
}

kern_return_t rtwb_info(rtwb_t *b, uint64_t out[RTWB_INFO_N])
{
	return call(b, RTWB_SEL_INFO, NULL, 0, out, RTWB_INFO_N);
}

kern_return_t rtwb_info2(rtwb_t *b, uint64_t out[RTWB_INFO2_N])
{
	return call(b, RTWB_SEL_INFO2, NULL, 0, out, RTWB_INFO2_N);
}

kern_return_t rtwb_cfg_read(rtwb_t *b, uint32_t off, unsigned width, uint32_t *val)
{
	uint64_t in[2] = { off, width }, out = 0;
	kern_return_t kr = call(b, RTWB_SEL_CFG_READ, in, 2, &out, 1);

	*val = (uint32_t)out;
	return kr;
}

kern_return_t rtwb_cfg_write(rtwb_t *b, uint32_t off, unsigned width, uint32_t val)
{
	uint64_t in[3] = { off, width, val };
	return call(b, RTWB_SEL_CFG_WRITE, in, 3, NULL, 0);
}

kern_return_t rtwb_bus_lead(rtwb_t *b, int on)
{
	uint64_t in = on ? 1 : 0;
	return call(b, RTWB_SEL_BUS_LEAD, &in, 1, NULL, 0);
}

kern_return_t rtwb_dma_alloc(rtwb_t *b, uint64_t size, rtwb_dma_t *d)
{
	uint64_t out[3] = { 0 };
	mach_vm_address_t addr = 0;
	mach_vm_size_t len = 0;
	kern_return_t kr;

	memset(d, 0, sizeof(*d));
	kr = call(b, RTWB_SEL_DMA_ALLOC, &size, 1, out, 3);
	if (kr != KERN_SUCCESS)
		return kr;
	d->handle = out[0];
	d->iova = out[1];
	d->size = out[2];
	kr = IOConnectMapMemory64(b->conn, RTWB_MEM_DMA_BASE + (uint32_t)d->handle, mach_task_self(), &addr, &len,
	                          kIOMapAnywhere);
	if (kr != KERN_SUCCESS || len < d->size) {
		call(b, RTWB_SEL_DMA_FREE, &d->handle, 1, NULL, 0);
		memset(d, 0, sizeof(*d));
		return kr != KERN_SUCCESS ? kr : kIOReturnNoSpace;
	}
	d->va = (void *)(uintptr_t)addr;
	return KERN_SUCCESS;
}

kern_return_t rtwb_dma_free(rtwb_t *b, rtwb_dma_t *d)
{
	kern_return_t kr = call(b, RTWB_SEL_DMA_FREE, &d->handle, 1, NULL, 0);

	if (kr == KERN_SUCCESS) {
		if (d->va)
			IOConnectUnmapMemory64(b->conn, RTWB_MEM_DMA_BASE + (uint32_t)d->handle, mach_task_self(),
			                       (mach_vm_address_t)(uintptr_t)d->va);
		memset(d, 0, sizeof(*d));
	}
	return kr;
}

kern_return_t rtwb_irq_arm(rtwb_t *b, int on)
{
	uint64_t in = on ? 1 : 0;
	return call(b, RTWB_SEL_IRQ_ARM, &in, 1, NULL, 0);
}

kern_return_t rtwb_irq_wait(rtwb_t *b, uint64_t last, uint32_t ms, uint64_t *count)
{
	uint64_t in[2] = { last, ms };
	return call(b, RTWB_SEL_IRQ_WAIT, in, 2, count, 1);
}
