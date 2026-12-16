/*
 * lkpi_80211_rxtx.c
 * RTW89 for macOS
 *
 * RX delivery, TX status, TX skb disposal, and the four event notifications.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_80211.h"

void
linuxkpi_ieee80211_rx(struct ieee80211_hw *hw, struct sk_buff *skb, struct ieee80211_sta *sta,
    struct napi_struct *napi, struct list_head *list)
{
	const struct lkpi80211_upper *u = lkpi80211_upper();

	(void)napi;
	(void)list;
	if (skb == NULL)
		return;

	{
		const struct ieee80211_rx_status *rs = IEEE80211_SKB_RXCB(skb);
		unsigned int fcs = ieee80211_hw_check(hw, RX_INCLUDES_FCS) ? FCS_LEN : 0;
		const struct ieee80211_hdr *hdr = (const void *)skb->data;

		if (rs->flag & (RX_FLAG_FAILED_FCS_CRC | RX_FLAG_FAILED_PLCP_CRC | RX_FLAG_ONLY_MONITOR |
		    RX_FLAG_NO_PSDU)) {
			lkpi80211_stats.rx_dropped_crc++;
			consume_skb(skb);
			return;
		}

		if (rs->flag & (RX_FLAG_RADIOTAP_HE | RX_FLAG_RADIOTAP_HE_MU | RX_FLAG_RADIOTAP_LSIG |
		    RX_FLAG_RADIOTAP_TLV_AT_END)) {
			lkpi80211_stats.rx_dropped_radiotap++;
			consume_skb(skb);
			return;
		}
		if (skb->len < 16 + fcs) {
			lkpi80211_stats.rx_dropped_short++;
			consume_skb(skb);
			return;
		}
		if (ieee80211_is_ctl(hdr->frame_control) && !ieee80211_is_pspoll(hdr->frame_control) &&
		    !ieee80211_is_back_req(hdr->frame_control)) {
			lkpi80211_stats.rx_dropped_ctl++;
			consume_skb(skb);
			return;
		}
		if (fcs) {
			skb_trim(skb, skb->len - fcs);
			lkpi80211_stats.rx_fcs_stripped++;
		}
	}

	if (u == NULL || u->rx == NULL) {
		LKPI80211_NOSINK("a received frame has nowhere to go; dropping it");
		lkpi80211_stats.rx_dropped_nosink++;
		consume_skb(skb);
		return;
	}
	lkpi80211_stats.rx_to_upper++;
	u->rx(hw, skb, sta);
}

void
linuxkpi_ieee80211_tx_status(struct ieee80211_hw *hw, struct sk_buff *skb)
{
	const struct lkpi80211_upper *u = lkpi80211_upper();
	struct ieee80211_tx_info *info;
	bool acked;

	if (skb == NULL)
		return;
	info = IEEE80211_SKB_CB(skb);
	acked = (info->flags & IEEE80211_TX_STAT_ACK) != 0;

	if (u == NULL || u->tx_status == NULL) {
		LKPI80211_NOSINK("a transmit completion has nowhere to go; dropping it");
		lkpi80211_stats.txstat_dropped_nosink++;
		consume_skb(skb);
		return;
	}
	lkpi80211_stats.txstat_to_upper++;
	u->tx_status(hw, skb, acked);
}

/*
 * The extended completion: the driver reports the frame, its tx info and the station separately. With a frame it is the plain
 * completion, the ACK taken from the info the driver passed (the frame's own control block when it passed none). Without a frame
 * (rate and airtime reports for aggregates) there is nothing for the upper half to settle, so it is counted and dropped.
 */
void
linuxkpi_ieee80211_tx_status_ext(struct ieee80211_hw *hw, struct ieee80211_tx_status *st)
{
	const struct lkpi80211_upper *u = lkpi80211_upper();
	struct ieee80211_tx_info *info;
	struct sk_buff *skb;
	bool acked;

	if (st == NULL)
		return;
	skb = st->skb;
	if (skb == NULL) {
		lkpi80211_stats.txstat_ext_no_skb++;
		return;
	}
	info = st->info != NULL ? st->info : IEEE80211_SKB_CB(skb);
	acked = (info->flags & IEEE80211_TX_STAT_ACK) != 0;
	if (u == NULL || u->tx_status == NULL) {
		LKPI80211_NOSINK("a transmit completion has nowhere to go; dropping it");
		lkpi80211_stats.txstat_dropped_nosink++;
		consume_skb(skb);
		return;
	}
	lkpi80211_stats.txstat_to_upper++;
	u->tx_status(hw, skb, acked);
}

