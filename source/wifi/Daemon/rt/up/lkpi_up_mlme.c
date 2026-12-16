/*
 * lkpi_up_mlme.c
 * RTW89 for macOS
 *
 * Station MLME: authentication, association and channel setup for one BSS.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_up_int.h"
int lkpi_up_target_override_on;	/* test control, off unless the daemon's target-override switch is present */
unsigned char lkpi_up_target_override[6];
int lkpi_up_small_frames;	/* default on; the big-frames switch turns it off */
int lkpi_up_vht_enable;	/* default on; the no-vht switch turns it off */
unsigned int lkpi_up_auth_settle_ms;	/* set by the daemon from the auth-delay switch */

#define UP_STYPE_ASSOC_RESP	1
#define UP_STYPE_REASSOC_RESP	3
#define UP_STYPE_DISASSOC	10
#define UP_STYPE_AUTH		11
#define UP_STYPE_DEAUTH		12
#define UP_AUTH_BODY		6
#define UP_ASSOC_RESP_BODY	6
#define UP_REASON_LEN		2

#define UP_AUTH_OPEN		0
/* An AP answers authentication and association within milliseconds; a lost frame is retried. 2 s x 3 left
   one try per 2 s, and on 5 GHz single frames are lost often (measured: attempt 1 lost, attempt 2 answered). */
#define UP_AUTH_JOIN_TIMEOUT	300
#define UP_AUTH_TRIES		12
#define UP_POLL_MS		10
#define UP_STYPE_ASSOC_REQ	0
#define UP_ASSOC_REQ_BODY	4
#define UP_ASSOC_TRIES		10
#define UP_ASSOC_TIMEOUT	400

#define UP_LISTEN_INTERVAL	5

struct up_mlme_frame {
	int		subtype;
	int		has_auth, alg, seq, status;
	int		has_assoc, assoc_status, aid, capab;

	int		has_ht_cap;
	const uint8_t	*ht_cap;
	int		wmm_rc;
	struct ieee80211_tx_queue_params wmm[IEEE80211_NUM_ACS];
	int		has_reason, reason;
};

static DEFINE_SPINLOCK(up_mlme_lock);
static struct {
	int		listening;
	int		expected;
	unsigned char	ourmac[ETH_ALEN];
	unsigned char	bssid[ETH_ALEN];
	int		auth_rx, alg, seq, status;
	int		assoc_rx, assoc_status, aid;

	int		assoc_ht_len;
	unsigned char	assoc_ht[UP_HT_CAP_LEN];
	int		wmm_rc;
	struct ieee80211_tx_queue_params wmm[IEEE80211_NUM_ACS];
	int		deauth_rx, deauth_reason;
	int		not_ours;
	int		from_bss;	/* any frame the AP sent (A2 = its BSSID) while we listen */
	int		other_mlme;
	unsigned long	tx_ok, tx_fail;
} up_mlme;

int
lkpi_up_mlme_auth_frame(uint8_t *buf, unsigned int len, const uint8_t *sa, const uint8_t *bssid,
    unsigned int alg, unsigned int seq, unsigned int status)
{
	uint16_t fc = (uint16_t)(UP_TYPE_MGMT << 2) | (uint16_t)(UP_STYPE_AUTH << 4);
	unsigned int p = UP_MGMT_HDR;

	if (buf == NULL || sa == NULL || bssid == NULL)
		return -EINVAL;
	if (len < UP_MGMT_HDR + UP_AUTH_BODY)
		return -ENOBUFS;
	memset(buf, 0, UP_MGMT_HDR + UP_AUTH_BODY);
	buf[0] = (uint8_t)(fc & 0xff);
	buf[1] = (uint8_t)(fc >> 8);

	ether_addr_copy(buf + UP_A1_OFF, bssid);
	ether_addr_copy(buf + UP_A1_OFF + ETH_ALEN, sa);
	ether_addr_copy(buf + UP_A3_OFF, bssid);
	buf[p++] = (uint8_t)(alg & 0xff);
	buf[p++] = (uint8_t)((alg >> 8) & 0xff);
	buf[p++] = (uint8_t)(seq & 0xff);
	buf[p++] = (uint8_t)((seq >> 8) & 0xff);
	buf[p++] = (uint8_t)(status & 0xff);
	buf[p++] = (uint8_t)((status >> 8) & 0xff);
	return (int)p;
}

int
lkpi_up_mlme_rsn_ie(uint8_t *buf, unsigned int len, unsigned int group, unsigned int pairwise, unsigned int akm,
    unsigned int rsn_cap)
{
	unsigned int p = 0;

	if (buf == NULL)
		return -EINVAL;
	if (len < 22)
		return -ENOBUFS;
	buf[p++] = WLAN_EID_RSN;
	buf[p++] = 20;
	buf[p++] = 1;
	buf[p++] = 0;
	buf[p++] = UP_RSN_OUI_0; buf[p++] = UP_RSN_OUI_1; buf[p++] = UP_RSN_OUI_2; buf[p++] = (uint8_t)group;
	buf[p++] = 1; buf[p++] = 0;
	buf[p++] = UP_RSN_OUI_0; buf[p++] = UP_RSN_OUI_1; buf[p++] = UP_RSN_OUI_2; buf[p++] = (uint8_t)pairwise;
	buf[p++] = 1; buf[p++] = 0;
	buf[p++] = UP_RSN_OUI_0; buf[p++] = UP_RSN_OUI_1; buf[p++] = UP_RSN_OUI_2; buf[p++] = (uint8_t)akm;
	buf[p++] = (uint8_t)(rsn_cap & 0xff);
	buf[p++] = (uint8_t)(rsn_cap >> 8);
	return (int)p;
}

int
lkpi_up_mlme_ht_ie(uint8_t *buf, unsigned int len, const struct ieee80211_sta_ht_cap *ht)
{
	unsigned int cap;

	if (buf == NULL || ht == NULL)
		return -EINVAL;
	if (!ht->ht_supported)
		return -EINVAL;
	if (len < UP_HT_IE_LEN)
		return -ENOBUFS;
	cap = ht->cap & ~(unsigned)(IEEE80211_HT_CAP_SUP_WIDTH_20_40 | IEEE80211_HT_CAP_SGI_40);
	/* Offer the smallest A-MSDU (3839): with 7935 offered, bulk receive stalled while ping worked (measured). */
	if (lkpi_up_small_frames)
		cap &= ~(unsigned)IEEE80211_HT_CAP_MAX_AMSDU;
	memset(buf, 0, UP_HT_IE_LEN);
	buf[0] = UP_EID_HT_CAP;
	buf[1] = UP_HT_CAP_LEN;
	buf[2] = (uint8_t)(cap & 0xff);
	buf[3] = (uint8_t)((cap >> 8) & 0xff);
	buf[4] = (uint8_t)(((ht->ampdu_factor << 0) & UP_HT_PARAM_FACTOR) |
	    ((ht->ampdu_density << UP_HT_PARAM_DENSITY_S) & UP_HT_PARAM_DENSITY));
	memcpy(buf + 5, &ht->mcs, sizeof(ht->mcs));

	buf[5 + UP_HT_MCS32_BYTE] &= (uint8_t)~UP_HT_MCS32_BIT;

	return UP_HT_IE_LEN;
}

