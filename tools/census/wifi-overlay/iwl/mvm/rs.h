/*
 * SPDX-License-Identifier: BSD-3-Clause
 * mvm/rs.h
 * RTW89 for macOS
 *
 * Rate-scaling interface of the mvm op mode for chips whose firmware does the rate scaling (AX200 and later). The driver-side rate-scaling
 * engine (rs.c, 7000/8000/9000 chips) is not part of the port: struct iwl_lq_sta stays an opaque placeholder and its entry points are only declared.
 *
 * Written for this port from the public API (names, argument order, values); no Linux source text is copied. This file would ship in place
 * of the corresponding file of the Linux iwlwifi driver, whose licence line is GPL-2.0 only for it.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 */
#ifndef NMX_IWL_MVM_RS_H
#define NMX_IWL_MVM_RS_H
#include <linux/types.h>
#include <net/mac80211.h>
#include "fw/api/rs.h"
#include "iwl-trans.h"

#define RS_NAME "iwl-mvm-rs"

/* aggregation and retry limits the station code reads */
#define LINK_QUAL_MAX_RETRY_NUM 16
#define LINK_QUAL_AGG_FRAME_LIMIT_DEF 63
#define LINK_QUAL_AGG_FRAME_LIMIT_MAX 63
#define LINK_QUAL_AGG_FRAME_LIMIT_GEN2_DEF 64
#define LINK_QUAL_AGG_FRAME_LIMIT_GEN2_MAX 64
#define LINK_QUAL_AGG_FRAME_LIMIT_MIN 0
#define IWL_AGG_TPT_THREHOLD 0
#define IWL_AGG_ALL_TID 0xff
#define TPC_MAX_REDUCTION 15
#define TPC_NO_REDUCTION 0
#define TPC_INVALID 0xff

/* the driver data word of a tx frame: low byte tx power, next three bits the link-quality colour */
#define RS_DRV_DATA_TXP_MSK 0xff
#define RS_DRV_DATA_LQ_COLOR_POS 8
#define RS_DRV_DATA_LQ_COLOR_MSK (7 << RS_DRV_DATA_LQ_COLOR_POS)
#define RS_DRV_DATA_LQ_COLOR_GET(_f) (((_f) & RS_DRV_DATA_LQ_COLOR_MSK) >> RS_DRV_DATA_LQ_COLOR_POS)
#define RS_DRV_DATA_PACK(_c, _p) ((void *)(uintptr_t)(((uintptr_t)(_c) << RS_DRV_DATA_LQ_COLOR_POS) | (uintptr_t)(_p)))

struct iwl_mvm;
struct iwl_mvm_sta;
struct iwl_mvm_link_sta;

/* driver-side rate-scaling state: only the members the station code touches (the rate-scaling engine itself is not ported) */
struct iwl_lq_sta {
	struct iwl_lq_cmd lq;	/* the link-quality command sta.c sends */
	struct {
		spinlock_t lock;
		u16 max_agg_bufsize;
	} pers;
};

/* firmware rate scaling: the last rate the firmware reported, and the per-station values the driver keeps */
struct iwl_lq_sta_rs_fw {
	u32 last_rate_n_flags;
	struct lq_sta_pers_rs_fw {
		u32 sta_id;
		u8 chains;
		s8 chain_signal[IEEE80211_MAX_CHAINS];
		s8 last_rssi;
		struct iwl_mvm *drv;
	} pers;
};

void iwl_mvm_rs_rate_init(struct iwl_mvm *mvm, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
			  struct ieee80211_bss_conf *link_conf, struct ieee80211_link_sta *link_sta, enum nl80211_band band);
void iwl_mvm_rs_tx_status(struct iwl_mvm *mvm, struct ieee80211_sta *sta, int tid, struct ieee80211_tx_info *info, bool is_ndp);
int iwl_mvm_rate_control_register(void);
void iwl_mvm_rate_control_unregister(void);
int iwl_mvm_tx_protection(struct iwl_mvm *mvm, struct iwl_mvm_sta *mvmsta, bool enable);
void iwl_mvm_reset_frame_stats(struct iwl_mvm *mvm);
void iwl_mvm_rs_add_sta(struct iwl_mvm *mvm, struct iwl_mvm_sta *mvmsta);
void iwl_mvm_rs_add_sta_link(struct iwl_mvm *mvm, struct iwl_mvm_link_sta *link_sta);
void iwl_mvm_rs_fw_rate_init(struct iwl_mvm *mvm, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
			     struct ieee80211_bss_conf *link_conf, struct ieee80211_link_sta *link_sta, enum nl80211_band band);
int rs_fw_tx_protection(struct iwl_mvm *mvm, struct iwl_mvm_sta *mvmsta, bool enable);
void iwl_mvm_tlc_update_notif(struct iwl_mvm *mvm, struct iwl_rx_cmd_buffer *rxb);
u16 rs_fw_get_max_amsdu_len(struct ieee80211_sta *sta, struct ieee80211_bss_conf *link_conf, struct ieee80211_link_sta *link_sta);
int rs_pretty_print_rate(char *buf, int bufsz, const u32 rate);
#endif
