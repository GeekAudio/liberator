/*
 * lkpi_up_ba.c
 * RTW89 for macOS
 *
 * Receive block-ack sessions: answer the access point's ADDBA request and tell the driver.
 *
 * An access point aggregates downlink frames (A-MPDU) only after the station accepts a block-ack session for that
 * traffic class. On Linux mac80211 answers the ADDBA request and calls the driver's ampdu_action(RX_START), which
 * programs the chip's block-ack table. Without it every downlink frame went out alone: measured 2.3 MB/s on a
 * 144 Mbps link while a Mac on the same network downloaded 30 MB/s.
 *
 * Received ADDBA/DELBA frames arrive on the NAPI thread; the driver call needs the wiphy lock, so they are queued here
 * and served from the link's L2 pump.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_up_int.h"

#define UP_STYPE_ACTION		13
#define UP_CAT_BACK		3
#define UP_BACK_ADDBA_REQ	0
#define UP_BACK_ADDBA_RESP	1
#define UP_BACK_DELBA		2
#define UP_BA_MAX_BUF		64
#define UP_BA_Q			8

struct up_ba_req { uint8_t action, token, da[ETH_ALEN], ta[ETH_ALEN], a3[ETH_ALEN]; uint16_t param, timeout, ssn; };
static struct { struct up_ba_req q[UP_BA_Q]; unsigned n; unsigned long served, refused, dropped, foreign; } up_ba;
static DEFINE_SPINLOCK(up_ba_lock);

static uint16_t up_le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

/* 1 = an ADDBA request or DELBA this module takes */
int
lkpi_up_ba_rx(const uint8_t *d, unsigned int len, uint16_t fc)
{
	struct up_ba_req r;

	if (d == NULL || UP_FC_TYPE(fc) != UP_TYPE_MGMT || UP_FC_SUBTYPE(fc) != UP_STYPE_ACTION ||
	    len < UP_MGMT_HDR + 2 || d[UP_MGMT_HDR] != UP_CAT_BACK)
		return 0;
	memset(&r, 0, sizeof(r));
	r.action = d[UP_MGMT_HDR + 1];
	ether_addr_copy(r.da, d + UP_A1_OFF);
	ether_addr_copy(r.ta, d + UP_A1_OFF + ETH_ALEN);
	ether_addr_copy(r.a3, d + UP_A1_OFF + 2 * ETH_ALEN);
	if (r.action == UP_BACK_ADDBA_REQ) {
		if (len < UP_MGMT_HDR + 9)
			return 1;
		r.token = d[UP_MGMT_HDR + 2];
		r.param = up_le16(d + UP_MGMT_HDR + 3);
		r.timeout = up_le16(d + UP_MGMT_HDR + 5);
		r.ssn = up_le16(d + UP_MGMT_HDR + 7) >> 4;
	} else if (r.action == UP_BACK_DELBA) {
		if (len < UP_MGMT_HDR + 4)
			return 1;
		r.param = up_le16(d + UP_MGMT_HDR + 2);	/* DELBA parameter set: initiator bit 11, TID bits 12-15 */
	} else {
		return 1;	/* ADDBA responses and others: nothing to do for a receive session */
	}
	spin_lock(&up_ba_lock);
	if (up_ba.n < UP_BA_Q)
		up_ba.q[up_ba.n++] = r;
	else
		up_ba.dropped++;
	spin_unlock(&up_ba_lock);
	return 1;
}

static void
up_ba_respond(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct linuxkpi_ieee80211_channel *chan,
    const uint8_t *bssid, const struct up_ba_req *r, uint16_t status, uint16_t param)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;
	const unsigned size = UP_MGMT_HDR + 9;
	struct ieee80211_tx_info *info;
	struct ieee80211_tx_control ctl;
	struct sk_buff *skb;
	uint8_t *f;

	skb = dev_alloc_skb(hw->extra_tx_headroom + size);
	if (skb == NULL)
		return;
	skb_reserve(skb, hw->extra_tx_headroom);
	f = skb_put(skb, size);
	memset(f, 0, size);
	f[0] = (uint8_t)(UP_STYPE_ACTION << 4);
	ether_addr_copy(f + UP_A1_OFF, r->ta);
	ether_addr_copy(f + UP_A1_OFF + ETH_ALEN, vif->addr);
	ether_addr_copy(f + UP_A3_OFF, bssid);
	f[UP_MGMT_HDR] = UP_CAT_BACK;
	f[UP_MGMT_HDR + 1] = UP_BACK_ADDBA_RESP;
	f[UP_MGMT_HDR + 2] = r->token;
	f[UP_MGMT_HDR + 3] = (uint8_t)status; f[UP_MGMT_HDR + 4] = (uint8_t)(status >> 8);
	f[UP_MGMT_HDR + 5] = (uint8_t)param; f[UP_MGMT_HDR + 6] = (uint8_t)(param >> 8);
	f[UP_MGMT_HDR + 7] = (uint8_t)r->timeout; f[UP_MGMT_HDR + 8] = (uint8_t)(r->timeout >> 8);
	info = IEEE80211_SKB_CB(skb);
	memset(info, 0, sizeof(*info));
	info->control.vif = vif;
	info->band = chan->band;
	/* Off 2.4 GHz no CCK rate exists; mac80211 never offers one there. rtw89 takes the management
	   rate from its own channel state, which right after a scan can still be 2.4 GHz: auth went out at
	   CCK 1 Mbps on channel 40 and the AP never answered (3 of 3 attempts), so every 5 GHz join fell
	   back to 2.4 GHz. */
	if (chan->band != NL80211_BAND_2GHZ)
		info->flags |= IEEE80211_TX_CTL_NO_CCK_RATE;
	memset(&ctl, 0, sizeof(ctl));
	ops->tx(hw, &ctl, skb);
}

