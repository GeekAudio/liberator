/*
 * mtk_wed.h
 * RTW89 for macOS
 *
 * <linux/soc/mediatek/mtk_wed.h>, switched off. WED is the MediaTek router SoC's wireless ethernet dispatch engine; a PC has none,
 * so the type exists, nothing is ever active, and every setup call reports there is no such device.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_MTK_WED_H
#define LKPI_MTK_WED_H
#include <lkpi/lkpi.h>

/* WED offload is off, but the command ids are plain constants drivers name in their MCU tables */
enum mtk_wed_wo_cmd {
	MTK_WED_WO_CMD_WA_REG_RW, WED_WO_CFG, WED_WO_RX_STAT, WED_WO_RRO_FLUSH, WED_WO_STA_REC, WED_WO_TX_STAT,
	WED_WO_RXCNT_INFO, WED_WO_RXCNT_CTRL, WED_WO_SET_RXCNT_INFO, WED_WO_CHANGE_STATE, WED_WO_RESERVE,
};

struct mtk_wed_device {
	int unused;
};
struct mtk_wed_bm_desc {
	__le32 buf0;
	__le32 token;
};

#define mtk_wed_device_active(_dev) ((void)(_dev), false)
#define mtk_wed_get_rx_capa(_dev) ((void)(_dev), false)
#define mtk_wed_device_detach(_dev) do { (void)(_dev); } while (0)
#define mtk_wed_device_irq_set_mask(_dev, _mask) do { (void)(_dev); (void)(_mask); } while (0)
#define mtk_wed_device_tx_ring_setup(_dev, _ring, _regs, _reset) ((void)(_dev), (void)(_ring), (void)(_regs), (void)(_reset), -ENODEV)
#define mtk_wed_device_txfree_ring_setup(_dev, _regs) ((void)(_dev), (void)(_regs), -ENODEV)
#define mtk_wed_device_rx_ring_setup(_dev, _ring, _regs, _reset) ((void)(_dev), (void)(_ring), (void)(_regs), (void)(_reset), -ENODEV)
#define mtk_wed_device_rro_rx_ring_setup(_dev, _ring, _regs) ((void)(_dev), (void)(_ring), (void)(_regs), -ENODEV)
#define mtk_wed_device_msdu_pg_rx_ring_setup(_dev, _ring, _regs) ((void)(_dev), (void)(_ring), (void)(_regs), -ENODEV)
#define mtk_wed_device_ind_rx_ring_setup(_dev, _regs) ((void)(_dev), (void)(_regs), -ENODEV)
#define mtk_wed_device_setup_tc(_dev, _netdev, _type, _data) ((void)(_dev), (void)(_netdev), (void)(_type), (void)(_data), -EOPNOTSUPP)
#define mtk_wed_device_update_msg(_dev, _id, _data, _len) ((void)(_dev), (void)(_id), (void)(_data), (void)(_len), -ENODEV)
#define mtk_wed_device_reg_read(_dev, _reg) ((void)(_dev), (void)(_reg), 0u)
#define mtk_wed_device_reg_write(_dev, _reg, _val) do { (void)(_dev); (void)(_reg); (void)(_val); } while (0)
#endif