int
lkpi_up_mlme_ht_negotiate(const struct ieee80211_supported_band *sband, const uint8_t *ap, unsigned int ap_len,
    struct ieee80211_link_sta *ls)
{
	const struct ieee80211_sta_ht_cap *ours;
	struct ieee80211_sta_ht_cap neg;
	unsigned int cap;
	int i, nss = 0;

	if (sband == NULL || ls == NULL)
		return -EINVAL;
	ours = &sband->ht_cap;
	if (!ours->ht_supported)
		return -ENOMSG;
	if (ap == NULL)
		return -ENOMSG;
	if (ap_len < UP_HT_CAP_LEN)
		return -EBADMSG;

	memset(&neg, 0, sizeof(neg));
	cap = (unsigned)ap[0] | ((unsigned)ap[1] << 8);

	cap &= ~(unsigned)(IEEE80211_HT_CAP_SUP_WIDTH_20_40 | IEEE80211_HT_CAP_SGI_40);

	if (!(ours->cap & IEEE80211_HT_CAP_LDPC_CODING))
		cap &= ~(unsigned)IEEE80211_HT_CAP_LDPC_CODING;
	if (!(ours->cap & IEEE80211_HT_CAP_TX_STBC))
		cap &= ~(unsigned)IEEE80211_HT_CAP_RX_STBC;
	if (!(ours->cap & IEEE80211_HT_CAP_SGI_20))
		cap &= ~(unsigned)IEEE80211_HT_CAP_SGI_20;
	neg.ht_supported = true;
	neg.cap = (uint16_t)cap;

	neg.ampdu_factor = (uint8_t)(ap[2] & UP_HT_PARAM_FACTOR);
	neg.ampdu_density = (uint8_t)((ap[2] & UP_HT_PARAM_DENSITY) >> UP_HT_PARAM_DENSITY_S);
	memcpy(&neg.mcs, ap + 3, sizeof(neg.mcs));
	if ((ours->mcs.tx_params & IEEE80211_HT_MCS_TX_RX_DIFF) == 0) {
		for (i = 0; i < IEEE80211_HT_MCS_MASK_LEN; i++)
			neg.mcs.rx_mask[i] &= ours->mcs.rx_mask[i];
	} else {

		printk(KERN_ERR "up: mlme: our band declares a transmit MCS set different from its receive set "
		    "(tx_params 0x%02x) — narrowing the peer's rates by our receive set would be a guess\n",
		    ours->mcs.tx_params);
		return -EOPNOTSUPP;
	}

	neg.mcs.rx_mask[UP_HT_MCS32_BYTE] &= (uint8_t)~UP_HT_MCS32_BIT;

	for (i = 0; i < 4; i++)
		if (neg.mcs.rx_mask[i] != 0)
			nss = i + 1;
	ls->ht_cap = neg;
	ls->rx_nss = (uint8_t)(nss > 0 ? nss : 1);
	ls->bandwidth = IEEE80211_STA_RX_BW_20;
	return 0;
}

int
lkpi_up_mlme_assoc_frame(uint8_t *buf, unsigned int len, const uint8_t *sa, const uint8_t *bssid,
    unsigned int capab, unsigned int listen_int, const uint8_t *ssid, unsigned int ssid_len,
    const struct ieee80211_supported_band *sband, const uint8_t *rsn, unsigned int rsn_len,
    const struct ieee80211_sta_ht_cap *ht)
{
	uint16_t fc = (uint16_t)(UP_TYPE_MGMT << 2) | (uint16_t)(UP_STYPE_ASSOC_REQ << 4);
	unsigned int p = UP_MGMT_HDR;
	uint8_t *end = buf + len;
	int n;

	if (buf == NULL || sa == NULL || bssid == NULL || ssid == NULL || sband == NULL)
		return -EINVAL;
	if (ssid_len == 0 || ssid_len > LKPI_UP_SSID_MAX)
		return -EINVAL;
	if (len < UP_MGMT_HDR + UP_ASSOC_REQ_BODY + 2 + ssid_len)
		return -ENOBUFS;
	memset(buf, 0, len);
	buf[0] = (uint8_t)(fc & 0xff);
	buf[1] = (uint8_t)(fc >> 8);
	ether_addr_copy(buf + UP_A1_OFF, bssid);
	ether_addr_copy(buf + UP_A1_OFF + ETH_ALEN, sa);
	ether_addr_copy(buf + UP_A3_OFF, bssid);
	buf[p++] = (uint8_t)(capab & 0xff);
	buf[p++] = (uint8_t)(capab >> 8);
	buf[p++] = (uint8_t)(listen_int & 0xff);
	buf[p++] = (uint8_t)(listen_int >> 8);

	buf[p++] = WLAN_EID_SSID;
	buf[p++] = (uint8_t)ssid_len;
	memcpy(buf + p, ssid, ssid_len);
	p += ssid_len;

	n = lkpi80211_put_srates(buf + p, end, sband, WLAN_EID_SUPP_RATES);
	if (n < 0)
		return n;
	p += (unsigned int)n;
	n = lkpi80211_put_srates(buf + p, end, sband, WLAN_EID_EXT_SUPP_RATES);
	if (n < 0)
		return n;
	p += (unsigned int)n;

	if (rsn != NULL && rsn_len > 0) {
		if (len - p < rsn_len)
			return -ENOBUFS;
		memcpy(buf + p, rsn, rsn_len);
		p += rsn_len;
	}
	if (ht != NULL) {
		n = lkpi_up_mlme_ht_ie(buf + p, len - p, ht);
		if (n < 0)
			return n;
		p += (unsigned int)n;
	}
	return (int)p;
}

int
lkpi_up_mlme_wmm(const uint8_t *ie, unsigned len,
    struct ieee80211_tx_queue_params out[IEEE80211_NUM_ACS])
{
	static const uint8_t ac_map[4] = {
		IEEE80211_AC_BE, IEEE80211_AC_BK, IEEE80211_AC_VI, IEEE80211_AC_VO
	};
	struct ieee80211_tx_queue_params tmp[IEEE80211_NUM_ACS];
	unsigned i, seen = 0;

	if (ie == NULL || out == NULL)
		return -EINVAL;
	if (len != 26 || ie[0] != 221 || ie[1] != 24 ||
	    ie[2] != 0 || ie[3] != 0x50 || ie[4] != 0xf2 ||
	    ie[5] != 2 || ie[6] != 1 || ie[7] != 1)
		return -EBADMSG;
	memset(tmp, 0, sizeof(tmp));
	for (i = 0; i < 4; i++) {
		const uint8_t *r = ie + 10 + i * 4;
		unsigned aci = (r[0] >> 5) & 3;
		unsigned emin = r[1] & 15, emax = r[1] >> 4;
		struct ieee80211_tx_queue_params *p = &tmp[ac_map[aci]];

		if ((seen & (1u << aci)) || (r[0] & 15) < 2 || emin > emax)
			return -EBADMSG;
		seen |= 1u << aci;
		p->aifs = r[0] & 15;
		p->acm = (r[0] & 0x10) != 0;
		p->cw_min = (uint16_t)((1u << emin) - 1);
		p->cw_max = (uint16_t)((1u << emax) - 1);
		p->txop = (uint16_t)(r[2] | (r[3] << 8));
	}
	if (seen != 15)
		return -EBADMSG;
	memcpy(out, tmp, sizeof(tmp));
	return 0;
}

