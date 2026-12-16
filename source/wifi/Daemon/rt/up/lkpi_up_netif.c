/*
 * lkpi_up_netif.c
 * RTW89 for macOS
 *
 * Network interface glue between the 802.11 link and the macOS networking stack.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_up_int.h"
#include <lkpi/host.h>
#define RTW_ECHO_FREESTANDING 1

#define UP_SVC_PING_NEED	3
#define UP_SVC_PING_MAX	8
#define UP_IP4(x)	(unsigned)(((x) >> 24) & 255), (unsigned)(((x) >> 16) & 255), (unsigned)(((x) >> 8) & 255), (unsigned)((x) & 255)
#include "../netif_echo.h"

#define UP_ARP_HTYPE_ETHER	1
#define UP_ARP_HLEN		6
#define UP_ARP_PLEN		4

static inline unsigned up_n_be16(const uint8_t *p) { return ((unsigned)p[0] << 8) | p[1]; }

static inline void
up_n_put_be16(uint8_t *p, unsigned v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)(v & 0xff);
}

static inline void
up_n_put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static inline uint32_t
up_n_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

int
lkpi_up_arp_frame(uint8_t *buf, unsigned cap, unsigned op, const uint8_t *sha, uint32_t spa, const uint8_t *tha,
    uint32_t tpa)
{

	if (buf == NULL || cap < UP_ARP_LEN)
		return -ENOBUFS;
	if (sha == NULL)
		return -EINVAL;
	if (op != UP_ARP_REQUEST && op != UP_ARP_REPLY)
		return -EINVAL;
	up_n_put_be16(buf + 0, UP_ARP_HTYPE_ETHER);
	up_n_put_be16(buf + 2, ETH_P_IP);
	buf[4] = UP_ARP_HLEN;
	buf[5] = UP_ARP_PLEN;
	up_n_put_be16(buf + 6, op);
	ether_addr_copy(buf + 8, sha);
	up_n_put_be32(buf + 14, spa);
	if (tha != NULL)
		ether_addr_copy(buf + 18, tha);
	else
		memset(buf + 18, 0, ETH_ALEN);
	up_n_put_be32(buf + 24, tpa);
	return UP_ARP_LEN;
}

int
lkpi_up_arp_parse(const uint8_t *p, unsigned len, unsigned *op, uint8_t *sha, uint32_t *spa, uint8_t *tha,
    uint32_t *tpa)
{
	unsigned o;

	if (p == NULL || len < UP_ARP_LEN)
		return -1;
	if (up_n_be16(p + 0) != UP_ARP_HTYPE_ETHER || up_n_be16(p + 2) != ETH_P_IP)
		return -1;
	if (p[4] != UP_ARP_HLEN || p[5] != UP_ARP_PLEN)
		return -1;
	o = up_n_be16(p + 6);
	if (o != UP_ARP_REQUEST && o != UP_ARP_REPLY)
		return -1;
	if (op != NULL)
		*op = o;
	if (sha != NULL)
		ether_addr_copy(sha, p + 8);
	if (spa != NULL)
		*spa = up_n_be32(p + 14);
	if (tha != NULL)
		ether_addr_copy(tha, p + 18);
	if (tpa != NULL)
		*tpa = up_n_be32(p + 24);
	return 0;
}

#define UP_NET_MBOX_DEPTH	32
#define UP_NET_FRAME		1600
#define UP_NET_ARP_CACHE	4

static DEFINE_SPINLOCK(up_net_lock);
static struct {
	int		listening;
	unsigned char	ourmac[ETH_ALEN];
	unsigned char	bssid[ETH_ALEN];
	uint32_t	ourip;
	int		n, head;
	int		taken, other, dropped;
	unsigned	len[UP_NET_MBOX_DEPTH];
	unsigned	et[UP_NET_MBOX_DEPTH];
	unsigned char	dec[UP_NET_MBOX_DEPTH];
	unsigned char	box[UP_NET_MBOX_DEPTH][UP_NET_FRAME];
} up_net;

void
lkpi_up_netif_listen(const unsigned char *ourmac, const unsigned char *bssid, unsigned ourip, int on)
{
	spin_lock(&up_net_lock);
	up_net.listening = on ? 1 : 0;
	if (on) {
		ether_addr_copy(up_net.ourmac, ourmac);
		ether_addr_copy(up_net.bssid, bssid);
		up_net.ourip = ourip;
	}
	spin_unlock(&up_net_lock);
}

void
lkpi_up_netif_reset(void)
{
	spin_lock(&up_net_lock);
	memset(&up_net, 0, sizeof(up_net));
	spin_unlock(&up_net_lock);
}

void
lkpi_up_netif_counts(unsigned long *taken, unsigned long *other, unsigned long *dropped)
{
	spin_lock(&up_net_lock);
	if (taken != NULL)
		*taken = (unsigned long)up_net.taken;
	if (other != NULL)
		*other = (unsigned long)up_net.other;
	if (dropped != NULL)
		*dropped = (unsigned long)up_net.dropped;
	spin_unlock(&up_net_lock);
}

#define UP_L2_DEPTH	1024	/* an 80 MHz A-MPDU of A-MSDUs is far more than 64 packets at once; 256 still overflowed in
				   bursts on a 24 MB/s download (61 and 64 of about 145000 packets dropped, measured) */
