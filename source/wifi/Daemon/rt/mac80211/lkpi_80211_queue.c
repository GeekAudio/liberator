/*
 * lkpi_80211_queue.c
 * RTW89 for macOS
 *
 * Hw queue stop/wake, and the five TXQ entry points.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_80211.h"

void
linuxkpi_ieee80211_stop_queues(struct ieee80211_hw *hw)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);

	lhw->queue_stopped = LKPI_Q_ALL;
	lkpi80211_stats.queues_stopped++;
}

void
linuxkpi_ieee80211_wake_queues(struct ieee80211_hw *hw)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);

	lhw->queue_stopped = 0;
	lkpi80211_stats.queues_woken++;
}

bool
lkpi80211_queue_stopped(struct ieee80211_hw *hw, uint16_t q)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);

	if (q >= sizeof(lhw->queue_stopped) * 8)
		return lhw->queue_stopped != 0;
	return (lhw->queue_stopped & (1UL << q)) != 0;
}

static bool
lkpi_ac_ok(int ac, const char *fn)
{
	if (ac < 0 || ac >= LKPI_AC_N) {
		printk(KERN_ERR "lkpi80211: %s: access category %d out of range (0..%d)\n", fn, ac, LKPI_AC_N - 1);
		return false;
	}
	return true;
}

void
linuxkpi_ieee80211_txq_schedule_start(struct ieee80211_hw *hw, uint8_t ac)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);

	if (!lkpi_ac_ok(ac, __func__))
		return;
	spin_lock(&lhw->txq_lock[ac]);
	lhw->txq_round[ac]++;
	spin_unlock(&lhw->txq_lock[ac]);
}

struct ieee80211_txq *
linuxkpi_ieee80211_next_txq(struct ieee80211_hw *hw, uint8_t ac)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);
	struct lkpi_txq *ltxq;
	struct ieee80211_txq *ret = NULL;

	if (!lkpi_ac_ok(ac, __func__))
		return NULL;

	spin_lock(&lhw->txq_lock[ac]);
	if (!list_empty(&lhw->txq_sched[ac])) {
		ltxq = list_first_entry(&lhw->txq_sched[ac], struct lkpi_txq, sched);

		if (ltxq->round != lhw->txq_round[ac]) {
			list_del_init(&ltxq->sched);
			ltxq->on_sched = false;
			ltxq->round = lhw->txq_round[ac];
			ret = &ltxq->txq;
			lkpi80211_stats.txq_served++;
		}
	}
	spin_unlock(&lhw->txq_lock[ac]);
	return ret;
}

void
linuxkpi_ieee80211_schedule_txq(struct ieee80211_hw *hw, struct ieee80211_txq *txq, bool withoutpkts)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);
	struct lkpi_txq *ltxq;
	int ac;
	bool empty;

	if (txq == NULL)
		return;
	ltxq = lkpi_txq_get(txq);
	ac = txq->ac;
	if (!lkpi_ac_ok(ac, __func__))
		return;

	spin_lock(&ltxq->lock);
	empty = skb_queue_len(&ltxq->q) == 0;
	spin_unlock(&ltxq->lock);

	if (empty && !withoutpkts)
		return;

	spin_lock(&lhw->txq_lock[ac]);
	if (!ltxq->on_sched) {
		list_add_tail(&ltxq->sched, &lhw->txq_sched[ac]);
		ltxq->on_sched = true;
		lkpi80211_stats.txq_scheduled++;
	}
	spin_unlock(&lhw->txq_lock[ac]);
}

struct sk_buff *
linuxkpi_ieee80211_tx_dequeue(struct ieee80211_hw *hw, struct ieee80211_txq *txq)
{
	struct lkpi_txq *ltxq;
	struct sk_buff *skb;

	(void)hw;
	if (txq == NULL)
		return NULL;
	ltxq = lkpi_txq_get(txq);

	spin_lock(&ltxq->lock);
	skb = __skb_dequeue(&ltxq->q);
	if (skb != NULL) {
		if (ltxq->bytes >= skb->len)
			ltxq->bytes -= skb->len;
		else
			ltxq->bytes = 0;
	}
	spin_unlock(&ltxq->lock);

	if (skb == NULL)
		lkpi80211_stats.txq_dequeued_empty++;
	else
		lkpi80211_stats.txq_dequeued++;
	return skb;
}

void
linuxkpi_ieee80211_txq_get_depth(struct ieee80211_txq *txq, unsigned long *frame_cnt, unsigned long *byte_cnt)
{
	struct lkpi_txq *ltxq;

	if (txq == NULL) {
		if (frame_cnt != NULL)
			*frame_cnt = 0;
		if (byte_cnt != NULL)
			*byte_cnt = 0;
		return;
	}
	ltxq = lkpi_txq_get(txq);

	spin_lock(&ltxq->lock);
	if (frame_cnt != NULL)
		*frame_cnt = skb_queue_len(&ltxq->q);
	if (byte_cnt != NULL)
		*byte_cnt = ltxq->bytes;
	spin_unlock(&ltxq->lock);
}

static const int lkpi_1d_to_ac[8] = {
	IEEE80211_AC_BE, IEEE80211_AC_BK, IEEE80211_AC_BK, IEEE80211_AC_BE,
	IEEE80211_AC_VI, IEEE80211_AC_VI, IEEE80211_AC_VO, IEEE80211_AC_VO,
};

int
lkpi80211_ac_from_tid(uint8_t tid)
{
	return lkpi_1d_to_ac[tid & 7];
}

void
lkpi80211_unschedule_txq(struct ieee80211_hw *hw, struct ieee80211_txq *txq)
{
	struct lkpi_hw *lhw;
	struct lkpi_txq *ltxq;
	int ac;

	if (hw == NULL || txq == NULL)
		return;
	lhw = lkpi_hw_get(hw);
	ltxq = lkpi_txq_get(txq);
	ac = txq->ac;
	if (!lkpi_ac_ok(ac, __func__))
		return;

	spin_lock(&lhw->txq_lock[ac]);
	if (ltxq->on_sched) {
		list_del_init(&ltxq->sched);
		ltxq->on_sched = false;
	}
	spin_unlock(&lhw->txq_lock[ac]);
}

struct ieee80211_txq *
lkpi80211_add_txq(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    uint8_t tid, int ac)
{
	struct lkpi_txq *ltxq;

	if (!lkpi_ac_ok(ac, __func__))
		return NULL;

	ltxq = kzalloc(sizeof(*ltxq) + hw->txq_data_size, GFP_KERNEL);
	if (ltxq == NULL)
		return NULL;

	INIT_LIST_HEAD(&ltxq->sched);
	spin_lock_init(&ltxq->lock);

	__skb_queue_head_init(&ltxq->q);
	ltxq->txq.vif = vif;
	ltxq->txq.sta = sta;
	ltxq->txq.tid = tid;
	ltxq->txq.ac = ac;
	return &ltxq->txq;
}

void
lkpi80211_del_txq(struct ieee80211_txq *txq)
{
	struct lkpi_txq *ltxq;
	struct sk_buff *skb;

	if (txq == NULL)
		return;
	ltxq = lkpi_txq_get(txq);

	if (ltxq->on_sched)
		printk(KERN_ERR "lkpi80211: del_txq: txq %p is still on a scheduling list\n", txq);

	spin_lock(&ltxq->lock);
	while ((skb = __skb_dequeue(&ltxq->q)) != NULL)
		consume_skb(skb);
	ltxq->bytes = 0;
	spin_unlock(&ltxq->lock);

	lkpi_lock_destroy(&ltxq->lock.l);
	kfree(ltxq);
}

void
lkpi80211_txq_enqueue(struct ieee80211_txq *txq, struct sk_buff *skb)
{
	struct lkpi_txq *ltxq;

	if (txq == NULL || skb == NULL) {
		if (skb != NULL)
			consume_skb(skb);
		return;
	}
	ltxq = lkpi_txq_get(txq);

	spin_lock(&ltxq->lock);
	__skb_queue_tail(&ltxq->q, skb);
	ltxq->bytes += skb->len;
	spin_unlock(&ltxq->lock);
}
