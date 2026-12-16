/*
 * lkpi_up_bss.c
 * RTW89 for macOS
 *
 * Station layer: scan results, BSS selection and management frames.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_up_int.h"

#define UP_STYPE_PROBE_RESP	5
#define UP_STYPE_BEACON		8

#define UP_FIXED_LEN		12

#define UP_EID_SSID		0
#define UP_EID_DS		3
#define UP_EID_HT_OPER		61

#define UP_EID_TIM		5
#define UP_TIM_MIN		2
#define UP_BEACON_INT_OFF	8
#define UP_HT_OPER_LEN		22

#define UP_IE_SRC_NONE		0
#define UP_IE_SRC_DS		1
#define UP_IE_SRC_HT_OPER	2

#define UP_FREQ_6GHZ_LOW	5925

#define UP_RSSI_FLOOR_DBM	(-110)

#define UP_EID_RSN		48
#define UP_EID_VENDOR		221
#define UP_RSN_VERSION		1
#define UP_SUITE_LEN		4
#define UP_PMKID_LEN		16
#define UP_RSN_CAP_MFPR		0x0040
#define UP_RSN_CAP_MFPC		0x0080
#define UP_CAP_PRIVACY		0x0010
#define UP_CAP_OFF		10

static const uint8_t up_oui_rsn[3] = { 0x00, 0x0f, 0xac };
static const uint8_t up_oui_wpa[3] = { 0x00, 0x50, 0xf2 };

static int
up_suite_type(const uint8_t *s)
{
	return memcmp(s, up_oui_rsn, 3) == 0 ? (int)s[3] : -1;
}

static int
up_rsn_decode(const uint8_t *b, unsigned int len, struct lkpi_up_sec *o)
{
	unsigned int p, i, n;
	int t;

	o->rsn_len_full = (int)len;
	o->rsn_len = (int)(len < LKPI_UP_RSN_MAX ? len : LKPI_UP_RSN_MAX);
	memcpy(o->rsn, b, (size_t)o->rsn_len);
	if (len < 2 + UP_SUITE_LEN + 2)
		return -EINVAL;
	if ((unsigned int)(b[0] | (b[1] << 8)) != UP_RSN_VERSION)
		return -EINVAL;
	p = 2;
	t = up_suite_type(b + p);
	o->group = t;
	if (t < 0)
		o->cipher_other++;
	p += UP_SUITE_LEN;

	n = (unsigned int)(b[p] | (b[p + 1] << 8));
	p += 2;
	if (n > (len - p) / UP_SUITE_LEN)
		return -EINVAL;
	for (i = 0; i < n; i++, p += UP_SUITE_LEN) {
		t = up_suite_type(b + p);
		if (t < 0)
			o->cipher_other++;
		else if (t < 32)
			o->pairwise |= 1u << t;
	}
	if (len - p < 2)
		return -EINVAL;
	n = (unsigned int)(b[p] | (b[p + 1] << 8));
	p += 2;
	if (n > (len - p) / UP_SUITE_LEN)
		return -EINVAL;
	for (i = 0; i < n; i++, p += UP_SUITE_LEN) {
		t = up_suite_type(b + p);
		if (t < 0)
			o->akm_other++;
		else if (t < 32)
			o->akm |= 1u << t;
	}
	if (len - p < 2)
		return 0;
	o->rsn_cap = (unsigned int)(b[p] | (b[p + 1] << 8));
	p += 2;
	o->mfpr = (o->rsn_cap & UP_RSN_CAP_MFPR) ? 1 : 0;
	o->mfpc = (o->rsn_cap & UP_RSN_CAP_MFPC) ? 1 : 0;
	if (len - p < 2)
		return 0;
	n = (unsigned int)(b[p] | (b[p + 1] << 8));
	p += 2;
	if (n > (len - p) / UP_PMKID_LEN)
		return -EINVAL;
	p += n * UP_PMKID_LEN;
	if (len - p < UP_SUITE_LEN)
		return 0;
	o->group_mgmt = up_suite_type(b + p);
	o->has_group_mgmt = 1;
	if (o->group_mgmt < 0)
		o->cipher_other++;
	return 0;
}

static struct ieee80211_hw *up_hw;
static DEFINE_SPINLOCK(up_lock);
static struct lkpi_up_bss up_tab[LKPI_UP_BSS_MAX];
static int up_n;
static struct lkpi_up_stats up_st;

static struct cfg80211_ssid up_wildcard;

struct ieee80211_hw *
lkpi_up_hw(void)
{
	return READ_ONCE(up_hw);
}

struct up_frame {
	const uint8_t	*bssid;
	const uint8_t	*ssid;
	int		ssid_len;
	int		ds_channel;
	int		ht_channel;
	unsigned	beacon_int;
	int		dtim_period;
	bool		probe_resp;
	bool		wpa1;
	unsigned int	caps;
	const uint8_t	*rsn;
	unsigned int	rsn_len;
	const uint8_t	*ht_cap;
	const uint8_t	*vht_cap;
	const uint8_t	*vht_op;
};

static int
up_parse(const uint8_t *d, unsigned int len, uint16_t fc, struct up_frame *f)
{
	unsigned int hdr = UP_MGMT_HDR + ((fc & UP_FC_ORDER) ? UP_HTC_LEN : 0);
	unsigned int p;

	if (len < hdr + UP_FIXED_LEN)
		return -EINVAL;
	f->bssid = d + UP_A3_OFF;
	f->ssid = NULL;
	f->ssid_len = -1;
	f->ds_channel = 0;
	f->ht_channel = 0;
	f->beacon_int = (unsigned)(d[hdr + UP_BEACON_INT_OFF] | (d[hdr + UP_BEACON_INT_OFF + 1] << 8));
	f->dtim_period = 0;
	f->probe_resp = UP_FC_SUBTYPE(fc) == UP_STYPE_PROBE_RESP;
	f->wpa1 = false;
	f->rsn = NULL;
	f->rsn_len = 0;
	f->ht_cap = NULL;
	f->vht_cap = NULL;
	f->vht_op = NULL;
	f->caps = (unsigned int)(d[hdr + UP_CAP_OFF] | (d[hdr + UP_CAP_OFF + 1] << 8));
	for (p = hdr + UP_FIXED_LEN; p < len; ) {
		unsigned int id, l;

		if (len - p < 2)
			return -EINVAL;
		id = d[p];
		l = d[p + 1];

		if (l > len - p - 2)
			return -EINVAL;
		if (id == UP_EID_SSID && f->ssid_len < 0) {
			if (l > LKPI_UP_SSID_MAX)
				return -EINVAL;
			f->ssid = d + p + 2;
			f->ssid_len = (int)l;
		} else if (id == UP_EID_DS && l == 1) {
			f->ds_channel = d[p + 2];
		} else if (id == UP_EID_HT_OPER && l >= UP_HT_OPER_LEN) {
			f->ht_channel = d[p + 2];
		} else if (id == UP_EID_TIM && l >= UP_TIM_MIN) {
			f->dtim_period = d[p + 3];
		} else if (id == 191 && l >= 12 && f->vht_cap == NULL) {
			f->vht_cap = d + p + 2;
		} else if (id == 192 && l >= 5 && f->vht_op == NULL) {
			f->vht_op = d + p + 2;
		} else if (id == UP_EID_HT_CAP && l >= UP_HT_CAP_LEN && f->ht_cap == NULL) {

			f->ht_cap = d + p + 2;
		} else if (id == UP_EID_RSN && f->rsn == NULL) {
			f->rsn = d + p + 2;
			f->rsn_len = l;
		} else if (id == UP_EID_VENDOR && l >= UP_SUITE_LEN &&
		    memcmp(d + p + 2, up_oui_wpa, 3) == 0 && d[p + 5] == 1) {
			f->wpa1 = true;
		}
		p += 2 + l;
	}
	return 0;
}

static bool
up_ssid_hidden(const uint8_t *s, int n)
{
	int i;

	if (s == NULL || n <= 0)
		return true;

	for (i = 0; i < n; i++)
		if (s[i] != 0)
			return false;
	return true;
}

static int
up_ie_channel(const struct up_frame *f, int *src)
{
	if (f->ds_channel != 0) {
		*src = UP_IE_SRC_DS;
		return f->ds_channel;
	}
	if (f->ht_channel != 0) {
		*src = UP_IE_SRC_HT_OPER;
		return f->ht_channel;
	}
	*src = UP_IE_SRC_NONE;
	return 0;
}

static void
up_table(const struct up_frame *f, const struct ieee80211_rx_status *rs)
{
	struct lkpi_up_bss *b = NULL;
	bool floor = rs->signal <= UP_RSSI_FLOOR_DBM;
	bool has_sig = !(rs->flag & RX_FLAG_NO_SIGNAL_VAL) && !floor;
	bool sixghz = rs->freq >= UP_FREQ_6GHZ_LOW;
	int ie_ch = 0, ie_src = UP_IE_SRC_NONE, ie_freq = 0;
	int i;

	if (rs->flag & RX_FLAG_NO_SIGNAL_VAL)
		up_st.no_signal_val++;
	else if (floor)
		up_st.rssi_floor++;
	if (!sixghz) {
		ie_ch = up_ie_channel(f, &ie_src);
		if (ie_ch != 0)
			ie_freq = (int)ieee80211_channel_to_frequency((uint32_t)ie_ch,
			    ie_ch > 14 ? NL80211_BAND_5GHZ : NL80211_BAND_2GHZ);
	}
	if (ie_freq == 0)
		up_st.no_ie_channel++;
	else if (ie_freq != rs->freq)
		up_st.freq_corrected++;

	for (i = 0; i < up_n; i++)
		if (memcmp(up_tab[i].bssid, f->bssid, 6) == 0) {
			b = &up_tab[i];
			break;
		}
	if (b == NULL) {
		if (up_n >= LKPI_UP_BSS_MAX) {
			up_st.overflow++;
			return;
		}
		b = &up_tab[up_n++];
		memset(b, 0, sizeof(*b));
		memcpy(b->bssid, f->bssid, 6);
		b->hidden = 1;
		b->rx_freq = rs->freq;
		b->freq = ie_freq != 0 ? ie_freq : rs->freq;
	}
	b->seen++;

	if (ie_freq != 0) {
		b->ie_channel = ie_ch;
		b->ie_src = ie_src;
		b->freq = ie_freq;
	}
	if (f->probe_resp)
		b->heard_probe_resp = 1;
	else
		b->heard_beacon = 1;
	if (f->ds_channel)
		b->ds_channel = f->ds_channel;

	if (f->ht_cap != NULL) {
		memcpy(b->ht_cap, f->ht_cap, UP_HT_CAP_LEN);
		b->has_ht_cap = 1;
	}
	if (f->vht_cap != NULL) {
		memcpy(b->vht_cap, f->vht_cap, 12);
		b->has_vht_cap = 1;
	}
	if (f->vht_op != NULL) {
		memcpy(b->vht_op, f->vht_op, 5);
		b->has_vht_op = 1;
	}

	if (f->beacon_int != 0)
		b->beacon_int = f->beacon_int;
	if (f->dtim_period > 0)
		b->dtim_period = f->dtim_period;

	if (f->rsn != NULL && !b->sec.has_rsn) {
		struct lkpi_up_sec s;

		memset(&s, 0, sizeof(s));
		if (up_rsn_decode(f->rsn, f->rsn_len, &s) == 0) {
			s.privacy = b->sec.privacy;
			s.has_wpa1 = b->sec.has_wpa1;

			s.rsn_malformed = b->sec.rsn_malformed;
			s.has_rsn = 1;
			b->sec = s;
		} else {

			b->sec.rsn_malformed = 1;
			memcpy(b->sec.rsn, s.rsn, sizeof(b->sec.rsn));
			b->sec.rsn_len = s.rsn_len;
			b->sec.rsn_len_full = s.rsn_len_full;
		}
	}
	if (f->caps & UP_CAP_PRIVACY)
		b->sec.privacy = 1;
	if (f->wpa1)
		b->sec.has_wpa1 = 1;

	if (b->hidden && !up_ssid_hidden(f->ssid, f->ssid_len)) {
		memcpy(b->ssid, f->ssid, (size_t)f->ssid_len);
		b->ssid_len = (unsigned char)f->ssid_len;
		b->hidden = 0;
	}
	if (has_sig && (!b->has_signal || rs->signal > b->best_signal)) {
		b->best_signal = rs->signal;
		b->has_signal = 1;
		b->rx_freq = rs->freq;

		if (b->ie_channel == 0)
			b->freq = rs->freq;
	}
}

static void
up_rx(struct ieee80211_hw *hw, struct sk_buff *skb, struct ieee80211_sta *sta)
{
	const struct ieee80211_rx_status *rs = IEEE80211_SKB_RXCB(skb);
	struct up_frame f;
	uint16_t fc = 0;
	int crypto_verified = 0;
	int verdict;

	(void)hw;
	(void)sta;
	if (skb->len >= 2)
		fc = (uint16_t)(skb->data[0] | (skb->data[1] << 8));
	if (!(rs->flag & RX_FLAG_FAILED_FCS_CRC) && skb->len >= 2 && UP_FC_TYPE(fc) == UP_TYPE_MGMT) {
		extern void lkpi_up_mlme_seen(const uint8_t *, unsigned int);
		lkpi_up_mlme_seen(skb->data, skb->len);
	}
	if (rs->flag & RX_FLAG_FAILED_FCS_CRC)
		verdict = -1;
	else if (skb->len < 2)
		verdict = -2;
	else if (lkpi_up_awdl_rx(skb->data, skb->len, rs->signal, rs->mactime, 0))
		verdict = 9;
	else if (UP_FC_TYPE(fc) != UP_TYPE_MGMT) {

		int crypto_rc = lkpi_up_ccmp_rx(skb);
		crypto_verified = crypto_rc == 1;
		if (crypto_rc < 0)
			verdict = crypto_rc == -EALREADY ? -4 : -3;
		else if (lkpi_up_wpa_rx(skb->data, skb->len, fc))
			verdict = 5;
		else {
			int dec = crypto_verified, took;

			if (lkpi_up_ip_rx(skb->data, skb->len, fc, dec))
				verdict = 6;

			else if ((took = lkpi_up_netif_rx(skb->data, skb->len, fc, dec)) != 0)
				verdict = took == 2 ? 8 : 7;
			else
				verdict = 2;
		}
	}
	else if (lkpi_up_ba_rx(skb->data, skb->len, fc))
		verdict = 4;	/* a block-ack request: answered from the L2 pump */
	else if (UP_FC_SUBTYPE(fc) != UP_STYPE_BEACON && UP_FC_SUBTYPE(fc) != UP_STYPE_PROBE_RESP)

		verdict = lkpi_up_mlme_rx(skb->data, skb->len, fc) ? 4 : 3;
	else
		verdict = up_parse(skb->data, skb->len, fc, &f) == 0 ? 0 : -2;

	spin_lock(&up_lock);
	up_st.rx++;
	switch (verdict) {
	case 0:
		if (f.probe_resp)
			up_st.probe_resps++;
		else
			up_st.beacons++;
		up_table(&f, rs);
		break;
	case -1:
		up_st.fcs_bad++;
		break;
	case -2:
		up_st.malformed++;
		break;
	case 9:
		up_st.awdl++;
		break;
	case -4:
		up_st.ccmp_replays++;
		fallthrough;
	case -3:
		up_st.protected_drops++;
		break;

	case 6:
	case 7:
	case 8:
	case 2:
		up_st.not_mgmt++;
		up_st.data++;

		if (crypto_verified)
			up_st.data_decrypted++;
		if (verdict == 6)
			up_st.dhcp++;
		else if (verdict == 7)
			up_st.netif++;
		else if (verdict == 8)
			up_st.arp++;
		break;
	case 5:
		up_st.eapol++;
		break;
	case 4:
		up_st.mlme_mgmt++;
		break;
	default:
		up_st.other_mgmt++;
		break;
	}
	spin_unlock(&up_lock);

	if (verdict < 0)
		kfree_skb(skb);
	else
		consume_skb(skb);
}

