/*
 * rtwb.h
 * RTW89 for macOS
 *
 * librtwb: open the bridge, map device registers, allocate DMA memory and receive interrupts.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTWB_H
#define RTWB_H

#include <stdint.h>
#include <IOKit/IOKitLib.h>

#include "rtw89bridge_abi.h"
#include "rtwb_metadata.h"

typedef struct rtwb {
	io_connect_t conn;
	volatile uint8_t *bar2;
	uint64_t bar2_len;
	volatile uint8_t *bar0;   /* NULL unless the kext exposes BAR 0 for this personality (ABI 3) */
	uint64_t bar0_len;
	uint64_t abi3_flags;      /* RTWB_INFO2_FLAGS, 0 when the kext predates ABI 3 */
	int abi3;                 /* the kext answered RTWB_SEL_INFO2 */
} rtwb_t;

typedef struct rtwb_dma {
	uint64_t handle, iova, size;
	void *va;
} rtwb_dma_t;

kern_return_t rtwb_open(rtwb_t *b);
void rtwb_close(rtwb_t *b);
kern_return_t rtwb_info(rtwb_t *b, uint64_t out[RTWB_INFO_N]);
kern_return_t rtwb_info2(rtwb_t *b, uint64_t out[RTWB_INFO2_N]);

kern_return_t rtwb_publish_mac(rtwb_t *b, const uint8_t mac[6]);
kern_return_t rtwb_cfg_read(rtwb_t *b, uint32_t off, unsigned width, uint32_t *val);
kern_return_t rtwb_cfg_write(rtwb_t *b, uint32_t off, unsigned width, uint32_t val);
kern_return_t rtwb_bus_lead(rtwb_t *b, int on);
kern_return_t rtwb_dma_alloc(rtwb_t *b, uint64_t size, rtwb_dma_t *d);
kern_return_t rtwb_dma_free(rtwb_t *b, rtwb_dma_t *d);
kern_return_t rtwb_irq_arm(rtwb_t *b, int on);
kern_return_t rtwb_irq_wait(rtwb_t *b, uint64_t last, uint32_t ms, uint64_t *count);
const char *rtwb_err(kern_return_t kr);

void rtwb_oob(const rtwb_t *b, uint32_t off, unsigned width) __attribute__((noreturn));

#define RTWB_CHECK(b, off, w) do { if ((uint64_t)(off) + (w) > (b)->bar2_len || ((off) & ((w) - 1))) rtwb_oob((b), (off), (w)); } while (0)

static inline uint8_t rtwb_r8(const rtwb_t *b, uint32_t off)
{
	RTWB_CHECK(b, off, 1);
	return *(volatile uint8_t *)(b->bar2 + off);
}
static inline uint16_t rtwb_r16(const rtwb_t *b, uint32_t off)
{
	RTWB_CHECK(b, off, 2);
	return *(volatile uint16_t *)(b->bar2 + off);
}
static inline uint32_t rtwb_r32(const rtwb_t *b, uint32_t off)
{
	RTWB_CHECK(b, off, 4);
	return *(volatile uint32_t *)(b->bar2 + off);
}
static inline void rtwb_w8(const rtwb_t *b, uint32_t off, uint8_t v)
{
	RTWB_CHECK(b, off, 1);
	*(volatile uint8_t *)(b->bar2 + off) = v;
}
static inline void rtwb_w16(const rtwb_t *b, uint32_t off, uint16_t v)
{
	RTWB_CHECK(b, off, 2);
	*(volatile uint16_t *)(b->bar2 + off) = v;
}
static inline void rtwb_w32(const rtwb_t *b, uint32_t off, uint32_t v)
{
	RTWB_CHECK(b, off, 4);
	*(volatile uint32_t *)(b->bar2 + off) = v;
}

#endif