#define UP_L2_FRAME	1600
static struct {
	int on; unsigned char ourmac[ETH_ALEN], bssid[ETH_ALEN];
	unsigned head, n; unsigned long taken, other, dropped, amsdu_frames, amsdu_subframes, amsdu_refused;
	unsigned len[UP_L2_DEPTH]; uint8_t box[UP_L2_DEPTH][UP_L2_FRAME];
} up_l2;
static DEFINE_SPINLOCK(up_l2_lock);

/* Caller holds up_l2_lock. One Ethernet frame into the pump's box. */
static void
up_l2_box_put(const uint8_t *da, const uint8_t *sa, unsigned etype, const uint8_t *p, unsigned plen)
{
	if (plen + 14 > UP_L2_FRAME || up_l2.n >= UP_L2_DEPTH) {
		up_l2.dropped++;
		return;
	}
	unsigned slot = (up_l2.head + up_l2.n) % UP_L2_DEPTH;
	uint8_t *f = up_l2.box[slot];
	memcpy(f, da, ETH_ALEN); memcpy(f + 6, sa, ETH_ALEN);
	f[12] = (uint8_t)(etype >> 8); f[13] = (uint8_t)etype;
	memcpy(f + 14, p, plen);
	up_l2.len[slot] = plen + 14; up_l2.n++; up_l2.taken++;
}

/* AN A-MSDU CARRIES SEVERAL PACKETS IN ONE MPDU: subframes of DA, SA, a big-endian length, then an LLC/SNAP-wrapped
   packet of that length, each padded to 4 octets except the last. A VHT AP sends bulk traffic this way once the block
   ack agreement allows A-MSDU (we accept the AP's A-MSDU bit), and lkpi_up_decap refuses such a frame (QoS A-MSDU
   bit), so every one was dropped: ping worked on the VHT 80 MHz link and every download stalled at 2 B/s. */
static int
up_l2_rx_amsdu(const uint8_t *d, unsigned len, uint16_t fc)
{
	unsigned h = lkpi_up_data_hdrlen(fc), p, n = 0;
	int mine = 0;

	if (len < h + 14)
		return 0;
	spin_lock(&up_l2_lock);
	if (up_l2.on && memcmp(d + UP_A1_OFF + ETH_ALEN, up_l2.bssid, ETH_ALEN) == 0) {
		/* The A-MSDU bit of the QoS header is not authenticated unless SPP A-MSDU is negotiated, and this daemon
		   does not negotiate it. A sender can therefore flip the bit on an ordinary encrypted frame, and the
		   frame's own LLC/SNAP header is then read as a subframe header, with attacker-chosen packets behind it
		   (CVE-2020-24588). As mac80211 does: an A-MSDU whose first subframe starts with the LLC/SNAP header is
		   dropped whole. In addition the frame must be addressed to this station alone, and every subframe must
		   be for this station: an aggregate cannot carry packets for group addresses or for anyone else. */
		static const uint8_t llc[6] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00 };
		if (memcmp(d + UP_A1_OFF, up_l2.ourmac, ETH_ALEN) != 0 || memcmp(d + h, llc, 6) == 0) {
			up_l2.amsdu_refused++; up_l2.dropped++;
			spin_unlock(&up_l2_lock);
			return 0;
		}
		for (p = h; p + 14 <= len; ) {
			const uint8_t *sub = d + p;
			unsigned sl = ((unsigned)sub[12] << 8) | sub[13];
			if (p + 14 + sl > len || sl < 8)
				break;
			if (memcmp(sub, up_l2.ourmac, ETH_ALEN) == 0) {
				static const uint8_t snap[6] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00 };
				unsigned et = ((unsigned)sub[14 + 6] << 8) | sub[14 + 7];
				if (memcmp(sub + 14, snap, 6) == 0 && et != 0x888e) {
					up_l2_box_put(sub, sub + 6, et, sub + 14 + 8, sl - 8);
					mine = 1;
				}
			}
			n++;
			p += 14 + sl;
			p = h + (((p - h) + 3u) & ~3u);
		}
		up_l2.amsdu_frames++; up_l2.amsdu_subframes += n;
	} else if (up_l2.on)
		up_l2.other++;
	spin_unlock(&up_l2_lock);
	return mine;
}

