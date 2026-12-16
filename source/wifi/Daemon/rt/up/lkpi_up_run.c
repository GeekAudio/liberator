/*
 * lkpi_up_run.c
 * RTW89 for macOS
 *
 * Station layer: device bring-up, interface creation, scanning and the join sequence.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_up_int.h"
#include "../lkpi_rt.h"

#define UP_TIMEOUT_MS_DEFAULT	30000
#define UP_CANCEL_GRACE_MS	3000
#define UP_POLL_MS		20

static long
up_wait_done(unsigned int limit_ms)
{
	struct lkpi_up_stats st;
	u64 t0 = ktime_get_ns();

	for (;;) {
		lkpi_up_stats_get(&st);
		if (st.scan_done)
			return (long)((ktime_get_ns() - t0) / NSEC_PER_MSEC);
		if ((ktime_get_ns() - t0) / NSEC_PER_MSEC >= limit_ms)
			return -1;
		msleep(UP_POLL_MS);
	}
}

int
lkpi_up_run(const struct lkpi_up_opts *o, struct lkpi_up_result *r)
{
	struct ieee80211_hw *hw;
	const struct ieee80211_ops *ops;
	struct ieee80211_vif *vif = NULL;
	struct ieee80211_scan_request *req = NULL;
	unsigned int limit = o->timeout_ms ? o->timeout_ms : UP_TIMEOUT_MS_DEFAULT;
	bool leak_req = false;
	long waited;
	struct lkpi_up_join_opts jo;
	int err, rc;

	memset(r, 0, sizeof(*r));
	r->join_rc = 1;
	rc = lkpi_up_register();
	if (rc != 0)
		return rc;
	lkpi_up_reset();
	lkpi_rcu_boot();

	printk(KERN_INFO "up: stage 1 probe\n");
	r->stages = 1;
	r->probe_rc = lkpi_rt_probe();
	if (r->probe_rc != 0) {
		rc = r->probe_rc;
		goto out_rcu;
	}
	hw = lkpi_up_hw();
	if (hw == NULL) {

		printk(KERN_ERR "up: probe returned 0 and no hw attached — register_hw never reached ifattach\n");
		rc = -ENODEV;
		goto out_remove;
	}

    rc = lkpi_host_bridge_publish_mac(hw->wiphy->perm_addr);
    if (rc < 0) {
        printk(KERN_ERR "up: permanent MAC publication failed %d\n", rc);
        goto out_remove;
    }
    printk(KERN_INFO "up: native identity %s (not a Wi-Fi link)\n",
        rc == 0 ? "published" : "unavailable on legacy bridge");
	memcpy(r->oui, hw->wiphy->perm_addr, 3);
	r->have_mac = !is_zero_ether_addr(hw->wiphy->perm_addr);
	ops = lkpi_hw_get(hw)->ops;
	r->conf_tx_rc = 1;
	if (ops->start == NULL || ops->stop == NULL || ops->add_interface == NULL || ops->remove_interface == NULL ||
	    ops->hw_scan == NULL) {
		printk(KERN_ERR "up: the driver's ops lack start/stop/add_interface/remove_interface/hw_scan\n");
		rc = -EOPNOTSUPP;
		goto out_remove;
	}

	wiphy_lock(hw->wiphy);
	printk(KERN_INFO "up: stage 2 start\n");
	r->stages = 2;
	r->start_rc = ops->start(hw);
	if (r->start_rc != 0) {
		rc = r->start_rc;
		wiphy_unlock(hw->wiphy);
		goto out_remove;
	}

	printk(KERN_INFO "up: stage 3 add_interface (station)\n");
	r->stages = 3;
	vif = lkpi80211_add_vif(hw, NL80211_IFTYPE_STATION,
	    (!is_zero_ether_addr(o->sta_addr) && !is_multicast_ether_addr(o->sta_addr)) ? o->sta_addr : hw->wiphy->perm_addr);
	if (vif == NULL) {
		r->add_if_rc = rc = -ENOMEM;
		goto out_stop;
	}
	r->add_if_rc = ops->add_interface(hw, vif);
	if (r->add_if_rc != 0) {
		rc = r->add_if_rc;
		goto out_delvif;
	}

	printk(KERN_INFO "up: stage 3b conf_tx (4 access categories)\n");

	r->conf_tx_rc = lkpi_up_mlme_conf_tx(hw, vif, 0 );
	if (r->conf_tx_rc != 0)
		printk(KERN_ERR "up: stage 3b conf_tx failed %d — EDCA left at init values\n", r->conf_tx_rc);

	req = lkpi_up_scan_req(hw, o, &err);
	if (req == NULL) {
		r->scan_rc = rc = err;
		goto out_rmif;
	}
	r->n_channels = (int)req->req.n_channels;
	r->n_listen_only = lkpi_up_listen_only(req);
	printk(KERN_INFO "up: stage 4 hw_scan over %d channels (%s)\n", r->n_channels, o->active ? "active" : "passive");
	r->stages = 4;
	r->scan_rc = ops->hw_scan(hw, vif, req);
	wiphy_unlock(hw->wiphy);

	if (r->scan_rc == 1) {

		r->scan_state = LKPI_UP_SCAN_NO_OFFLOAD;
		rc = 1;
	} else if (r->scan_rc != 0) {
		rc = r->scan_rc;
	} else {
		waited = up_wait_done(limit);
		if (waited >= 0) {
			struct lkpi_up_stats st;

			lkpi_up_stats_get(&st);
			r->wait_ms = (unsigned long)waited;
			r->scan_state = st.scan_aborted ? LKPI_UP_SCAN_ABORTED : LKPI_UP_SCAN_DONE;
			rc = st.scan_aborted ? -ECANCELED : 0;
		} else {
			r->wait_ms = limit;
			r->scan_state = LKPI_UP_SCAN_TIMEOUT;
			rc = -ETIMEDOUT;
			printk(KERN_ERR "up: no scan_completed after %u ms — cancelling\n", limit);
			if (ops->cancel_hw_scan != NULL) {
				wiphy_lock(hw->wiphy);
				ops->cancel_hw_scan(hw, vif);
				wiphy_unlock(hw->wiphy);
			}

			if (up_wait_done(UP_CANCEL_GRACE_MS) < 0) {
				leak_req = true;
				printk(KERN_ERR "up: the scan never completed, even after cancel — the request is leaked on purpose\n");
			}
		}
	}

	if (o->join && rc != 0)
		printk(KERN_ERR "up: stage 4 ended rc %d (scan state %d, %lu ms): no join\n", rc, (int)r->scan_state, (unsigned long)r->wait_ms);
	if (o->join && rc == 0 && o->join_ssid_len > 0) {
		printk(KERN_INFO "up: stage 5 join\n");
		r->stages = 5;
		r->join_rc = lkpi_up_pick_target(o->join_ssid, o->join_ssid_len, &jo);
		/* Test control (the daemon's root-only target-override switch): keep the real target's channel and
		   capabilities and address the join to a station address that does not exist. Nothing can acknowledge
		   those frames, so every unanswered try must read "0 acknowledged": that is what shows the counter
		   can say "not". Never set in normal use. */
		if (r->join_rc == 0 && lkpi_up_target_override_on) {
			printk(KERN_ERR "up: TEST CONTROL ACTIVE: this join is aimed at %02x:%02x:%02x:%02x:%02x:%02x, which does not exist, "
			    "instead of the access point %02x:%02x:%02x:%02x:%02x:%02x - it cannot succeed\n",
			    lkpi_up_target_override[0], lkpi_up_target_override[1], lkpi_up_target_override[2],
			    lkpi_up_target_override[3], lkpi_up_target_override[4], lkpi_up_target_override[5],
			    jo.bssid[0], jo.bssid[1], jo.bssid[2], jo.bssid[3], jo.bssid[4], jo.bssid[5]);
			memcpy(jo.bssid, lkpi_up_target_override, 6);
		}
		if (r->join_rc != 0) {
			r->join.stage = LKPI_UP_JOIN_NO_TARGET;
		} else {
			jo.timeout_ms = o->join_timeout_ms;
			jo.tries = o->join_tries;
			jo.assoc = o->assoc;

			jo.ht = o->ht;
			jo.qos = o->qos;
			jo.wpa = o->wpa;
			jo.dhcp = o->dhcp;
			jo.netif = o->netif;
			jo.netif_ms = o->netif_ms;
			jo.netif_ping = o->netif_ping;
			jo.service = o->service;
			jo.l2 = o->l2;
			jo.internet = o->internet;
			jo.psk_len = o->psk_len;
			if (o->psk_len > 0)
				memcpy(jo.psk, o->psk, sizeof(jo.psk));

			r->join_rc = lkpi_up_mlme_join(hw, vif, &jo, &r->join);
		}

	}
	wiphy_lock(hw->wiphy);

