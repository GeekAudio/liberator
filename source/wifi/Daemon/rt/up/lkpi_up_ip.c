/*
 * lkpi_up_ip.c
 * RTW89 for macOS
 *
 * IPv4 data-frame construction and the DHCP exchange used to bring the link up.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_up_int.h"
#include <lkpi/host.h>
#include "../lease_policy.h"

static inline unsigned up_be16(const uint8_t *p) { return ((unsigned)p[0] << 8) | p[1]; }
static inline void up_put_be16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xff); }
static inline void up_put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static inline uint32_t up_get_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static const uint8_t up_snap[6] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00 };

unsigned
lkpi_up_data_hdrlen(uint16_t fc)
{
	unsigned h = UP_MGMT_HDR;
	int subtype = (int)UP_FC_SUBTYPE(fc);

	if ((fc & (UP_DATA_TODS | UP_DATA_FROMDS) << 8) == ((UP_DATA_TODS | UP_DATA_FROMDS) << 8))
		h += UP_A4_LEN;
	if (subtype & 0x8)
		h += UP_QOS_CTL_LEN;
	if ((subtype & 0x8) && (fc & UP_FC_ORDER))
		h += UP_HTC_LEN;
	return h;
}

static int up_qos_override;

void
lkpi_up_qos_set_override(int v)
{
	up_qos_override = v;
}

int
lkpi_up_qos_tx(const struct ieee80211_sta *sta)
{
	if (up_qos_override != 0)
		return up_qos_override > 0;

	return sta != NULL && sta->deflink.ht_cap.ht_supported;
}

int
lkpi_up_data_frame(uint8_t *buf, unsigned len, const uint8_t *da, const uint8_t *sa, const uint8_t *bssid,
    unsigned etype, const uint8_t *body, unsigned body_len, int qos)
{
	unsigned hdr = UP_MGMT_HDR + (qos ? UP_QOS_CTL_LEN : 0);
	unsigned p;

	if (buf == NULL || da == NULL || sa == NULL || bssid == NULL || body == NULL)
		return -EINVAL;
	if (etype > 65535u || (qos != 0 && qos != 1) ||
	    body_len > 0x7fffffffu - hdr - UP_LLC_LEN)
		return -EINVAL;
	if (len < hdr + UP_LLC_LEN + body_len)
		return -ENOBUFS;

	memset(buf, 0, hdr);
	buf[0] = qos ? UP_DATA_FC0_QOS : UP_DATA_FC0;
	buf[1] = UP_DATA_TODS;
	ether_addr_copy(buf + UP_A1_OFF, bssid);
	ether_addr_copy(buf + UP_A1_OFF + ETH_ALEN, sa);
	ether_addr_copy(buf + UP_A3_OFF, da);
	p = hdr;
	memcpy(buf + p, up_snap, sizeof(up_snap));
	p += sizeof(up_snap);
	up_put_be16(buf + p, etype);
	p += 2;
	memcpy(buf + p, body, body_len);
	return (int)(p + body_len);
}

int
lkpi_up_decap(const uint8_t *d, unsigned len, uint16_t fc, uint8_t *da, uint8_t *sa, unsigned *etype)
{
	unsigned h;

	if (d == NULL || UP_FC_TYPE(fc) != 2)
		return -1;
	if (UP_FC_SUBTYPE(fc) & 0x4)
		return -1;
	h = lkpi_up_data_hdrlen(fc);
	if (len < h + UP_LLC_LEN)
		return -1;

	if ((UP_FC_SUBTYPE(fc) & 0x8) &&
	    (d[UP_MGMT_HDR + (((fc & 0x0300) == 0x0300) ? UP_A4_LEN : 0)] & 0x80))
		return -1;
	if (memcmp(d + h, up_snap, sizeof(up_snap)) != 0)
		return -1;
	if (da != NULL || sa != NULL) {
		const uint8_t *a1 = d + UP_A1_OFF, *a2 = a1 + ETH_ALEN, *a3 = d + UP_A3_OFF, *a4 = d + UP_MGMT_HDR;
		const uint8_t *pda, *psa;

		switch (fc & ((UP_DATA_TODS | UP_DATA_FROMDS) << 8)) {
		case 0:					pda = a1; psa = a2; break;
		case (UP_DATA_TODS << 8):		pda = a3; psa = a2; break;
		case (UP_DATA_FROMDS << 8):		pda = a1; psa = a3; break;
		default:				pda = a3; psa = a4; break;
		}
		if (da != NULL)
			ether_addr_copy(da, pda);
		if (sa != NULL)
			ether_addr_copy(sa, psa);
	}
	if (etype != NULL)
		*etype = up_be16(d + h + sizeof(up_snap));
	return (int)(h + UP_LLC_LEN);
}

#define UP_IP_VER_IHL		0x45
#define UP_IP_TOS_LOWDELAY	0x10
#define UP_IP_TTL		128
#define UP_IP_PROTO_UDP		17

static unsigned
up_csum(const uint8_t *p, unsigned n, unsigned sum)
{
	unsigned i;

	for (i = 0; i + 1 < n; i += 2) {
		sum += ((unsigned)p[i] << 8) | p[i + 1];
		if (sum > 0xffff)
			sum -= 0xffff;
	}
	if (i < n) {
		sum += (unsigned)p[i] << 8;
		if (sum > 0xffff)
			sum -= 0xffff;
	}
	return sum;
}

static unsigned
up_wrapsum(unsigned sum)
{
	return ~sum & 0xffffu;
}

#define UP_BOOTP_FIXED		236
#define UP_BOOTP_MIN		300
#define UP_DHCP_COOKIE0		0x63
#define UP_DHCP_COOKIE1		0x82
#define UP_DHCP_COOKIE2		0x53
#define UP_DHCP_COOKIE3		0x63
#define UP_BOOTREQUEST		1
#define UP_BOOTREPLY		2
#define UP_HTYPE_ETHER		1
#define UP_PORT_SERVER		67
#define UP_PORT_CLIENT		68

#define UP_DHO_PAD		0
#define UP_DHO_SUBNET_MASK	1
#define UP_DHO_ROUTERS		3
#define UP_DHO_DNS		6
#define UP_DHO_REQUESTED_ADDR	50
#define UP_DHO_LEASE_TIME	51
#define UP_DHO_MSG_TYPE		53
#define UP_DHO_SERVER_ID	54
#define UP_DHO_PARAM_LIST	55
#define UP_DHO_RENEWAL	58
#define UP_DHO_REBINDING	59
#define UP_DHO_CLIENT_ID	61
#define UP_DHO_END		255

#define UP_DHCP_MAX		(UP_IP_HDR + UP_UDP_HDR + 576)

int
lkpi_up_dhcp_build(uint8_t *buf, unsigned cap, const uint8_t *mac, uint32_t xid, unsigned msgtype, uint32_t server,
    uint32_t requested)
{
	static const uint8_t params[] = { UP_DHO_SUBNET_MASK, UP_DHO_ROUTERS, UP_DHO_DNS, UP_DHO_LEASE_TIME,
	    UP_DHO_SERVER_ID };
	uint8_t pseudo[8];
	unsigned bootp, o, total, sum;

	if (buf == NULL || mac == NULL)
		return -EINVAL;
	if (msgtype != 1 && msgtype != 3)
		return -EINVAL;
	if (cap < UP_IP_HDR + UP_UDP_HDR + UP_BOOTP_MIN)
		return -ENOBUFS;

	bootp = UP_IP_HDR + UP_UDP_HDR;
	memset(buf, 0, cap < UP_DHCP_MAX ? cap : UP_DHCP_MAX);
	buf[bootp + 0] = UP_BOOTREQUEST;
	buf[bootp + 1] = UP_HTYPE_ETHER;
	buf[bootp + 2] = ETH_ALEN;
	buf[bootp + 3] = 0;
	up_put_be32(buf + bootp + 4, xid);
	up_put_be16(buf + bootp + 8, 0);

	up_put_be16(buf + bootp + 10, 0);

	memcpy(buf + bootp + 28, mac, ETH_ALEN);
	buf[bootp + UP_BOOTP_FIXED + 0] = UP_DHCP_COOKIE0;
	buf[bootp + UP_BOOTP_FIXED + 1] = UP_DHCP_COOKIE1;
	buf[bootp + UP_BOOTP_FIXED + 2] = UP_DHCP_COOKIE2;
	buf[bootp + UP_BOOTP_FIXED + 3] = UP_DHCP_COOKIE3;

	o = bootp + UP_BOOTP_FIXED + 4;
	buf[o++] = UP_DHO_MSG_TYPE;
	buf[o++] = 1;
	buf[o++] = (uint8_t)msgtype;
	if (server != 0) {
		buf[o++] = UP_DHO_SERVER_ID;
		buf[o++] = 4;
		up_put_be32(buf + o, server);
		o += 4;
	}
	if (requested != 0) {
		buf[o++] = UP_DHO_REQUESTED_ADDR;
		buf[o++] = 4;
		up_put_be32(buf + o, requested);
		o += 4;
	}
	buf[o++] = UP_DHO_PARAM_LIST;
	buf[o++] = (uint8_t)sizeof(params);
	memcpy(buf + o, params, sizeof(params));
	o += sizeof(params);

	buf[o++] = UP_DHO_CLIENT_ID;
	buf[o++] = 1 + ETH_ALEN;
	buf[o++] = UP_HTYPE_ETHER;
	memcpy(buf + o, mac, ETH_ALEN);
	o += ETH_ALEN;
	buf[o++] = UP_DHO_END;
	if (o - bootp < UP_BOOTP_MIN)
		o = bootp + UP_BOOTP_MIN;
	total = o;

	up_put_be16(buf + bootp - UP_UDP_HDR + 0, UP_PORT_CLIENT);
	up_put_be16(buf + bootp - UP_UDP_HDR + 2, UP_PORT_SERVER);
	up_put_be16(buf + bootp - UP_UDP_HDR + 4, total - bootp + UP_UDP_HDR);
	up_put_be16(buf + bootp - UP_UDP_HDR + 6, 0);

	buf[0] = UP_IP_VER_IHL;
	buf[1] = UP_IP_TOS_LOWDELAY;
	up_put_be16(buf + 2, total);
	up_put_be16(buf + 4, 0);
	up_put_be16(buf + 6, 0);
	buf[8] = UP_IP_TTL;
	buf[9] = UP_IP_PROTO_UDP;
	up_put_be16(buf + 10, 0);
	up_put_be32(buf + 12, 0);
	up_put_be32(buf + 16, 0xffffffffu);
	up_put_be16(buf + 10, up_wrapsum(up_csum(buf, UP_IP_HDR, 0)));

	memcpy(pseudo, buf + 12, 8);
	sum = up_csum(pseudo, 8, UP_IP_PROTO_UDP + (total - bootp + UP_UDP_HDR));
	sum = up_csum(buf + UP_IP_HDR, UP_UDP_HDR, sum);
	sum = up_csum(buf + bootp, total - bootp, sum);
	sum = up_wrapsum(sum);

	up_put_be16(buf + UP_IP_HDR + 6, sum == 0 ? 0xffffu : sum);
	return (int)total;
}

static int
up_udp_check(const uint8_t *p, unsigned ihl, unsigned ulen)
{
	unsigned pseudo, sum, usum;

	if (up_wrapsum(up_csum(p, ihl, 0)) != 0)
		return -1;
	usum = up_be16(p + ihl + 6);
	if (usum == 0)
		return 0;

	pseudo = up_csum(p + 12, 2 * 4, UP_IP_PROTO_UDP + ulen);

	sum = up_csum(p + ihl, 6, pseudo);
	sum = up_wrapsum(up_csum(p + ihl + UP_UDP_HDR, ulen - UP_UDP_HDR, sum));
	if (sum == 0)
		sum = 0xffffu;
	if (usum != sum && usum != (pseudo & 0xffffu))
		return -1;
	return 0;
}

int
lkpi_up_dhcp_parse(const uint8_t *p, unsigned len, const uint8_t *mac, uint32_t xid, struct lkpi_up_dhcp *out)
{
	unsigned ihl, total, ulen, bootp, o, msgtype = 0;

	if (p == NULL || mac == NULL || out == NULL)
		return -1;
	if (len < UP_IP_HDR + UP_UDP_HDR + UP_BOOTP_FIXED + 4)
		return -1;
	if ((p[0] >> 4) != 4)
		return -1;
	ihl = (unsigned)(p[0] & 0x0f) * 4;
	if (ihl < UP_IP_HDR || ihl > len)
		return -1;
	if (up_be16(p + 6) & 0x3fffu) return -1;
	if (p[9] != UP_IP_PROTO_UDP)
		return -1;
	total = up_be16(p + 2);
	if (total > len || total < ihl + UP_UDP_HDR)
		return -1;
	if (up_be16(p + ihl + 0) != UP_PORT_SERVER || up_be16(p + ihl + 2) != UP_PORT_CLIENT)
		return -1;
	ulen = up_be16(p + ihl + 4);
	if (ulen < UP_UDP_HDR || ihl + ulen > total)
		return -1;
	bootp = ihl + UP_UDP_HDR;
	if (ulen - UP_UDP_HDR < UP_BOOTP_FIXED + 4)
		return -1;
	if (up_udp_check(p, ihl, ulen) != 0)
		return -1;
	if (p[bootp + 1] != UP_HTYPE_ETHER || p[bootp + 2] != ETH_ALEN) return -1;
	if (p[bootp] != UP_BOOTREPLY)
		return -1;

	if (up_get_be32(p + bootp + 4) != xid)
		return -1;
	if (memcmp(p + bootp + 28, mac, ETH_ALEN) != 0)
		return -1;
	if (p[bootp + UP_BOOTP_FIXED + 0] != UP_DHCP_COOKIE0 || p[bootp + UP_BOOTP_FIXED + 1] != UP_DHCP_COOKIE1 ||
	    p[bootp + UP_BOOTP_FIXED + 2] != UP_DHCP_COOKIE2 || p[bootp + UP_BOOTP_FIXED + 3] != UP_DHCP_COOKIE3)
		return -EBADMSG;

	memset(out, 0, sizeof(*out));
	out->ip = up_get_be32(p + bootp + 16);
	out->siaddr = up_get_be32(p + bootp + 20);
	o = bootp + UP_BOOTP_FIXED + 4;
	while (o < bootp + ulen - UP_UDP_HDR) {
		unsigned code = p[o++], l;

		if (code == UP_DHO_END)
			break;
		if (code == UP_DHO_PAD)
			continue;
		if (o >= bootp + ulen - UP_UDP_HDR)
			return -EBADMSG;
		l = p[o++];
		if (o + l > bootp + ulen - UP_UDP_HDR)
			return -EBADMSG;
		switch (code) {
		case UP_DHO_MSG_TYPE:
			if (l != 1)
				return -EBADMSG;
			msgtype = p[o];
			break;
		case UP_DHO_SUBNET_MASK:
			if (l == 4) { out->mask = up_get_be32(p + o); out->has_mask = 1; }
			break;
		case UP_DHO_ROUTERS:

			if (l >= 4) { out->router = up_get_be32(p + o); out->has_router = 1; }
			break;
		case UP_DHO_DNS:
			if (l >= 4) { out->dns = up_get_be32(p + o); out->has_dns = 1; }
			break;
		case UP_DHO_LEASE_TIME:
			if (l == 4) { out->lease = up_get_be32(p + o); out->has_lease = 1; }
			break;
        case UP_DHO_RENEWAL:
            if (l != 4 || out->has_t1) return -EBADMSG;
            out->t1 = up_get_be32(p + o); out->has_t1 = 1; break;
        case UP_DHO_REBINDING:
            if (l != 4 || out->has_t2) return -EBADMSG;
            out->t2 = up_get_be32(p + o); out->has_t2 = 1; break;
		case UP_DHO_SERVER_ID:
			if (l == 4) { out->server = up_get_be32(p + o); out->has_server = 1; }
			break;
		default:
			break;
		}
		o += l;
	}

	if (msgtype != 2 && msgtype != 5 && msgtype != 6)
		return -EBADMSG;
	out->msgtype = (int)msgtype;
	return 0;
}

#define UP_IP_MBOX_DEPTH	4
#define UP_IP_MBOX_FRAME	UP_DHCP_MAX

static DEFINE_SPINLOCK(up_ip_lock);
static struct {
	int		listening;
	unsigned char	ourmac[ETH_ALEN];
	unsigned char	bssid[ETH_ALEN];
	int		n, head;
	int		taken;
	int		other;
	int		dropped;
	unsigned	len[UP_IP_MBOX_DEPTH];
	unsigned char	dec[UP_IP_MBOX_DEPTH];
	unsigned char	box[UP_IP_MBOX_DEPTH][UP_IP_MBOX_FRAME];
} up_ip;

void
lkpi_up_ip_listen(const unsigned char *ourmac, const unsigned char *bssid, int on)
{
	spin_lock(&up_ip_lock);
	up_ip.listening = on ? 1 : 0;
	if (on) {
		ether_addr_copy(up_ip.ourmac, ourmac);
		ether_addr_copy(up_ip.bssid, bssid);
	}
	spin_unlock(&up_ip_lock);
}

void
lkpi_up_ip_reset(void)
{
	spin_lock(&up_ip_lock);
	memset(&up_ip, 0, sizeof(up_ip));
	spin_unlock(&up_ip_lock);
}

void
lkpi_up_ip_counts(unsigned long *taken, unsigned long *other, unsigned long *dropped)
{
	spin_lock(&up_ip_lock);
	if (taken != NULL)
		*taken = (unsigned long)up_ip.taken;
	if (other != NULL)
		*other = (unsigned long)up_ip.other;
	if (dropped != NULL)
		*dropped = (unsigned long)up_ip.dropped;
	spin_unlock(&up_ip_lock);
}

int
lkpi_up_ip_rx(const uint8_t *d, unsigned len, uint16_t fc, int decrypted)
{
	uint8_t da[ETH_ALEN], sa[ETH_ALEN];
	unsigned etype, plen;
	int off, took = 0;

	if (d == NULL || !decrypted)
		return 0;
	off = lkpi_up_decap(d, len, fc, da, sa, &etype);
	if (off < 0 || etype != ETH_P_IP)
		return 0;
	plen = len - (unsigned)off;
	if (plen < UP_IP_HDR + UP_UDP_HDR)
		return 0;
	if (d[off + 9] != UP_IP_PROTO_UDP)
		return 0;
	{
		unsigned ihl = (unsigned)(d[off] & 0x0f) * 4;

		if ((d[off] >> 4) != 4 || ihl < UP_IP_HDR || plen < ihl + UP_UDP_HDR)
			return 0;
		if (up_be16(d + off + ihl) != UP_PORT_SERVER || up_be16(d + off + ihl + 2) != UP_PORT_CLIENT)
			return 0;
	}
	spin_lock(&up_ip_lock);
	if (!up_ip.listening) {
		spin_unlock(&up_ip_lock);
		return 0;
	}

	if (!is_broadcast_ether_addr(da) && memcmp(da, up_ip.ourmac, ETH_ALEN) != 0)
		up_ip.other++;
	else if (memcmp(d + UP_A1_OFF + ETH_ALEN, up_ip.bssid, ETH_ALEN) != 0)
		up_ip.other++;
	else if (plen > UP_IP_MBOX_FRAME)
		up_ip.other++;
	else if (up_ip.n >= UP_IP_MBOX_DEPTH)
		up_ip.dropped++;
	else {
		int slot = (up_ip.head + up_ip.n) % UP_IP_MBOX_DEPTH;

		memcpy(up_ip.box[slot], d + off, plen);
		up_ip.len[slot] = plen;
		up_ip.dec[slot] = decrypted ? 1 : 0;
		up_ip.n++;
		up_ip.taken++;
		took = 1;
	}
	spin_unlock(&up_ip_lock);
	(void)took;

	return 1;
}

static unsigned
up_ip_pop(uint8_t *buf, unsigned cap, int *decrypted)
{
	unsigned n = 0;

	spin_lock(&up_ip_lock);
	if (up_ip.n > 0) {
		unsigned l = up_ip.len[up_ip.head];

		if (l <= cap) {
			memcpy(buf, up_ip.box[up_ip.head], l);
			if (decrypted != NULL)
				*decrypted = up_ip.dec[up_ip.head];
			n = l;
		}
		up_ip.head = (up_ip.head + 1) % UP_IP_MBOX_DEPTH;
		up_ip.n--;
	}
	spin_unlock(&up_ip_lock);
	return n;
}

#define UP_DHCP_TIMEOUT		2000
#define UP_DHCP_POLL_MS		10
#define UP_DHCP_TRIES		3

int
lkpi_up_data_tx(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    struct linuxkpi_ieee80211_channel *chan, const uint8_t *bssid, const uint8_t *da, unsigned etype,
    const uint8_t *body, unsigned body_len)
{
	const struct ieee80211_ops *ops;
	struct ieee80211_key_conf *key;
	int qos;
	unsigned size, payload_off, ihl = 0;
	int ip_noninitial_fragment = 0;
	struct ieee80211_tx_info *info;
	struct ieee80211_tx_control ctl;
	struct sk_buff *skb;
	int n;

	if (hw == NULL || vif == NULL || sta == NULL || chan == NULL || bssid == NULL ||
	    da == NULL || body == NULL || etype > 65535u)
		return -EINVAL;
	ops = lkpi_hw_get(hw)->ops;
	if (ops == NULL || ops->tx == NULL)
		return -EOPNOTSUPP;
	key = lkpi_up_wpa_ptk_conf();
	if (key == NULL)
		return -ENOKEY;
	qos = lkpi_up_qos_tx(sta);
	payload_off = UP_MGMT_HDR + (qos ? UP_QOS_CTL_LEN : 0) + UP_LLC_LEN;
	if (body_len > 0x7fffffffu - payload_off)
		return -EMSGSIZE;
	size = payload_off + body_len;
	if (hw->extra_tx_headroom > 0x7fffffffu - size)
		return -EMSGSIZE;
	if (etype == ETH_P_IP) {
		unsigned total;
		if (body_len < UP_IP_HDR || (body[0] >> 4) != 4)
			return -EINVAL;
		ihl = (unsigned)(body[0] & 15) * 4;
		total = up_be16(body + 2);
		if (ihl < UP_IP_HDR || ihl > body_len || total < ihl || total > body_len)
			return -EINVAL;
		ip_noninitial_fragment = (up_be16(body + 6) & 0x1fff) != 0;

		if (!ip_noninitial_fragment && body[9] == UP_IP_PROTO_UDP && total - ihl < UP_UDP_HDR)
			return -EINVAL;
	}
	skb = dev_alloc_skb(hw->extra_tx_headroom + size);
	if (skb == NULL)
		return -ENOMEM;
	skb_reserve(skb, hw->extra_tx_headroom);
	n = lkpi_up_data_frame(skb_put(skb, size), size, da, vif->addr, bssid, etype, body, body_len, qos);
	if (n < 0) {
		kfree_skb(skb);
		return n;
	}
	skb_trim(skb, (unsigned int)n);
	skb->priority = 0;
	skb->protocol = htons((uint16_t)etype);

	if (etype == ETH_P_IP) {
		skb_set_network_header(skb, (int)payload_off);
		skb_set_transport_header(skb, (int)(payload_off + ihl));
		if (ip_noninitial_fragment)
			skb->protocol = 0;
	}
	info = IEEE80211_SKB_CB(skb);
	memset(info, 0, sizeof(*info));
	info->control.vif = vif;
	info->control.hw_key = key;
    if (etype == 0x888eu) info->control.flags |= IEEE80211_TX_CTRL_PORT_CTRL_PROTO;
	info->band = chan->band;
	/* Off 2.4 GHz no CCK rate exists; mac80211 never offers one there. rtw89 takes the management
	   rate from its own channel state, which right after a scan can still be 2.4 GHz: auth went out at
	   CCK 1 Mbps on channel 40 and the AP never answered (3 of 3 attempts), so every 5 GHz join fell
	   back to 2.4 GHz. */
	if (chan->band != NL80211_BAND_2GHZ)
		info->flags |= IEEE80211_TX_CTL_NO_CCK_RATE;
	memset(&ctl, 0, sizeof(ctl));
	ctl.sta = sta;
	ops->tx(hw, &ctl, skb);
	return n;
}

