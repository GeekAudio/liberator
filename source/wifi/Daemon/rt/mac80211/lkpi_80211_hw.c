/*
 * lkpi_80211_hw.c
 * RTW89 for macOS
 *
 * hw/wiphy lifecycle and the registry for the station layer.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_80211.h"

struct lkpi80211_stats lkpi80211_stats;

int linuxkpi_debug_80211;

const uint8_t rfc1042_header[6] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00 };
/* the bridge-tunnel encapsulation header: the same LLC/SNAP prefix with OUI 00:00:f8 */
const uint8_t bridge_tunnel_header[6] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0xf8 };

/* The channel of the wiphy with this centre frequency in MHz, or NULL. */
struct linuxkpi_ieee80211_channel *
linuxkpi_ieee80211_get_channel(struct wiphy *wiphy, uint32_t freq)
{
	for (int band = 0; band < NUM_NL80211_BANDS; band++) {
		struct ieee80211_supported_band *sband = wiphy->bands[band];

		if (sband == NULL)
			continue;
		for (int i = 0; i < sband->n_channels; i++)
			if (sband->channels[i].center_freq == freq)
				return (&sband->channels[i]);
	}
	return (NULL);
}

/* The wireless_dev that belongs to a vif (filled from the vif when asked, as the vif's type and wiphy can change after creation). */
struct wireless_dev *
linuxkpi_ieee80211_vif_to_wdev(struct ieee80211_vif *vif)
{
	struct lkpi_vif *lvif = lkpi_vif_get(vif);

	lvif->wdev.wiphy = lvif->lhw->wiphy;
	lvif->wdev.iftype = vif->type;
	memcpy(lvif->wdev.address, vif->addr, ETH_ALEN);
	return (&lvif->wdev);
}

static const struct lkpi80211_upper *lkpi_upper;

int
lkpi80211_register_upper(const struct lkpi80211_upper *u)
{
	if (u == NULL)
		return -EINVAL;

	if (lkpi_upper != NULL) {
		printk(KERN_ERR "lkpi80211: upper half \"%s\" already registered, refusing \"%s\"\n",
		    lkpi_upper->name ? lkpi_upper->name : "?", u->name ? u->name : "?");
		return -EBUSY;
	}
	lkpi_upper = u;
	printk(KERN_INFO "lkpi80211: upper half \"%s\" registered\n", u->name ? u->name : "?");
	return 0;
}

const struct lkpi80211_upper *
lkpi80211_upper(void)
{
	return lkpi_upper;
}

void
lkpi80211_nosink(const char *fn, unsigned long *n, const char *what)
{
	unsigned long c, t;

	c = ++*n;
	lkpi80211_stats.nosink++;

	for (t = 1; t < c; t *= 10)
		;
	if (t == c)
		printk(KERN_WARNING "lkpi80211: %s: NO UPPER HALF (deliverable 4) — %s [%lu so far]\n", fn, what, c);
}