static void
up_mlme_find_ht(const uint8_t *d, unsigned int len, unsigned int p, struct up_mlme_frame *o)
{
	o->wmm_rc = 1;
	while (p < len) {
		unsigned l;
		if (len - p < 2) {
			o->wmm_rc = -EBADMSG;
			return;
		}
		l = d[p + 1];
		if (l > len - p - 2) {
			o->wmm_rc = -EBADMSG;
			return;
		}
		if (d[p] == UP_EID_HT_CAP) {
			o->ht_cap = d + p + 2;
			o->has_ht_cap = (int)l;
		}

		if (d[p] == 221 && l >= 5 && d[p+2] == 0 &&
		    d[p+3] == 0x50 && d[p+4] == 0xf2 && d[p+5] == 2 && d[p+6] == 1) {
			if (o->wmm_rc != 1) {
				o->wmm_rc = -EBADMSG;
				return;
			}
			o->wmm_rc = lkpi_up_mlme_wmm(d + p, l + 2, o->wmm);
			if (o->wmm_rc < 0)
				return;
		}
		p += 2 + l;
	}
}

static int
up_mlme_decode(const uint8_t *d, unsigned int len, uint16_t fc, struct up_mlme_frame *o)
{
	unsigned int hdr = UP_MGMT_HDR + ((fc & UP_FC_ORDER) ? UP_HTC_LEN : 0);
	int st = (int)UP_FC_SUBTYPE(fc);

	memset(o, 0, sizeof(*o));
	o->subtype = st;
	switch (st) {
	case UP_STYPE_AUTH:
		if (len < hdr + UP_AUTH_BODY)
			return 1;
		o->alg = d[hdr] | (d[hdr + 1] << 8);
		o->seq = d[hdr + 2] | (d[hdr + 3] << 8);
		o->status = d[hdr + 4] | (d[hdr + 5] << 8);
		o->has_auth = 1;
		return 1;
	case UP_STYPE_ASSOC_RESP:
	case UP_STYPE_REASSOC_RESP:
		if (len < hdr + UP_ASSOC_RESP_BODY)
			return 1;
		o->capab = d[hdr] | (d[hdr + 1] << 8);
		o->assoc_status = d[hdr + 2] | (d[hdr + 3] << 8);

		o->aid = (d[hdr + 4] | (d[hdr + 5] << 8)) & 0x3fff;
		o->has_assoc = 1;
		up_mlme_find_ht(d, len, hdr + UP_ASSOC_RESP_BODY, o);
		return 1;
	case UP_STYPE_DEAUTH:
	case UP_STYPE_DISASSOC:
		if (len < hdr + UP_REASON_LEN)
			return 1;
		o->reason = d[hdr] | (d[hdr + 1] << 8);
		o->has_reason = 1;
		return 1;
	default:
		return 0;
	}
}

/* Every management frame, beacons included, before they are routed: counts what the AP sends while we listen. */
void
lkpi_up_mlme_seen(const uint8_t *d, unsigned int len)
{
	if (d == NULL || len < UP_MGMT_HDR)
		return;
	spin_lock(&up_mlme_lock);
	if (up_mlme.listening && ether_addr_equal(d + UP_A1_OFF + ETH_ALEN, up_mlme.bssid))
		up_mlme.from_bss++;
	spin_unlock(&up_mlme_lock);
}

int
lkpi_up_mlme_rx(const uint8_t *d, unsigned int len, uint16_t fc)
{
	struct up_mlme_frame f;
	int ours;

	if (d == NULL || (fc & 0x000c) != 0)
		return 0;
	if (!up_mlme_decode(d, len, fc, &f))
		return 0;
	if (len < UP_MGMT_HDR)
		return 1;

	spin_lock(&up_mlme_lock);
	if (!up_mlme.listening) {
		spin_unlock(&up_mlme_lock);
		return 0;
	}

	ours = ether_addr_equal(d + UP_A1_OFF, up_mlme.ourmac) &&
	    ether_addr_equal(d + UP_A1_OFF + ETH_ALEN, up_mlme.bssid) &&
	    ether_addr_equal(d + UP_A3_OFF, up_mlme.bssid);
	if (!ours) {
		up_mlme.not_ours++;
	} else if ((f.has_auth && (f.alg != UP_AUTH_OPEN || f.seq != 2)) ||
	    ((f.has_auth || f.has_assoc) && up_mlme.expected != 0 &&
	    up_mlme.expected != f.subtype + 1)) {
		up_mlme.other_mlme++;
	} else if (f.has_auth) {
		up_mlme.auth_rx++;
		up_mlme.alg = f.alg;
		up_mlme.seq = f.seq;
		up_mlme.status = f.status;
	} else if (f.has_assoc) {
		up_mlme.assoc_rx++;
		up_mlme.assoc_status = f.assoc_status;
		up_mlme.aid = f.aid;
		up_mlme.wmm_rc = f.wmm_rc;
		memcpy(up_mlme.wmm, f.wmm, sizeof(up_mlme.wmm));
		up_mlme.assoc_ht_len = f.has_ht_cap;
		if (f.ht_cap != NULL && f.has_ht_cap >= UP_HT_CAP_LEN)
			memcpy(up_mlme.assoc_ht, f.ht_cap, UP_HT_CAP_LEN);
		else

			memset(up_mlme.assoc_ht, 0, sizeof(up_mlme.assoc_ht));
	} else if (f.has_reason) {
		up_mlme.deauth_rx++;
		up_mlme.deauth_reason = f.reason;
	} else {
		up_mlme.other_mlme++;
	}
	spin_unlock(&up_mlme_lock);
	return 1;
}

void
lkpi_up_mlme_tx_status(bool acked)
{
	spin_lock(&up_mlme_lock);
	if (!up_mlme.listening) {
		spin_unlock(&up_mlme_lock);
		return;
	}
	if (acked)
		up_mlme.tx_ok++;
	else
		up_mlme.tx_fail++;
	spin_unlock(&up_mlme_lock);
}

void
lkpi_up_mlme_tx_counts(unsigned long *ok, unsigned long *fail)
{
	spin_lock(&up_mlme_lock);
	if (ok != NULL)
		*ok = up_mlme.tx_ok;
	if (fail != NULL)
		*fail = up_mlme.tx_fail;
	spin_unlock(&up_mlme_lock);
}

void
lkpi_up_mlme_reset(void)
{
	spin_lock(&up_mlme_lock);
	memset(&up_mlme, 0, sizeof(up_mlme));
	spin_unlock(&up_mlme_lock);

	lkpi_up_wpa_reset();

	lkpi_up_ip_reset();

	lkpi_up_netif_reset();
}

static struct linuxkpi_ieee80211_channel *up_find_channel(struct ieee80211_hw *hw, int ch);

/* The same channel table lookup, under a name the AWDL side can call. */
struct linuxkpi_ieee80211_channel *
lkpi_up_find_channel(struct ieee80211_hw *hw, int ch)
{
	return up_find_channel(hw, ch);
}