static int
up_dhcp_wait(const uint8_t *mac, uint32_t xid, unsigned want, struct lkpi_up_dhcp *out, unsigned limit_ms,
    unsigned long *waited_ms, int *decrypted, int *malformed,
    struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_join_opts *opts, struct lkpi_up_join_result *j,
    struct linuxkpi_ieee80211_channel *chan)
{
	uint8_t frame[UP_DHCP_MAX];
	unsigned waited = 0;

	while (waited < limit_ms) {
        if (opts->service) {
            int rc;
            if (lkpi_host_service_stop()) return -ECANCELED;
            if (lkpi_up_mlme_disconnected()) return -ENOLINK;
            rc=lkpi_up_wpa_maintain(hw,vif,sta,opts,j,chan);
            if (rc) return rc;
        }
		int dec = 0;
		unsigned n = up_ip_pop(frame, sizeof(frame), &dec);

		if (n > 0) {
			int rc = lkpi_up_dhcp_parse(frame, n, mac, xid, out);

			if (rc == 0 && (unsigned)out->msgtype == want) {
				if (decrypted != NULL)
					*decrypted = dec;
				if (waited_ms != NULL)
					*waited_ms += waited;
				return out->msgtype;
			}
			if (rc == -EBADMSG && malformed != NULL)
				(*malformed)++;

		}
		msleep(UP_DHCP_POLL_MS);
		waited += UP_DHCP_POLL_MS;
	}
	if (waited_ms != NULL)
		*waited_ms += waited;
	return 0;
}

