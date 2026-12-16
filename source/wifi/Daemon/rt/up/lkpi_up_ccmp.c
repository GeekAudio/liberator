/*
 * lkpi_up_ccmp.c
 * RTW89 for macOS
 *
 * Decrypted CCMP-128 receive envelope and replay protection.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_up_int.h"

#define CCMP_IV_LEN 8u
#define CCMP_MIC_LEN 8u
#define CCMP_PN_MAX UINT64_C(0xffffffffffff)
#define CCMP_NON_QOS 16u
#define CCMP_QUEUES 17u
#define CCMP_PAIR_SLOT 4u

static DEFINE_SPINLOCK(ccmp_lock);
static struct {
	int configured;
	uint8_t local[ETH_ALEN], ap[ETH_ALEN];
	struct {
		int active;
		uint64_t pn[CCMP_QUEUES];
	} key[5];
} ccmp;

void
lkpi_up_ccmp_reset(void)
{
	spin_lock(&ccmp_lock);
	memset(&ccmp, 0, sizeof(ccmp));
	spin_unlock(&ccmp_lock);
}

int
lkpi_up_ccmp_begin(const uint8_t *local, const uint8_t *ap)
{
	unsigned i;
	if (local == NULL || ap == NULL || !is_valid_ether_addr(local) || !is_valid_ether_addr(ap))
		return -EINVAL;
	spin_lock(&ccmp_lock);

	for (i = 0; i < 5; ++i) {
		if (ccmp.key[i].active) {
			spin_unlock(&ccmp_lock);
			return -EBUSY;
		}
	}
	memset(&ccmp, 0, sizeof(ccmp));
	ether_addr_copy(ccmp.local, local);
	ether_addr_copy(ccmp.ap, ap);
	ccmp.configured = 1;
	spin_unlock(&ccmp_lock);
	return 0;
}

int
lkpi_up_ccmp_key_ready(unsigned id, int pairwise, const uint8_t *rsc)
{
	uint64_t floor = 0;
	unsigned i, slot;
	if (id > 3 || (pairwise != 0 && pairwise != 1) || (pairwise && id != 0))
		return -EINVAL;
	if (!pairwise && rsc == NULL)
		return -EINVAL;
	if (rsc != NULL) {
		if (rsc[6] != 0 || rsc[7] != 0)
			return -EINVAL;
		for (i = 0; i < 6; ++i)
			floor |= (uint64_t)rsc[i] << (8 * i);
	}
	if (pairwise && floor != 0)
		return -EINVAL;
	slot = pairwise ? CCMP_PAIR_SLOT : id;
	spin_lock(&ccmp_lock);
	if (!ccmp.configured || ccmp.key[slot].active) {
		int rc = ccmp.configured ? -EALREADY : -ENOKEY;
		spin_unlock(&ccmp_lock);
		return rc;
	}
	for (i = 0; i < CCMP_QUEUES; ++i)
		ccmp.key[slot].pn[i] = floor;
	ccmp.key[slot].active = 1;
	spin_unlock(&ccmp_lock);
	return 0;
}

int
lkpi_up_ccmp_rx(struct sk_buff *skb)
{
	struct ieee80211_rx_status *rs;
	uint8_t *d, *iv;
	uint64_t pn;
	uint16_t fc;
	unsigned h, tid = CCMP_NON_QOS, id, slot, tail, length;
	int group;

	if (skb == NULL || skb->data == NULL || skb->len < 2)
		return -EBADMSG;
	d = skb->data;
	fc = (uint16_t)(d[0] | ((uint16_t)d[1] << 8));
	rs = IEEE80211_SKB_RXCB(skb);
	if (UP_FC_TYPE(fc) != 2)
		return 0;
	if (!(fc & 0x4000))
		return rs->flag & RX_FLAG_DECRYPTED ? -EPROTO : 0;
	if (!(rs->flag & RX_FLAG_DECRYPTED) || (rs->flag & RX_FLAG_FAILED_FCS_CRC))
		return -EACCES;
	if (rs->flag & (RX_FLAG_IV_STRIPPED | RX_FLAG_ALLOW_SAME_PN))
		return -EOPNOTSUPP;

	if ((fc & 3) || (UP_FC_SUBTYPE(fc) & 7) || (fc & 0x0300) != 0x0200 || (fc & 0x0400))
		return -EOPNOTSUPP;
	h = lkpi_up_data_hdrlen(fc);
	tail = rs->flag & RX_FLAG_MIC_STRIPPED ? 0 : CCMP_MIC_LEN;
	if (skb->len < h + CCMP_IV_LEN + tail + UP_LLC_LEN || (d[22] & 0x0f))
		return -EBADMSG;
	if (UP_FC_SUBTYPE(fc) & 8) {
		/* An A-MSDU (QoS bit 7) is checked and stripped like any MPDU - the chip already decrypted it; the
		   subframes are split after this (up_l2_rx_amsdu). It used to be refused here, so on a VHT link,
		   where the AP aggregates bulk traffic this way, every such frame was dropped. */
		tid = d[UP_MGMT_HDR] & 0x0f;
	}
	iv = d + h;
	if (iv[2] != 0 || (iv[3] & 0x3f) != 0x20)
		return -EBADMSG;
	id = iv[3] >> 6;
	pn = (uint64_t)iv[0] | ((uint64_t)iv[1] << 8) | ((uint64_t)iv[4] << 16) |
	    ((uint64_t)iv[5] << 24) | ((uint64_t)iv[6] << 32) | ((uint64_t)iv[7] << 40);
	group = (d[UP_A1_OFF] & 1) != 0;
	if (!group && id != 0)
		return -ENOKEY;
	slot = group ? id : CCMP_PAIR_SLOT;

	spin_lock(&ccmp_lock);
	if (!ccmp.configured || !ccmp.key[slot].active ||
	    !ether_addr_equal(d + UP_A1_OFF + ETH_ALEN, ccmp.ap) ||
	    (!group && !ether_addr_equal(d + UP_A1_OFF, ccmp.local))) {
		spin_unlock(&ccmp_lock);
		return -ENOKEY;
	}
	if (pn == 0 || pn > CCMP_PN_MAX || pn <= ccmp.key[slot].pn[tid]) {
		spin_unlock(&ccmp_lock);
		return -EALREADY;
	}
	ccmp.key[slot].pn[tid] = pn;
	spin_unlock(&ccmp_lock);

	length = skb->len - h - CCMP_IV_LEN - tail;
	memmove(d + h, d + h + CCMP_IV_LEN, length);
	skb_trim(skb, h + length);
	rs->flag |= RX_FLAG_IV_STRIPPED | RX_FLAG_MIC_STRIPPED | RX_FLAG_PN_VALIDATED;
	return 1;
}

int lkpi_up_ccmp_retire_group(unsigned id)
{
    if (id > 3) return -EINVAL;
    spin_lock(&ccmp_lock);
    ccmp.key[id].active = 0;
    spin_unlock(&ccmp_lock);
    return 0;
}