struct ieee80211_hw *
linuxkpi_ieee80211_alloc_hw(size_t priv_len, const struct ieee80211_ops *ops)
{
	struct wiphy *wiphy;
	struct lkpi_hw *lhw;
	size_t lhw_off, priv_off, total;
	int ac;

	if (ops == NULL) {
		printk(KERN_ERR "lkpi80211: alloc_hw with no ops table\n");
		return NULL;
	}

	lhw_off = offsetof(struct wiphy, priv);
	priv_off = lhw_off + ALIGN(sizeof(struct lkpi_hw), CACHE_LINE_SIZE);
	total = priv_off + priv_len;

	wiphy = kzalloc(total, GFP_KERNEL);
	if (wiphy == NULL)
		return NULL;

	lhw = (struct lkpi_hw *)((uint8_t *)wiphy + lhw_off);
	lhw->wiphy = wiphy;
	lhw->ops = ops;
	lhw->hw.wiphy = wiphy;
	lhw->hw.priv = priv_len > 0 ? (void *)((uint8_t *)wiphy + priv_off) : NULL;

	mutex_init(&wiphy->mtx);
	INIT_LIST_HEAD(&wiphy->wdev_list);

	INIT_LIST_HEAD(&lhw->vifs);
	INIT_LIST_HEAD(&lhw->stas);
	spin_lock_init(&lhw->obj_lock);
	for (ac = 0; ac < LKPI_AC_N; ac++) {
		INIT_LIST_HEAD(&lhw->txq_sched[ac]);
		spin_lock_init(&lhw->txq_lock[ac]);
	}
	INIT_LIST_HEAD(&lhw->wwk_list);
	spin_lock_init(&lhw->wwk_lock);
	lkpi_init_work(&lhw->wwk_runner, lkpi80211_wwk_runner);

	lhw->wq = lkpi_alloc_workqueue("lkpi80211", __WQ_ORDERED, 1);
	if (lhw->wq == NULL) {
		mutex_destroy(&wiphy->mtx);
		kfree(wiphy);
		return NULL;
	}

	printk(KERN_INFO "lkpi80211: alloc_hw: hw=%p wiphy=%p priv=%p (%zu bytes)\n",
	    &lhw->hw, wiphy, lhw->hw.priv, priv_len);
	return &lhw->hw;
}

void
linuxkpi_wiphy_free(struct wiphy *wiphy)
{
	struct lkpi_hw *lhw;

	if (wiphy == NULL)
		return;
	lhw = wiphy_priv(wiphy);

	if (lhw->registered)
		printk(KERN_ERR "lkpi80211: wiphy_free on a STILL-REGISTERED wiphy %p — "
		    "ieee80211_unregister_hw() was never called\n", wiphy);

	if (lhw->wq != NULL)
		destroy_workqueue(lhw->wq);

	{
		int ac;

		for (ac = 0; ac < LKPI_AC_N; ac++)
			lkpi_lock_destroy(&lhw->txq_lock[ac].l);
	}
	lkpi_lock_destroy(&lhw->wwk_lock.l);
	lkpi_lock_destroy(&lhw->obj_lock.l);
	mutex_destroy(&wiphy->mtx);
	kfree(wiphy);
}

struct ieee80211_hw *
linuxkpi_wiphy_to_ieee80211_hw(struct wiphy *wiphy)
{
	struct lkpi_hw *lhw;

	if (wiphy == NULL)
		return NULL;
	lhw = wiphy_priv(wiphy);
	return &lhw->hw;
}

void
linuxkpi_set_ieee80211_dev(struct ieee80211_hw *hw)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);

	lhw->dev = wiphy_dev(hw->wiphy);
	if (lhw->dev == NULL)
		printk(KERN_WARNING "lkpi80211: set_ieee80211_dev: hw=%p has no device\n", hw);
}