static int
up_l2_rx(const uint8_t *d, unsigned len, uint16_t fc)
{
	uint8_t da[ETH_ALEN], sa[ETH_ALEN];
	unsigned etype, plen;
	int off, mine = 0;

	if (UP_FC_TYPE(fc) == 2 && (UP_FC_SUBTYPE(fc) & 0x8) && !(UP_FC_SUBTYPE(fc) & 0x4) &&
	    len > UP_MGMT_HDR + (((fc & 0x0300) == 0x0300) ? 6u : 0u) &&
	    (d[UP_MGMT_HDR + (((fc & 0x0300) == 0x0300) ? 6u : 0u)] & 0x80))
		return up_l2_rx_amsdu(d, len, fc);
	off = lkpi_up_decap(d, len, fc, da, sa, &etype);
	if (off < 0 || etype == 0x888e)
		return 0;
	plen = len - (unsigned)off;
	spin_lock(&up_l2_lock);
	if (up_l2.on && memcmp(d + UP_A1_OFF + ETH_ALEN, up_l2.bssid, ETH_ALEN) == 0 &&
	    ((da[0] & 1) || memcmp(da, up_l2.ourmac, ETH_ALEN) == 0)) {
		mine = 1;
		if (plen + 14 > UP_L2_FRAME || up_l2.n >= UP_L2_DEPTH)
			up_l2.dropped++;
		else {
			unsigned slot = (up_l2.head + up_l2.n) % UP_L2_DEPTH;
			uint8_t *f = up_l2.box[slot];
			memcpy(f, da, ETH_ALEN); memcpy(f + 6, sa, ETH_ALEN);
			f[12] = (uint8_t)(etype >> 8); f[13] = (uint8_t)etype;
			memcpy(f + 14, d + off, plen);
			up_l2.len[slot] = plen + 14; up_l2.n++; up_l2.taken++;
		}
	} else if (up_l2.on)
		up_l2.other++;
	spin_unlock(&up_l2_lock);
	return mine;
}

static unsigned
up_l2_pop(uint8_t *buf, unsigned cap)
{
	unsigned n = 0;
	spin_lock(&up_l2_lock);
	if (up_l2.n > 0) {
		unsigned l = up_l2.len[up_l2.head];
		if (l <= cap) { memcpy(buf, up_l2.box[up_l2.head], l); n = l; }
		up_l2.head = (up_l2.head + 1) % UP_L2_DEPTH; up_l2.n--;
		/* An empty box starts again at slot 0. Otherwise the ring walks through all of its memory (1.6 MB at
		   this depth) however few packets are waiting; this way a burst of n packets touches n slots, the same
		   ones each time, and the depth only costs when it is used. */
		if (up_l2.n == 0)
			up_l2.head = 0;
	}
	spin_unlock(&up_l2_lock);
	return n;
}

int
lkpi_up_l2_run(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_join_opts *o, struct lkpi_up_join_result *j, struct linuxkpi_ieee80211_channel *chan)
{
	const struct lkpi_up_l2_ops *ops = o->l2;
	static uint8_t f[UP_L2_FRAME];
	unsigned long tx = 0, rx = 0, txfail = 0;
	int rc = 0;

	if (ops == NULL || ops->tx_pop == NULL || ops->rx_push == NULL)
		return -EINVAL;
	spin_lock(&up_l2_lock);
	memset(&up_l2.head, 0, sizeof(up_l2.head)); up_l2.n = 0; up_l2.taken = up_l2.other = up_l2.dropped = 0;
	ether_addr_copy(up_l2.ourmac, vif->addr); ether_addr_copy(up_l2.bssid, o->bssid); up_l2.on = 1;
	spin_unlock(&up_l2_lock);
	lkpi_host_service_arm();
	/* Additive: a refusal here (no awdl0, or a radio that cannot leave its channel) leaves the link as it is. */
	lkpi_up_awdl_start(hw, vif, sta, ops, chan);
	if (ops->link_up)
		ops->link_up(ops->ctx, o->bssid, chan ? chan->hw_value : 0, chan ? chan->center_freq : 0);
	printk(KERN_INFO "up: l2: link handed to the kernel (%02x:%02x:%02x:%02x:%02x:%02x on ch %d)\n", o->bssid[0], o->bssid[1],
	    o->bssid[2], o->bssid[3], o->bssid[4], o->bssid[5], chan ? chan->hw_value : 0);
	for (;;) {
		int k, did = 0;
		for (k = 0; k < 32; k++) {
			unsigned n = up_l2_pop(f, sizeof(f));
			if (n == 0) break;
			did++;
			if (ops->rx_push(ops->ctx, f, n) == 0) rx++;
		}
		for (k = 0; k < 16; k++) {
			int n = ops->tx_pop(ops->ctx, f, sizeof(f));
			if (n < 0) { rc = 0; goto out; }
			if (n == 0) break;
			did++;
			if (n < 14) continue;
			if (lkpi_up_data_tx(hw, vif, sta, chan, o->bssid, f, ((unsigned)f[12] << 8) | f[13], f + 14, (unsigned)n - 14) < 0)
				txfail++;
			else
				tx++;
		}
		lkpi_up_awdl_pump();
		lkpi_up_ba_service(hw, vif, sta, chan, o->bssid);
		/* Group-key rekeys and a pairwise rekey from the access point arrive as EAPOL frames while the link is the
		 * system's; without this they were never answered and broadcast traffic stopped at the first rekey. */
		{
			int mrc = lkpi_up_wpa_maintain(hw, vif, sta, o, j, chan);
			static int mshown;
			if (mrc < 0 && mrc != -ENOKEY && mshown < 8) { mshown++; printk(KERN_ERR "up: l2: key upkeep %d\n", mrc); }
		}
		if (lkpi_host_service_stop())
			break;
		if (!did)
			msleep(1);
	}
out:
	lkpi_up_awdl_stop();
	spin_lock(&up_l2_lock); up_l2.on = 0; spin_unlock(&up_l2_lock);
	{ extern void lkpi_up_rx_drop_counts(unsigned long *, unsigned long *); unsigned long rp = 0, pd = 0;
	  lkpi_up_rx_drop_counts(&rp, &pd);
	printk(KERN_INFO "up: l2: done — tx %lu (%lu failed), rx %lu, other %lu, dropped %lu, a-msdu %lu (%lu packets, %lu refused), "
	    "ccmp replays %lu, protected refused %lu\n", tx, txfail, rx,
	    up_l2.other, up_l2.dropped, up_l2.amsdu_frames, up_l2.amsdu_subframes, up_l2.amsdu_refused, rp, pd); }
	return rc;
}