static struct linuxkpi_ieee80211_channel *
up_find_channel(struct ieee80211_hw *hw, int ch)
{
	int b, i;

	for (b = 0; b < NUM_NL80211_BANDS; b++) {
		struct ieee80211_supported_band *sb = hw->wiphy->bands[b];

		if (sb == NULL)
			continue;
		for (i = 0; i < sb->n_channels; i++) {
			if (sb->channels[i].hw_value != ch)
				continue;
			if (sb->channels[i].flags & IEEE80211_CHAN_DISABLED)
				return NULL;
			return &sb->channels[i];
		}
	}
	return NULL;
}

static long
up_mlme_wait(unsigned int limit_ms)
{
	u64 t0 = ktime_get_ns();

	for (;;) {
		int got;

		spin_lock(&up_mlme_lock);
		got = up_mlme.auth_rx + up_mlme.deauth_rx;
		spin_unlock(&up_mlme_lock);
		if (got > 0)
			return (long)((ktime_get_ns() - t0) / NSEC_PER_MSEC);
		if ((ktime_get_ns() - t0) / NSEC_PER_MSEC >= limit_ms)
			return -1;
		msleep(UP_POLL_MS);
	}
}

static long
up_mlme_wait_assoc(unsigned int limit_ms)
{
	unsigned int waited = 0;
	int done;

	for (;;) {
		spin_lock(&up_mlme_lock);
		done = up_mlme.assoc_rx + up_mlme.deauth_rx;
		spin_unlock(&up_mlme_lock);
		if (done > 0)
			return (long)waited;
		if (waited >= limit_ms)
			return -1;
		msleep(UP_POLL_MS);
		waited += UP_POLL_MS;
	}
}

static void
up_mlme_harvest(struct lkpi_up_join_result *j)
{
	spin_lock(&up_mlme_lock);
	j->auth_rx = up_mlme.auth_rx;
	j->auth_alg = up_mlme.alg;
	j->auth_seq = up_mlme.seq;
	j->auth_status = up_mlme.status;
	j->assoc_rx = up_mlme.assoc_rx;
	j->assoc_status = up_mlme.assoc_status;
	j->aid = up_mlme.aid;
	j->deauth_rx = up_mlme.deauth_rx;
	j->deauth_reason = up_mlme.deauth_reason;
	j->not_ours = up_mlme.not_ours;
	j->other_mlme = up_mlme.other_mlme;
	j->tx_status_ok = up_mlme.tx_ok;
	j->tx_status_fail = up_mlme.tx_fail;

	j->ap_ht = up_mlme.assoc_ht_len;
	spin_unlock(&up_mlme_lock);
}

static int
up_mlme_assoc_ht(uint8_t *out)
{
	int n;

	spin_lock(&up_mlme_lock);
	n = up_mlme.assoc_ht_len;
	memcpy(out, up_mlme.assoc_ht, UP_HT_CAP_LEN);
	spin_unlock(&up_mlme_lock);
	return n;
}

static const struct { uint16_t cw_min, cw_max, txop; uint8_t aifs; } up_edca_qos[IEEE80211_NUM_ACS] = {
	[IEEE80211_AC_VO] = {  3,    7, 47, 2 },
	[IEEE80211_AC_VI] = {  7,   15, 94, 2 },
	[IEEE80211_AC_BE] = { 15, 1023,  0, 3 },
	[IEEE80211_AC_BK] = { 15, 1023,  0, 7 },
};

static const struct { uint16_t cw_min, cw_max, txop; uint8_t aifs; } up_edca_nonqos = { 15, 1023, 0, 2 };

int
lkpi_up_mlme_edca(unsigned ac, int qos, unsigned *cw_min, unsigned *cw_max, unsigned *txop, unsigned *aifs)
{
	if (ac >= IEEE80211_NUM_ACS || cw_min == NULL || cw_max == NULL || txop == NULL || aifs == NULL)
		return -EINVAL;

	*cw_min = qos ? up_edca_qos[ac].cw_min : up_edca_nonqos.cw_min;
	*cw_max = qos ? up_edca_qos[ac].cw_max : up_edca_nonqos.cw_max;
	*txop = qos ? up_edca_qos[ac].txop : up_edca_nonqos.txop;
	*aifs = qos ? up_edca_qos[ac].aifs : up_edca_nonqos.aifs;
	return 0;
}

int
lkpi_up_mlme_conf_tx(struct ieee80211_hw *hw, struct ieee80211_vif *vif, int qos)
{
	const struct ieee80211_ops *ops;
	struct ieee80211_tx_queue_params p;
	unsigned ac;
	int rc, first = 0;

	if (hw == NULL || vif == NULL)
		return -EINVAL;
	ops = lkpi_hw_get(hw)->ops;
	if (ops->conf_tx == NULL) {

		printk(KERN_ERR "up: mlme: the driver has no conf_tx — EDCA is whatever init left behind\n");
		return -EOPNOTSUPP;
	}
	for (ac = 0; ac < IEEE80211_NUM_ACS; ac++) {
		memset(&p, 0, sizeof(p));
		p.cw_min = qos ? up_edca_qos[ac].cw_min : up_edca_nonqos.cw_min;
		p.cw_max = qos ? up_edca_qos[ac].cw_max : up_edca_nonqos.cw_max;
		p.txop = qos ? up_edca_qos[ac].txop : up_edca_nonqos.txop;
		p.aifs = qos ? up_edca_qos[ac].aifs : up_edca_nonqos.aifs;
		rc = ops->conf_tx(hw, vif, 0 , (uint16_t)ac, &p);
		if (rc != 0) {
			printk(KERN_ERR "up: mlme: conf_tx ac %u failed %d\n", ac, rc);
			if (first == 0)
				first = rc;
		}
	}
	return first;
}

static int
up_mlme_assoc_edca(struct ieee80211_hw *hw, struct ieee80211_vif *vif)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;
	struct ieee80211_tx_queue_params p[IEEE80211_NUM_ACS];
	unsigned ac;
	int rc;

	spin_lock(&up_mlme_lock);
	rc = up_mlme.wmm_rc;
	memcpy(p, up_mlme.wmm, sizeof(p));
	spin_unlock(&up_mlme_lock);
	if (rc == 1) {
		printk(KERN_INFO "up: mlme: no AP WMM Parameter IE; using QoS defaults\n");
		return lkpi_up_mlme_conf_tx(hw, vif, 1);
	}
	if (rc < 0)
		return rc;
	if (ops->conf_tx == NULL)
		return -EOPNOTSUPP;
	for (ac = 0; ac < IEEE80211_NUM_ACS; ac++) {
		rc = ops->conf_tx(hw, vif, 0, (uint16_t)ac, &p[ac]);
		if (rc != 0)
			return rc;
	}
	printk(KERN_INFO "up: mlme: applied AP WMM Parameter IE to four queues\n");
	return 0;
}

