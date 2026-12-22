/*
 * bridge_policy.h
 * RTW89 for macOS
 *
 * Input validation for RTW89Bridge requests, as pure functions that can be tested on the host.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTW89BRIDGE_POLICY_H
#define RTW89BRIDGE_POLICY_H

#include <stdint.h>
#include "rtw89bridge_abi.h"

struct rtwb_range {
	uint32_t off, len;
};

#define RTWB_FIXED_PROTECT { { 0x04, 2 }, { 0x10, 0x18 }, { 0x30, 4 } }
#define RTWB_MAX_PROTECT   8u

static inline int rtwb_width_ok(uint64_t width)
{
	return width == 1 || width == 2 || width == 4;
}

static inline int rtwb_cfg_ok(uint64_t off, uint64_t width, int write, const struct rtwb_range *prot, unsigned nprot)
{
	unsigned i;

	if (!rtwb_width_ok(width) || off % width)
		return 0;

	if (off >= RTWB_CFG_LIMIT || off + width > RTWB_CFG_LIMIT)
		return 0;
	if (!write)
		return 1;
#ifndef RTWB_MUTANT_NO_PROTECT
	for (i = 0; i < nprot; i++)
		if (off < (uint64_t)prot[i].off + prot[i].len && prot[i].off < off + width)
			return 0;
#else
	(void)i; (void)prot; (void)nprot;
#endif
	return 1;
}

static inline uint64_t rtwb_dma_round(uint64_t size)
{
	return (size + 4095u) & ~(uint64_t)4095u;
}

static inline int rtwb_dma_ok(uint64_t size, uint32_t nbufs, uint64_t total)
{
	if (size == 0 || size > RTWB_DMA_MAX_BYTES)
		return 0;
	if (nbufs >= RTWB_DMA_MAX_BUFS)
		return 0;
	return total + rtwb_dma_round(size) <= RTWB_DMA_MAX_TOTAL;
}

static inline int rtwb_seg_ok(uint32_t nseg, uint64_t seglen, uint64_t iova, uint64_t size, unsigned bits)
{
	if (nseg != 1 || seglen != size || (iova & 4095u))
		return 0;
#ifndef RTWB_MUTANT_ANY_IOVA
	if (bits < 64 && iova + size > ((uint64_t)1 << bits))
		return 0;
#else
	(void)bits;
#endif
	return 1;
}

static inline int rtwb_free_ok(int bus_lead)
{
#ifndef RTWB_MUTANT_FREE_LIVE
	return !bus_lead;
#else
	(void)bus_lead;
	return 1;
#endif
}

/*
 * DMA memory the device may still address is never handed back to the kernel.
 *
 * rtw89d probes the chip again for every scan and join (each runs in a fresh child), and the Linux probe enables bus
 * mastering before it resets the chip and reprograms its rings.  In that window the chip still DMAs to the ring
 * addresses of the previous client.  Freeing those buffers to the kernel let received frames land in pages the kernel
 * had already reused, page tables included ("Possible memory corruption: pmap_pv_remove").
 *
 * So a buffer a client releases is parked, owned by the bridge.  A parked buffer is reused first for a new
 * allocation of the same rounded size, and is released to the kernel only once two later client lifetimes have
 * passed: each of those probed the chip, reset it and reprogrammed its rings, so the old addresses are dead.
 */
#define RTWB_PARK_GENERATIONS 2u

static inline int rtwb_park_release_ok(uint64_t parked_gen, uint64_t now_gen)
{
#ifndef RTWB_MUTANT_PARK_RELEASE_NOW
	return now_gen >= parked_gen + RTWB_PARK_GENERATIONS;
#else
	(void)parked_gen;
	(void)now_gen;
	return 1;
#endif
}

static inline int rtwb_park_reuse_ok(uint64_t parked_size, uint64_t want_size)
{
#ifndef RTWB_MUTANT_PARK_REUSE_ANY
	return parked_size == rtwb_dma_round(want_size);
#else
	(void)parked_size;
	(void)want_size;
	return 1;
#endif
}

static inline unsigned rtwb_dma_mode(int mapper)
{
	return mapper ? RTWB_DMA_MAPPED : RTWB_DMA_PHYS;
}

static inline uint64_t rtwb_phys_mask(unsigned bits)
{
	return (bits >= 64 ? ~0ull : ((1ull << bits) - 1)) & ~4095ull;
}

static inline int rtwb_phys_seg_ok(uint64_t iova, uint64_t phys, uint64_t physlen, uint64_t size)
{
#ifndef RTWB_MUTANT_BOUNCE
	return iova == phys && physlen >= size;
#else
	(void)iova;
	(void)phys;
	(void)physlen;
	(void)size;
	return 1;
#endif
}

static inline int rtwb_irq_allowed(int have_msi)
{
	return have_msi != 0;
}

static inline int rtwb_wait_ok(uint64_t ms)
{
	return ms <= RTWB_IRQ_WAIT_MAX_MS;
}

#endif