static int
up_ifattach(struct ieee80211_hw *hw)
{
	int rc = 0;

	spin_lock(&up_lock);

	if (up_hw != NULL)
		rc = -EBUSY;
	else
		WRITE_ONCE(up_hw, hw);
	spin_unlock(&up_lock);
	if (rc)
		printk(KERN_ERR "up: a second hw tried to attach; the bring-up drives exactly one radio\n");
	return rc;
}

static void
up_detach(struct ieee80211_hw *hw)
{
	spin_lock(&up_lock);
	if (up_hw == hw)
		WRITE_ONCE(up_hw, NULL);
	spin_unlock(&up_lock);
}

static void
up_scan_completed(struct ieee80211_hw *hw, struct cfg80211_scan_info *info)
{
	(void)hw;
	spin_lock(&up_lock);

	up_st.scan_aborted = (info == NULL || info->aborted) ? 1 : 0;
	up_st.scan_done = 1;
	spin_unlock(&up_lock);
}

static void
up_tx_status(struct ieee80211_hw *hw, struct sk_buff *skb, bool acked)
{
	(void)hw;
	spin_lock(&up_lock);
	up_st.tx_status++;
	spin_unlock(&up_lock);

	lkpi_up_mlme_tx_status(acked);
	consume_skb(skb);
}