out_rmif:
	ops->remove_interface(hw, vif);
out_delvif:
	lkpi80211_del_vif(vif);
out_stop:
	ops->stop(hw, false);
	wiphy_unlock(hw->wiphy);
out_remove:
	r->irq_handled = lkpi_irq_counts(&r->irq_spurious);
	r->todo = lkpi_todo_count();
	r->nosink = lkpi80211_stats.nosink;
	r->rx_to_upper = lkpi80211_stats.rx_to_upper;
	r->rx_dropped_nosink = lkpi80211_stats.rx_dropped_nosink;
	r->rx_fcs_stripped = lkpi80211_stats.rx_fcs_stripped;
	r->rx_dropped_crc = lkpi80211_stats.rx_dropped_crc;
	r->rx_dropped_short = lkpi80211_stats.rx_dropped_short;
	r->rx_dropped_ctl = lkpi80211_stats.rx_dropped_ctl;
	r->rx_dropped_radiotap = lkpi80211_stats.rx_dropped_radiotap;
	lkpi_rt_remove();
	if (!leak_req)
		kfree(req);
out_rcu:
	if (r->stages == 1 && r->probe_rc != 0) {
		r->irq_handled = lkpi_irq_counts(&r->irq_spurious);
		r->todo = lkpi_todo_count();
	}
	lkpi_rcu_stop();
	return rc;
}

