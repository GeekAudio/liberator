/*
 * lkpi_up_wpa.c
 * RTW89 for macOS
 *
 * WPA2-PSK 4-way and group key handshakes, and key installation.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_up_int.h"
#include <lkpi/host.h>

#define UP_ETH_P_EAPOL		0x888e
#define UP_EAPOL_VER		2
#define UP_EAPOL_TYPE_KEY	3
#define UP_EAPOL_HDR		4
#define UP_KEY_DESC_RSN		2

#define UP_K_DESC		4
#define UP_K_INFO		5
#define UP_K_LEN		7
#define UP_K_REPLAY		9
#define UP_K_NONCE		17
#define UP_K_IV			49
#define UP_K_RSC		65
#define UP_K_ID			73
#define UP_K_MIC		81
#define UP_K_MIC_LEN		16
#define UP_K_KDLEN		97
#define UP_K_DATA		99
#define UP_KEY_MIN		UP_K_DATA
#define UP_KEY_BODY_LEN		95

#define UP_KI_TYPE_MASK		0x0007
#define UP_KI_SHA1_AES		2
#define UP_KI_PAIRWISE		0x0008
#define UP_KI_INSTALL		0x0040
#define UP_KI_ACK		0x0080
#define UP_KI_MIC		0x0100
#define UP_KI_SECURE		0x0200
#define UP_KI_ERROR		0x0400
#define UP_KI_REQUEST		0x0800
#define UP_KI_ENC_KEYDATA	0x1000

#define UP_NONCE_LEN		32
#define UP_REPLAY_LEN		8
#define UP_PMK_LEN		32
#define UP_PTK_LEN		48
#define UP_KCK_LEN		16
#define UP_KEK_LEN		16
#define UP_TK_LEN		16
#define UP_PSK_ITERS		4096
#define UP_GTK_MAX		32

#define UP_KDE_TYPE_GTK		1
#define UP_EID_VENDOR		221

#define UP_WPA_TIMEOUT		2000
#define UP_WPA_POLL_MS		10
#define UP_WPA_DWELL_MS		2000

#define UP_MBOX_DEPTH		4
#define UP_MBOX_FRAME		512

static DEFINE_SPINLOCK(up_wpa_lock);
static struct {
	int		listening;
	unsigned char	ourmac[ETH_ALEN];
	unsigned char	bssid[ETH_ALEN];
	int		n;
	int		head;
	int		eapol_rx;
	int		eapol_other;
	int		dropped;
	unsigned	len[UP_MBOX_DEPTH];
	uint16_t	fcv[UP_MBOX_DEPTH];
	unsigned char	box[UP_MBOX_DEPTH][UP_MBOX_FRAME];
} up_wpa;

static struct up_keyslot {
	struct ieee80211_key_conf	c;
	uint8_t				k[UP_GTK_MAX];

	int				in_chip;
} up_ptk_slot, up_gtk_slots[4];

static struct {
    int active;
    uint8_t ptk[UP_PTK_LEN], replay[UP_REPLAY_LEN];
    uint8_t m3[UP_MBOX_FRAME], last_group[UP_MBOX_FRAME];
    unsigned m3_len, last_group_len;
    uint8_t old_gtk[64][UP_TK_LEN];
    unsigned old_gtk_n;
} up_session;

static inline unsigned up_be16(const uint8_t *p) { return ((unsigned)p[0] << 8) | p[1]; }
static inline void up_put_be16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xff); }

static void up_zero_secret(void *p, unsigned n)
{
	volatile uint8_t *q = (volatile uint8_t *)p;
	while (n--) *q++ = 0;
}

static int up_equal_secret(const uint8_t *a, const uint8_t *b, unsigned n)
{
	unsigned i;
	volatile unsigned diff = 0;
	for (i = 0; i < n; ++i) diff |= (unsigned)(a[i] ^ b[i]);
	return diff == 0;
}

int
lkpi_up_hexkey(const unsigned char *hex, unsigned len, uint8_t *out, unsigned outlen)
{
	unsigned i;

	if (hex == NULL || out == NULL || (len & 1) || outlen != len / 2)
		return -EINVAL;
	for (i = 0; i < len; i++) {
		unsigned c = hex[i];
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
			return -EINVAL;
	}
	for (i = 0; i < len; i++) {
		unsigned c = hex[i], v;

		if (c >= '0' && c <= '9')
			v = c - '0';
		else if (c >= 'a' && c <= 'f')
			v = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F')
			v = c - 'A' + 10;
		else
			return -EINVAL;
		if ((i & 1) == 0)
			out[i / 2] = (uint8_t)(v << 4);
		else
			out[i / 2] |= (uint8_t)v;
	}
	return 0;
}

int
lkpi_up_wpa_prf(const uint8_t *key, unsigned keylen, const char *label, const uint8_t *data, unsigned datalen,
    uint8_t *out, unsigned outlen)
{
	const uint8_t *chunks[4];
	unsigned lens[4];
	uint8_t mac[20];
	uint8_t counter = 0;
	unsigned pos = 0, labellen = 0;
	int rc;

	if (key == NULL || label == NULL || out == NULL || outlen == 0 ||
	    outlen > 256u * 20u || (datalen != 0 && data == NULL))
		return -EINVAL;
	while (label[labellen] != '\0')
		labellen++;
	chunks[0] = (const uint8_t *)label;
	lens[0] = labellen + 1;
	chunks[1] = data;
	lens[1] = datalen;
	chunks[2] = &counter;
	lens[2] = 1;
	while (pos < outlen) {
		unsigned take = outlen - pos < sizeof(mac) ? outlen - pos : (unsigned)sizeof(mac);

		rc = -lkpi_host_hmac_sha1(key, keylen, chunks, lens, 3, mac);
		if (rc != 0) {
			up_zero_secret(out, outlen);
			up_zero_secret(mac, sizeof(mac));
			return rc;
		}
		memcpy(out + pos, mac, take);
		pos += take;
		counter++;
	}
	up_zero_secret(mac, sizeof(mac));
	return 0;
}

int
lkpi_up_wpa_ptk(const uint8_t *pmk, const uint8_t *aa, const uint8_t *spa, const uint8_t *anonce,
    const uint8_t *snonce, uint8_t *ptk)
{
	uint8_t data[2 * ETH_ALEN + 2 * UP_NONCE_LEN];
	int rc;

	if (pmk == NULL || aa == NULL || spa == NULL || anonce == NULL || snonce == NULL || ptk == NULL)
		return -EINVAL;

	if (memcmp(aa, spa, ETH_ALEN) < 0) {
		memcpy(data, aa, ETH_ALEN);
		memcpy(data + ETH_ALEN, spa, ETH_ALEN);
	} else {
		memcpy(data, spa, ETH_ALEN);
		memcpy(data + ETH_ALEN, aa, ETH_ALEN);
	}
	if (memcmp(anonce, snonce, UP_NONCE_LEN) < 0) {
		memcpy(data + 2 * ETH_ALEN, anonce, UP_NONCE_LEN);
		memcpy(data + 2 * ETH_ALEN + UP_NONCE_LEN, snonce, UP_NONCE_LEN);
	} else {
		memcpy(data + 2 * ETH_ALEN, snonce, UP_NONCE_LEN);
		memcpy(data + 2 * ETH_ALEN + UP_NONCE_LEN, anonce, UP_NONCE_LEN);
	}
	rc = lkpi_up_wpa_prf(pmk, UP_PMK_LEN, "Pairwise key expansion", data, sizeof(data), ptk, UP_PTK_LEN);
	up_zero_secret(data, sizeof(data));
	return rc;
}

int
lkpi_up_wpa_key_frame(uint8_t *buf, unsigned len, unsigned key_info, unsigned key_len, const uint8_t *replay,
    const uint8_t *nonce, const uint8_t *keydata, unsigned keydata_len)
{
	unsigned total;

	if (buf == NULL || replay == NULL)
		return -EINVAL;
	if (keydata_len > 0 && keydata == NULL)
		return -EINVAL;

	if (keydata_len > 65535u - UP_KEY_BODY_LEN || key_info > 65535u || key_len > 65535u)
		return -EINVAL;
	total = UP_K_DATA + keydata_len;
	if (len < total)
		return -ENOBUFS;
	memset(buf, 0, total);
	buf[0] = UP_EAPOL_VER;
	buf[1] = UP_EAPOL_TYPE_KEY;

	up_put_be16(buf + 2, UP_KEY_BODY_LEN + keydata_len);
	buf[UP_K_DESC] = UP_KEY_DESC_RSN;
	up_put_be16(buf + UP_K_INFO, key_info);
	up_put_be16(buf + UP_K_LEN, key_len);
	memcpy(buf + UP_K_REPLAY, replay, UP_REPLAY_LEN);
	if (nonce != NULL)
		memcpy(buf + UP_K_NONCE, nonce, UP_NONCE_LEN);
	up_put_be16(buf + UP_K_KDLEN, keydata_len);
	if (keydata_len > 0)
		memcpy(buf + UP_K_DATA, keydata, keydata_len);
	return (int)total;
}

int
lkpi_up_wpa_key_mic(uint8_t *frame, unsigned len, const uint8_t *kck, uint8_t *mic_out)
{
	const uint8_t *chunks[1];
	unsigned lens[1];
	uint8_t mac[20], save[UP_K_MIC_LEN];
	int rc;

	if (frame == NULL || kck == NULL || mic_out == NULL)
		return -EINVAL;
	if (len < UP_K_DATA)
		return -EINVAL;

	memcpy(save, frame + UP_K_MIC, UP_K_MIC_LEN);
	memset(frame + UP_K_MIC, 0, UP_K_MIC_LEN);
	chunks[0] = frame;
	lens[0] = len;
	rc = -lkpi_host_hmac_sha1(kck, UP_KCK_LEN, chunks, lens, 1, mac);
	memcpy(frame + UP_K_MIC, save, UP_K_MIC_LEN);
	if (rc != 0) {
		up_zero_secret(mac, sizeof(mac));
		up_zero_secret(save, sizeof(save));
		return rc;
	}
	memcpy(mic_out, mac, UP_K_MIC_LEN);
	up_zero_secret(save, sizeof(save));
	up_zero_secret(mac, sizeof(mac));
	return 0;
}

int
lkpi_up_wpa_data_frame(uint8_t *buf, unsigned len, const uint8_t *sa, const uint8_t *bssid, const uint8_t *body,
    unsigned body_len, int qos)
{
	if (bssid == NULL)
		return -EINVAL;
	return lkpi_up_data_frame(buf, len, bssid, sa, bssid, UP_ETH_P_EAPOL, body, body_len, qos);
}

int
lkpi_up_wpa_eapol_offset(const uint8_t *d, unsigned len, uint16_t fc)
{
	unsigned etype = 0;
	int off = lkpi_up_decap(d, len, fc, NULL, NULL, &etype);

	if (off < 0 || etype != UP_ETH_P_EAPOL)
		return -1;
	return off;
}

int
lkpi_up_wpa_gtk_kde(const uint8_t *kd, unsigned len, uint8_t *gtk, unsigned *gtk_len, int *key_id, int *tx)
{
	unsigned p = 0, at = 0;
	int found = 0;
	if (kd == NULL || gtk == NULL || gtk_len == NULL || key_id == NULL || tx == NULL)
		return -EINVAL;
	while (p < len) {
		unsigned id = kd[p], l, i;

		if ((id == 0xdd && (p + 1 == len || kd[p + 1] == 0)) || id == 0) {
			for (i = p + (id == 0xdd); i < len; ++i)
				if (kd[i] != 0) return -EBADMSG;
			break;
		}
		if (len - p < 2) return -EBADMSG;
		l = kd[p + 1];
		if (l > len - p - 2) return -EBADMSG;
		if (id == UP_EID_VENDOR && l >= 4 && kd[p + 2] == UP_RSN_OUI_0 &&
		    kd[p + 3] == UP_RSN_OUI_1 && kd[p + 4] == UP_RSN_OUI_2 && kd[p + 5] == UP_KDE_TYPE_GTK) {

			if (found || l != 6 + UP_TK_LEN || (kd[p + 6] & ~7u) || kd[p + 7] != 0)
				return -EBADMSG;
			found = 1;
			at = p;
		}
		p += 2 + l;
	}
	if (!found) return -ENOENT;

	*key_id = kd[at + 6] & 3;
	*tx = (kd[at + 6] >> 2) & 1;
	*gtk_len = UP_TK_LEN;
	memcpy(gtk, kd + at + 8, UP_TK_LEN);
	return 0;
}

void
lkpi_up_wpa_listen(const unsigned char *ourmac, const unsigned char *bssid, int on)
{
	spin_lock(&up_wpa_lock);
	up_wpa.listening = on;
	if (on) {
		ether_addr_copy(up_wpa.ourmac, ourmac);
		ether_addr_copy(up_wpa.bssid, bssid);
	}
	spin_unlock(&up_wpa_lock);
}

void
lkpi_up_wpa_reset(void)
{
	spin_lock(&up_wpa_lock);
	memset(&up_wpa, 0, sizeof(up_wpa));
	spin_unlock(&up_wpa_lock);

	memset(&up_ptk_slot, 0, sizeof(up_ptk_slot));
	memset(up_gtk_slots, 0, sizeof(up_gtk_slots));
	up_zero_secret(&up_session, sizeof(up_session));
	lkpi_up_ccmp_reset();
}

int
lkpi_up_wpa_rx(const uint8_t *d, unsigned len, uint16_t fc)
{
	int off = lkpi_up_wpa_eapol_offset(d, len, fc);
	unsigned body, declared = 0;
	int slot;

	if (off < 0)
		return 0;
	body = len - (unsigned)off;

	spin_lock(&up_wpa_lock);
	if (!up_wpa.listening) {
		spin_unlock(&up_wpa_lock);
		return 0;
	}

	if (!ether_addr_equal(d + UP_A1_OFF, up_wpa.ourmac) ||
	    !ether_addr_equal(d + UP_A1_OFF + ETH_ALEN, up_wpa.bssid)) {
		spin_unlock(&up_wpa_lock);
		return 0;
	}
	up_wpa.eapol_rx++;
	if (body >= UP_EAPOL_HDR)
		declared = UP_EAPOL_HDR + up_be16(d + off + 2);
	if (declared < UP_KEY_MIN || declared > body || declared > UP_MBOX_FRAME ||
	    d[off] < 1 || d[off] > 3 || d[off + 1] != UP_EAPOL_TYPE_KEY ||
	    (fc & 0x0300) != 0x0200 || (fc & (0x0400 | 3)) || (d[22] & 0x0f) ||
	    up_be16(d + off + UP_K_KDLEN) != declared - UP_KEY_MIN) {
		up_wpa.eapol_other++;
		spin_unlock(&up_wpa_lock);
		return 1;
	}

	body = declared;
	if (up_wpa.n >= UP_MBOX_DEPTH) {
		up_wpa.dropped++;
		spin_unlock(&up_wpa_lock);
		return 1;
	}
	slot = (up_wpa.head + up_wpa.n) % UP_MBOX_DEPTH;
	memcpy(up_wpa.box[slot], d + off, body);
	up_wpa.len[slot] = body;
	up_wpa.fcv[slot] = fc;
	up_wpa.n++;
	spin_unlock(&up_wpa_lock);
	return 1;
}

static unsigned
up_wpa_pop(uint8_t *buf, unsigned cap, uint16_t *fcout)
{
	unsigned n = 0;

	spin_lock(&up_wpa_lock);
	if (up_wpa.n > 0) {
		n = up_wpa.len[up_wpa.head];
		if (fcout != NULL)
			*fcout = up_wpa.fcv[up_wpa.head];
		if (n > cap)
			n = 0;
		else
			memcpy(buf, up_wpa.box[up_wpa.head], n);
		up_wpa.head = (up_wpa.head + 1) % UP_MBOX_DEPTH;
		up_wpa.n--;
	}
	spin_unlock(&up_wpa_lock);
	return n;
}

static unsigned
up_wpa_wait(uint8_t *buf, unsigned cap, unsigned limit_ms, unsigned long *waited_ms, uint16_t *fcout)
{
	unsigned waited = 0, n;

	for (;;) {
		n = up_wpa_pop(buf, cap, fcout);
		if (n > 0) {
			*waited_ms += waited;
			return n;
		}
		if (waited >= limit_ms) {
			*waited_ms += waited;
			return 0;
		}
		msleep(UP_WPA_POLL_MS);
		waited += UP_WPA_POLL_MS;
	}
}

static int
up_wpa_send(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    struct linuxkpi_ieee80211_channel *chan, const uint8_t *bssid, const uint8_t *body, unsigned body_len)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;

	int qos = lkpi_up_qos_tx(sta);
	unsigned size = UP_MGMT_HDR + (qos ? UP_QOS_CTL_LEN : 0) + UP_LLC_LEN + body_len;
	struct ieee80211_tx_info *info;
	struct ieee80211_tx_control ctl;
	struct sk_buff *skb;
	int n;

	skb = dev_alloc_skb(hw->extra_tx_headroom + size);
	if (skb == NULL)
		return -ENOMEM;
	skb_reserve(skb, hw->extra_tx_headroom);
	n = lkpi_up_wpa_data_frame(skb_put(skb, size), size, vif->addr, bssid, body, body_len, qos);
	if (n < 0) {
		kfree_skb(skb);
		return n;
	}
	skb_trim(skb, (unsigned int)n);
	skb->priority = 0;
	info = IEEE80211_SKB_CB(skb);
	memset(info, 0, sizeof(*info));
	info->control.vif = vif;
	info->control.flags = IEEE80211_TX_CTRL_PORT_CTRL_PROTO;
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
up_wpa_install(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    struct up_keyslot *slot, const uint8_t *key, unsigned keylen, unsigned keyidx, int pairwise)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;
	int rc;

	if (ops->set_key == NULL)
		return -EOPNOTSUPP;
	if (key == NULL || keylen != UP_TK_LEN || keyidx > 3 || (pairwise && keyidx != 0))
		return -EINVAL;
	if (slot->in_chip)
		return -EBUSY;
	memset(slot, 0, sizeof(*slot));
	slot->c.cipher = WLAN_CIPHER_SUITE_CCMP;
	slot->c.keylen = (uint8_t)keylen;
	slot->c.keyidx = (uint8_t)keyidx;
	slot->c.iv_len = 8;
	slot->c.icv_len = 8;
	slot->c.link_id = -1;
	slot->c.flags = pairwise ? IEEE80211_KEY_FLAG_PAIRWISE : 0;
	memcpy(slot->c.key, key, keylen);
	rc = lkpi80211_add_key(vif, pairwise ? sta : NULL, &slot->c);
	if (rc != 0)
		return rc;
	wiphy_lock(hw->wiphy);
	rc = ops->set_key(hw, SET_KEY, vif, pairwise ? sta : NULL, &slot->c);
	wiphy_unlock(hw->wiphy);
	slot->in_chip = rc == 0;
    if (rc) (void)lkpi80211_del_key(vif, pairwise ? sta : NULL, &slot->c);
	return rc;
}

int
lkpi_up_wpa_keys_release(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    int *released)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;
	struct up_keyslot *order[5];
	int rc = 0, n = 0, i;

	lkpi_up_wpa_listen(NULL, NULL, 0);
    up_zero_secret(&up_session, sizeof(up_session));
    lkpi_up_ccmp_reset();
	if (released != NULL)
		*released = 0;

	if (!up_ptk_slot.in_chip && !up_gtk_slots[0].in_chip && !up_gtk_slots[1].in_chip &&
        !up_gtk_slots[2].in_chip && !up_gtk_slots[3].in_chip)
		return 0;
	if (ops->set_key == NULL)
		return -EOPNOTSUPP;
	order[0] = &up_ptk_slot;
	for (i = 0; i < 4; i++) order[i + 1] = &up_gtk_slots[i];
	for (i = 0; i < 5; i++) {
		struct up_keyslot *slot = order[i];
		int pairwise = (slot->c.flags & IEEE80211_KEY_FLAG_PAIRWISE) != 0;
		int one;

		if (!slot->in_chip)
			continue;
		one = ops->set_key(hw, DISABLE_KEY, vif, pairwise ? sta : NULL, &slot->c);
		if (one != 0) {

			printk(KERN_ERR "up: wpa: the driver refused DISABLE_KEY for the %s key (%d) — the chip still "
			    "holds that CAM slot\n", pairwise ? "pairwise" : "group", one);
			if (rc == 0)
				rc = one;
			continue;
		}
		n++;
		memset(slot, 0, sizeof(*slot));
	}
	if (released != NULL)
		*released = n;
	return rc;
}

struct ieee80211_key_conf *
lkpi_up_wpa_ptk_conf(void)
{
	return READ_ONCE(up_ptk_slot.in_chip) ? &up_ptk_slot.c : NULL;
}

int
lkpi_up_wpa_run(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_join_opts *o, struct lkpi_up_join_result *j, struct linuxkpi_ieee80211_channel *chan)
{
	uint8_t pmk[UP_PMK_LEN], ptk[UP_PTK_LEN];
	uint8_t anonce[UP_NONCE_LEN], snonce[UP_NONCE_LEN];
	uint8_t replay1[UP_REPLAY_LEN], replay3[UP_REPLAY_LEN], gtk_rsc[UP_REPLAY_LEN];
	uint8_t frame[UP_MBOX_FRAME], mic[UP_K_MIC_LEN], theirs[UP_K_MIC_LEN];
	uint8_t kd[UP_MBOX_FRAME], gtk[UP_GTK_MAX];
	uint8_t rsn[24];
	unsigned limit = o->timeout_ms ? o->timeout_ms : UP_WPA_TIMEOUT;
	unsigned n, info1, info3, kdlen, gtk_len = 0;
	unsigned m1_retries = 0;

	uint16_t fc1 = 0, fc3 = 0;
	unsigned long ack0 = 0, ackf0 = 0, ack1 = 0, ackf1 = 0;
	unsigned long before_rx = 0, before_dec = 0;
	int rc, rsn_len, gtk_id = 0, gtk_tx = 0;

	j->wpa_rc = -EINVAL;

	lkpi_up_qos_set_override(o->qos);
	j->qos_tx = lkpi_up_qos_tx(sta);
	j->psk_len_seen = o->psk_len;
	if (o->psk_len <= 0)
		return -EINVAL;
	if (o->pairwise_cipher != UP_CIPHER_CCMP128 || o->group_cipher != UP_CIPHER_CCMP128 ||
	    o->akm != UP_AKM_PSK) {
		printk(KERN_ERR "up: wpa: this rung implements CCMP-128 with AKM PSK only; the BSS asked for pairwise "
		    "%u akm %u\n", o->pairwise_cipher, o->akm);
		return -EOPNOTSUPP;
	}
	rsn_len = lkpi_up_mlme_rsn_ie(rsn, sizeof(rsn), o->group_cipher, o->pairwise_cipher, o->akm, 0);
	if (rsn_len < 0)
		return rsn_len;

	if (o->psk_len == 64 && lkpi_up_hexkey(o->psk, 64, pmk, UP_PMK_LEN) == 0) {
		j->psk_kind = 2;
	} else {
		rc = -lkpi_host_pbkdf2_sha1((const char *)o->psk, (unsigned)o->psk_len, o->ssid,
		    (unsigned)o->ssid_len, UP_PSK_ITERS, pmk, UP_PMK_LEN);
		if (rc != 0) {
			printk(KERN_ERR "up: wpa: the passphrase is not 8..63 octets (§J.4.1) — refusing to derive a "
			    "PMK from it\n");
			up_zero_secret(pmk, sizeof(pmk));
			return rc;
		}
		j->psk_kind = 1;
	}

	get_random_bytes(snonce, sizeof(snonce));

	rc = lkpi_up_ccmp_begin(vif->addr, o->bssid);
	if (rc != 0) goto out;
	lkpi_up_wpa_listen(vif->addr, o->bssid, 1);
	j->stage = LKPI_UP_JOIN_WPA_WAIT;

	n = up_wpa_wait(frame, sizeof(frame), limit, &j->wpa_wait_ms, &fc1);
	if (n == 0) {
		rc = -ETIMEDOUT;
		goto out;
	}
	j->m1_rx++;
	j->m1_len = (int)n;
	j->m1_body_len = (int)(n > sizeof(j->m1_body) ? sizeof(j->m1_body) : n);
	memcpy(j->m1_body, frame, (size_t)j->m1_body_len);
	j->m1_fc = (int)fc1;
	info1 = up_be16(frame + UP_K_INFO);
	j->m1_info = (int)info1;
	if (frame[UP_K_DESC] != UP_KEY_DESC_RSN) {

		printk(KERN_ERR "up: wpa: msg 1 carries key descriptor %u, not RSN (2)\n", frame[UP_K_DESC]);
		j->desc_bad++;
		rc = -EPROTO;
		goto out;
	}
	if ((info1 & UP_KI_TYPE_MASK) != UP_KI_SHA1_AES) {
		printk(KERN_ERR "up: wpa: msg 1 asks for MIC algorithm %u; this rung implements 2 (HMAC-SHA1)\n",
		    info1 & UP_KI_TYPE_MASK);
		rc = -EOPNOTSUPP;
		goto out;
	}

	if (info1 != (UP_KI_SHA1_AES | UP_KI_PAIRWISE | UP_KI_ACK)) {
		printk(KERN_ERR "up: wpa: key_info 0x%04x is not a message 1 of 4\n", info1);
		j->info_bad++;
		rc = -EPROTO;
		goto out;
	}
	memcpy(anonce, frame + UP_K_NONCE, UP_NONCE_LEN);
	memcpy(replay1, frame + UP_K_REPLAY, UP_REPLAY_LEN);

	memcpy(j->spa, vif->addr, ETH_ALEN);
	rc = lkpi_up_wpa_ptk(pmk, o->bssid, vif->addr, anonce, snonce, ptk);
	if (rc != 0)
		goto out;

	lkpi_up_mlme_tx_counts(&ack0, &ackf0);
resend_m2:

	rc = lkpi_up_wpa_key_frame(frame, sizeof(frame), UP_KI_SHA1_AES | UP_KI_PAIRWISE | UP_KI_MIC, 0, replay1,
	    snonce, rsn, (unsigned)rsn_len);
	if (rc < 0)
		goto out;
	n = (unsigned)rc;

	rc = lkpi_up_wpa_key_mic(frame, n, ptk, mic);
	if (rc != 0)
		goto out;
	memcpy(frame + UP_K_MIC, mic, UP_K_MIC_LEN);

	j->m2_body_len = (int)(n > sizeof(j->m2_body) ? sizeof(j->m2_body) : n);
	memcpy(j->m2_body, frame, (size_t)j->m2_body_len);
	rc = up_wpa_send(hw, vif, sta, chan, o->bssid, frame, n);
	if (rc < 0)
		goto out;
	j->m2_tx++;
	j->m2_len = (int)n;
	j->stage = LKPI_UP_JOIN_WPA_M2;

	n = up_wpa_wait(frame, sizeof(frame), limit, &j->wpa_wait_ms, &fc3);

	lkpi_up_mlme_tx_counts(&ack1, &ackf1);
	j->m2_acked = (int)(ack1 - ack0);
	j->m2_noack = (int)(ackf1 - ackf0);
	if (n == 0) {
		rc = -ETIMEDOUT;
		goto out;
	}
	info3 = up_be16(frame + UP_K_INFO);
	j->m2ans_fc = (int)fc3;
	if ((info3 & UP_KI_PAIRWISE) && (info3 & UP_KI_ACK) && !(info3 & UP_KI_MIC)) {
		j->m1_again++;
		if (frame[UP_K_DESC] != UP_KEY_DESC_RSN) {
			j->desc_bad++;
			rc = -EPROTO;
			goto out;
		}
		if (info3 != (UP_KI_SHA1_AES | UP_KI_PAIRWISE | UP_KI_ACK)) {
			j->info_bad++;
			rc = -EPROTO;
			goto out;
		}
		if (memcmp(frame + UP_K_REPLAY, replay1, UP_REPLAY_LEN) < 0) {
			j->replay_stale++;
			rc = -EPROTO;
			goto out;
		}
		if (memcmp(frame + UP_K_NONCE, anonce, UP_NONCE_LEN) != 0) {

			j->anonce_mismatch++;
			rc = -EPROTO;
			goto out;
		}
		if (m1_retries >= 3) {
			printk(KERN_ERR "up: wpa: M1 retry budget exhausted; no authenticated M3, cause undetermined\n");
			rc = -ETIMEDOUT;
			goto out;
		}
		m1_retries++;
		memcpy(replay1, frame + UP_K_REPLAY, UP_REPLAY_LEN);

		j->m1_len = (int)n;
		j->m1_body_len = (int)(n > sizeof(j->m1_body) ? sizeof(j->m1_body) : n);
		memcpy(j->m1_body, frame, (size_t)j->m1_body_len);
		j->m1_fc = (int)fc3;
		j->m1_info = (int)info3;
		printk(KERN_INFO "up: wpa: repeated M1; resending M2 (%u/3), not a password verdict\n", m1_retries);
		goto resend_m2;
	}
	j->m3_rx++;
	j->m3_len = (int)n;
	j->m3_info = (int)info3;
	j->install_bit = (info3 & UP_KI_INSTALL) != 0;
	j->secure_bit = (info3 & UP_KI_SECURE) != 0;
	j->encrypted_keydata = (info3 & UP_KI_ENC_KEYDATA) != 0;
	if (frame[UP_K_DESC] != UP_KEY_DESC_RSN) {
		j->desc_bad++;
		rc = -EPROTO;
		goto out;
	}
	if ((info3 & UP_KI_TYPE_MASK) != UP_KI_SHA1_AES ||
	    !(info3 & UP_KI_PAIRWISE) || !(info3 & UP_KI_MIC) || !(info3 & UP_KI_ACK) ||
	    !(info3 & UP_KI_INSTALL) || !(info3 & UP_KI_SECURE) ||
	    (info3 & ~(UP_KI_TYPE_MASK | UP_KI_PAIRWISE | UP_KI_INSTALL | UP_KI_ACK |
	    UP_KI_MIC | UP_KI_SECURE | UP_KI_ENC_KEYDATA))) {
		printk(KERN_ERR "up: wpa: key_info 0x%04x is not a message 3 of 4\n", info3);
		j->info_bad++;
		rc = -EPROTO;
		goto out;
	}

	memcpy(replay3, frame + UP_K_REPLAY, UP_REPLAY_LEN);
	if (memcmp(replay3, replay1, UP_REPLAY_LEN) <= 0) {
		printk(KERN_ERR "up: wpa: msg 3's replay counter did not advance past msg 1's — replayed frame\n");
		j->replay_stale++;
		rc = -EPROTO;
		goto out;
	}

	memcpy(theirs, frame + UP_K_MIC, UP_K_MIC_LEN);
	rc = lkpi_up_wpa_key_mic(frame, n, ptk, mic);
	if (rc != 0)
		goto out;
	if (!up_equal_secret(mic, theirs, UP_K_MIC_LEN)) {
		j->mic_bad++;
		printk(KERN_ERR "up: wpa: msg 3's MIC does not verify — the PMK is wrong (wrong passphrase) or the "
		    "frame was forged. Nothing in it is used.\n");
		rc = -EACCES;
		goto out;
	}
	j->mic_ok++;

	if (memcmp(frame + UP_K_NONCE, anonce, UP_NONCE_LEN) != 0) {
		j->anonce_mismatch++;
		printk(KERN_ERR "up: wpa: msg 3's ANonce differs from msg 1's — refusing\n");
		rc = -EPROTO;
		goto out;
	}

	if (up_be16(frame + UP_K_LEN) != UP_TK_LEN) {
		j->keylen_bad++;
		printk(KERN_ERR "up: wpa: msg 3 names a %u-octet pairwise key; CCMP-128 is %u\n",
		    up_be16(frame + UP_K_LEN), UP_TK_LEN);
		rc = -EPROTO;
		goto out;
	}
	kdlen = up_be16(frame + UP_K_KDLEN);
	if (kdlen == 0 || UP_K_DATA + kdlen > n) {
		printk(KERN_ERR "up: wpa: msg 3's key data length %u does not fit in %u octets\n", kdlen, n);
		rc = -EBADMSG;
		goto out;
	}
	if (j->encrypted_keydata) {

		rc = -lkpi_host_aes_unwrap(ptk + UP_KCK_LEN, UP_KEK_LEN, frame + UP_K_DATA, kdlen, kd, sizeof(kd));
		if (rc != 0) {
			j->unwrap_fail++;
			printk(KERN_ERR "up: wpa: msg 3's key data failed the AES-unwrap integrity check (%d)\n", rc);
			goto out;
		}
		kdlen -= 8;
	} else {

		printk(KERN_ERR "up: wpa: msg 3's key data is not encrypted, which RSN requires\n");
		rc = -EPROTO;
		goto out;
	}
	j->keydata_len = (int)kdlen;
	rc = lkpi_up_wpa_gtk_kde(kd, kdlen, gtk, &gtk_len, &gtk_id, &gtk_tx);
	if (rc == 0) {
		j->has_gtk = 1;
		j->gtk_len = (int)gtk_len;
		j->gtk_id = gtk_id;
		j->gtk_tx = gtk_tx;
	} else if (rc == -ENOENT) {

		printk(KERN_ERR "up: wpa: deferred GTK handshake is not supported by this path\n");
		rc = -EOPNOTSUPP;
		goto out;
	} else {
		printk(KERN_ERR "up: wpa: msg 3's key data is malformed (%d)\n", rc);
		goto out;
	}

	memcpy(gtk_rsc, frame + UP_K_RSC, sizeof(gtk_rsc));
	j->ptk_set_rc = up_wpa_install(hw, vif, sta, &up_ptk_slot,
	    ptk + UP_KCK_LEN + UP_KEK_LEN, UP_TK_LEN, 0, 1);
	if (j->ptk_set_rc != 0) { rc = j->ptk_set_rc; goto out; }
	rc = lkpi_up_ccmp_key_ready(0, 1, NULL);
	if (rc != 0) goto out;
	j->gtk_set_rc = up_wpa_install(hw, vif, sta, &up_gtk_slots[gtk_id], gtk, gtk_len, (unsigned)gtk_id, 0);
	if (j->gtk_set_rc != 0) { rc = j->gtk_set_rc; goto out; }
	rc = lkpi_up_ccmp_key_ready((unsigned)gtk_id, 0, gtk_rsc);
	if (rc != 0) goto out;
	j->stage = LKPI_UP_JOIN_WPA_PTK;

    if (o->service) {
        memcpy(up_session.m3, frame, n);
        up_session.m3_len = n;
    }

	rc = lkpi_up_wpa_key_frame(frame, sizeof(frame), UP_KI_SHA1_AES | UP_KI_PAIRWISE | UP_KI_MIC | UP_KI_SECURE,
	    0, replay3, NULL, NULL, 0);
	if (rc < 0)
		goto out;
	n = (unsigned)rc;

	rc = lkpi_up_wpa_key_mic(frame, n, ptk, mic);
	if (rc != 0)
		goto out;
	memcpy(frame + UP_K_MIC, mic, UP_K_MIC_LEN);
	rc = up_wpa_send(hw, vif, sta, chan, o->bssid, frame, n);
	if (rc < 0)
		goto out;
	j->m4_tx++;
	j->m4_len = (int)n;
    if (o->service) {
        memcpy(up_session.ptk, ptk, sizeof(ptk));
        memcpy(up_session.replay, replay3, sizeof(replay3));
        up_session.active = 1;
        if (j->has_gtk) { memcpy(up_session.old_gtk[0],gtk,UP_TK_LEN); up_session.old_gtk_n=1; }
    }
	j->stage = LKPI_UP_JOIN_WPA_M4;

	j->stage = LKPI_UP_JOIN_WPA_PTK;

	lkpi_up_data_counts(&before_rx, &before_dec);
    /* The dwell only measures that protected frames decrypt. When the link is handed to the system it is skipped:
     * the system gives a whole join about 2.5 s and the 2 s dwell alone made every join late ("join failure", then
     * "join out of sync" when the link came up after the system had given up). Key upkeep moves into the L2 pump. */
    if (o->l2) {
        /* nothing: lkpi_up_l2_run keeps the keys */
    } else if (o->service) {
        unsigned dwell;
        for (dwell = 0; dwell < UP_WPA_DWELL_MS; dwell += UP_WPA_POLL_MS) {
            rc = lkpi_up_wpa_maintain(hw, vif, sta, o, j, chan);
            if (rc || lkpi_host_service_stop()) { if (!rc) rc=-ECANCELED; goto out; }
            msleep(UP_WPA_POLL_MS);
        }
    } else msleep(UP_WPA_DWELL_MS);
	lkpi_up_data_counts(&j->after_data_rx, &j->after_data_dec);
	j->after_data_rx -= before_rx;
	j->after_data_dec -= before_dec;
	if (j->after_data_dec > 0)
		j->stage = LKPI_UP_JOIN_PROTECTED;
	rc = 0;
