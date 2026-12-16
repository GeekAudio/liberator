/*
 * lkpi_80211_work.c
 * RTW89 for macOS
 *
 * Wiphy work, wiphy delayed work, and the two ieee80211_queue_*work entry points.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_80211.h"

static bool
lkpi_wwk_usable(struct wiphy_work *wwk, const char *fn)
{
	if (wwk == NULL) {
		printk(KERN_ERR "lkpi80211: %s: NULL wiphy_work\n", fn);
		return false;
	}
	if (wwk->entry.next == NULL || wwk->entry.prev == NULL) {
		printk(KERN_ERR "lkpi80211: %s: wiphy_work %p was never wiphy_work_init()ed "
		    "(entry.next=%p prev=%p) — refusing to queue it\n",
		    fn, wwk, wwk->entry.next, wwk->entry.prev);
		return false;
	}
	if (wwk->fn == NULL) {
		printk(KERN_ERR "lkpi80211: %s: wiphy_work %p has no function\n", fn, wwk);
		return false;
	}
	return true;
}

void
lkpi80211_wwk_runner(struct work_struct *w)
{
	struct lkpi_hw *lhw = container_of(w, struct lkpi_hw, wwk_runner);
	struct wiphy *wiphy = lhw->wiphy;

	for (;;) {
		struct wiphy_work *wwk;

		spin_lock(&lhw->wwk_lock);
		if (list_empty(&lhw->wwk_list)) {
			lhw->wwk_current = NULL;
			spin_unlock(&lhw->wwk_lock);
			return;
		}
		wwk = list_first_entry(&lhw->wwk_list, struct wiphy_work, entry);
		list_del_init(&wwk->entry);
		lhw->wwk_current = wwk;
		spin_unlock(&lhw->wwk_lock);

		mutex_lock(&wiphy->mtx);
		wwk->fn(wiphy, wwk);
		mutex_unlock(&wiphy->mtx);

		spin_lock(&lhw->wwk_lock);
		lhw->wwk_current = NULL;
		spin_unlock(&lhw->wwk_lock);
		lkpi80211_stats.wwk_run++;
	}
}

void
lkpi80211_wwk_drain(struct lkpi_hw *lhw)
{
	struct wiphy_work *wwk, *tmp;
	unsigned long dropped = 0;

	spin_lock(&lhw->wwk_lock);
	list_for_each_entry_safe(wwk, tmp, &lhw->wwk_list, entry) {
		list_del_init(&wwk->entry);
		dropped++;
	}
	spin_unlock(&lhw->wwk_lock);

	cancel_work_sync(&lhw->wwk_runner);
	if (dropped > 0) {
		lkpi80211_stats.wwk_cancelled += dropped;
		printk(KERN_INFO "lkpi80211: wwk_drain: dropped %lu queued wiphy work item(s)\n", dropped);
	}
}

void
linuxkpi_wiphy_work_queue(struct wiphy *wiphy, struct wiphy_work *wwk)
{
	struct lkpi_hw *lhw;
	bool queued = false;

	if (wiphy == NULL || !lkpi_wwk_usable(wwk, __func__))
		return;
	lhw = wiphy_priv(wiphy);

	spin_lock(&lhw->wwk_lock);

	if (list_empty(&wwk->entry)) {
		list_add_tail(&wwk->entry, &lhw->wwk_list);
		queued = true;
	}
	spin_unlock(&lhw->wwk_lock);

	if (queued) {
		lkpi80211_stats.wwk_queued++;
		queue_work(lhw->wq, &lhw->wwk_runner);
	}
}

void
linuxkpi_wiphy_work_cancel(struct wiphy *wiphy, struct wiphy_work *wwk)
{
	struct lkpi_hw *lhw;

	if (wiphy == NULL || wwk == NULL || wwk->entry.next == NULL)
		return;
	lhw = wiphy_priv(wiphy);

	spin_lock(&lhw->wwk_lock);
	if (!list_empty(&wwk->entry)) {
		list_del_init(&wwk->entry);
		lkpi80211_stats.wwk_cancelled++;
	}
	spin_unlock(&lhw->wwk_lock);
}

void
lkpi_wiphy_delayed_work_timer(struct timer_list *t)
{
	struct wiphy_delayed_work *wdwk = from_timer(wdwk, t, timer);

	lkpi80211_stats.dwk_fired++;

	if (wdwk->wiphy == NULL) {
		printk(KERN_ERR "lkpi80211: delayed_work_timer: wiphy_delayed_work %p fired with no wiphy\n", wdwk);
		return;
	}
	linuxkpi_wiphy_work_queue(wdwk->wiphy, &wdwk->work);
}

void
linuxkpi_wiphy_delayed_work_queue(struct wiphy *wiphy, struct wiphy_delayed_work *wdwk, unsigned long delay)
{
	if (wiphy == NULL || wdwk == NULL)
		return;
	wdwk->wiphy = wiphy;

	if (delay == 0) {
		linuxkpi_wiphy_work_queue(wiphy, &wdwk->work);
		return;
	}
	lkpi80211_stats.dwk_armed++;
	mod_timer(&wdwk->timer, jiffies + delay);
}

void
linuxkpi_wiphy_delayed_work_cancel(struct wiphy *wiphy, struct wiphy_delayed_work *wdwk)
{
	if (wiphy == NULL || wdwk == NULL)
		return;
	timer_delete_sync(&wdwk->timer);
	lkpi80211_stats.dwk_cancelled++;
	linuxkpi_wiphy_work_cancel(wiphy, &wdwk->work);
}

void
linuxkpi_wiphy_delayed_work_flush(struct wiphy *wiphy, struct wiphy_delayed_work *wdwk)
{
	struct lkpi_hw *lhw;
	struct wiphy_work *wwk;
	bool got = false, held;

	if (wiphy == NULL || wdwk == NULL)
		return;
	lhw = wiphy_priv(wiphy);
	wwk = &wdwk->work;

	timer_delete_sync(&wdwk->timer);

	spin_lock(&lhw->wwk_lock);
	if (wwk->entry.next != NULL && !list_empty(&wwk->entry)) {
		list_del_init(&wwk->entry);
		got = true;
	}
	spin_unlock(&lhw->wwk_lock);

	held = lkpi_lock_held(&wiphy->mtx.l);

	if (got && wwk->fn != NULL) {
		if (!held)
			mutex_lock(&wiphy->mtx);
		wwk->fn(wiphy, wwk);
		if (!held)
			mutex_unlock(&wiphy->mtx);
		lkpi80211_stats.wwk_run++;
		return;
	}

	if (!held)
		flush_work(&lhw->wwk_runner);
}

void
linuxkpi_ieee80211_queue_work(struct ieee80211_hw *hw, struct work_struct *w)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);

	queue_work(lhw->wq, w);
}

void
linuxkpi_ieee80211_queue_delayed_work(struct ieee80211_hw *hw, struct delayed_work *dw, int delay)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);

	if (delay < 0) {
		printk(KERN_WARNING "lkpi80211: queue_delayed_work: negative delay %d, queueing immediately\n", delay);
		delay = 0;
	}
	queue_delayed_work(lhw->wq, dw, (unsigned long)delay);
}