/*
 * The resident radio. lkpi_up_run powers the chip up from nothing, does one scan or one join, and powers it down: a
 * process per request. Every request then paid the chip's cold start (probe, firmware, start: about 0.33 s) before
 * its scan, and a 5 GHz join needed 1.25-2.4 s against airportd's habit of sending the next candidate about 1 s later.
 * These four keep the chip started between requests: open once, then any number of scans and joins, then close.
 * The interface is re-created only when a join needs a different station address (the system's private address
 * per network); the chip itself is never restarted between requests.
 */
static struct {
	struct ieee80211_hw	*hw;
	struct ieee80211_vif	*vif;
	unsigned char		addr[ETH_ALEN];
	int			open;
} up_res;

int
lkpi_up_res_open(struct lkpi_up_result *r)
{
	struct ieee80211_hw *hw;
	const struct ieee80211_ops *ops;
	int rc;

	memset(r, 0, sizeof(*r));
	memset(&up_res, 0, sizeof(up_res));
	r->join_rc = 1;
	rc = lkpi_up_register();
	if (rc != 0)
		return rc;
	lkpi_up_reset();
	lkpi_rcu_boot();
	printk(KERN_INFO "up: resident: stage 1 probe\n");
	r->stages = 1;
	r->probe_rc = lkpi_rt_probe();
	if (r->probe_rc != 0) {
		lkpi_rcu_stop();
		return r->probe_rc;
	}
	hw = lkpi_up_hw();
	if (hw == NULL) {
		rc = -ENODEV;
		goto out_remove;
	}
	rc = lkpi_host_bridge_publish_mac(hw->wiphy->perm_addr);
	if (rc < 0)
		goto out_remove;
	memcpy(r->oui, hw->wiphy->perm_addr, 3);
	r->have_mac = !is_zero_ether_addr(hw->wiphy->perm_addr);
	ops = lkpi_hw_get(hw)->ops;
	if (ops->start == NULL || ops->stop == NULL || ops->add_interface == NULL || ops->remove_interface == NULL ||
	    ops->hw_scan == NULL) {
		rc = -EOPNOTSUPP;
		goto out_remove;
	}
	wiphy_lock(hw->wiphy);
	printk(KERN_INFO "up: resident: stage 2 start\n");
	r->stages = 2;
	r->start_rc = rc = ops->start(hw);
	wiphy_unlock(hw->wiphy);
	if (rc != 0)
		goto out_remove;
	up_res.hw = hw;
	up_res.open = 1;
	return 0;
out_remove:
	lkpi_rt_remove();
	lkpi_rcu_stop();
	return rc;
}