int
lkpi_up_netif_rx(const uint8_t *d, unsigned len, uint16_t fc, int decrypted)
{
	uint8_t da[ETH_ALEN], sa[ETH_ALEN];
	unsigned etype, plen;
	int off, mine = 0;

	if (d == NULL || !decrypted)
		return 0;
	if (up_l2.on)
		return up_l2_rx(d, len, fc);
	off = lkpi_up_decap(d, len, fc, da, sa, &etype);
	if (off < 0 || (etype != ETH_P_IP && etype != ETH_P_ARP))
		return 0;
	plen = len - (unsigned)off;
	if (plen == 0)
		return 0;
	spin_lock(&up_net_lock);
	if (!up_net.listening) {
		spin_unlock(&up_net_lock);
		return 0;
	}

	mine = 1;

	if (!is_broadcast_ether_addr(da) && memcmp(da, up_net.ourmac, ETH_ALEN) != 0) {
		up_net.other++;
		mine = 0;
	} else if (memcmp(d + UP_A1_OFF + ETH_ALEN, up_net.bssid, ETH_ALEN) != 0) {
		up_net.other++;
		mine = 0;
	} else if (plen > UP_NET_FRAME) {
		up_net.other++;
		mine = 0;
	} else if (up_net.n >= UP_NET_MBOX_DEPTH)
		up_net.dropped++;
	else {
		int slot = (up_net.head + up_net.n) % UP_NET_MBOX_DEPTH;

		memcpy(up_net.box[slot], d + off, plen);
		up_net.len[slot] = plen;
		up_net.et[slot] = etype;
		up_net.dec[slot] = decrypted ? 1 : 0;
		up_net.n++;
		up_net.taken++;
	}
	spin_unlock(&up_net_lock);
	if (!mine)
		return 0;
	return etype == ETH_P_ARP ? 2 : 1;
}

static unsigned
up_net_pop(uint8_t *buf, unsigned cap, unsigned *etype, int *decrypted)
{
	unsigned n = 0;

	spin_lock(&up_net_lock);
	if (up_net.n > 0) {
		unsigned l = up_net.len[up_net.head];

		if (l <= cap) {
			memcpy(buf, up_net.box[up_net.head], l);
			if (etype != NULL)
				*etype = up_net.et[up_net.head];
			if (decrypted != NULL)
				*decrypted = up_net.dec[up_net.head];
			n = l;
		}
		up_net.head = (up_net.head + 1) % UP_NET_MBOX_DEPTH;
		up_net.n--;
	}
	spin_unlock(&up_net_lock);
	return n;
}

#define UP_NET_MS		8000
#define UP_NET_POLL_MS		2
#define UP_NET_ARP_TRIES	UP_ARP_TRIES
#define UP_NET_ARP_WAIT_MS	500
#define UP_NET_BURST		8
#define UP_NET_MTU		1500