/*
 * Block Ack Request to a peer, handed to the driver's own tx like any frame mac80211 builds. Compressed BAR, normal ack policy,
 * the TID in the control field and the starting sequence number in the high 12 bits of the sequence control.
 */
void
linuxkpi_ieee80211_send_bar(struct ieee80211_vif *vif, uint8_t *ra, uint16_t tid, uint16_t ssn)
{
	struct lkpi_hw *lhw;
	struct ieee80211_tx_control control;
	struct ieee80211_tx_info *info;
	struct sk_buff *skb;
	uint8_t *p;
	uint16_t v;

	if (vif == NULL || ra == NULL)
		return;
	lhw = lkpi_vif_get(vif)->lhw;
	if (lhw == NULL || lhw->ops == NULL || lhw->ops->tx == NULL) {
		LKPI80211_NOSINK("a block ack request has no transmit path");
		return;
	}
	skb = dev_alloc_skb(lhw->hw.extra_tx_headroom + 20);
	if (skb == NULL)
		return;
	skb_reserve(skb, lhw->hw.extra_tx_headroom);
	/* frame control 2, duration 2, RA 6, TA 6, BAR control 2, starting sequence control 2 */
	p = skb_put_zero(skb, 20);
	v = htole16(IEEE80211_FTYPE_CTL | 0x0080);	/* control frame, subtype 8: block ack request */
	memcpy(p, &v, 2);
	ether_addr_copy(p + 4, ra);
	ether_addr_copy(p + 10, vif->addr);
	v = htole16((uint16_t)(0x0004 | ((tid & 0xf) << IEEE80211_BAR_CTRL_TID_INFO_SHIFT)));	/* compressed bitmap, normal ack */
	memcpy(p + 16, &v, 2);
	v = htole16((uint16_t)((ssn & 0xfff) << 4));
	memcpy(p + 18, &v, 2);
	info = IEEE80211_SKB_CB(skb);
	memset(info, 0, sizeof(*info));
	info->control.vif = vif;
	memset(&control, 0, sizeof(control));
	control.sta = linuxkpi_ieee80211_find_sta(vif, ra);
	lkpi80211_stats.bar_sent++;
	lhw->ops->tx(&lhw->hw, &control, skb);
}

void
linuxkpi_ieee80211_free_txskb(struct ieee80211_hw *hw, struct sk_buff *skb, int status)
{
	(void)hw;
	if (skb == NULL)
		return;
	lkpi80211_stats.txskb_freed++;
	if (linuxkpi_debug_80211 != 0)
		printk(KERN_DEBUG "lkpi80211: free_txskb: %u bytes, status 0x%x\n", skb->len, (unsigned)status);
	consume_skb(skb);
}

void
linuxkpi_ieee80211_scan_completed(struct ieee80211_hw *hw, struct cfg80211_scan_info *info)
{
	const struct lkpi80211_upper *u = lkpi80211_upper();

	if (u == NULL || u->scan_completed == NULL) {
		LKPI80211_NOSINK("a scan finished and nothing requested it");
		return;
	}
	u->scan_completed(hw, info);
}

void
linuxkpi_ieee80211_beacon_loss(struct ieee80211_vif *vif)
{
	const struct lkpi80211_upper *u = lkpi80211_upper();

	if (u == NULL || u->beacon_loss == NULL) {
		LKPI80211_NOSINK("beacon loss reported with no MLME to act on it");
		return;
	}
	u->beacon_loss(vif);
}

void
linuxkpi_ieee80211_connection_loss(struct ieee80211_vif *vif)
{
	const struct lkpi80211_upper *u = lkpi80211_upper();

	if (u == NULL || u->connection_loss == NULL) {
		LKPI80211_NOSINK("connection loss reported with no MLME to act on it");
		return;
	}
	u->connection_loss(vif);
}

int
linuxkpi_ieee80211_start_tx_ba_session(struct ieee80211_sta *sta, uint8_t tid, int timeout)
{
	const struct lkpi80211_upper *u = lkpi80211_upper();

	if (u == NULL || u->start_tx_ba_session == NULL) {
		LKPI80211_NOSINK("cannot send an ADDBA request; this TID stays unaggregated");
		return -EOPNOTSUPP;
	}
	return u->start_tx_ba_session(sta, tid, timeout);
}
