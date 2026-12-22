/*
 * lkpi_80211_frame.c
 * RTW89 for macOS
 *
 * Frame builders and the TID extractor.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_80211.h"

struct lkpi_pspoll {
	__le16		frame_control;
	__le16		aid;
	uint8_t		bssid[ETH_ALEN];
	uint8_t		ta[ETH_ALEN];
} __packed;
CTASSERT(sizeof(struct lkpi_pspoll) == 16);

static const uint8_t lkpi_bcast[ETH_ALEN] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

static struct ieee80211_bss_conf *
lkpi_link_conf(struct ieee80211_vif *vif, int linkid)
{
	if (linkid >= 0 && linkid < IEEE80211_MLD_MAX_NUM_LINKS && vif->link_conf[linkid] != NULL)
		return vif->link_conf[linkid];
	return &vif->bss_conf;
}

uint8_t
linuxkpi_ieee80211_get_tid(struct ieee80211_hdr *hdr, bool nonqos_ok)
{
	const struct ieee80211_qos_hdr *qh;

	if (!ieee80211_is_data_qos(hdr->frame_control)) {
		lkpi80211_stats.get_tid_nonqos++;
		if (!nonqos_ok) {
			static unsigned long n;

			if (++n == 1)
				printk(KERN_DEBUG "lkpi80211: get_tid on a non-QoS frame (fc 0x%04x); "
				    "reporting TID 0\n", (unsigned)le16toh(hdr->frame_control));
		}
		return 0;
	}
	qh = (const struct ieee80211_qos_hdr *)hdr;
	return (uint8_t)(le16toh(qh->qos_ctrl) & IEEE80211_QOS_CTL_TID_MASK);
}

struct sk_buff *
linuxkpi_ieee80211_pspoll_get(struct ieee80211_hw *hw, struct ieee80211_vif *vif)
{
	struct ieee80211_bss_conf *conf = lkpi_link_conf(vif, -1);
	struct lkpi_pspoll *ps;
	struct sk_buff *skb;
	uint16_t aid;

	if (conf->bssid == NULL) {
		lkpi80211_stats.frame_no_bssid++;
		printk(KERN_WARNING "lkpi80211: pspoll_get: vif has no BSSID yet\n");
		return NULL;
	}

	skb = dev_alloc_skb(hw->extra_tx_headroom + sizeof(*ps));
	if (skb == NULL)
		return NULL;
	skb_reserve(skb, hw->extra_tx_headroom);

	ps = skb_put_zero(skb, sizeof(*ps));
	ps->frame_control = htole16(IEEE80211_FTYPE_CTL | IEEE80211_FC0_SUBTYPE_PS_POLL | IEEE80211_FCTL_PM);

	aid = (uint16_t)(vif->cfg.aid & 0x3fff);
	ps->aid = htole16((uint16_t)(aid | 0xc000));
	ether_addr_copy(ps->bssid, conf->bssid);
	ether_addr_copy(ps->ta, vif->addr);
	return skb;
}

struct sk_buff *
linuxkpi_ieee80211_nullfunc_get(struct ieee80211_hw *hw, struct ieee80211_vif *vif, int linkid, bool qos)
{
	struct ieee80211_bss_conf *conf = lkpi_link_conf(vif, linkid);
	struct ieee80211_hdr_3addr *hdr;
	struct sk_buff *skb;
	size_t len = sizeof(*hdr) + (qos ? 2 : 0);
	uint16_t fc;

	if (conf->bssid == NULL) {
		lkpi80211_stats.frame_no_bssid++;
		printk(KERN_WARNING "lkpi80211: nullfunc_get: vif has no BSSID yet\n");
		return NULL;
	}

	skb = dev_alloc_skb(hw->extra_tx_headroom + len);
	if (skb == NULL)
		return NULL;
	skb_reserve(skb, hw->extra_tx_headroom);

	hdr = skb_put_zero(skb, sizeof(*hdr));
	fc = IEEE80211_FTYPE_DATA | IEEE80211_FCTL_TODS;
	fc |= qos ? IEEE80211_STYPE_QOS_NULLFUNC : IEEE80211_FC0_SUBTYPE_NODATA;
	hdr->frame_control = htole16(fc);

	ether_addr_copy(hdr->addr1, conf->bssid);
	ether_addr_copy(hdr->addr2, vif->addr);
	ether_addr_copy(hdr->addr3, conf->bssid);

	if (qos)
		skb_put_zero(skb, 2);
	return skb;
}

int
lkpi80211_put_srates(uint8_t *p, const uint8_t *end, const struct ieee80211_supported_band *sband, uint8_t eid)
{
	uint8_t *start = p;
	int i, rates, skip;

	rates = sband->n_bitrates;
	if (eid == WLAN_EID_SUPP_RATES) {
		if (rates > 8)
			rates = 8;
		skip = 0;
	} else {
		skip = 8;
		if (rates <= skip)
			return 0;
		rates -= skip;
	}
	if (end - p < rates + 2)
		return -ENOBUFS;
	*p++ = eid;
	*p++ = (uint8_t)rates;
	for (i = 0; i < sband->n_bitrates && rates > 0; i++) {
		if (skip > 0) {
			skip--;
			continue;
		}
		*p++ = (uint8_t)DIV_ROUND_UP(sband->bitrates[i].bitrate, 5);
		rates--;
	}
	return (int)(p - start);
}

int
lkpi80211_build_preq_ies(struct ieee80211_hw *hw, struct ieee80211_scan_ies *ies, uint8_t *buf, size_t len,
    unsigned bands_used)
{
	uint8_t *p, *end;
	int band, n;

	if (hw == NULL || ies == NULL || buf == NULL)
		return -EINVAL;
	p = buf;
	end = buf + len;
	memset(ies, 0, sizeof(*ies));

	for (band = 0; band < NUM_NL80211_BANDS; band++) {
		struct ieee80211_supported_band *sb = hw->wiphy->bands[band];
		uint8_t *slice = p;

		if (!(bands_used & (1u << (unsigned)band)))
			continue;
		if (sb == NULL || sb->n_bitrates == 0) {

			printk(KERN_WARNING "lkpi80211: band %d is in the scan but registers no bitrates — its probe "
			    "request carries no rates\n", band);
			continue;
		}
		n = lkpi80211_put_srates(p, end, sb, WLAN_EID_SUPP_RATES);
		if (n < 0)
			return n;
		p += n;
		n = lkpi80211_put_srates(p, end, sb, WLAN_EID_EXT_SUPP_RATES);
		if (n < 0)
			return n;
		p += n;
		ies->ies[band] = slice;
		ies->len[band] = (int)(p - slice);
	}

	return (int)(p - buf);
}

struct sk_buff *
linuxkpi_ieee80211_probereq_get(struct ieee80211_hw *hw, const uint8_t *addr, const uint8_t *ssid,
    size_t ssid_len, size_t tailroom)
{
	struct ieee80211_hdr_3addr *hdr;
	struct sk_buff *skb;
	uint8_t *ie;

	if (addr == NULL) {
		printk(KERN_WARNING "lkpi80211: probereq_get: no source address\n");
		return NULL;
	}
	if (ssid_len > IEEE80211_MAX_SSID_LEN) {
		printk(KERN_ERR "lkpi80211: probereq_get: ssid_len %zu exceeds the 802.11 maximum of %d\n",
		    ssid_len, IEEE80211_MAX_SSID_LEN);
		return NULL;
	}

	skb = dev_alloc_skb(hw->extra_tx_headroom + sizeof(*hdr) + 2 + ssid_len + tailroom + LKPI80211_PREQ_IES_MAX);
	if (skb == NULL)
		return NULL;
	skb_reserve(skb, hw->extra_tx_headroom);

	hdr = skb_put_zero(skb, sizeof(*hdr));
	hdr->frame_control = htole16(IEEE80211_FTYPE_MGMT | IEEE80211_STYPE_PROBE_REQ);

	ether_addr_copy(hdr->addr1, lkpi_bcast);
	ether_addr_copy(hdr->addr2, addr);
	ether_addr_copy(hdr->addr3, lkpi_bcast);

	ie = skb_put(skb, 2 + ssid_len);
	ie[0] = WLAN_EID_SSID;
	ie[1] = (uint8_t)ssid_len;
	if (ssid_len > 0) {
		if (ssid == NULL) {
			printk(KERN_ERR "lkpi80211: probereq_get: ssid_len %zu with a NULL ssid\n", ssid_len);
			consume_skb(skb);
			return NULL;
		}
		memcpy(&ie[2], ssid, ssid_len);
	}

	return skb;
}