int
lkpi_up_ip_run(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_join_opts *o, struct lkpi_up_join_result *j, struct linuxkpi_ieee80211_channel *chan)
{
	static const uint8_t bcast[ETH_ALEN] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	uint8_t body[UP_DHCP_MAX];
	struct lkpi_up_dhcp got;
	unsigned limit = o->timeout_ms ? o->timeout_ms : UP_DHCP_TIMEOUT;
	uint32_t xid, offered_ip = 0, offered_server = 0;
	unsigned try;
	int rc, n;

	j->dhcp_rc = -EINVAL;

	get_random_bytes(&xid, sizeof(xid));

	lkpi_up_ip_listen(vif->addr, o->bssid, 1);

	for (try = 0; try < UP_DHCP_TRIES; try++) {
		n = lkpi_up_dhcp_build(body, sizeof(body), vif->addr, xid, 1, 0, 0);
		if (n < 0) {
			rc = n;
			goto out;
		}
		j->discover_len = n;
		rc = lkpi_up_data_tx(hw, vif, sta, chan, o->bssid, bcast, ETH_P_IP, body, (unsigned)n);
		if (rc < 0)
			goto out;
		j->discover_tx++;
		j->stage = LKPI_UP_JOIN_DHCP_SENT;
		rc=up_dhcp_wait(vif->addr, xid, 2, &got, limit, &j->dhcp_wait_ms, &j->offer_decrypted,
            &j->dhcp_malformed, hw,vif,sta,o,j,chan);
        if (rc<0) goto out;
        if (rc==2) break;
	}
	if (try == UP_DHCP_TRIES) {
		printk(KERN_ERR "up: dhcp: no OFFER after %u DISCOVERs of %d octets each — the AP has keys and our "
		    "encrypted transmit is not reaching it\n", UP_DHCP_TRIES, j->discover_len);
		rc = -ETIMEDOUT;
		goto out;
	}
	j->offer_rx++;
	j->lease = got;
	j->stage = LKPI_UP_JOIN_OFFERED;

	if (!got.has_server) {
		printk(KERN_ERR "up: dhcp: the OFFER carried no server identifier (option 54) — refusing to request "
		    "an address from a server we cannot name\n");
		rc = -EBADMSG;
		goto out;
	}

	offered_ip = got.ip; offered_server = got.server;
	for (try = 0; try < UP_DHCP_TRIES; try++) {
		n = lkpi_up_dhcp_build(body, sizeof(body), vif->addr, xid, 3, offered_server, offered_ip);
		if (n < 0) {
			rc = n;
			goto out;
		}
		j->request_len = n;
		if (try == 0) j->lease_started_ms = lkpi_host_boot_ns() / 1000000ULL;
		rc = lkpi_up_data_tx(hw, vif, sta, chan, o->bssid, bcast, ETH_P_IP, body, (unsigned)n);
		if (rc < 0)
			goto out;
		j->request_tx++;
		rc=up_dhcp_wait(vif->addr, xid, 5, &got, limit, &j->dhcp_wait_ms, &j->ack_decrypted,
            &j->dhcp_malformed, hw,vif,sta,o,j,chan);
        if (rc<0) goto out;
        if (rc==5) break;
	}
	if (try == UP_DHCP_TRIES) {
		printk(KERN_ERR "up: dhcp: the server offered an address and then never ACKed our REQUEST\n");
		rc = -ETIMEDOUT;
		goto out;
	}
	if (got.ip != offered_ip || !got.has_server || got.server != offered_server) { rc = -EBADMSG; goto out; }
	j->ack_rx++;
	j->lease = got;
	j->stage = LKPI_UP_JOIN_LEASED;
	rc = 0;
out:
	lkpi_up_ip_listen(NULL, NULL, 0);
	spin_lock(&up_ip_lock);
	j->dhcp_taken = up_ip.taken;
	j->dhcp_other = up_ip.other;
	j->dhcp_dropped = up_ip.dropped;
	spin_unlock(&up_ip_lock);
	j->dhcp_rc = rc;
	return rc;
}