static void
up_restart_hw(struct ieee80211_hw *hw)
{
	(void)hw;
	spin_lock(&up_lock);
	up_st.restart_hw++;
	spin_unlock(&up_lock);

	printk(KERN_WARNING "up: the driver asked for restart_hw (SER) — counted, not honoured by the bring-up\n");
}

static const struct lkpi80211_upper up_upper = {
	.name		= "bringup",
	.ifattach	= up_ifattach,
	.iffree		= up_detach,
	.unregister	= up_detach,
	.rx		= up_rx,
	.tx_status	= up_tx_status,
	.scan_completed	= up_scan_completed,
	.restart_hw	= up_restart_hw,
};

int
lkpi_up_register(void)
{
	return lkpi80211_register_upper(&up_upper);
}

void
lkpi_up_reset(void)
{
	spin_lock(&up_lock);
	memset(up_tab, 0, sizeof(up_tab));
	up_n = 0;
	memset(&up_st, 0, sizeof(up_st));
	spin_unlock(&up_lock);
}

int
lkpi_up_bss_count(void)
{
	int n;

	spin_lock(&up_lock);
	n = up_n;
	spin_unlock(&up_lock);
	return n;
}

int
lkpi_up_bss_get(int i, struct lkpi_up_bss *out)
{
	int rc = -EINVAL;

	spin_lock(&up_lock);
	if (i >= 0 && i < up_n) {
		*out = up_tab[i];
		rc = 0;
	}
	spin_unlock(&up_lock);
	return rc;
}