out:
	if (rc || !o->service) lkpi_up_wpa_listen(vif->addr, o->bssid, 0);
	spin_lock(&up_wpa_lock);
	j->eapol_rx = up_wpa.eapol_rx;
	j->eapol_other = up_wpa.eapol_other;
	j->eapol_dropped = up_wpa.dropped;
	spin_unlock(&up_wpa_lock);

	up_zero_secret(pmk, sizeof(pmk));
	up_zero_secret(ptk, sizeof(ptk));
	up_zero_secret(gtk, sizeof(gtk));
	up_zero_secret(kd, sizeof(kd));
	up_zero_secret(frame, sizeof(frame));
	up_zero_secret(mic, sizeof(mic));
	j->wpa_rc = rc;
	return rc;
}

static int up_m3_same(const uint8_t *a, unsigned an, const uint8_t *b, unsigned bn)
{
    unsigned i, diff = 0;
    if (an != bn) return 0;
    for (i = 0; i < an; i++) {
        if ((i >= UP_K_REPLAY && i < UP_K_REPLAY + 8) ||
            (i >= UP_K_MIC && i < UP_K_MIC + 16)) continue;
        diff |= a[i] ^ b[i];
    }
    return diff == 0;
}
static int up_key_ack(struct ieee80211_hw *hw, struct ieee80211_vif *vif,
    struct ieee80211_sta *sta, struct linuxkpi_ieee80211_channel *chan,
    const uint8_t *ap, const uint8_t *replay, int pairwise)
{
    uint8_t frame[UP_KEY_MIN], mic[16];
    int rc = lkpi_up_wpa_key_frame(frame, sizeof(frame), UP_KI_SHA1_AES |
        UP_KI_MIC | UP_KI_SECURE | (pairwise ? UP_KI_PAIRWISE : 0), 0, replay, NULL, NULL, 0);
    if (rc < 0) return rc;
    rc = lkpi_up_wpa_key_mic(frame, sizeof(frame), up_session.ptk, mic);
    if (!rc) {
        memcpy(frame + UP_K_MIC, mic, sizeof(mic));

        rc = pairwise ? up_wpa_send(hw, vif, sta, chan, ap, frame, sizeof(frame)) :
            lkpi_up_data_tx(hw, vif, sta, chan, ap, ap, UP_ETH_P_EAPOL, frame, sizeof(frame));
    }
    up_zero_secret(frame, sizeof(frame)); up_zero_secret(mic, sizeof(mic));
    return rc < 0 ? rc : 0;
}