int lkpi_up_dhcp_renew_build(uint8_t *buf, unsigned cap, const uint8_t *mac,
    uint32_t xid, uint32_t ip, uint32_t dst)
{
    int n;
    unsigned sum;
    if (!ip || !dst) return -EINVAL;
    n = lkpi_up_dhcp_build(buf, cap, mac, xid, 3, 0, 0);
    if (n < 0) return n;
    up_put_be16(buf + UP_IP_HDR + UP_UDP_HDR + 10, 0);
    up_put_be32(buf + UP_IP_HDR + UP_UDP_HDR + 12, ip);
    up_put_be32(buf + 12, ip); up_put_be32(buf + 16, dst);
    up_put_be16(buf + 10, 0);
    up_put_be16(buf + 10, up_wrapsum(up_csum(buf, UP_IP_HDR, 0)));
    up_put_be16(buf + UP_IP_HDR + 6, 0);
    sum = up_csum(buf + 12, 8, UP_IP_PROTO_UDP + n - UP_IP_HDR);
    sum = up_wrapsum(up_csum(buf + UP_IP_HDR, n - UP_IP_HDR, sum));
    up_put_be16(buf + UP_IP_HDR + 6, sum ? sum : 0xffffu);
    return n;
}

static struct {
    struct rtw_lease_clock clock;
    struct lkpi_up_dhcp lease;
    uint32_t xid;
    unsigned long long requested;
    int active, outstanding;
} up_renew;
int lkpi_up_dhcp_maint_start(const struct lkpi_up_join_result *j)
{
    memset(&up_renew, 0, sizeof(up_renew));
    if (!j || !j->lease.ip || !j->lease.has_server || !j->lease.server ||
        !j->lease.has_lease || rtw_lease_bind(&up_renew.clock, j->lease_started_ms,
        j->lease.lease, j->lease.has_t1 ? j->lease.t1 : 0, j->lease.has_t2 ? j->lease.t2 : 0))
        return -EBADMSG;
    if (rtw_lease_phase(&up_renew.clock,lkpi_host_boot_ns()/1000000ULL)<0) return -EADDRNOTAVAIL;
    up_renew.lease = j->lease;
    up_renew.active = 1;
    return 0;
}
void lkpi_up_dhcp_maint_stop(void)
{
    lkpi_up_ip_listen(NULL, NULL, 0);
    memset(&up_renew, 0, sizeof(up_renew));
}
void lkpi_up_dhcp_maint_sent(struct lkpi_up_join_result *j)
{
    unsigned long long now = lkpi_host_boot_ns() / 1000000ULL;
    if (!up_renew.outstanding) up_renew.requested = now;
    up_renew.outstanding = 1;
    rtw_lease_sent(&up_renew.clock, now);
    j->renew_tx++;
}