void
lkpi_up_stats_get(struct lkpi_up_stats *out)
{
	spin_lock(&up_lock);
	*out = up_st;
	spin_unlock(&up_lock);
}

void
lkpi_up_data_counts(unsigned long *rx, unsigned long *decrypted)
{
	spin_lock(&up_lock);
	if (rx != NULL)
		*rx = up_st.data;
	if (decrypted != NULL)
		*decrypted = up_st.data_decrypted;
	spin_unlock(&up_lock);
}

static unsigned char up_pin[ETH_ALEN];
static int up_pin_on;

void
lkpi_up_pick_pin(const unsigned char *bssid)
{
	spin_lock(&up_lock);
	if (bssid == NULL) {
		up_pin_on = 0;
		memset(up_pin, 0, sizeof(up_pin));
	} else {
		memcpy(up_pin, bssid, sizeof(up_pin));
		up_pin_on = 1;
	}
	spin_unlock(&up_lock);
}

unsigned
lkpi_up_bssid_tag(const unsigned char *bssid)
{
	unsigned h = 2166136261u;
	int i;

	for (i = 3; i < 6; i++)
		h = (h ^ bssid[i]) * 16777619u;
	return (h ^ (h >> 16)) & 0xffff;
}

static unsigned char up_avoid_oui[3];
static unsigned up_avoid_tag;
static int up_avoid_on;

