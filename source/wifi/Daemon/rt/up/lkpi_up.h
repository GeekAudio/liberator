/*
 * lkpi_up.h
 * RTW89 for macOS
 *
 * The station layer above mac80211 that lets rtw89 scan, join and pass traffic.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_UP_H
#define LKPI_UP_H

#define UP_HT_CAP_LEN		26
#define LKPI_UP_SSID_MAX	32
#define LKPI_UP_BSS_MAX		128
#define LKPI_UP_RSN_MAX		64

struct lkpi_up_sec {
	int		privacy;
	int		has_rsn;
	int		rsn_malformed;
	int		has_wpa1;
	unsigned	akm;
	unsigned	pairwise;
	int		group;
	int		has_group_mgmt;
	int		group_mgmt;
	int		akm_other, cipher_other;
	unsigned	rsn_cap;
	int		mfpc, mfpr;
	unsigned char	rsn[LKPI_UP_RSN_MAX];
	int		rsn_len;
	int		rsn_len_full;
};

struct rtwl_awdl_af;
struct rtwl_awdl_msg;

/*
 * The kernel side of the link. The four AWDL entries carry awdl0's traffic and state to and from RTW89Legacy; they
 * are optional, and when any is absent AWDL is simply not served and the infrastructure link is untouched.
 */
struct lkpi_up_l2_ops {
	void *ctx;
	void (*link_up)(void *ctx, const unsigned char *bssid, int channel, int freq);
	int  (*tx_pop)(void *ctx, unsigned char *frame, unsigned cap);
	int  (*rx_push)(void *ctx, const unsigned char *frame, unsigned len);
	int  (*awdl_pop)(void *ctx, struct rtwl_awdl_msg *msg);
	int  (*awdl_tx_pop)(void *ctx, unsigned char *frame, unsigned cap);
	int  (*awdl_rx_af)(void *ctx, const struct rtwl_awdl_af *af);
	int  (*awdl_rx_data)(void *ctx, const unsigned char *eth, unsigned len);
	int  (*awdl_event)(void *ctx, unsigned int msg, const void *data, unsigned len);
};

struct lkpi_up_bss {
	unsigned char	bssid[6];
	unsigned char	ssid[LKPI_UP_SSID_MAX];
	unsigned char	ssid_len;
	unsigned char	hidden;
	unsigned char	heard_beacon;
	unsigned char	heard_probe_resp;
	int		ds_channel;

	unsigned	beacon_int;
	int		dtim_period;

	unsigned char	has_ht_cap;
	unsigned char	ht_cap[UP_HT_CAP_LEN];
	unsigned char	has_vht_cap, vht_cap[12];	/* VHT Capabilities body (IE 191) */
	unsigned char	has_vht_op, vht_op[5];	/* VHT Operation body (IE 192): width, seg0, seg1, basic MCS */
	int		ie_channel;
	int		ie_src;
	int		freq;
	int		rx_freq;
	int		best_signal;
	int		has_signal;
	unsigned long	seen;
	struct lkpi_up_sec sec;
};

struct lkpi_up_stats {
	unsigned long	rx;
	unsigned long	beacons, probe_resps;
	unsigned long	other_mgmt, not_mgmt;
	unsigned long	awdl;		/* frames the AWDL engine took, so the buckets still add up to rx */
	unsigned long	mlme_mgmt;
	unsigned long	fcs_bad;
	unsigned long	malformed;
	unsigned long	overflow;

	unsigned long	no_signal_val;
	unsigned long	rssi_floor;
	unsigned long	freq_corrected;
	unsigned long	no_ie_channel;
	unsigned long	tx_status;

	unsigned long	eapol;
	unsigned long	data;
	unsigned long	protected_drops;
	unsigned long	ccmp_replays;
	unsigned long	data_decrypted;
	unsigned long	dhcp;
	unsigned long	arp;
	unsigned long	netif;
	unsigned long	restart_hw;
	int		scan_done;
	int		scan_aborted;
};

enum { LKPI_UP_SCAN_NOT_RUN = 0, LKPI_UP_SCAN_DONE, LKPI_UP_SCAN_ABORTED, LKPI_UP_SCAN_TIMEOUT, LKPI_UP_SCAN_NO_OFFLOAD };

struct lkpi_up_opts {
	int		active;
	unsigned	bands;
	unsigned	timeout_ms;
	/* Centre frequency (MHz) of the one channel the join scan visits; 0 = every channel. The system's join request
	 * names the network it picked and the system gives a join about 2.5 s; a scan of every channel took 2.1 s of it. */
	unsigned	scan_freq;

