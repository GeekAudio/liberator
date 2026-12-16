/*
 * airoha_offload.h
 * RTW89 for macOS
 *
 * LinuxKPI compatibility header for <linux/soc/airoha/airoha_offload.h>. There is no Airoha NPU or PPE on a PC: the types exist so mt76
 * compiles, the calls report "not supported", and a queue that is not an NPU queue never reaches them. The command enums hold one
 * placeholder each; the real command ids are only used by mt76's NPU code, which is not built here.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_AIROHA_OFFLOAD_H
#define LKPI_AIROHA_OFFLOAD_H
#include <lkpi/lkpi.h>

struct airoha_ppe_dev;
struct airoha_npu;

/* descriptor records of the NPU rings: mt76 sizes a ring with sizeof() before it knows the queue is not an NPU one, so they need a size.
 * The layout is not Airoha's; no NPU ring is ever created here. */
struct airoha_npu_rx_dma_desc { __le32 w[8]; };
struct airoha_npu_tx_dma_desc { __le32 w[4]; u8 txwi[192]; };

enum airoha_npu_wlan_set_cmd { WLAN_FUNC_SET_NONE };
enum airoha_npu_wlan_get_cmd { WLAN_FUNC_GET_NONE };

static inline int airoha_npu_wlan_send_msg(struct airoha_npu *npu, int ifindex, enum airoha_npu_wlan_set_cmd cmd, void *val,
					    u32 val_len, gfp_t gfp)
{
	(void)npu; (void)ifindex; (void)cmd; (void)val; (void)val_len; (void)gfp;
	return -EOPNOTSUPP;
}
static inline int airoha_npu_wlan_get_msg(struct airoha_npu *npu, int ifindex, enum airoha_npu_wlan_get_cmd cmd, void *val,
					   u32 val_len, gfp_t gfp)
{
	(void)npu; (void)ifindex; (void)cmd; (void)val; (void)val_len; (void)gfp;
	return -EOPNOTSUPP;
}
#endif