void
lkpi_up_pick_avoid(const unsigned char *oui, int tag)
{
	spin_lock(&up_lock);
	if (oui == NULL || tag < 0) {
		up_avoid_on = 0;
	} else {
		memcpy(up_avoid_oui, oui, sizeof(up_avoid_oui));
		up_avoid_tag = (unsigned)tag & 0xffff;
		up_avoid_on = 1;
	}
	spin_unlock(&up_lock);
}

int
lkpi_up_pick_target(const unsigned char *ssid, int ssid_len, struct lkpi_up_join_opts *o)
{
	int i, best = -1, best_sig = 0, have_sig = 0, avoided = -1;

	if (ssid == NULL || ssid_len <= 0 || ssid_len > LKPI_UP_SSID_MAX || o == NULL)
		return -EINVAL;
	spin_lock(&up_lock);
	for (i = 0; i < up_n; i++) {
		const struct lkpi_up_bss *b = &up_tab[i];

		if (b->hidden || b->ssid_len != (unsigned char)ssid_len)
			continue;
		if (memcmp(b->ssid, ssid, (size_t)ssid_len) != 0)
			continue;

		if (up_pin_on && memcmp(b->bssid, up_pin, sizeof(up_pin)) != 0)
			continue;

		if (up_avoid_on && memcmp(b->bssid, up_avoid_oui, 3) == 0 &&
		    lkpi_up_bssid_tag(b->bssid) == up_avoid_tag) {
			if (avoided < 0 || (b->has_signal && (!up_tab[avoided].has_signal ||
			    b->best_signal > up_tab[avoided].best_signal)))
				avoided = i;
			continue;
		}
		if (b->has_signal) {
			if (!have_sig || b->best_signal > best_sig) {
				best = i;
				best_sig = b->best_signal;
				have_sig = 1;
			}
		} else if (best < 0) {
			best = i;
		}
	}

	if (best < 0 && avoided >= 0)
		best = avoided;
	if (best >= 0) {
		const struct lkpi_up_bss *b = &up_tab[best];

		memset(o, 0, sizeof(*o));
		memcpy(o->bssid, b->bssid, 6);

		memcpy(o->ssid, b->ssid, sizeof(o->ssid));
		o->ssid_len = b->ssid_len;
		o->privacy = b->sec.privacy;

		o->beacon_int = b->beacon_int;
		o->dtim_period = b->dtim_period;
		if (b->sec.has_rsn) {
			o->group_cipher = (unsigned)(b->sec.group >= 0 ? b->sec.group : UP_CIPHER_CCMP128);
			o->pairwise_cipher = (b->sec.pairwise & (1u << UP_CIPHER_CCMP128)) ? UP_CIPHER_CCMP128 : 0;
			o->akm = (b->sec.akm & (1u << UP_AKM_PSK)) ? UP_AKM_PSK : 0;
		}

		o->channel = b->ie_channel;

		o->ap_has_ht = b->has_ht_cap;
		if (b->has_ht_cap)
			memcpy(o->ap_ht_cap, b->ht_cap, UP_HT_CAP_LEN);
		o->ap_has_vht = b->has_vht_cap;
		if (b->has_vht_cap)
			memcpy(o->ap_vht_cap, b->vht_cap, 12);
		o->ap_has_vht_op = b->has_vht_op;
		if (b->has_vht_op)
			memcpy(o->ap_vht_op, b->vht_op, 5);
	}
	spin_unlock(&up_lock);
	if (best < 0)
		return -ENOENT;
	if (o->channel == 0) {
		printk(KERN_ERR "up: the target BSS advertised no channel (no DS Param, no HT Operation) — refusing to "
		    "infer one from the frequency the radio was parked on\n");
		return -ENODATA;
	}
	return 0;
}