int
linuxkpi_80211_wiphy_register(struct wiphy *wiphy)
{
	struct lkpi_hw *lhw;
	int band, nchan = 0, nrate = 0, nband = 0;

	if (wiphy == NULL)
		return -EINVAL;
	lhw = wiphy_priv(wiphy);

	if (lhw->registered) {
		printk(KERN_ERR "lkpi80211: wiphy_register: wiphy %p already registered\n", wiphy);
		return -EALREADY;
	}

	for (band = 0; band < NUM_NL80211_BANDS; band++) {
		struct ieee80211_supported_band *sb = wiphy->bands[band];

		if (sb == NULL)
			continue;
		nband++;
		if (sb->n_channels <= 0 || sb->channels == NULL) {
			printk(KERN_ERR "lkpi80211: wiphy_register: band %d supplied with %d channels / channels=%p\n",
			    band, sb->n_channels, sb->channels);
			return -EINVAL;
		}
		nchan += sb->n_channels;
		nrate += sb->n_bitrates;
	}
	if (nband == 0) {
		printk(KERN_ERR "lkpi80211: wiphy_register: no supported band on wiphy %p\n", wiphy);
		return -EINVAL;
	}
	if (is_zero_ether_addr(wiphy->perm_addr) && wiphy->n_addresses == 0) {
		printk(KERN_ERR "lkpi80211: wiphy_register: perm_addr is all zeroes and no address list — "
		    "the efuse/MAC read has not happened\n");
		return -EINVAL;
	}
	if (wiphy->n_cipher_suites > 0 && wiphy->cipher_suites == NULL) {
		printk(KERN_ERR "lkpi80211: wiphy_register: n_cipher_suites=%d with a NULL table\n",
		    wiphy->n_cipher_suites);
		return -EINVAL;
	}

	lhw->registered = true;
	printk(KERN_INFO "lkpi80211: wiphy_register: %d band(s), %d channel(s), %d bitrate(s), %d cipher(s), "
	    "iftypes 0x%x, mac OUI %02x:%02x:%02x (rest withheld)\n",
	    nband, nchan, nrate, wiphy->n_cipher_suites, wiphy->interface_modes,
	    wiphy->perm_addr[0], wiphy->perm_addr[1], wiphy->perm_addr[2]);

	if (wiphy->reg_notifier != NULL) {
		struct regulatory_request req;

		memset(&req, 0, sizeof(req));
		req.alpha2[0] = '0';
		req.alpha2[1] = '0';
		req.initiator = NL80211_REGDOM_SET_BY_CORE;
		wiphy->reg_notifier(wiphy, &req);
	}
	return 0;
}

int
linuxkpi_ieee80211_ifattach(struct ieee80211_hw *hw)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);
	const struct lkpi80211_upper *u = lkpi80211_upper();
	int ret;

	if (u == NULL || u->ifattach == NULL) {
		LKPI80211_NOSINK("cannot attach the radio to a network stack; ieee80211_register_hw() fails");
		return -ENXIO;
	}
	ret = u->ifattach(hw);
	if (ret == 0)
		lhw->attached = true;
	else
		printk(KERN_ERR "lkpi80211: ifattach: upper half \"%s\" refused: %d\n", u->name, ret);
	return ret;
}

void
linuxkpi_ieee80211_iffree(struct ieee80211_hw *hw)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);
	const struct lkpi80211_upper *u = lkpi80211_upper();

	if (!lhw->attached)
		return;
	if (u == NULL || u->iffree == NULL) {
		LKPI80211_NOSINK("attached earlier but cannot detach; the upper half vanished");
		return;
	}
	u->iffree(hw);
	lhw->attached = false;
}

void
linuxkpi_ieee80211_unregister_hw(struct ieee80211_hw *hw)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);
	const struct lkpi80211_upper *u = lkpi80211_upper();

	if (!lhw->registered) {
		printk(KERN_WARNING "lkpi80211: unregister_hw on a wiphy that was never registered\n");
		return;
	}

	linuxkpi_ieee80211_stop_queues(hw);
	lkpi80211_wwk_drain(lhw);

	if (u != NULL && u->unregister != NULL)
		u->unregister(hw);
	else
		LKPI80211_NOSINK("nothing to tell that the radio is going away");

	linuxkpi_ieee80211_iffree(hw);
	lhw->registered = false;
	printk(KERN_INFO "lkpi80211: unregister_hw: done\n");
}

void
linuxkpi_ieee80211_restart_hw(struct ieee80211_hw *hw)
{
	const struct lkpi80211_upper *u = lkpi80211_upper();

	if (u == NULL || u->restart_hw == NULL) {
		LKPI80211_NOSINK("the driver asked for a full restart and there is no state to replay");
		return;
	}
	u->restart_hw(hw);
}

struct linuxkpi_ieee80211_regdomain *
lkpi_get_linuxkpi_ieee80211_regdomain(size_t n)
{
	struct linuxkpi_ieee80211_regdomain *regd;

	regd = kzalloc(sizeof(*regd) + n * sizeof(regd->reg_rules[0]), GFP_KERNEL);
	if (regd == NULL)
		return NULL;
	regd->n_reg_rules = (int)n;
	return regd;
}