static int up_group_install(struct ieee80211_hw *hw, struct ieee80211_vif *vif,
    struct ieee80211_sta *sta, const uint8_t *gtk, unsigned id, const uint8_t *rsc)
{
    const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;
    struct up_keyslot *slot;
    int i, rc;
    if (id > 3 || rsc[6] || rsc[7]) return -EINVAL;
    slot = &up_gtk_slots[id];
    for (i = 0; i < 4; i++) {
        if (up_gtk_slots[i].in_chip && up_equal_secret(up_gtk_slots[i].c.key, gtk, UP_TK_LEN))
            return (unsigned)i == id ? 1 : -EPROTO;
    }

    for (i=0; i<up_session.old_gtk_n; i++)
        if (up_equal_secret(gtk,up_session.old_gtk[i],UP_TK_LEN)) return -EPROTO;
    if (up_session.old_gtk_n >= 64) return -EAGAIN;
    if (slot->in_chip) {
        lkpi_up_ccmp_retire_group(id);
        wiphy_lock(hw->wiphy);
        rc = ops->set_key(hw, DISABLE_KEY, vif, NULL, &slot->c);
        wiphy_unlock(hw->wiphy);
        if (rc) return rc;
        slot->in_chip = 0;
        rc = lkpi80211_del_key(vif, NULL, &slot->c);
        if (rc) return rc;
        up_zero_secret(slot, sizeof(*slot));
    }
    rc = up_wpa_install(hw, vif, sta, slot, gtk, UP_TK_LEN, id, 0);
    if (!rc) rc = lkpi_up_ccmp_key_ready(id, 0, rsc);
    if (!rc) memcpy(up_session.old_gtk[up_session.old_gtk_n++],gtk,UP_TK_LEN);
    return rc;
}