	int		join;
	unsigned char	join_ssid[LKPI_UP_SSID_MAX];
	int		join_ssid_len;
	unsigned	join_timeout_ms;
	unsigned	join_tries;
	int		assoc;
	int		ht;

	int		qos;

	int		wpa;
	unsigned char	psk[64];
	int		psk_len;

	int		dhcp;

	int		netif;
	unsigned	netif_ms;
	unsigned	netif_ping;
	int		service;
	int		internet;
	const struct lkpi_up_l2_ops *l2;
	/* The address the station uses on the air. All zero means the chip's own (permanent) address. The system
	 * can ask for another one (a private address); the interface is created with it, so every frame the
	 * driver builds and every filter it programs follows. */
	unsigned char	sta_addr[6];
};

enum { LKPI_UP_JOIN_NOT_RUN = 0, LKPI_UP_JOIN_NO_TARGET, LKPI_UP_JOIN_CHANCTX, LKPI_UP_JOIN_TUNED,
	LKPI_UP_JOIN_BSSID, LKPI_UP_JOIN_STA, LKPI_UP_JOIN_SENT, LKPI_UP_JOIN_AUTH_RESP,
	LKPI_UP_JOIN_AUTHED, LKPI_UP_JOIN_ASSOC_SENT, LKPI_UP_JOIN_ASSOCIATED,

	LKPI_UP_JOIN_WPA_WAIT, LKPI_UP_JOIN_WPA_M2, LKPI_UP_JOIN_WPA_M4, LKPI_UP_JOIN_WPA_PTK,
	LKPI_UP_JOIN_PROTECTED,

	LKPI_UP_JOIN_DHCP_SENT, LKPI_UP_JOIN_OFFERED, LKPI_UP_JOIN_LEASED,

	LKPI_UP_JOIN_NETIF, LKPI_UP_JOIN_GATEWAY, LKPI_UP_JOIN_CARRYING };
#define LKPI_UP_JOIN_LAST	LKPI_UP_JOIN_CARRYING

#define	LKPI_UP_HT_FROM_ASSOC	1
#define	LKPI_UP_HT_FROM_BEACON	2

struct lkpi_up_join_opts {
	unsigned char	bssid[6];
	int		channel;
	unsigned	beacon_int;
	int		dtim_period;
	unsigned	basic_rates;
	unsigned	timeout_ms;
	unsigned	tries;

	int		assoc;
	unsigned char	ssid[LKPI_UP_SSID_MAX];
	int		ssid_len;
	int		privacy;
	unsigned	group_cipher;
	unsigned	pairwise_cipher;
	unsigned	akm;

	int		ht;

	int		qos;
	int		ap_has_ht;
	unsigned char	ap_ht_cap[UP_HT_CAP_LEN];
	int		ap_has_vht, ap_has_vht_op;
	unsigned char	ap_vht_cap[12], ap_vht_op[5];
	int		wpa;
	unsigned char	psk[64];
	int		psk_len;
	int		dhcp;
	int		netif;
	unsigned	netif_ms;
	unsigned	netif_ping;
	int		service;
	int		internet;
	const struct lkpi_up_l2_ops *l2;
};

struct lkpi_up_dhcp {
	int		msgtype;
	unsigned	ip;
	unsigned	siaddr;
	unsigned	server, mask, router, dns, lease, t1, t2;
	int		has_server, has_mask, has_router, has_dns, has_lease, has_t1, has_t2;
};

struct lkpi_up_join_result {
	unsigned long long lease_started_ms;
	unsigned long long service_ms;
	unsigned renew_tx, renew_ack, renew_bad, group_rekeys, key_retries, key_drops;
	int service_ready, service_stopped, service_reason;
	int		stage;
	unsigned char	bssid[6];
	int		channel, tuned_freq;

	unsigned	beacon_int;
	int		dtim_period;
	int		chanctx_rc, assign_rc, sta_state_rc, tx_rc;
	int		auth_tx;
	int		auth_rx;
	int		auth_alg, auth_seq, auth_status;
	int		assoc_rx, assoc_status, aid;
	int		deauth_rx, deauth_reason;

	int		not_ours;
	int		other_mlme;
	unsigned long	tx_status_ok, tx_status_fail;
	unsigned long	wait_ms;

	int		assoc_tx;
	int		assoc_len;
	int		assoc_rc;
	int		sta_auth_rc;
	int		sta_assoc_rc;
	int		conf_tx_rc;
	unsigned long	assoc_wait_ms;

