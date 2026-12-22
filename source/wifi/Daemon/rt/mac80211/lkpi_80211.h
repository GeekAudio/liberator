/*
 * lkpi_80211.h
 * RTW89 for macOS
 *
 * Private interface of the userspace mac80211/cfg80211 layer that rtw89 links against.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_80211_H
#define LKPI_80211_H

#include <lkpi/lkpi.h>
#include <linux/ieee80211.h>
#include <net/cfg80211.h>
#include <net/mac80211.h>

struct lkpi80211_upper {
	const char	*name;
	int	(*ifattach)(struct ieee80211_hw *hw);
	void	(*iffree)(struct ieee80211_hw *hw);
	void	(*unregister)(struct ieee80211_hw *hw);

	void	(*rx)(struct ieee80211_hw *hw, struct sk_buff *skb, struct ieee80211_sta *sta);

	void	(*tx_status)(struct ieee80211_hw *hw, struct sk_buff *skb, bool acked);
	void	(*scan_completed)(struct ieee80211_hw *hw, struct cfg80211_scan_info *info);
	void	(*beacon_loss)(struct ieee80211_vif *vif);
	void	(*connection_loss)(struct ieee80211_vif *vif);
	void	(*restart_hw)(struct ieee80211_hw *hw);
	int	(*start_tx_ba_session)(struct ieee80211_sta *sta, uint8_t tid, int timeout);
};
int lkpi80211_register_upper(const struct lkpi80211_upper *u);
const struct lkpi80211_upper *lkpi80211_upper(void);

void lkpi80211_nosink(const char *fn, unsigned long *n, const char *what);
#define LKPI80211_NOSINK(what) do {					\
	static unsigned long _lkpi_nosink_n;				\
	lkpi80211_nosink(__func__, &_lkpi_nosink_n, (what));		\
} while (0)

struct lkpi80211_stats {
	unsigned long	nosink;
	unsigned long	rx_to_upper, rx_dropped_nosink;

	unsigned long	rx_fcs_stripped, rx_dropped_crc, rx_dropped_short, rx_dropped_ctl, rx_dropped_radiotap;
	unsigned long	txstat_to_upper, txstat_dropped_nosink;
	unsigned long	txstat_ext_no_skb, bar_sent;
	unsigned long	txskb_freed;
	unsigned long	wwk_queued, wwk_run, wwk_cancelled;
	unsigned long	dwk_armed, dwk_fired, dwk_cancelled;
	unsigned long	txq_scheduled, txq_served, txq_dequeued, txq_dequeued_empty;
	unsigned long	queues_stopped, queues_woken;
	unsigned long	get_tid_nonqos;
	unsigned long	bitrate_unknown;
	unsigned long	frame_no_bssid;
};
extern struct lkpi80211_stats lkpi80211_stats;

struct lkpi_vif {
	struct list_head	entry;
	struct list_head	keys;
	struct lkpi_hw		*lhw;

	bool			active;
	/* before vif: ieee80211_vif ends in the driver's private area, so nothing may follow it */
	struct wireless_dev	wdev;
	struct ieee80211_vif	vif;
};

struct lkpi_sta {
	struct list_head	entry;
	struct list_head	keys;
	struct lkpi_hw		*lhw;
	struct ieee80211_vif	*vif;
	struct ieee80211_sta	sta;
};

struct lkpi_chanctx {
	struct lkpi_hw			*lhw;
	struct ieee80211_chanctx_conf	conf;
};

struct lkpi_txq {
	struct list_head	sched;

	spinlock_t		lock;
	struct sk_buff_head	q;
	unsigned long		bytes;

	unsigned long		round;
	bool			on_sched;
	struct ieee80211_txq	txq;
};

struct lkpi_key {
	struct list_head		entry;
	struct ieee80211_sta		*sta;
	struct ieee80211_key_conf	*conf;
};

#define LKPI_AC_N	IEEE80211_NUM_ACS

struct lkpi_hw {