static int
up_mlme_assoc(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_join_opts *o, struct lkpi_up_join_result *j, struct linuxkpi_ieee80211_channel *chan)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;
	const struct ieee80211_supported_band *sband = hw->wiphy->bands[chan->band];
	unsigned int limit = o->timeout_ms ? o->timeout_ms : UP_ASSOC_TIMEOUT;
	unsigned int tries = o->tries ? o->tries : UP_ASSOC_TRIES;
	unsigned int capab, size;
	uint8_t rsn[24];
	struct ieee80211_tx_info *info;
	struct ieee80211_tx_control ctl;
	struct sk_buff *skb;
	unsigned int t;
	const struct ieee80211_sta_ht_cap *ht;
	long waited;
	int rc, n, rsn_len = 0;

	if (ops->vif_cfg_changed == NULL) {
		printk(KERN_ERR "up: mlme: the driver has no vif_cfg_changed — BSS_CHANGED_ASSOC is the only call that "
		    "programs rtw89 for an associated station, so there is nothing to associate through\n");
		return -EOPNOTSUPP;
	}
	if (sband == NULL || sband->n_bitrates == 0)
		return -ENODEV;
	if (o->ssid_len <= 0)
		return -EINVAL;

	capab = UP_CAP_ESS;
	if (o->privacy)
		capab |= UP_CAP_PRIVACY;
	if (chan->band == NL80211_BAND_2GHZ)
		capab |= UP_CAP_SHORT_SLOT_TIME | UP_CAP_SHORT_PREAMBLE;

	if (o->akm != 0) {
		rsn_len = lkpi_up_mlme_rsn_ie(rsn, sizeof(rsn), o->group_cipher, o->pairwise_cipher, o->akm, 0);
		if (rsn_len < 0)
			return rsn_len;
	}

	wiphy_lock(hw->wiphy);
	j->sta_auth_rc = ops->sta_state(hw, vif, sta, IEEE80211_STA_NONE, IEEE80211_STA_AUTH);
	wiphy_unlock(hw->wiphy);
	if (j->sta_auth_rc != 0)
		return j->sta_auth_rc;
	j->stage = LKPI_UP_JOIN_AUTHED;

	ht = (o->ht && o->ap_has_ht && sband->ht_cap.ht_supported) ? &sband->ht_cap : NULL;
	size = UP_MGMT_HDR + UP_ASSOC_REQ_BODY + 2 + (unsigned int)o->ssid_len + 2 + 12 + 2 + 12 +
	    (unsigned int)rsn_len + (ht != NULL ? UP_HT_IE_LEN : 0) + (j->vht_bw == 80 ? 14u : 0u);
	for (t = 0; t < tries; t++) {
		skb = dev_alloc_skb(hw->extra_tx_headroom + size);
		if (skb == NULL)
			return -ENOMEM;
		skb_reserve(skb, hw->extra_tx_headroom);
		n = lkpi_up_mlme_assoc_frame(skb_put(skb, size), size, vif->addr, o->bssid, capab,
		    UP_LISTEN_INTERVAL, o->ssid, (unsigned int)o->ssid_len, sband,
		    rsn_len > 0 ? rsn : NULL, (unsigned int)rsn_len, ht);
		if (n < 0) {
			kfree_skb(skb);
			return n;
		}

		if (j->vht_bw == 80) {
			/* A VHT station on 80 MHz supports 40 MHz in HT too; the HT IE is the last one written. */
			uint8_t *f8 = skb->data;
			if (ht != NULL && n >= (int)UP_HT_IE_LEN && f8[n - UP_HT_IE_LEN] == UP_EID_HT_CAP) {
				unsigned int hc = (unsigned)f8[n - UP_HT_IE_LEN + 2] | ((unsigned)f8[n - UP_HT_IE_LEN + 3] << 8);
				hc |= ht->cap & (unsigned)(IEEE80211_HT_CAP_SUP_WIDTH_20_40 | IEEE80211_HT_CAP_SGI_40);
				f8[n - UP_HT_IE_LEN + 2] = (uint8_t)(hc & 0xff); f8[n - UP_HT_IE_LEN + 3] = (uint8_t)(hc >> 8);
			}
			/* Our VHT capabilities, 80 MHz only: the chip is tuned to 80, so 160 / 80+80 and their short GI
			   must not be offered (the AP would then send 160 MHz frames we cannot hear). */
			uint32_t vc = sband->vht_cap.cap & ~(uint32_t)(IEEE80211_VHT_CAP_SUPP_CHAN_WIDTH_MASK |
			    IEEE80211_VHT_CAP_SHORT_GI_160);
			if (lkpi_up_small_frames)
				vc &= ~(uint32_t)IEEE80211_VHT_CAP_MAX_MPDU_MASK;	/* 3895-octet MPDUs */
			f8[n] = 191; f8[n + 1] = 12;
			f8[n + 2] = (uint8_t)vc; f8[n + 3] = (uint8_t)(vc >> 8); f8[n + 4] = (uint8_t)(vc >> 16); f8[n + 5] = (uint8_t)(vc >> 24);
			memcpy(f8 + n + 6, &sband->vht_cap.vht_mcs, 8);
			n += 14;
		}
		skb_trim(skb, (unsigned int)n);
		j->assoc_len = n;
		j->ht_sent = ht != NULL;
		j->ht_ie_len = ht != NULL ? UP_HT_IE_LEN : 0;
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
		j->assoc_tx++;
		j->stage = LKPI_UP_JOIN_ASSOC_SENT;
		spin_lock(&up_mlme_lock);
		up_mlme.expected = UP_STYPE_ASSOC_RESP + 1;
		spin_unlock(&up_mlme_lock);
		ops->tx(hw, &ctl, skb);

		waited = up_mlme_wait_assoc(limit);
		j->assoc_wait_ms += (unsigned long)(waited >= 0 ? waited : (long)limit);
		if (waited >= 0)
			break;
		{
			unsigned long ack = 0, noack = 0;

			lkpi_up_mlme_tx_counts(&ack, &noack);
			printk(KERN_INFO "up: mlme: no association response after %u ms (attempt %u of %u); our frames so far: %lu acknowledged, %lu not\n",
			    limit, t + 1, tries, ack, noack);
		}
	}
	up_mlme_harvest(j);
	if (j->assoc_rx == 0)
		return j->deauth_rx > 0 ? -ECONNREFUSED : -ETIMEDOUT;

	if (j->assoc_status != 0)
		return -ECONNREFUSED;

	wiphy_lock(hw->wiphy);
	sta->aid = (uint16_t)j->aid;

	sta->deflink.supp_rates[chan->band] = (uint32_t)((1u << sband->n_bitrates) - 1u);

	sta->deflink.rx_nss = 1;
	j->ht_neg_rc = 1;
	if (j->ht_sent) {
		uint8_t apht[UP_HT_CAP_LEN];
		int aplen = up_mlme_assoc_ht(apht);

		j->ht_from = aplen > 0 ? LKPI_UP_HT_FROM_ASSOC : 0;
		if (aplen <= 0 && o->ap_has_ht) {
			memcpy(apht, o->ap_ht_cap, UP_HT_CAP_LEN);
			aplen = UP_HT_CAP_LEN;
			j->ht_from = LKPI_UP_HT_FROM_BEACON;
		}
		j->ht_neg_rc = lkpi_up_mlme_ht_negotiate(sband, aplen > 0 ? apht : NULL, (unsigned int)aplen,
		    &sta->deflink);
		if (j->ht_neg_rc != 0)
			printk(KERN_ERR "up: mlme: the association succeeded but its HT capability did not "
			    "negotiate (%d) — the link will run at legacy rates\n", j->ht_neg_rc);
		j->ht_neg_cap = sta->deflink.ht_cap.cap;
		memcpy(j->ht_neg_mcs, sta->deflink.ht_cap.mcs.rx_mask, sizeof(j->ht_neg_mcs));
		j->ht_rx_nss = sta->deflink.rx_nss;
		j->ht_bandwidth = (int)sta->deflink.bandwidth;
	}
	if (j->vht_bw == 80 && j->ht_neg_rc == 0) {
		/* The AP's VHT capabilities as the station's (mac80211 keeps the PEER's), narrowed by ours: its receive
		   map limited stream by stream by what we can send, its transmit map by what we can receive. */
		const struct ieee80211_sta_vht_cap *our = &sband->vht_cap;
		struct ieee80211_sta_vht_cap *pv = &sta->deflink.vht_cap;
		uint32_t apc = (uint32_t)o->ap_vht_cap[0] | ((uint32_t)o->ap_vht_cap[1] << 8) |
		    ((uint32_t)o->ap_vht_cap[2] << 16) | ((uint32_t)o->ap_vht_cap[3] << 24);
		uint16_t ap_rx = (uint16_t)(o->ap_vht_cap[4] | (o->ap_vht_cap[5] << 8));
		uint16_t ap_tx = (uint16_t)(o->ap_vht_cap[8] | (o->ap_vht_cap[9] << 8));
		uint16_t rxm = 0, txm = 0; int s, nss = 0;
		for (s = 0; s < 8; s++) {
			unsigned a = (ap_rx >> (2 * s)) & 3, b = (our->vht_mcs.tx_mcs_map >> (2 * s)) & 3;
			unsigned m = (a == 3 || b == 3) ? 3 : (a < b ? a : b);
			unsigned c = (ap_tx >> (2 * s)) & 3, e = (our->vht_mcs.rx_mcs_map >> (2 * s)) & 3;
			unsigned k = (c == 3 || e == 3) ? 3 : (c < e ? c : e);
			rxm |= (uint16_t)(m << (2 * s)); txm |= (uint16_t)(k << (2 * s));
			if (m != 3) nss = s + 1;
		}
		memset(pv, 0, sizeof(*pv));
		pv->vht_supported = true;
		pv->cap = apc & ~(uint32_t)(IEEE80211_VHT_CAP_SUPP_CHAN_WIDTH_MASK | IEEE80211_VHT_CAP_SHORT_GI_160);
		if (!(our->cap & IEEE80211_VHT_CAP_SHORT_GI_80))
			pv->cap &= ~(uint32_t)IEEE80211_VHT_CAP_SHORT_GI_80;
		if (!(our->cap & IEEE80211_VHT_CAP_RXLDPC))
			pv->cap &= ~(uint32_t)IEEE80211_VHT_CAP_RXLDPC;
		pv->vht_mcs.rx_mcs_map = rxm;
		pv->vht_mcs.tx_mcs_map = txm;
		pv->vht_mcs.rx_highest = (uint16_t)(o->ap_vht_cap[6] | (o->ap_vht_cap[7] << 8));
		pv->vht_mcs.tx_highest = (uint16_t)(o->ap_vht_cap[10] | (o->ap_vht_cap[11] << 8));
		sta->deflink.ht_cap.cap |= (uint16_t)(((unsigned)o->ap_ht_cap[0] | ((unsigned)o->ap_ht_cap[1] << 8)) &
		    sband->ht_cap.cap & (unsigned)(IEEE80211_HT_CAP_SUP_WIDTH_20_40 | IEEE80211_HT_CAP_SGI_40));
		if (nss > 0)
			sta->deflink.rx_nss = (uint8_t)nss;
		sta->deflink.bandwidth = IEEE80211_STA_RX_BW_80;
		j->ht_bandwidth = (int)sta->deflink.bandwidth;
		printk(KERN_INFO "up: mlme: VHT 80 MHz: %d stream(s), peer cap 0x%08x, rx map 0x%04x\n", nss, pv->cap, rxm);
	}
	j->conf_tx_rc = up_mlme_assoc_edca(hw, vif);
	if (j->conf_tx_rc != 0) {
		printk(KERN_ERR "up: mlme: association EDCA failed %d; not entering ASSOC\n", j->conf_tx_rc);
		wiphy_unlock(hw->wiphy);
		return j->conf_tx_rc;
	}
	vif->cfg.aid = (uint16_t)j->aid;
	vif->cfg.assoc = true;
	ether_addr_copy(vif->cfg.ap_addr, o->bssid);
	memcpy(vif->cfg.ssid, o->ssid, (size_t)o->ssid_len);
	vif->cfg.ssid_len = (size_t)o->ssid_len;
	j->sta_assoc_rc = ops->sta_state(hw, vif, sta, IEEE80211_STA_AUTH, IEEE80211_STA_ASSOC);
	if (j->sta_assoc_rc == 0)
		ops->vif_cfg_changed(hw, vif, BSS_CHANGED_ASSOC);
	else
		vif->cfg.assoc = false;
	wiphy_unlock(hw->wiphy);
	rc = j->sta_assoc_rc;
	if (rc == 0)
		j->stage = LKPI_UP_JOIN_ASSOCIATED;
	return rc;
}