int
lkpi_up_listen_only(const struct ieee80211_scan_request *req)
{
	int i, n = 0;

	if (req == NULL)
		return 0;
	for (i = 0; i < (int)req->req.n_channels; i++)
		if (req->req.channels[i]->flags & (IEEE80211_CHAN_RADAR | IEEE80211_CHAN_NO_IR))
			n++;
	return n;
}

struct ieee80211_scan_request *
lkpi_up_scan_req(struct ieee80211_hw *hw, const struct lkpi_up_opts *o, int *err)
{
	struct ieee80211_scan_request *req;
	unsigned int bands = (o != NULL && o->bands != 0) ? o->bands : ~0u;
	int b, i, n = 0;

	unsigned freq = 0;
	for (b = 0; o != NULL && o->scan_freq != 0 && b < NUM_NL80211_BANDS; b++) {
		struct ieee80211_supported_band *sb = hw->wiphy->bands[b];

		for (i = 0; sb != NULL && i < sb->n_channels; i++)
			if (sb->channels[i].center_freq == o->scan_freq && !(sb->channels[i].flags & IEEE80211_CHAN_DISABLED))
				freq = o->scan_freq;
	}
	for (b = 0; b < NUM_NL80211_BANDS; b++) {
		struct ieee80211_supported_band *sb = hw->wiphy->bands[b];

		if (!(bands & (1u << b)) || sb == NULL)
			continue;
		for (i = 0; i < sb->n_channels; i++)
			if (!(sb->channels[i].flags & IEEE80211_CHAN_DISABLED) && (!freq || sb->channels[i].center_freq == freq))
				n += freq ? 3 : 1;	/* one channel: visited three times; one active dwell often missed the reply */
	}
	if (n == 0) {

		*err = -ENODATA;
		return NULL;
	}

	req = kzalloc(sizeof(*req) + (size_t)n * sizeof(req->req.channels[0]) + LKPI80211_PREQ_IES_MAX, GFP_KERNEL);
	if (req == NULL) {
		*err = -ENOMEM;
		return NULL;
	}
	n = 0;
	for (b = 0; b < NUM_NL80211_BANDS; b++) {
		struct ieee80211_supported_band *sb = hw->wiphy->bands[b];

		if (!(bands & (1u << b)) || sb == NULL)
			continue;
		for (i = 0; i < sb->n_channels; i++)
			if (!(sb->channels[i].flags & IEEE80211_CHAN_DISABLED) && (!freq || sb->channels[i].center_freq == freq)) {
				int rep = freq ? 3 : 1;
				while (rep-- > 0) req->req.channels[n++] = &sb->channels[i];
			}
	}
	req->req.n_channels = n;
	req->req.wiphy = hw->wiphy;

	{
		uint8_t *iebuf = (uint8_t *)req + sizeof(*req) + (size_t)n * sizeof(req->req.channels[0]);
		unsigned used = 0;
		int rc;

		for (i = 0; i < n; i++)
			used |= 1u << (unsigned)req->req.channels[i]->band;
		rc = lkpi80211_build_preq_ies(hw, &req->ies, iebuf, LKPI80211_PREQ_IES_MAX, used);
		if (rc < 0) {

			kfree(req);
			*err = rc;
			return NULL;
		}
	}

	if (o != NULL && o->active) {
		req->req.ssids = &up_wildcard;
		req->req.n_ssids = 1;
	}
	*err = 0;
	return req;
}


/* receive drops for the L2 summary line: CCMP packet numbers at or below the last one seen, and protected frames
   refused by the CCMP step */
void
lkpi_up_rx_drop_counts(unsigned long *replays, unsigned long *protected_drops)
{
	if (replays != NULL)
		*replays = (unsigned long)up_st.ccmp_replays;
	if (protected_drops != NULL)
		*protected_drops = (unsigned long)up_st.protected_drops;
}