/* Called from the L2 pump: serve queued requests. */
void
lkpi_up_ba_service(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    struct linuxkpi_ieee80211_channel *chan, const uint8_t *bssid)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;
	struct up_ba_req q[UP_BA_Q];
	unsigned n, i;

	spin_lock(&up_ba_lock);
	n = up_ba.n; memcpy(q, up_ba.q, n * sizeof(q[0])); up_ba.n = 0;
	spin_unlock(&up_ba_lock);
	for (i = 0; i < n; i++) {
		struct ieee80211_ampdu_params p;
		int rc = -EOPNOTSUPP;

		/* A block-ack request changes how the chip reorders and releases received frames, so it is taken only
		   from the access point this link is associated with, addressed to this station: any other station on
		   the channel could otherwise open, move or tear down our receive sessions. Management frame
		   protection (802.11w) is not negotiated by this daemon, so a frame forged with the access point's
		   address is still accepted; closing that needs protected management frames. */
		if (bssid == NULL || vif == NULL || !ether_addr_equal(q[i].ta, bssid) || !ether_addr_equal(q[i].a3, bssid) ||
		    !ether_addr_equal(q[i].da, vif->addr)) {
			up_ba.foreign++;
			printk(KERN_INFO "up: ba: request not from our access point to us: ignored (%lu so far)\n", up_ba.foreign);
			continue;
		}
		memset(&p, 0, sizeof(p));
		p.sta = sta;
		if (q[i].action == UP_BACK_ADDBA_REQ) {
			uint16_t buf = (uint16_t)(q[i].param >> 6);
			if (buf == 0 || buf > UP_BA_MAX_BUF)
				buf = UP_BA_MAX_BUF;
			p.action = IEEE80211_AMPDU_RX_START;
			p.tid = (uint8_t)((q[i].param >> 2) & 0xf);
			p.ssn = q[i].ssn;
			p.buf_size = buf;
			p.timeout = q[i].timeout;
			p.amsdu = (q[i].param & 1) != 0;
			if (ops != NULL && ops->ampdu_action != NULL && p.tid < IEEE80211_NUM_TIDS) {
				wiphy_lock(hw->wiphy);
				rc = ops->ampdu_action(hw, vif, &p);
				wiphy_unlock(hw->wiphy);
			}
			/* accepted: same A-MSDU bit, immediate policy, TID, our buffer size; refused: status 37 */
			up_ba_respond(hw, vif, chan, bssid, &q[i], rc == 0 ? 0 : 37,
			    (uint16_t)((q[i].param & 1) | 2 | (p.tid << 2) | (buf << 6)));
			if (rc == 0) up_ba.served++; else up_ba.refused++;
			printk(KERN_INFO "up: ba: ADDBA tid %u ssn %u buf %u -> %s (%d)\n", p.tid, p.ssn, buf,
			    rc == 0 ? "accepted" : "refused", rc);
		} else if (q[i].action == UP_BACK_DELBA) {
			p.action = IEEE80211_AMPDU_RX_STOP;
			p.tid = (uint8_t)(q[i].param >> 12);
			if (ops != NULL && ops->ampdu_action != NULL && p.tid < IEEE80211_NUM_TIDS && (q[i].param & 0x800)) {	/* from the originator: our receive session ends */
				wiphy_lock(hw->wiphy);
				(void)ops->ampdu_action(hw, vif, &p);
				wiphy_unlock(hw->wiphy);
			}
			printk(KERN_INFO "up: ba: DELBA tid %u\n", p.tid);
		}
	}
}