/* A Deauthentication frame (reason 3, "station is leaving") to the access point. mac80211 sends one whenever a
 * station leaves; this daemon never did, so a join that was cut short or a link that ended left the access point
 * holding our address. Measured on a desktop PC (300+ joins): a 5 GHz join right after an unanswered one failed 51
 * times in 64, a join after a link that ended normally failed 12 in 78 - the access point keeps ignoring an address it
 * still holds. Sent best effort: a frame that cannot be built or queued only costs the cleanup. */
static void
up_mlme_send_deauth(struct ieee80211_hw *hw, struct ieee80211_vif *vif, const uint8_t *bssid,
    const struct linuxkpi_ieee80211_channel *chan)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;
	struct ieee80211_tx_control ctl;
	struct ieee80211_tx_info *info;
	struct sk_buff *skb;
	uint8_t *b;
	uint16_t fc = (uint16_t)(UP_TYPE_MGMT << 2) | (uint16_t)(UP_STYPE_DEAUTH << 4);

	skb = dev_alloc_skb(hw->extra_tx_headroom + UP_MGMT_HDR + 2);
	if (skb == NULL)
		return;
	skb_reserve(skb, hw->extra_tx_headroom);
	b = skb_put(skb, UP_MGMT_HDR + 2);
	memset(b, 0, UP_MGMT_HDR + 2);
	b[0] = (uint8_t)(fc & 0xff);
	b[1] = (uint8_t)(fc >> 8);
	ether_addr_copy(b + UP_A1_OFF, bssid);
	ether_addr_copy(b + UP_A1_OFF + ETH_ALEN, vif->addr);
	ether_addr_copy(b + UP_A3_OFF, bssid);
	b[UP_MGMT_HDR] = 3;
	info = IEEE80211_SKB_CB(skb);
	memset(info, 0, sizeof(*info));
	info->control.vif = vif;
	info->band = chan->band;
	if (chan->band != NL80211_BAND_2GHZ)
		info->flags |= IEEE80211_TX_CTL_NO_CCK_RATE;
	memset(&ctl, 0, sizeof(ctl));
	ops->tx(hw, &ctl, skb);
	msleep(20);	/* let it leave the ring before the channel context or the station goes away */
}