	int		wpa_rc;
	int		psk_kind;
	int		psk_len_seen;
	int		eapol_rx;
	int		eapol_other;
	int		eapol_dropped;
	int		m1_rx, m2_tx, m3_rx, m4_tx;
	int		m1_len, m2_len, m3_len, m4_len;

	unsigned char	m1_body[128], m2_body[160];
	int		m1_body_len, m2_body_len;
	unsigned char	spa[6];
	int		m1_info, m3_info;

	int		m1_again;

	int		m1_fc;
	int		m2ans_fc;

	int		qos_tx;
	int		m2_acked;
	int		m2_noack;
	int		mic_ok, mic_bad;
	int		anonce_mismatch, replay_stale, keylen_bad, unwrap_fail, info_bad, desc_bad;
	int		keydata_len;
	int		has_gtk, gtk_len, gtk_id, gtk_tx;

	int		ap_ht;
	int		ht_sent;
	int		ht_ie_len;
	int		ht_from;
	int		ht_neg_rc;
	unsigned	ht_neg_cap;
	unsigned char	ht_neg_mcs[4];
	int		ht_rx_nss, ht_bandwidth;
	int		vht_bw;		/* 80 when the link runs VHT 80 MHz, else 0 */
	int		tunes;		/* channel assignments before the AP was heard */
	unsigned	vht_center;	/* MHz */
	int		ptk_set_rc, gtk_set_rc;

	int		key_release_rc, keys_released;
	int		install_bit, secure_bit, encrypted_keydata;
	unsigned long	wpa_wait_ms;

	unsigned long	after_data_rx, after_data_dec;

	int		dhcp_rc;
	int		discover_tx, offer_rx, request_tx, ack_rx;
	int		discover_len, request_len;
	int		offer_decrypted, ack_decrypted;
	int		dhcp_taken, dhcp_other, dhcp_dropped, dhcp_malformed;
	unsigned long	dhcp_wait_ms;
	struct lkpi_up_dhcp lease;

	int		netif_rc;
    int route_prepare_rc, route_apply_rc, route_cleanup_rc;
    unsigned long net_os_reads, net_os_read_fail;
    unsigned long net_echo_requests, net_echo_replies;
	unsigned char	ifname[16];
	int		gw_resolved;
	unsigned char	gw_mac[6];
	int		net_arp_tx, net_arp_rx, net_arp_replied, net_arp_pending, net_arp_other;
	unsigned long	net_tx_pkts, net_tx_bytes, net_tx_fail;
	unsigned long	net_rx_pkts, net_rx_bytes, net_rx_fail;
	unsigned long	net_v6_dropped;
	unsigned long	net_taken, net_other, net_dropped;
	int		ping_rc;
	unsigned	ping_requested, ping_sent, ping_recvd;
	unsigned long	netif_ms;
};

struct lkpi_up_result {
	int		probe_rc, start_rc, add_if_rc, scan_rc;

	int		conf_tx_rc;
	int		scan_state;
	int		n_channels;

	int		n_listen_only;
	unsigned long	wait_ms;
	unsigned long	irq_handled, irq_spurious;
	unsigned	todo;
	unsigned long	nosink, rx_to_upper, rx_dropped_nosink;
	unsigned long	rx_fcs_stripped, rx_dropped_crc, rx_dropped_short, rx_dropped_ctl, rx_dropped_radiotap;
	unsigned char	oui[3];
	int		have_mac;
	int		stages;
	int		join_rc;
	struct lkpi_up_join_result join;
};

int lkpi_up_register(void);
void lkpi_up_reset(void);
int lkpi_up_bss_count(void);
int lkpi_up_bss_get(int i, struct lkpi_up_bss *out);
void lkpi_up_stats_get(struct lkpi_up_stats *out);
int lkpi_up_run(const struct lkpi_up_opts *o, struct lkpi_up_result *r);
/* the resident radio: open once, any number of requests, close (lkpi_up_run.c) */
int lkpi_up_res_open(struct lkpi_up_result *r);
int lkpi_up_res_request(const struct lkpi_up_opts *o, struct lkpi_up_result *r);
void lkpi_up_res_close(void);

int lkpi_up_pick_target(const unsigned char *ssid, int ssid_len, struct lkpi_up_join_opts *o);

void lkpi_up_pick_pin(const unsigned char *bssid);

unsigned lkpi_up_bssid_tag(const unsigned char *bssid);
void lkpi_up_pick_avoid(const unsigned char *oui, int tag);

/* Test control: aim the next join at this (nonexistent) station address instead of the access point's. */
extern int lkpi_up_target_override_on;
extern unsigned char lkpi_up_target_override[6];

#endif