struct up_net_run {
	struct ieee80211_hw	*hw;
	struct ieee80211_vif	*vif;
	struct ieee80211_sta	*sta;
	struct linuxkpi_ieee80211_channel *chan;
	const unsigned char	*bssid;
	struct lkpi_up_join_result *j;
	int			fd;
	uint32_t		ip, mask, router;
	unsigned char		gw[ETH_ALEN];
	int			gw_ok;
	u64 gw_seen, arp_next, last_poll, last_mono, service_start, report_next;
	struct rtw_echo_book echoes;
	struct {
		uint32_t	ip;
		unsigned char	mac[ETH_ALEN];
		int		valid;
        u64 expires;
	} cache[UP_NET_ARP_CACHE];
};

static int
up_net_arp_tx(struct up_net_run *r, unsigned op, const unsigned char *da, const unsigned char *tha, uint32_t tpa)
{
	static const unsigned char bcast[ETH_ALEN] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	uint8_t body[UP_ARP_LEN];
	int n;

	if (da == NULL)
		da = bcast;
	n = lkpi_up_arp_frame(body, sizeof(body), op, r->vif->addr, r->ip, tha, tpa);
	if (n < 0)
		return n;
	n = lkpi_up_data_tx(r->hw, r->vif, r->sta, r->chan, r->bssid, da, ETH_P_ARP, body, (unsigned)n);
	if (n < 0)
		return n;
	r->j->net_arp_tx++;
	return 0;
}

static void
up_net_cache_put(struct up_net_run *r, uint32_t ip, const unsigned char *mac)
{
	int i, spare = 0;

	for (i = 0; i < UP_NET_ARP_CACHE; i++) {
		if (r->cache[i].valid && r->cache[i].ip == ip) {
			ether_addr_copy(r->cache[i].mac, mac);
            r->cache[i].expires = lkpi_host_boot_ns()/1000000ULL + 60000;
			return;
		}
		if (!r->cache[i].valid)
			spare = i;
	}

	r->cache[spare].ip = ip;
	ether_addr_copy(r->cache[spare].mac, mac);
	r->cache[spare].valid = 1;
    r->cache[spare].expires = lkpi_host_boot_ns()/1000000ULL + 60000;
}

static const unsigned char *
up_net_cache_get(struct up_net_run *r, uint32_t ip)
{
	int i;

	for (i = 0; i < UP_NET_ARP_CACHE; i++)
		if (r->cache[i].valid && r->cache[i].ip == ip &&
            lkpi_host_boot_ns()/1000000ULL < r->cache[i].expires)
			return r->cache[i].mac;
	return NULL;
}

static int
up_net_drain(struct up_net_run *r)
{
	uint8_t frame[UP_NET_FRAME];
	int did = 0;

	for (unsigned batch = 0; batch < UP_NET_MBOX_DEPTH; ++batch) {
		unsigned etype = 0, n;
		int dec = 0;

		n = up_net_pop(frame, sizeof(frame), &etype, &dec);
		if (n == 0)
			break;
		did++;
		if (etype == ETH_P_ARP) {
			unsigned char sha[ETH_ALEN], tha[ETH_ALEN];
			uint32_t spa = 0, tpa = 0;
			unsigned op = 0;

			r->j->net_arp_rx++;
			if (lkpi_up_arp_parse(frame, n, &op, sha, &spa, tha, &tpa) != 0) {
				r->j->net_arp_other++;
				continue;
			}

			if (spa != 0 && !is_zero_ether_addr(sha))
				up_net_cache_put(r, spa, sha);
			if (spa == r->router && !is_zero_ether_addr(sha) && !(sha[0] & 1)) {
				ether_addr_copy(r->gw, sha);
				r->gw_ok = 1;
                r->gw_seen = lkpi_host_boot_ns()/1000000ULL;
				ether_addr_copy(r->j->gw_mac, sha);
				r->j->gw_resolved = 1;
			}
			if (op == UP_ARP_REQUEST && tpa == r->ip && r->ip != 0) {

				if (up_net_arp_tx(r, UP_ARP_REPLY, sha, sha, spa) == 0)
					r->j->net_arp_replied++;
				else
					r->j->net_tx_fail++;
			} else if (op == UP_ARP_REQUEST) {
				r->j->net_arp_other++;
			}
			continue;
		}

		if (lkpi_host_netif_write(r->fd, frame, n) == 0) {
			r->j->net_rx_pkts++;
			r->j->net_rx_bytes += n;
			r->j->net_echo_replies += rtw_echo_received(&r->echoes, frame, n, r->router, r->ip);
		} else {
			r->j->net_rx_fail++;
		}
	}
	return did;
}

