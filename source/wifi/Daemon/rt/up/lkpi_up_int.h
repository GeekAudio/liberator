/*
 * lkpi_up_int.h
 * RTW89 for macOS
 *
 * Internal declarations of the station layer.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_UP_INT_H
#define LKPI_UP_INT_H
#include "../mac80211/lkpi_80211.h"
#include "lkpi_up.h"

#define UP_FC_TYPE(fc)		(((fc) >> 2) & 0x3)
#define UP_FC_SUBTYPE(fc)	(((fc) >> 4) & 0xf)
#define UP_FC_ORDER		0x8000
#define UP_TYPE_MGMT		0
#define UP_MGMT_HDR		24
#define UP_HTC_LEN		4
#define UP_A1_OFF		4
#define UP_A3_OFF		16

#define UP_DATA_FC0		0x08

#define UP_DATA_FC0_QOS		0x88
#define UP_DATA_TODS		0x01
#define UP_DATA_FROMDS		0x02
#define UP_QOS_CTL_LEN		2
#define UP_A4_LEN		6
#define UP_LLC_LEN		8

#define UP_IP_HDR		20
#define UP_UDP_HDR		8
#define UP_IP_DST_OFF		16

#define UP_CAP_ESS		0x0001
#define UP_CAP_PRIVACY		0x0010
#define UP_CAP_SHORT_PREAMBLE	0x0020
#define UP_CAP_SHORT_SLOT_TIME	0x0400

#define UP_RSN_OUI_0		0x00
#define UP_RSN_OUI_1		0x0f
#define UP_RSN_OUI_2		0xac
#define UP_CIPHER_CCMP128	4
#define UP_AKM_PSK		2

struct ieee80211_hw *lkpi_up_hw(void);

int lkpi_up_mlme_auth_frame(uint8_t *buf, unsigned int len, const uint8_t *sa, const uint8_t *bssid,
    unsigned int alg, unsigned int seq, unsigned int status);

int lkpi_up_mlme_rsn_ie(uint8_t *buf, unsigned int len, unsigned int group, unsigned int pairwise, unsigned int akm,
    unsigned int rsn_cap);

int lkpi_up_mlme_assoc_frame(uint8_t *buf, unsigned int len, const uint8_t *sa, const uint8_t *bssid,
    unsigned int capab, unsigned int listen_int, const uint8_t *ssid, unsigned int ssid_len,
    const struct ieee80211_supported_band *sband, const uint8_t *rsn, unsigned int rsn_len,
    const struct ieee80211_sta_ht_cap *ht);

int lkpi_up_mlme_rx(const uint8_t *d, unsigned int len, uint16_t fc);
void lkpi_up_mlme_tx_status(bool acked);

void lkpi_up_mlme_tx_counts(unsigned long *ok, unsigned long *fail);
void lkpi_up_mlme_reset(void);
int lkpi_up_mlme_join(struct ieee80211_hw *hw, struct ieee80211_vif *vif, const struct lkpi_up_join_opts *o,
    struct lkpi_up_join_result *j);

void lkpi_up_mlme_listen(const uint8_t *ourmac, const uint8_t *bssid, int on);
void lkpi_up_mlme_get(struct lkpi_up_join_result *j);

int lkpi_up_mlme_conf_tx(struct ieee80211_hw *hw, struct ieee80211_vif *vif, int qos);

int lkpi_up_mlme_wmm(const uint8_t *ie, unsigned len,
    struct ieee80211_tx_queue_params out[IEEE80211_NUM_ACS]);
int lkpi_up_mlme_edca(unsigned ac, int qos, unsigned *cw_min, unsigned *cw_max, unsigned *txop, unsigned *aifs);

int lkpi_up_hexkey(const unsigned char *hex, unsigned len, uint8_t *out, unsigned outlen);
int lkpi_up_wpa_prf(const uint8_t *key, unsigned keylen, const char *label, const uint8_t *data, unsigned datalen,
    uint8_t *out, unsigned outlen);
int lkpi_up_wpa_ptk(const uint8_t *pmk, const uint8_t *aa, const uint8_t *spa, const uint8_t *anonce,
    const uint8_t *snonce, uint8_t *ptk);
int lkpi_up_wpa_key_frame(uint8_t *buf, unsigned len, unsigned key_info, unsigned key_len, const uint8_t *replay,
    const uint8_t *nonce, const uint8_t *keydata, unsigned keydata_len);

int lkpi_up_wpa_key_mic(uint8_t *frame, unsigned len, const uint8_t *kck, uint8_t *mic_out);
int lkpi_up_wpa_data_frame(uint8_t *buf, unsigned len, const uint8_t *sa, const uint8_t *bssid, const uint8_t *body,
    unsigned body_len, int qos);

int lkpi_up_wpa_eapol_offset(const uint8_t *d, unsigned len, uint16_t fc);
int lkpi_up_wpa_gtk_kde(const uint8_t *kd, unsigned len, uint8_t *gtk, unsigned *gtk_len, int *key_id, int *tx);

int lkpi_up_wpa_rx(const uint8_t *d, unsigned len, uint16_t fc);

void lkpi_up_ccmp_reset(void);
int lkpi_up_ccmp_retire_group(unsigned);
int lkpi_up_ccmp_begin(const uint8_t *local, const uint8_t *ap);
int lkpi_up_ccmp_key_ready(unsigned id, int pairwise, const uint8_t *rsc);
int lkpi_up_ccmp_rx(struct sk_buff *skb);
void lkpi_up_wpa_listen(const unsigned char *ourmac, const unsigned char *bssid, int on);
void lkpi_up_wpa_reset(void);

int lkpi_up_wpa_keys_release(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    int *released);
int lkpi_up_wpa_run(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_join_opts *o, struct lkpi_up_join_result *j, struct linuxkpi_ieee80211_channel *chan);

void lkpi_up_data_counts(unsigned long *rx, unsigned long *decrypted);

struct ieee80211_key_conf *lkpi_up_wpa_ptk_conf(void);

unsigned lkpi_up_data_hdrlen(uint16_t fc);
int lkpi_up_qos_tx(const struct ieee80211_sta *sta);
void lkpi_up_qos_set_override(int v);
int lkpi_up_data_frame(uint8_t *buf, unsigned len, const uint8_t *da, const uint8_t *sa, const uint8_t *bssid,
    unsigned etype, const uint8_t *body, unsigned body_len, int qos);

int lkpi_up_decap(const uint8_t *d, unsigned len, uint16_t fc, uint8_t *da, uint8_t *sa, unsigned *etype);
int lkpi_up_dhcp_build(uint8_t *buf, unsigned cap, const uint8_t *mac, uint32_t xid, unsigned msgtype,
    uint32_t server, uint32_t requested);

int lkpi_up_dhcp_parse(const uint8_t *p, unsigned len, const uint8_t *mac, uint32_t xid, struct lkpi_up_dhcp *out);
int lkpi_up_ip_rx(const uint8_t *d, unsigned len, uint16_t fc, int decrypted);

int lkpi_up_data_tx(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    struct linuxkpi_ieee80211_channel *chan, const uint8_t *bssid, const uint8_t *da, unsigned etype,
    const uint8_t *body, unsigned body_len);
void lkpi_up_ip_counts(unsigned long *taken, unsigned long *other, unsigned long *dropped);
void lkpi_up_ip_listen(const unsigned char *ourmac, const unsigned char *bssid, int on);
void lkpi_up_ip_reset(void);
int lkpi_up_ip_run(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_join_opts *o, struct lkpi_up_join_result *j, struct linuxkpi_ieee80211_channel *chan);

#define UP_EID_HT_CAP		45
#define UP_HT_IE_LEN		(2 + UP_HT_CAP_LEN)
#define UP_HT_PARAM_FACTOR	0x03
#define UP_HT_PARAM_DENSITY	0x1c
#define UP_HT_PARAM_DENSITY_S	2
#define UP_HT_MCS32_BYTE	4
#define UP_HT_MCS32_BIT		0x01

int lkpi_up_mlme_ht_ie(uint8_t *buf, unsigned int len, const struct ieee80211_sta_ht_cap *ht);

int lkpi_up_mlme_ht_negotiate(const struct ieee80211_supported_band *sband, const uint8_t *ap, unsigned int ap_len,
    struct ieee80211_link_sta *ls);

#define UP_ARP_LEN		28
#define UP_ARP_REQUEST		1
#define UP_ARP_REPLY		2
#define UP_ARP_TRIES		3

int lkpi_up_arp_frame(uint8_t *buf, unsigned cap, unsigned op, const uint8_t *sha, uint32_t spa, const uint8_t *tha,
    uint32_t tpa);
int lkpi_up_arp_parse(const uint8_t *p, unsigned len, unsigned *op, uint8_t *sha, uint32_t *spa, uint8_t *tha,
    uint32_t *tpa);

int lkpi_up_netif_rx(const uint8_t *d, unsigned len, uint16_t fc, int decrypted);

struct linuxkpi_ieee80211_channel *lkpi_up_find_channel(struct ieee80211_hw *hw, int ch);

int lkpi_up_awdl_start(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_l2_ops *l2, struct linuxkpi_ieee80211_channel *home);
void lkpi_up_awdl_pump(void);
int lkpi_up_ba_rx(const uint8_t *d, unsigned int len, uint16_t fc);
void lkpi_up_ba_service(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    struct linuxkpi_ieee80211_channel *chan, const uint8_t *bssid);
int lkpi_up_awdl_rx(const uint8_t *d, unsigned len, int signal, uint64_t mactime, int channel);
void lkpi_up_awdl_stop(void);
void lkpi_up_netif_listen(const unsigned char *ourmac, const unsigned char *bssid, unsigned ourip, int on);
int lkpi_up_l2_run(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_join_opts *o, struct lkpi_up_join_result *j, struct linuxkpi_ieee80211_channel *chan);
void lkpi_up_netif_reset(void);
void lkpi_up_netif_counts(unsigned long *taken, unsigned long *other, unsigned long *dropped);
int lkpi_up_netif_run(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_join_opts *o, struct lkpi_up_join_result *j, struct linuxkpi_ieee80211_channel *chan);

int lkpi_up_mlme_disconnected(void);
int lkpi_up_wpa_maintain(struct ieee80211_hw *, struct ieee80211_vif *, struct ieee80211_sta *,
    const struct lkpi_up_join_opts *, struct lkpi_up_join_result *, struct linuxkpi_ieee80211_channel *);
int lkpi_up_dhcp_renew_build(uint8_t *, unsigned, const uint8_t *, uint32_t, uint32_t, uint32_t);
int lkpi_up_dhcp_maint_start(const struct lkpi_up_join_result *);
int lkpi_up_dhcp_maint_poll(const uint8_t *, uint8_t *, unsigned, struct lkpi_up_join_result *);
void lkpi_up_dhcp_maint_sent(struct lkpi_up_join_result *);
void lkpi_up_dhcp_maint_stop(void);

struct ieee80211_scan_request *lkpi_up_scan_req(struct ieee80211_hw *hw, const struct lkpi_up_opts *o, int *err);

int lkpi_up_listen_only(const struct ieee80211_scan_request *req);

#endif