int
lkpi_up_mlme_join(struct ieee80211_hw *hw, struct ieee80211_vif *vif, const struct lkpi_up_join_opts *o,
    struct lkpi_up_join_result *j)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;
	struct ieee80211_bss_conf *link = vif->link_conf[0] != NULL ? vif->link_conf[0] : &vif->bss_conf;
	struct linuxkpi_ieee80211_channel *chan;
	struct ieee80211_chanctx_conf *ctx = NULL;
	struct ieee80211_sta *sta = NULL;
	struct ieee80211_tx_info *info;
	struct ieee80211_tx_control ctl;
	unsigned int limit = o->timeout_ms ? o->timeout_ms : UP_AUTH_JOIN_TIMEOUT;
	unsigned int tries = o->tries ? o->tries : UP_AUTH_TRIES;
	struct sk_buff *skb;
	unsigned int t;
	long waited;
	int rc, n;

	memset(j, 0, sizeof(*j));
	memcpy(j->bssid, o->bssid, ETH_ALEN);
	j->channel = o->channel;

	if (ops->add_chanctx == NULL || ops->assign_vif_chanctx == NULL || ops->unassign_vif_chanctx == NULL ||
	    ops->remove_chanctx == NULL || ops->link_info_changed == NULL || ops->sta_state == NULL ||
	    ops->tx == NULL) {

		printk(KERN_ERR "up: mlme: the driver lacks one of add_chanctx/assign_vif_chanctx/unassign/remove/"
		    "link_info_changed/sta_state/tx — the join chain cannot be driven\n");
		return -EOPNOTSUPP;
	}
	chan = up_find_channel(hw, o->channel);
	if (chan == NULL) {
		printk(KERN_ERR "up: mlme: channel %d is not an enabled channel of any registered band\n", o->channel);
		return -ENODEV;
	}
	j->tuned_freq = chan->center_freq;
	if (chan->flags & (IEEE80211_CHAN_RADAR | IEEE80211_CHAN_NO_IR)) {

		printk(KERN_ERR "up: mlme: channel %d is RADAR/NO_IR — we may not initiate radiation there\n",
		    o->channel);
		return -EPERM;
	}

	lkpi_up_mlme_reset();
	spin_lock(&up_mlme_lock);
	ether_addr_copy(up_mlme.ourmac, vif->addr);
	ether_addr_copy(up_mlme.bssid, o->bssid);
	up_mlme.listening = 1;
	spin_unlock(&up_mlme_lock);

	wiphy_lock(hw->wiphy);
	/* VHT 80 MHz when both sides have VHT on 5 GHz: the AP's VHT Operation IE names the 80 MHz segment (seg0 for
	   width 1 = 80, 160 and 80+80; for the old width-2 160 form seg0 is the 160 centre and the 80 holding the primary
	   is 8 channels to its side). The primary must lie inside it (|primary - centre| <= 30 MHz). */
	j->vht_bw = 0; j->vht_center = 0;
	if (lkpi_up_vht_enable && chan->band == NL80211_BAND_5GHZ)
		printk(KERN_INFO "up: mlme: VHT wanted: AP cap %d op %d, our band vht %d\n", o->ap_has_vht, o->ap_has_vht_op,
		    hw->wiphy->bands[chan->band] != NULL ? (int)hw->wiphy->bands[chan->band]->vht_cap.vht_supported : -1);
	if (lkpi_up_vht_enable && chan->band == NL80211_BAND_5GHZ && o->ap_has_vht && o->ap_has_vht_op &&
	    hw->wiphy->bands[chan->band] != NULL && hw->wiphy->bands[chan->band]->vht_cap.vht_supported) {
		unsigned int w = o->ap_vht_op[0], s0 = o->ap_vht_op[1], pch = (chan->center_freq - 5000) / 5, c = 0;
		if ((w == 1 || w == 3) && s0 != 0)
			c = s0;
		else if (w == 2 && s0 != 0)
			c = pch < s0 ? s0 - 8 : s0 + 8;
		if (c != 0) {
			int cf = 5000 + 5 * (int)c, dd = (int)chan->center_freq - cf;
			if (dd >= -30 && dd <= 30) { j->vht_bw = 80; j->vht_center = (unsigned)cf; }
		}
		printk(KERN_INFO "up: mlme: AP VHT operation width %u seg0 %u -> %s\n", w, s0,
		    j->vht_bw == 80 ? "80 MHz" : "20 MHz (segment does not hold the primary)");
	}
	ctx = lkpi80211_add_chanctx(hw, chan, j->vht_bw == 80 ? NL80211_CHAN_WIDTH_80 : NL80211_CHAN_WIDTH_20);
	if (ctx != NULL && j->vht_bw == 80) {
		ctx->def.center_freq1 = j->vht_center;
		ctx->min_def = ctx->def;
		printk(KERN_INFO "up: mlme: channel context %u MHz, 80 MHz centred on %u MHz\n", chan->center_freq, j->vht_center);
	}
	if (ctx == NULL) {
		rc = j->chanctx_rc = -ENOMEM;
		goto out_unlock;
	}

	link->chanreq.oper = ctx->def;
	j->chanctx_rc = ops->add_chanctx(hw, ctx);
	if (j->chanctx_rc != 0) {
		rc = j->chanctx_rc;
		goto out_delctx;
	}
	j->stage = LKPI_UP_JOIN_CHANCTX;

	j->assign_rc = ops->assign_vif_chanctx(hw, vif, link, ctx);
	if (j->assign_rc != 0) {
		rc = j->assign_rc;
		goto out_remctx;
	}

	link->chanctx_conf = ctx;
	j->stage = LKPI_UP_JOIN_TUNED;
	if (!vif->cfg.idle) {

	} else {
		vif->cfg.idle = false;
		if (ops->vif_cfg_changed != NULL)
			ops->vif_cfg_changed(hw, vif, BSS_CHANGED_IDLE);
	}

	link->bssid = up_mlme.bssid;
	link->beacon_int = o->beacon_int ? o->beacon_int : 100;

	link->dtim_period = (uint8_t)(o->dtim_period ? o->dtim_period : 1);
	j->beacon_int = link->beacon_int;
	j->dtim_period = link->dtim_period;
	link->basic_rates = o->basic_rates;
	ops->link_info_changed(hw, vif, link, BSS_CHANGED_BSSID | BSS_CHANGED_BASIC_RATES | BSS_CHANGED_BEACON_INT);
	j->stage = LKPI_UP_JOIN_BSSID;

	sta = lkpi80211_add_sta(vif, o->bssid, 0);
	if (sta == NULL) {
		rc = j->sta_state_rc = -ENOMEM;
		goto out_unassign;
	}
	j->sta_state_rc = ops->sta_state(hw, vif, sta, IEEE80211_STA_NOTEXIST, IEEE80211_STA_NONE);
	if (j->sta_state_rc != 0) {
		rc = j->sta_state_rc;
		goto out_delsta;
	}
	j->stage = LKPI_UP_JOIN_STA;
	/* EXPERIMENT (the auth-delay switch = ms): let the radio settle on a 5/6 GHz channel before the
	   first authentication frame. A 5 GHz join answered once with the chip driver's debug log on (slower) and never
	   without it. */
	if (chan->band != NL80211_BAND_2GHZ) {
		unsigned int dly = lkpi_up_auth_settle_ms;
		if (dly > 0 && dly <= 2000) { printk(KERN_INFO "up: mlme: settle %u ms before auth on %u MHz\n", dly, chan->center_freq); msleep(dly); }
	}
	spin_lock(&up_mlme_lock);
	up_mlme.expected = UP_STYPE_AUTH + 1;
	spin_unlock(&up_mlme_lock);
	wiphy_unlock(hw->wiphy);
	/* Clear whatever the access point still holds for our address from an earlier join that ended without a goodbye. */
	up_mlme_send_deauth(hw, vif, o->bssid, chan);
	printk(KERN_INFO "up: mlme: deauthentication sent before the join (clears a stale entry at the access point)\n");


	for (t = 0; t < tries; t++) {
		skb = dev_alloc_skb(hw->extra_tx_headroom + UP_MGMT_HDR + UP_AUTH_BODY);
		if (skb == NULL) {
			rc = j->tx_rc = -ENOMEM;
			goto out_relock;
		}
		skb_reserve(skb, hw->extra_tx_headroom);
		n = lkpi_up_mlme_auth_frame(skb_put(skb, UP_MGMT_HDR + UP_AUTH_BODY), UP_MGMT_HDR + UP_AUTH_BODY,
		    vif->addr, o->bssid, UP_AUTH_OPEN, 1, 0);
		if (n != UP_MGMT_HDR + UP_AUTH_BODY) {
			kfree_skb(skb);
			rc = j->tx_rc = -EINVAL;
			goto out_relock;
		}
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

		j->auth_tx++;
		ops->tx(hw, &ctl, skb);
		j->tx_rc = 0;

		waited = up_mlme_wait(limit);
		j->wait_ms += (unsigned long)(waited >= 0 ? waited : (long)limit);
		if (waited >= 0)
			break;
		{
			/* Whether the access point acknowledged our frames decides where to look: acknowledged and
			   unanswered is the access point's choice (steering, a busy radio); unacknowledged is our
			   transmit side (channel, rate, power) or a frame it cannot hear. */
			unsigned long ack = 0, noack = 0;

			lkpi_up_mlme_tx_counts(&ack, &noack);
			printk(KERN_INFO "up: mlme: no authentication response after %u ms (attempt %u of %u); our frames so far: %lu acknowledged, %lu not\n",
			    limit, t + 1, tries, ack, noack);
		}
		/* Re-assigning the channel context after unanswered tries was measured and does not help: a failing
		   5 GHz tune stays deaf through 2-10 re-tunes. Removed. */
	}
	up_mlme_harvest(j);
	if (j->auth_rx > 0) {
		j->stage = LKPI_UP_JOIN_AUTH_RESP;
		rc = j->auth_status == 0 ? 0 : -ECONNREFUSED;
	} else if (j->deauth_rx > 0) {
		j->stage = LKPI_UP_JOIN_SENT;
		rc = -ECONNREFUSED;
	} else {
		j->stage = LKPI_UP_JOIN_SENT;
		rc = -ETIMEDOUT;
	}

	j->assoc_rc = 1;
	j->conf_tx_rc = 1;
	if (rc == 0 && j->auth_status == 0 && o->assoc) {
		rc = j->assoc_rc = up_mlme_assoc(hw, vif, sta, o, j, chan);
		up_mlme_harvest(j);
	}

	j->wpa_rc = 1;
	if (rc == 0 && o->wpa) {
		if (j->stage != LKPI_UP_JOIN_ASSOCIATED || o->psk_len <= 0)
			rc = j->wpa_rc = -EINVAL;
		else
			rc = j->wpa_rc = lkpi_up_wpa_run(hw, vif, sta, o, j, chan);
	}

	if (rc == 0 && o->l2 && j->stage >= LKPI_UP_JOIN_WPA_PTK)
		rc = j->netif_rc = lkpi_up_l2_run(hw, vif, sta, o, j, chan);
	j->dhcp_rc = 1;
	if (rc == 0 && !o->l2 && o->dhcp && j->stage >= LKPI_UP_JOIN_WPA_PTK)
		rc = j->dhcp_rc = lkpi_up_ip_run(hw, vif, sta, o, j, chan);

	j->netif_rc = 1;
	if (rc == 0 && o->netif && j->stage >= LKPI_UP_JOIN_LEASED)
		rc = j->netif_rc = lkpi_up_netif_run(hw, vif, sta, o, j, chan);

	/* Every way out after the first authentication frame says goodbye, so the access point frees our address. */
	if (j->auth_tx > 0)
		up_mlme_send_deauth(hw, vif, o->bssid, chan);