	struct ieee80211_hw		hw;
	struct wiphy			*wiphy;
	const struct ieee80211_ops	*ops;
	struct device			*dev;

	bool				registered;
	bool				attached;

	struct list_head		vifs;
	struct list_head		stas;
	spinlock_t			obj_lock;

	unsigned long			queue_stopped;

	struct list_head		txq_sched[LKPI_AC_N];
	spinlock_t			txq_lock[LKPI_AC_N];
	unsigned long			txq_round[LKPI_AC_N];

	struct workqueue_struct		*wq;

	struct list_head		wwk_list;
	spinlock_t			wwk_lock;
	struct work_struct		wwk_runner;
	struct wiphy_work		*wwk_current;
};
#define LKPI_Q_ALL	(~0UL)

static inline struct lkpi_hw *lkpi_hw_get(struct ieee80211_hw *hw)
{
	return container_of(hw, struct lkpi_hw, hw);
}
static inline struct lkpi_vif *lkpi_vif_get(struct ieee80211_vif *vif)
{
	return container_of(vif, struct lkpi_vif, vif);
}
static inline struct lkpi_sta *lkpi_sta_get(struct ieee80211_sta *sta)
{
	return container_of(sta, struct lkpi_sta, sta);
}
static inline struct lkpi_txq *lkpi_txq_get(struct ieee80211_txq *txq)
{
	return container_of(txq, struct lkpi_txq, txq);
}
static inline struct lkpi_chanctx *lkpi_chanctx_get(struct ieee80211_chanctx_conf *conf)
{
	return container_of(conf, struct lkpi_chanctx, conf);
}

void lkpi80211_wwk_runner(struct work_struct *w);

void lkpi80211_wwk_drain(struct lkpi_hw *lhw);

struct ieee80211_vif *lkpi80211_add_vif(struct ieee80211_hw *hw, enum nl80211_iftype type, const uint8_t *addr);

void lkpi80211_set_vif_active(struct ieee80211_vif *vif, bool active);
void lkpi80211_del_vif(struct ieee80211_vif *vif);

#define LKPI80211_DEFLINK_ID	0

struct ieee80211_sta *lkpi80211_add_sta(struct ieee80211_vif *vif, const uint8_t *addr, uint16_t aid);
void lkpi80211_del_sta(struct ieee80211_sta *sta);
struct ieee80211_txq *lkpi80211_add_txq(struct ieee80211_hw *hw, struct ieee80211_vif *vif,
    struct ieee80211_sta *sta, uint8_t tid, int ac);
void lkpi80211_del_txq(struct ieee80211_txq *txq);

void lkpi80211_unschedule_txq(struct ieee80211_hw *hw, struct ieee80211_txq *txq);

int lkpi80211_ac_from_tid(uint8_t tid);

int lkpi80211_put_srates(uint8_t *p, const uint8_t *end, const struct ieee80211_supported_band *sband, uint8_t eid);

void lkpi80211_txq_enqueue(struct ieee80211_txq *txq, struct sk_buff *skb);
int lkpi80211_del_key(struct ieee80211_vif *, struct ieee80211_sta *, struct ieee80211_key_conf *);
int lkpi80211_add_key(struct ieee80211_vif *vif, struct ieee80211_sta *sta, struct ieee80211_key_conf *conf);
void lkpi80211_del_keys(struct ieee80211_vif *vif);

bool lkpi80211_queue_stopped(struct ieee80211_hw *hw, uint16_t q);

struct ieee80211_chanctx_conf *lkpi80211_add_chanctx(struct ieee80211_hw *hw,
    struct linuxkpi_ieee80211_channel *chan, enum nl80211_chan_width width);
void lkpi80211_del_chanctx(struct ieee80211_chanctx_conf *ctx);

#define LKPI80211_PREQ_IES_MAX	256

int lkpi80211_build_preq_ies(struct ieee80211_hw *hw, struct ieee80211_scan_ies *ies, uint8_t *buf, size_t len,
    unsigned bands_used);

#endif