int lkpi_up_wpa_maintain(struct ieee80211_hw *hw, struct ieee80211_vif *vif,
    struct ieee80211_sta *sta, const struct lkpi_up_join_opts *o,
    struct lkpi_up_join_result *j, struct linuxkpi_ieee80211_channel *chan)
{
    uint8_t frame[UP_MBOX_FRAME], mic[16], kd[UP_MBOX_FRAME], gtk[UP_GTK_MAX];
    int i, ret = 0;
    if (!o->service) return 0;
    if (!up_session.active || !up_ptk_slot.in_chip) return -ENOKEY;
    for (i = 0; i < UP_MBOX_DEPTH; i++) {
        uint16_t fc;
        unsigned n = up_wpa_pop(frame, sizeof(frame), &fc), info, len, glen = 0;
        int rc, id = -1, tx = 0, cmp;
        (void)fc;
        if (!n) break;
        if (n < UP_KEY_MIN || frame[UP_K_DESC] != UP_KEY_DESC_RSN) { j->key_drops++; continue; }
        info = up_be16(frame + UP_K_INFO);
        cmp = memcmp(frame + UP_K_REPLAY, up_session.replay, UP_REPLAY_LEN);
        if (cmp < 0) { j->key_drops++; continue; }
        if (info == (UP_KI_SHA1_AES | UP_KI_PAIRWISE | UP_KI_ACK)) {
            if (cmp > 0 && memcmp(frame + UP_K_NONCE, up_session.m3 + UP_K_NONCE, UP_NONCE_LEN)) {
                printk(KERN_INFO "R5_REASSOCIATE reason=pairwise-key-request no-inplace-PN-reset\n");
                ret=-EAGAIN; break;
            }
            j->key_drops++; continue;
        }
        if (!(info & UP_KI_MIC) || lkpi_up_wpa_key_mic(frame, n, up_session.ptk, mic) ||
            !up_equal_secret(mic, frame + UP_K_MIC, sizeof(mic))) { j->key_drops++; continue; }
        if (info & UP_KI_PAIRWISE) {
            if (!up_m3_same(frame, n, up_session.m3, up_session.m3_len)) { j->key_drops++; continue; }
            rc = up_key_ack(hw, vif, sta, chan, o->bssid, frame + UP_K_REPLAY, 1);
            if (rc) { ret=rc; break; }
            memcpy(up_session.replay, frame + UP_K_REPLAY, UP_REPLAY_LEN);
            j->key_retries++; continue;
        }
        if (info != (UP_KI_SHA1_AES | UP_KI_ACK | UP_KI_MIC | UP_KI_SECURE | UP_KI_ENC_KEYDATA) ||
            up_be16(frame + UP_K_LEN) != UP_TK_LEN) { j->key_drops++; continue; }
        if (!cmp) {
            if (n != up_session.last_group_len || memcmp(frame, up_session.last_group, n)) {
                j->key_drops++; continue;
            }
            rc = up_key_ack(hw, vif, sta, chan, o->bssid, frame + UP_K_REPLAY, 0);
            if (rc) { ret=rc; break; }
            j->key_retries++; continue;
        }
        len = up_be16(frame + UP_K_KDLEN);
        if (len < 24 || (len & 7) || len + UP_K_DATA != n ||
            lkpi_host_aes_unwrap(up_session.ptk + UP_KCK_LEN, UP_KEK_LEN,
                frame + UP_K_DATA, len, kd, sizeof(kd)) ||
            lkpi_up_wpa_gtk_kde(kd, len - 8, gtk, &glen, &id, &tx) || glen != UP_TK_LEN) {
            j->key_drops++; continue;
        }
        rc = up_group_install(hw, vif, sta, gtk, (unsigned)id, frame + UP_K_RSC);
        if (rc < 0) { ret=rc; break; }
        if (!rc) j->group_rekeys++;

        memcpy(up_session.replay, frame + UP_K_REPLAY, UP_REPLAY_LEN);
        memcpy(up_session.last_group, frame, n); up_session.last_group_len=n;
        rc = up_key_ack(hw, vif, sta, chan, o->bssid, frame + UP_K_REPLAY, 0);
        if (rc) { ret=rc; break; }
        printk(KERN_INFO "R5_GROUP_KEY index=%d installations=%u\n", id, j->group_rekeys);
    }
    up_zero_secret(frame, sizeof(frame)); up_zero_secret(kd, sizeof(kd));
    up_zero_secret(gtk, sizeof(gtk)); up_zero_secret(mic, sizeof(mic));
    return ret;
}
