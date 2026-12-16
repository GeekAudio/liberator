/*
 * lkpi_80211_iter.c
 * RTW89 for macOS
 *
 * The interface/station/key iterators, find_sta, and the vif/sta/key object API.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_80211.h"

void
linuxkpi_ieee80211_iterate_interfaces(struct ieee80211_hw *hw, enum ieee80211_iface_iter flags,
    void (*iterfunc)(void *, uint8_t *, struct ieee80211_vif *), void *arg)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);
	struct lkpi_vif *lvif;

	if (iterfunc == NULL)
		return;

	if ((flags & IEEE80211_IFACE_ITER__MTX) && !lkpi_lock_held(&hw->wiphy->mtx.l))
		printk(KERN_ERR "lkpi80211: iterate_interfaces: IFACE_ITER__MTX without wiphy->mtx held\n");

	rcu_read_lock();
	for (struct list_head *lvif_node = (&lhw->vifs)->next; lvif_node != (&lhw->vifs); lvif_node = lvif_node->next) {
		lvif = list_entry(lvif_node, struct lkpi_vif, entry);

		if ((flags & IEEE80211_IFACE_ITER_ACTIVE) && !lvif->active)
			continue;
		iterfunc(arg, lvif->vif.addr, &lvif->vif);
	}
	rcu_read_unlock();
}

void
linuxkpi_ieee80211_iterate_keys(struct ieee80211_hw *hw, struct ieee80211_vif *vif,
    void (*iterfunc)(struct ieee80211_hw *, struct ieee80211_vif *, struct ieee80211_sta *,
    struct ieee80211_key_conf *, void *), void *arg, bool rcu)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);
	struct lkpi_vif *lvif;
	struct lkpi_sta *lsta;
	struct lkpi_key *lkey;

	(void)rcu;
	if (iterfunc == NULL)
		return;

	rcu_read_lock();
	for (struct list_head *lvif_node = (&lhw->vifs)->next; lvif_node != (&lhw->vifs); lvif_node = lvif_node->next) {
		lvif = list_entry(lvif_node, struct lkpi_vif, entry);
		if (vif != NULL && &lvif->vif != vif)
			continue;
		for (struct list_head *lkey_node = (&lvif->keys)->next; lkey_node != (&lvif->keys); lkey_node = lkey_node->next) {
			lkey = list_entry(lkey_node, struct lkpi_key, entry);
			iterfunc(hw, &lvif->vif, NULL, lkey->conf, arg);
		}
		for (struct list_head *lsta_node = (&lhw->stas)->next; lsta_node != (&lhw->stas); lsta_node = lsta_node->next) {
			lsta = list_entry(lsta_node, struct lkpi_sta, entry);
			if (lsta->vif != &lvif->vif)
				continue;
			for (struct list_head *lkey_node = (&lsta->keys)->next; lkey_node != (&lsta->keys); lkey_node = lkey_node->next) {
				lkey = list_entry(lkey_node, struct lkpi_key, entry);
				iterfunc(hw, &lvif->vif, &lsta->sta, lkey->conf, arg);
			}
		}
	}
	rcu_read_unlock();
}

void
linuxkpi_ieee80211_iterate_stations_atomic(struct ieee80211_hw *hw,
    void (*iterfunc)(void *, struct ieee80211_sta *), void *arg)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);
	struct lkpi_sta *lsta;

	if (iterfunc == NULL)
		return;

	rcu_read_lock();
	for (struct list_head *lsta_node = (&lhw->stas)->next; lsta_node != (&lhw->stas); lsta_node = lsta_node->next) {
		lsta = list_entry(lsta_node, struct lkpi_sta, entry);
		iterfunc(arg, &lsta->sta);
	}
	rcu_read_unlock();
}

struct ieee80211_sta *
__ieee80211_iterate_stations(struct ieee80211_hw *hw, struct ieee80211_sta *prev)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);
	struct lkpi_sta *lsta;
	struct list_head *next;
	struct ieee80211_sta *ret = NULL;

	if (!rcu_read_lock_held() && !lkpi_lock_held(&hw->wiphy->mtx.l)) {
		static unsigned long unprotected;

		if (++unprotected == 1)
			printk(KERN_ERR "lkpi80211: for_each_station() without rcu_read_lock() or wiphy->mtx — "
			    "a station freed mid-walk would be read after free\n");
	}

	rcu_read_lock();
	next = (prev == NULL) ? lhw->stas.next : lkpi_sta_get(prev)->entry.next;
	if (next != &lhw->stas) {
		lsta = container_of(next, struct lkpi_sta, entry);
		ret = &lsta->sta;
	}
	rcu_read_unlock();
	return ret;
}

struct ieee80211_sta *
linuxkpi_ieee80211_find_sta(struct ieee80211_vif *vif, const u8 *peer)
{
	struct lkpi_vif *lvif;
	struct lkpi_hw *lhw;
	struct lkpi_sta *lsta;
	struct ieee80211_sta *ret = NULL;

	if (vif == NULL || peer == NULL)
		return NULL;
	lvif = lkpi_vif_get(vif);
	lhw = lvif->lhw;

	rcu_read_lock();
	for (struct list_head *lsta_node = (&lhw->stas)->next; lsta_node != (&lhw->stas); lsta_node = lsta_node->next) {
		lsta = list_entry(lsta_node, struct lkpi_sta, entry);
		if (lsta->vif != vif)
			continue;
		if (ether_addr_equal(lsta->sta.addr, peer)) {
			ret = &lsta->sta;
			break;
		}
	}
	rcu_read_unlock();
	return ret;
}

struct ieee80211_vif *
lkpi80211_add_vif(struct ieee80211_hw *hw, enum nl80211_iftype type, const uint8_t *addr)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);
	struct lkpi_vif *lvif;

	lvif = kzalloc(sizeof(*lvif) + hw->vif_data_size, GFP_KERNEL);
	if (lvif == NULL)
		return NULL;

	INIT_LIST_HEAD(&lvif->entry);
	INIT_LIST_HEAD(&lvif->keys);
	lvif->lhw = lhw;
	lvif->active = true;
	lvif->vif.type = type;
	if (addr != NULL)
		ether_addr_copy(lvif->vif.addr, addr);

	lvif->vif.link_conf[0] = &lvif->vif.bss_conf;
	lvif->vif.bss_conf.vif = &lvif->vif;

	ether_addr_copy(lvif->vif.bss_conf.addr, lvif->vif.addr);
	lvif->vif.bss_conf.link_id = LKPI80211_DEFLINK_ID;

	spin_lock(&lhw->obj_lock);
	list_add_tail(&lvif->entry, &lhw->vifs);
	spin_unlock(&lhw->obj_lock);
	return &lvif->vif;
}

void
lkpi80211_set_vif_active(struct ieee80211_vif *vif, bool active)
{
	if (vif == NULL)
		return;
	lkpi_vif_get(vif)->active = active;
}

void
lkpi80211_del_vif(struct ieee80211_vif *vif)
{
	struct lkpi_vif *lvif;
	struct lkpi_hw *lhw;

	if (vif == NULL)
		return;
	lvif = lkpi_vif_get(vif);
	lhw = lvif->lhw;

	spin_lock(&lhw->obj_lock);
	list_del_init(&lvif->entry);
	spin_unlock(&lhw->obj_lock);

	lkpi80211_del_keys(vif);

	synchronize_rcu();
	kfree(lvif);
}

struct ieee80211_sta *
lkpi80211_add_sta(struct ieee80211_vif *vif, const uint8_t *addr, uint16_t aid)
{
	struct lkpi_vif *lvif;
	struct lkpi_hw *lhw;
	struct lkpi_sta *lsta;
	int tid;

	if (vif == NULL)
		return NULL;
	lvif = lkpi_vif_get(vif);
	lhw = lvif->lhw;

	lsta = kzalloc(sizeof(*lsta) + lhw->hw.sta_data_size, GFP_KERNEL);
	if (lsta == NULL)
		return NULL;

	INIT_LIST_HEAD(&lsta->entry);
	INIT_LIST_HEAD(&lsta->keys);
	lsta->lhw = lhw;
	lsta->vif = vif;
	lsta->sta.aid = aid;
	if (addr != NULL)
		ether_addr_copy(lsta->sta.addr, addr);

	lsta->sta.deflink.sta = &lsta->sta;
	lsta->sta.deflink.link_id = LKPI80211_DEFLINK_ID;
	lsta->sta.link[LKPI80211_DEFLINK_ID] = &lsta->sta.deflink;
	ether_addr_copy(lsta->sta.deflink.addr, lsta->sta.addr);

	for (tid = 0; tid < IEEE80211_NUM_TIDS; tid++) {
		lsta->sta.txq[tid] = lkpi80211_add_txq(&lhw->hw, vif, &lsta->sta, (uint8_t)tid,
		    lkpi80211_ac_from_tid((uint8_t)tid));
		if (lsta->sta.txq[tid] == NULL) {

			while (tid-- > 0) {
				lkpi80211_del_txq(lsta->sta.txq[tid]);
				lsta->sta.txq[tid] = NULL;
			}
			kfree(lsta);
			return NULL;
		}
	}

	spin_lock(&lhw->obj_lock);
	list_add_tail(&lsta->entry, &lhw->stas);
	spin_unlock(&lhw->obj_lock);
	return &lsta->sta;
}

void
lkpi80211_del_sta(struct ieee80211_sta *sta)
{
	struct lkpi_sta *lsta;
	struct lkpi_hw *lhw;
	struct lkpi_key *lkey;
	struct list_head doomed;
	int tid;

	if (sta == NULL)
		return;
	lsta = lkpi_sta_get(sta);
	lhw = lsta->lhw;
	INIT_LIST_HEAD(&doomed);

	spin_lock(&lhw->obj_lock);
	list_del_init(&lsta->entry);
	for (struct list_head *node = (&lsta->keys)->next, *next = node->next;
	    node != (&lsta->keys); node = next, next = node->next) {
		lkey = list_entry(node, struct lkpi_key, entry);
		list_del_init(&lkey->entry);
		list_add_tail(&lkey->entry, &doomed);
	}
	spin_unlock(&lhw->obj_lock);

	synchronize_rcu();
	for (struct list_head *node = (&doomed)->next, *next = node->next;
	    node != (&doomed); node = next, next = node->next) {
		lkey = list_entry(node, struct lkpi_key, entry);
		list_del_init(&lkey->entry);
		kfree(lkey);
	}

	for (tid = 0; tid < IEEE80211_NUM_TIDS; tid++) {
		if (sta->txq[tid] == NULL)
			continue;
		lkpi80211_unschedule_txq(&lhw->hw, sta->txq[tid]);
		lkpi80211_del_txq(sta->txq[tid]);
		sta->txq[tid] = NULL;
	}
	kfree(lsta);
}

int
lkpi80211_add_key(struct ieee80211_vif *vif, struct ieee80211_sta *sta, struct ieee80211_key_conf *conf)
{
	struct lkpi_vif *lvif;
	struct lkpi_key *lkey;
	struct list_head *head;

	if (vif == NULL || conf == NULL)
		return -EINVAL;
	lvif = lkpi_vif_get(vif);

	lkey = kzalloc(sizeof(*lkey), GFP_KERNEL);
	if (lkey == NULL)
		return -ENOMEM;
	lkey->sta = sta;
	lkey->conf = conf;

	head = (sta != NULL) ? &lkpi_sta_get(sta)->keys : &lvif->keys;
	spin_lock(&lvif->lhw->obj_lock);
	list_add_tail(&lkey->entry, head);
	spin_unlock(&lvif->lhw->obj_lock);
	return 0;
}

void
lkpi80211_del_keys(struct ieee80211_vif *vif)
{
	struct lkpi_vif *lvif;
	struct lkpi_key *lkey;
	struct list_head doomed;
	bool any = false;

	if (vif == NULL)
		return;
	lvif = lkpi_vif_get(vif);
	INIT_LIST_HEAD(&doomed);

	spin_lock(&lvif->lhw->obj_lock);
	for (struct list_head *node = (&lvif->keys)->next, *next = node->next;
	    node != (&lvif->keys); node = next, next = node->next) {
		lkey = list_entry(node, struct lkpi_key, entry);
		list_del_init(&lkey->entry);
		list_add_tail(&lkey->entry, &doomed);
		any = true;
	}
	spin_unlock(&lvif->lhw->obj_lock);

	if (!any)
		return;
	synchronize_rcu();
	for (struct list_head *node = (&doomed)->next, *next = node->next;
	    node != (&doomed); node = next, next = node->next) {
		lkey = list_entry(node, struct lkpi_key, entry);
		list_del_init(&lkey->entry);
		kfree(lkey);
	}
}

int lkpi80211_del_key(struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    struct ieee80211_key_conf *conf)
{
    struct lkpi_vif *lvif;
    struct list_head *head, *node;
    struct lkpi_key *found = NULL;
    if (!vif || !conf) return -EINVAL;
    lvif = lkpi_vif_get(vif);
    head = sta ? &lkpi_sta_get(sta)->keys : &lvif->keys;
    spin_lock(&lvif->lhw->obj_lock);
    for (node = head->next; node != head; node = node->next) {
        struct lkpi_key *key = list_entry(node, struct lkpi_key, entry);
        if (key->conf == conf) { found = key; list_del_init(node); break; }
    }
    spin_unlock(&lvif->lhw->obj_lock);
    if (!found) return -ENOENT;
    synchronize_rcu();
    kfree(found);
    return 0;
}

/*
 * The station with this address on the interface whose own address is ourvifaddr (any interface when ourvifaddr is NULL).
 * Same walk and locking as find_sta above.
 */
struct ieee80211_sta *
linuxkpi_ieee80211_find_sta_by_ifaddr(struct ieee80211_hw *hw, const uint8_t *addr, const uint8_t *ourvifaddr)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);
	struct ieee80211_sta *ret = NULL;
	struct list_head *n;

	if (addr == NULL)
		return NULL;
	rcu_read_lock();
	for (n = lhw->stas.next; n != &lhw->stas; n = n->next) {
		struct lkpi_sta *lsta = list_entry(n, struct lkpi_sta, entry);

		if (!ether_addr_equal(lsta->sta.addr, addr))
			continue;
		if (ourvifaddr != NULL && !ether_addr_equal(lsta->vif->addr, ourvifaddr))
			continue;
		ret = &lsta->sta;
		break;
	}
	rcu_read_unlock();
	return ret;
}
