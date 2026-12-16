/*
 * fix_ieee80211.h
 * RTW89 for macOS
 *
 * Corrections applied after the FreeBSD <linux/ieee80211.h> to match current Linux values.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_FIX_IEEE80211_H
#define LKPI_FIX_IEEE80211_H

#define IEEE80211_HT_MAX_AMPDU_64K 3

#define IEEE80211_P2P_ATTR_ABSENCE_NOTICE 12

#undef IEEE80211_PPE_THRES_NSS_MASK
#define IEEE80211_PPE_THRES_NSS_MASK 0x07
#undef IEEE80211_PPE_THRES_RU_INDEX_BITMASK_MASK
#define IEEE80211_PPE_THRES_RU_INDEX_BITMASK_MASK 0x78
#undef IEEE80211_PPE_THRES_INFO_PPET_SIZE
#define IEEE80211_PPE_THRES_INFO_PPET_SIZE 3

#undef IEEE80211_WMM_IE_STA_QOSINFO_SP_ALL
#define IEEE80211_WMM_IE_STA_QOSINFO_SP_ALL 0x00

#define IEEE80211_SN_MASK 0x0fff
static inline u16 ieee80211_get_sn(struct ieee80211_hdr *hdr)
{
	return (u16)((le16_to_cpu(hdr->seq_ctrl) & IEEE80211_SEQ_SEQ_MASK) >> IEEE80211_SEQ_SEQ_SHIFT);
}

#endif