/* The station interface with this address (the chip's own when none is given), re-created only when it changes. */
static int
up_res_vif(const unsigned char *want, struct lkpi_up_result *r)
{
	struct ieee80211_hw *hw = up_res.hw;
	const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;
	const unsigned char *a = (!is_zero_ether_addr(want) && !is_multicast_ether_addr(want)) ? want : hw->wiphy->perm_addr;
	struct ieee80211_vif *vif;
	int rc;

	if (up_res.vif != NULL && ether_addr_equal(up_res.addr, a))
		return 0;
	wiphy_lock(hw->wiphy);
	if (up_res.vif != NULL) {
		ops->remove_interface(hw, up_res.vif);
		lkpi80211_del_vif(up_res.vif);
		up_res.vif = NULL;
	}
	printk(KERN_INFO "up: resident: stage 3 add_interface (station)\n");
	vif = lkpi80211_add_vif(hw, NL80211_IFTYPE_STATION, a);
	if (vif == NULL) {
		wiphy_unlock(hw->wiphy);
		return r->add_if_rc = -ENOMEM;
	}
	r->add_if_rc = rc = ops->add_interface(hw, vif);
	if (rc != 0) {
		lkpi80211_del_vif(vif);
		wiphy_unlock(hw->wiphy);
		return rc;
	}
	r->conf_tx_rc = lkpi_up_mlme_conf_tx(hw, vif, 0);
	if (r->conf_tx_rc != 0)
		printk(KERN_ERR "up: resident: conf_tx failed %d - EDCA left at init values\n", r->conf_tx_rc);
	wiphy_unlock(hw->wiphy);
	up_res.vif = vif;
	ether_addr_copy(up_res.addr, a);
	return 0;
}

/* One scan on the started chip (o->scan_freq limits it to one channel, as for a join). The table is emptied first. */
static int
up_res_scan(const struct lkpi_up_opts *o, struct lkpi_up_result *r)
{
	struct ieee80211_hw *hw = up_res.hw;
	const struct ieee80211_ops *ops = lkpi_hw_get(hw)->ops;
	unsigned int limit = o->timeout_ms ? o->timeout_ms : UP_TIMEOUT_MS_DEFAULT;
	struct ieee80211_scan_request *req;
	long waited;
	int err, rc;

	lkpi_up_reset();
	wiphy_lock(hw->wiphy);
	req = lkpi_up_scan_req(hw, o, &err);
	if (req == NULL) {
		wiphy_unlock(hw->wiphy);
		return r->scan_rc = err;
	}
	r->n_channels = (int)req->req.n_channels;
	printk(KERN_INFO "up: resident: stage 4 hw_scan over %d channels (%s)\n", r->n_channels, o->active ? "active" : "passive");
	r->stages = 4;
	r->scan_rc = ops->hw_scan(hw, up_res.vif, req);
	wiphy_unlock(hw->wiphy);
	if (r->scan_rc == 1) {
		r->scan_state = LKPI_UP_SCAN_NO_OFFLOAD;
		kfree(req);
		return 1;
	}
	if (r->scan_rc != 0) {
		kfree(req);
		return r->scan_rc;
	}
	waited = up_wait_done(limit);
	if (waited >= 0) {
		struct lkpi_up_stats st;

		lkpi_up_stats_get(&st);
		r->wait_ms = (unsigned long)waited;
		r->scan_state = st.scan_aborted ? LKPI_UP_SCAN_ABORTED : LKPI_UP_SCAN_DONE;
		rc = st.scan_aborted ? -ECANCELED : 0;
		kfree(req);
		return rc;
	}
	r->wait_ms = limit;
	r->scan_state = LKPI_UP_SCAN_TIMEOUT;
	printk(KERN_ERR "up: resident: no scan_completed after %u ms - cancelling\n", limit);
	if (ops->cancel_hw_scan != NULL) {
		wiphy_lock(hw->wiphy);
		ops->cancel_hw_scan(hw, up_res.vif);
		wiphy_unlock(hw->wiphy);
	}
	if (up_wait_done(UP_CANCEL_GRACE_MS) < 0) {
		/* the chip may still write into it: leaked on purpose, and the caller must close the radio */
		printk(KERN_ERR "up: resident: the scan never completed, even after cancel - the request is leaked on purpose\n");
		return -EIO;
	}
	kfree(req);
	return -ETIMEDOUT;
}

