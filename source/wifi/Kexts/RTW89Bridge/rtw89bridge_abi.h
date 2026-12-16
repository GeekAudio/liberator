/*
 * rtw89bridge_abi.h
 * RTW89 for macOS
 *
 * The interface between RTW89Bridge and its userspace client, librtwb.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTW89BRIDGE_ABI_H
#define RTW89BRIDGE_ABI_H

#include <stdint.h>

#define RTWB_ABI_VERSION     2u
#define RTWB_SERVICE_CLASS   "RTW89Bridge"
#define RTWB_PCI_ID          0x892210ecu

enum rtwb_selector {
	RTWB_SEL_INFO = 0,
	RTWB_SEL_CFG_READ,
	RTWB_SEL_CFG_WRITE,
	RTWB_SEL_BUS_LEAD,
	RTWB_SEL_DMA_ALLOC,
	RTWB_SEL_DMA_FREE,
	RTWB_SEL_IRQ_ARM,
	RTWB_SEL_IRQ_WAIT,
	RTWB_SEL_INFO2,
	RTWB_SEL_COUNT
};

/* ABI 3 is additive. RTWB_SEL_INFO keeps its shape and still reports RTWB_ABI_VERSION (2), so a daemon built for ABI 2
 * runs unchanged on a kext that also speaks ABI 3. A daemon built for ABI 3 asks RTWB_SEL_INFO2; a kext without it answers
 * "bad argument", which the daemon reports as "bridge kext is ABI 2" and refuses. */
#define RTWB_ABI_VERSION_BAR0 3u

enum rtwb_info2 {
	RTWB_INFO2_ABI = 0,      /* RTWB_ABI_VERSION_BAR0 */
	RTWB_INFO2_BAR0_LEN,     /* 0 when BAR 0 is not exposed for this personality */
	RTWB_INFO2_FLAGS,
	RTWB_INFO2_N
};
#define RTWB_INFO2_F_BAR2_ABSENT 1u   /* this personality has no BAR 2 (BAR 2 optional) and the kext mapped none */

#define RTWB_DMA_MAPPED      1u
#define RTWB_DMA_PHYS        2u

enum rtwb_info {
	RTWB_INFO_ABI = 0,
	RTWB_INFO_CONFIG_ID,
	RTWB_INFO_BAR2_LEN,
	RTWB_INFO_MAPPER,
	RTWB_INFO_BUS_LEAD,
	RTWB_INFO_IRQ_ARMED,
	RTWB_INFO_IRQ_COUNT,
	RTWB_INFO_MSI_INDEX,
	RTWB_INFO_DMA_BUFS,
	RTWB_INFO_DMA_BYTES,
	RTWB_INFO_N
};

#define RTWB_MEM_BAR2        0u
#define RTWB_MEM_BAR0        1u
#define RTWB_MEM_DMA_BASE    0x1000u

#define RTWB_DMA_MAX_BYTES   (4ull << 20)
#define RTWB_DMA_MAX_TOTAL   (64ull << 20)
#define RTWB_DMA_MAX_BUFS    4096u
#define RTWB_DMA_ADDR_BITS   32u
#define RTWB_IRQ_WAIT_MAX_MS 5000u
#define RTWB_CFG_LIMIT       0x1000u

#endif