int lkpi_up_dhcp_maint_poll(const uint8_t *mac, uint8_t *out, unsigned cap,
    struct lkpi_up_join_result *j)
{
    uint8_t frame[UP_DHCP_MAX];
    unsigned long long now = lkpi_host_boot_ns() / 1000000ULL;
    int phase, i;
    if (!up_renew.active) return -EINVAL;
    phase = rtw_lease_phase(&up_renew.clock, now);
    if (phase < 0) return -EADDRNOTAVAIL;
    for (i = 0; i < UP_IP_MBOX_DEPTH; i++) {
        struct lkpi_up_dhcp got;
        struct rtw_lease_clock clock;
        int dec = 0, rc;
        unsigned n = up_ip_pop(frame, sizeof(frame), &dec);
        if (!n) break;
        if (!dec || !up_renew.outstanding) continue;
        rc = lkpi_up_dhcp_parse(frame, n, mac, up_renew.xid, &got);
        if (rc || !got.has_server || !got.server ||
            (phase == RTW_LEASE_RENEW && got.server != up_renew.lease.server)) {
            j->renew_bad++; continue;
        }
        if (got.msgtype == 6) return -EADDRNOTAVAIL;
        if (got.msgtype != 5) continue;
        if (got.ip != up_renew.lease.ip) return -ESTALE;
        if (!got.has_lease ||
            rtw_lease_bind(&clock, up_renew.requested, got.lease,
                got.has_t1 ? got.t1 : 0, got.has_t2 ? got.t2 : 0)) {
            j->renew_bad++; continue;
        }

        if ((got.has_mask && got.mask != up_renew.lease.mask) ||
            (got.has_router && got.router != up_renew.lease.router) ||
            (got.has_dns && got.dns != up_renew.lease.dns)) return -ESTALE;
        if (!got.has_mask) { got.mask=up_renew.lease.mask; got.has_mask=up_renew.lease.has_mask; }
        if (!got.has_router) { got.router=up_renew.lease.router; got.has_router=up_renew.lease.has_router; }
        if (!got.has_dns) { got.dns=up_renew.lease.dns; got.has_dns=up_renew.lease.has_dns; }
        up_renew.lease=got; up_renew.clock=clock; up_renew.outstanding=0;
        j->lease=got; j->lease_started_ms=up_renew.requested; j->renew_ack++;
        printk(KERN_INFO "R5_LEASE_RENEWED seconds=%u acknowledgements=%u\n", got.lease, j->renew_ack);
    }
    phase = rtw_lease_due(&up_renew.clock, now);
    if (phase < 0) return -EADDRNOTAVAIL;
    if (!phase) return 0;
    if (!up_renew.outstanding) get_random_bytes(&up_renew.xid, sizeof(up_renew.xid));
    return lkpi_up_dhcp_renew_build(out, cap, mac, up_renew.xid, up_renew.lease.ip,
        phase == RTW_LEASE_RENEW ? up_renew.lease.server : 0xffffffffu);
}