/* A scan (o->join = 0) or a scan plus a join (o->join = 1), exactly as lkpi_up_run does them, on the started chip.
   A join returns when the link ends or the caller asks it to stop (lkpi_host_service_stop). -EIO means the chip is in
   a state only a close can clear. */
int
lkpi_up_res_request(const struct lkpi_up_opts *o, struct lkpi_up_result *r)
{
	struct lkpi_up_join_opts jo;
	int rc;

	memset(r, 0, sizeof(*r));
	r->join_rc = 1;
	if (!up_res.open)
		return -ENODEV;
	rc = up_res_vif(o->join ? o->sta_addr : (const unsigned char *)"\0\0\0\0\0\0", r);
	if (rc != 0)
		return rc;
	rc = up_res_scan(o, r);
	if (rc != 0 || !o->join || o->join_ssid_len <= 0)
		return rc;
	printk(KERN_INFO "up: resident: stage 5 join\n");
	r->stages = 5;
	memset(&jo, 0, sizeof(jo));
	r->join_rc = lkpi_up_pick_target(o->join_ssid, o->join_ssid_len, &jo);
	/* On the started chip a one-channel join scan takes about 60 ms, and measured on a desktop PC 3 joins in 12 found no
	   reply from the access point in it (-ENOENT) and failed at once. Two more looks cost about 120 ms. */
	for (int again = 0; again < 2 && r->join_rc == -ENOENT && o->scan_freq != 0; again++) {
		printk(KERN_INFO "up: resident: the access point did not answer the join scan - scanning its channel again\n");
		rc = up_res_scan(o, r);
		if (rc != 0)
			return rc;
		memset(&jo, 0, sizeof(jo));
		r->join_rc = lkpi_up_pick_target(o->join_ssid, o->join_ssid_len, &jo);
	}
	if (r->join_rc == 0 && lkpi_up_target_override_on)
		memcpy(jo.bssid, lkpi_up_target_override, 6);
	if (r->join_rc != 0) {
		r->join.stage = LKPI_UP_JOIN_NO_TARGET;
		return 0;
	}
	jo.timeout_ms = o->join_timeout_ms;
	jo.tries = o->join_tries;
	jo.assoc = o->assoc;
	jo.ht = o->ht;
	jo.qos = o->qos;
	jo.wpa = o->wpa;
	jo.dhcp = o->dhcp;
	jo.netif = o->netif;
	jo.netif_ms = o->netif_ms;
	jo.netif_ping = o->netif_ping;
	jo.service = o->service;
	jo.l2 = o->l2;
	jo.internet = o->internet;
	jo.psk_len = o->psk_len;
	if (o->psk_len > 0)
		memcpy(jo.psk, o->psk, sizeof(jo.psk));
	r->join_rc = lkpi_up_mlme_join(up_res.hw, up_res.vif, &jo, &r->join);
	memset(jo.psk, 0, sizeof(jo.psk));
	return 0;
}

void
lkpi_up_res_close(void)
{
	struct ieee80211_hw *hw = up_res.hw;
	const struct ieee80211_ops *ops;

	if (!up_res.open)
		return;
	ops = lkpi_hw_get(hw)->ops;
	wiphy_lock(hw->wiphy);
	if (up_res.vif != NULL) {
		ops->remove_interface(hw, up_res.vif);
		lkpi80211_del_vif(up_res.vif);
		up_res.vif = NULL;
	}
	ops->stop(hw, false);
	wiphy_unlock(hw->wiphy);
	lkpi_rt_remove();
	lkpi_rcu_stop();
	up_res.open = 0;
}