static int
up_net_pump_tx(struct up_net_run *r)
{
	uint8_t pkt[UP_NET_FRAME];
	int did = 0, i;

	for (i = 0; i < UP_NET_BURST; i++) {
		const unsigned char *da;
        unsigned char multicast[ETH_ALEN];
		uint32_t dst;
		size_t len = 0;
		int rc;

		rc = lkpi_host_netif_read(r->fd, pkt, sizeof(pkt), &len);
		if (rc == 11)
			break;
		if (rc == 97) {
			r->j->net_v6_dropped++;
			did++;
			continue;
		}
		if (rc != 0) {
			r->j->net_os_read_fail++;
            if (rc == 5 || rc == 9 || rc == 19 || rc == 32) return -rc;
			break;
		}
		did++;
		r->j->net_os_reads++;
		if (len < UP_IP_HDR) {
			r->j->net_tx_fail++;
			continue;
		}
		dst = up_n_be32(pkt + 16);

		if (dst == 0xffffffffu || (r->mask != 0 && dst == ((r->ip & r->mask) | ~r->mask))) {
			static const unsigned char bcast[ETH_ALEN] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

			da = bcast;
		} else if ((dst & 0xf0000000u) == 0xe0000000u) {
            multicast[0]=0x01; multicast[1]=0x00; multicast[2]=0x5e;
            multicast[3]=(dst >> 16)&0x7f; multicast[4]=(dst >> 8)&0xff; multicast[5]=dst&0xff;
            da=multicast;
        } else if (r->mask != 0 && (dst & r->mask) == (r->ip & r->mask) && dst != r->router) {
			da = up_net_cache_get(r, dst);
			if (da == NULL) {
				if (up_net_arp_tx(r, UP_ARP_REQUEST, NULL, NULL, dst) != 0)
					r->j->net_tx_fail++;
				r->j->net_arp_pending++;
				continue;
			}
		} else if (r->gw_ok) {
			da = r->gw;
		} else {
			r->j->net_arp_pending++;
			continue;
		}
		rc = lkpi_up_data_tx(r->hw, r->vif, r->sta, r->chan, r->bssid, da, ETH_P_IP, pkt, (unsigned)len);
		if (rc < 0) {
			r->j->net_tx_fail++;
			continue;
		}
		r->j->net_tx_pkts++;
		r->j->net_tx_bytes += len;
		r->j->net_echo_requests += rtw_echo_sent(&r->echoes, pkt, (unsigned)len, r->ip, r->router);
	}
	return did;
}

static int up_net_service_tick(struct up_net_run *, const struct lkpi_up_join_opts *);

static int
up_net_resolve_gw(struct up_net_run *r, const struct lkpi_up_join_opts *o)
{
	unsigned try;

	if (r->router == 0)
		return -EDESTADDRREQ;
	for (try = 0; try < UP_NET_ARP_TRIES && !r->gw_ok; try++) {
		unsigned waited = 0;
		int rc = up_net_arp_tx(r, UP_ARP_REQUEST, NULL, NULL, r->router);

		if (rc < 0)
			return rc;
		while (waited < UP_NET_ARP_WAIT_MS && !r->gw_ok) {
            if (o->service) { int state=up_net_service_tick(r,o); if (state) return state; }
            (void)up_net_drain(r);
            if (!r->gw_ok) {
                msleep(UP_NET_POLL_MS);
                waited += UP_NET_POLL_MS;
            }
		}
		r->j->netif_ms += waited;
	}
	return r->gw_ok ? 0 : -EHOSTUNREACH;
}

static int
up_net_ping_path(char *buf, unsigned cap)
{
	const char *t = lkpi_host_getenv("TMPDIR");

	if (t == NULL || t[0] == '\0')
		t = ".";
	int n = snprintf(buf, cap, "%s%srtw89-ping.txt", t, t[strlen(t) - 1] == '/' ? "" : "/");
    return n < 0 || (unsigned)n >= cap ? -ENAMETOOLONG : 0;
}

static int
up_net_service_tick(struct up_net_run *r, const struct lkpi_up_join_opts *o)
{
    uint8_t pkt[UP_NET_FRAME];
    static const uint8_t bcast[6]={255,255,255,255,255,255};
    const uint8_t *da;
    uint32_t dst;
    u64 now=lkpi_host_boot_ns()/1000000ULL;
    u64 mono=ktime_get_ns()/1000000ULL;
    int n, rc;
    if (lkpi_host_service_stop()) return -ECANCELED;
    if (now < r->last_poll || mono < r->last_mono) return -ESTALE;

    if ((now-r->last_poll) > 15000 ||
        (now-r->last_poll) > (mono-r->last_mono)+2000) return -ESTALE;
    r->last_poll=now; r->last_mono=mono;
    if (lkpi_up_mlme_disconnected()) return -ENOLINK;
    rc=lkpi_up_wpa_maintain(r->hw,r->vif,r->sta,o,r->j,r->chan);
    if (rc) return rc;
    n=lkpi_up_dhcp_maint_poll(r->vif->addr,pkt,sizeof(pkt),r->j);
    if (n < 0) return n;
    if (n) {
        dst=up_n_be32(pkt+16);
        if (dst==0xffffffffu) da=bcast;
        else if (r->mask && (dst&r->mask)==(r->ip&r->mask) && dst!=r->router) {
            da=up_net_cache_get(r,dst);
            if (!da) {

                if (now>=r->arp_next) {
                    rc=up_net_arp_tx(r,UP_ARP_REQUEST,NULL,NULL,dst);
                    r->arp_next=now+1000;
                    if (rc) return rc;
                }
            }
        } else da=r->gw_ok?r->gw:NULL;
        if (da) {
            rc=lkpi_up_data_tx(r->hw,r->vif,r->sta,r->chan,r->bssid,da,ETH_P_IP,pkt,(unsigned)n);
            if (rc<0) return rc;
            lkpi_up_dhcp_maint_sent(r->j);
        }
    }

    if (r->gw_ok && now-r->gw_seen >= 60000) return -EHOSTUNREACH;
    if (r->gw_ok && now-r->gw_seen >= 15000 && now>=r->arp_next) {
        rc=up_net_arp_tx(r,UP_ARP_REQUEST,NULL,NULL,r->router);
        r->arp_next=now+5000;
        if (rc) return rc;
    }
    return 0;
}