out_relock:
	wiphy_lock(hw->wiphy);

	j->key_release_rc = lkpi_up_wpa_keys_release(hw, vif, sta, &j->keys_released);
	if (rc == 0 && j->key_release_rc != 0)
		rc = j->key_release_rc;

	if (j->stage >= LKPI_UP_JOIN_ASSOCIATED) {
		vif->cfg.assoc = false;
		if (ops->vif_cfg_changed != NULL)
			ops->vif_cfg_changed(hw, vif, BSS_CHANGED_ASSOC);
		ops->sta_state(hw, vif, sta, IEEE80211_STA_ASSOC, IEEE80211_STA_AUTH);
	}
	if (j->stage >= LKPI_UP_JOIN_AUTHED)
		ops->sta_state(hw, vif, sta, IEEE80211_STA_AUTH, IEEE80211_STA_NONE);
	ops->sta_state(hw, vif, sta, IEEE80211_STA_NONE, IEEE80211_STA_NOTEXIST);
out_delsta:
	lkpi80211_del_sta(sta);
out_unassign:
	link->chanctx_conf = NULL;
	ops->unassign_vif_chanctx(hw, vif, link, ctx);

	link->bssid = NULL;
out_remctx:
	ops->remove_chanctx(hw, ctx);
out_delctx:
	lkpi80211_del_chanctx(ctx);
out_unlock:
	wiphy_unlock(hw->wiphy);
	up_mlme_harvest(j);
	spin_lock(&up_mlme_lock);
	up_mlme.listening = 0;
	spin_unlock(&up_mlme_lock);
	return rc;
}

void
lkpi_up_mlme_listen(const uint8_t *ourmac, const uint8_t *bssid, int on)
{
	spin_lock(&up_mlme_lock);
	if (ourmac != NULL)
		ether_addr_copy(up_mlme.ourmac, ourmac);
	if (bssid != NULL)
		ether_addr_copy(up_mlme.bssid, bssid);
	up_mlme.listening = on ? 1 : 0;
	spin_unlock(&up_mlme_lock);
}

void
lkpi_up_mlme_get(struct lkpi_up_join_result *j)
{
	memset(j, 0, sizeof(*j));
	up_mlme_harvest(j);
}

int lkpi_up_mlme_disconnected(void)
{
    int lost;
    spin_lock(&up_mlme_lock);
    lost = up_mlme.deauth_rx != 0;
    spin_unlock(&up_mlme_lock);
    return lost;
}