int
lkpi_up_netif_run(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_join_opts *o, struct lkpi_up_join_result *j, struct linuxkpi_ieee80211_channel *chan)
{
	static const unsigned char bcast[ETH_ALEN] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	unsigned limit = o->netif_ms ? o->netif_ms : UP_NET_MS;
	char name[16], pingpath[256];
	struct up_net_run r;
	unsigned waited = 0;
	int rc, pid = -1;
	void *route_cookie = NULL;
    int maint=0;
	u64 started;

	j->netif_rc = -EINVAL;
	j->ping_rc = 1;
	j->route_prepare_rc = j->route_apply_rc = j->route_cleanup_rc = -1;
	j->ping_requested = o->netif_ping;
    if (limit > 120000 || o->netif_ping > 32 ||
        (o->service && (o->netif_ping < UP_SVC_PING_NEED || o->netif_ping > UP_SVC_PING_MAX))) return -EINVAL;

    if (o->internet) return -EOPNOTSUPP;
	if (j->lease.ip == 0) {
		printk(KERN_ERR "up: netif: no leased address — an interface configured with 0.0.0.0 is not an "
		    "interface, and this rung exists to carry the lease, not to invent one\n");
		return -EINVAL;
	}
	memset(&r, 0, sizeof(r));
	r.hw = hw;
	r.vif = vif;
	r.sta = sta;
	r.chan = chan;
	r.bssid = o->bssid;
	r.j = j;
	r.fd = -1;
	r.ip = j->lease.ip;
	r.mask = j->lease.has_mask ? j->lease.mask : 0;
	r.router = j->lease.has_router ? j->lease.router : 0;

    if (o->service) {
        rc=lkpi_up_dhcp_maint_start(j);
        if (rc) { j->netif_rc=rc; goto out; }
        maint=1;
        lkpi_up_ip_listen(vif->addr,o->bssid,1);
        r.service_start=r.last_poll=lkpi_host_boot_ns()/1000000ULL;
        r.last_mono=ktime_get_ns()/1000000ULL;
        r.report_next=r.service_start+30000;
    }

	rc = lkpi_host_netif_open(name, sizeof(name), &r.fd);
	if (rc != 0) {
		printk(KERN_ERR "up: netif: the utun control socket refused us (%d) — this needs root and "
		    "com.apple.net.utun_control\n", rc);
		j->netif_rc = -rc;
		goto out;
	}
	memcpy(j->ifname, name, sizeof(j->ifname) < sizeof(name) ? sizeof(j->ifname) : sizeof(name));
	j->ifname[sizeof(j->ifname) - 1] = '\0';
	rc = lkpi_host_netif_route_begin(name, r.ip, r.router, &route_cookie);
    j->route_prepare_rc = rc;
    if (rc) { j->netif_rc = -rc; goto out; }

    rc = lkpi_host_netif_config(name, r.ip, 0xffffffffu, UP_NET_MTU);
	if (rc != 0) {
		printk(KERN_ERR "up: netif: %s would not take the address (%d)\n", name, rc);
		j->netif_rc = -rc;
		goto out;
	}
	j->stage = LKPI_UP_JOIN_NETIF;
	lkpi_up_netif_listen(vif->addr, o->bssid, r.ip, 1);
    if (o->service) { rc=up_net_service_tick(&r,o); if(rc) { j->netif_rc=rc; goto out_listen; } }

	if (up_net_arp_tx(&r, UP_ARP_REQUEST, bcast, NULL, r.ip) < 0)
		j->net_tx_fail++;

	rc = up_net_resolve_gw(&r,o);
	if (rc != 0) {
		printk(KERN_ERR "up: netif: the router at the address it leased us never answered ARP after %u "
		    "requests — the link is up and nothing on it will talk to us\n", UP_NET_ARP_TRIES);
		j->netif_rc = rc;
		goto out_listen;
	}
	j->stage = LKPI_UP_JOIN_GATEWAY;

    j->route_apply_rc = lkpi_host_netif_route_apply(route_cookie);
    if (j->route_apply_rc) {
        j->netif_rc = -j->route_apply_rc;
        goto out_listen;
    }
    if (o->netif_ping > 0) {
        rc = up_net_ping_path(pingpath, sizeof(pingpath));
        if (rc) { j->netif_rc = rc; goto out_listen; }
        j->ping_rc = lkpi_host_netif_ping_start(name, r.ip, r.router, o->netif_ping, pingpath, &pid);
        if (j->ping_rc) { j->netif_rc = -j->ping_rc; goto out_listen; }
    }
    started = ktime_get_ns();
    while (waited < limit) {
        u64 now;
        if (o->service) {
            rc=up_net_service_tick(&r,o);
            if (rc) { j->netif_rc=rc; goto out_reap; }
        }
        (void)up_net_drain(&r);
        rc=up_net_pump_tx(&r);
        if (o->service && rc<0) { j->netif_rc=rc; goto out_reap; }

        msleep(UP_NET_POLL_MS);
        now = ktime_get_ns();
        if (now < started) { j->netif_rc = -EIO; goto out_reap; }
        waited = (unsigned)((now-started) / 1000000ULL);
    }

    (void)up_net_drain(&r);
    j->netif_ms += waited;
    j->netif_rc = 0;
out_reap:
    if (pid >= 0 && j->ping_rc == 0) {
        unsigned sent = 0, got = 0;
        j->ping_rc = lkpi_host_netif_ping_reap(pid, pingpath, 2000, &sent, &got);
        pid = -1;

        if (!j->ping_rc) { j->ping_sent = sent; j->ping_recvd = got; }
        if (j->netif_rc) goto out_listen;
        if (j->ping_rc) j->netif_rc = -j->ping_rc;
        else if (!j->net_os_reads) j->netif_rc = -ENETUNREACH;
        else if (!got) j->netif_rc = -EHOSTUNREACH;
        else if (sent != o->netif_ping || got > sent ||
            j->net_echo_requests < sent || j->net_echo_replies < got)
            j->netif_rc = -EIO;
        else if (got != sent && (!o->service || got < UP_SVC_PING_NEED))
            j->netif_rc = o->service ? -EAGAIN : -EIO;
        else j->stage = LKPI_UP_JOIN_CARRYING;
    }

    if (o->service && !j->netif_rc && j->stage==LKPI_UP_JOIN_CARRYING) {
        j->service_ready=1;

        printk(KERN_INFO "R5_SERVICE_READY mode=scoped interface=%s address=%u.%u.%u.%u router=%u.%u.%u.%u "
            "dns=%u.%u.%u.%u initial_ping=%u/%u\n", name, UP_IP4(r.ip), UP_IP4(r.router),
            UP_IP4(j->lease.has_dns ? j->lease.dns : 0u), j->ping_recvd, j->ping_sent);
        for (;;) {
            u64 now;
            rc=up_net_service_tick(&r,o);
            if (rc) { j->netif_rc=rc; break; }
            (void)up_net_drain(&r);
            rc=up_net_pump_tx(&r);
            if (rc<0) { j->netif_rc=rc; break; }
            now=lkpi_host_boot_ns()/1000000ULL;
            j->service_ms=now-r.service_start;
            if (now>=r.report_next) {
                printk(KERN_INFO "R5_SERVICE_STATS elapsed_ms=%llu tx=%lu rx=%lu renew_ack=%u group_rekeys=%u\n",
                    j->service_ms,j->net_tx_pkts,j->net_rx_pkts,j->renew_ack,j->group_rekeys);
                r.report_next=now+30000;
            }
            msleep(UP_NET_POLL_MS);
        }
    }

out_listen:
    if (o->service) {
        j->service_reason=j->netif_rc;
        if (j->netif_rc==-ECANCELED) { j->service_stopped=1; j->netif_rc=0; }
    }
	lkpi_up_netif_listen(NULL, NULL, 0, 0);
out:
    if (maint) lkpi_up_dhcp_maint_stop();
    if (route_cookie) {
        j->route_cleanup_rc = lkpi_host_netif_route_end(route_cookie);
        if (j->route_cleanup_rc && !j->netif_rc) j->netif_rc = -j->route_cleanup_rc;
        if (j->route_cleanup_rc && j->stage == LKPI_UP_JOIN_CARRYING)
            j->stage = LKPI_UP_JOIN_GATEWAY;
    }

	if (r.fd >= 0) lkpi_host_netif_close(r.fd);
	lkpi_up_netif_counts(&j->net_taken, &j->net_other, &j->net_dropped);
	return j->netif_rc;
}
