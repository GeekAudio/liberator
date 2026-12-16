/*
 * lkpi_up_awdl.c
 * RTW89 for macOS
 *
 * AWDL on the radio: the engine (../../awdl/awdl_engine.h) bound to the rtw89 driver and to the kernel extension.
 *
 * The infrastructure link owns the radio. AWDL borrows it one availability window at a time through the driver's
 * remain-on-channel operation — the way an Apple device leaves and returns to its home channel — and gives
 * it straight back in the windows the channel sequence leaves empty. Everything here is additive: with no AWDL
 * interface, or with a driver that cannot leave its channel, this file does nothing at all and the link is untouched.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_up_int.h"

#include <lkpi/host.h>

#include "../../awdl/awdl_engine.h"

/*
 * TWO THREADS REACH THIS FILE, AND THE ENGINE IS NOT SAFE FOR THAT. `lkpi_up_awdl_rx` runs on the rtw89
 *    napi thread (lkpi_napi.c), `lkpi_up_awdl_pump` on the netif service loop — and `struct awdl_eng` holds a
 *    window clock whose adopt path writes six fields in sequence, plus the master address and every counter.
 *    A tick reading a half-updated lattice would take the radio off the infrastructure channel for a duration
 *    computed from a torn aw_us, and the timing IS the product.
 * SO THE ENGINE KEEPS ONE OWNER, the service loop, exactly as this file's own data path does for en1: the
 *    napi thread decides with the PURE classifier (frame bytes only, no engine state), boxes the frame under a
 *    spinlock, and the service loop drains it. No lock is held across a call into the driver, which a lock
 *    around the engine would have required — and which would have invited a lock-ordering problem against the
 *    napi thread's own tx locks.
 */
#define UP_AWDL_BOX	8
struct up_awdl_frame {
	uint8_t		f[AWDL_ENG_FRAME_MAX];
	unsigned	len;
	int		signal;
	uint64_t	mactime;
	int		channel;
};
static struct {
	int				on;
	struct awdl_eng			eng;
	struct up_awdl_frame		box[UP_AWDL_BOX];
	unsigned			boxHead, boxN;
	/* PRINTED WITH %lu IN THE DONE LINE: as an `unsigned` this read 8 bytes of a 4-byte vararg and the
	 *    reported drop count was garbage (clang -Wformat said so and the warning was shipped). */
	unsigned long			boxDrop;
	struct ieee80211_hw		*hw;
	struct ieee80211_vif		*vif;
	struct ieee80211_sta		*sta;
	struct linuxkpi_ieee80211_channel *home;
	const struct lkpi_up_l2_ops	*l2;
	uint8_t				home_channel;
	int				roc;		/* the radio is off its home channel */
	unsigned long			pop_fail, pop_fail_run;
	uint64_t			pop_retry_us;	/* do not spin on a failing user client */
	uint64_t			last_idle_us;	/* last poll while no awdl0 exists */
	uint64_t			last_state_us;	/* last live state line (awdl0 up only) */
	uint64_t			last_mac_us;	/* last read of awdl0's live address */
	int				mac_now;	/* read it on the next pass (awdl0 just changed) */
	unsigned long			msgs, ticks, roc_fail, tx_fail, fltr, fltr_fail;
} up_awdl;
static DEFINE_SPINLOCK(up_awdl_box_lock);

static uint64_t
up_awdl_now_us(void)
{
	return lkpi_host_mono_ns() / 1000ull;
}

/*
 * The time fields peers read are a 32-bit microsecond counter. This chip's own counter is not exposed through the
 * driver's operations, so the host's monotonic clock stands in: what matters to a peer is that the three stamped
 * fields agree with each other and with when the frame actually left, which they do — the receiver corrects by
 * (phy_tx_time - target_tx_time) and reads only differences.
 */
static uint32_t
up_awdl_tsf(void *ctx)
{
	(void)ctx;
	return (uint32_t)up_awdl_now_us();
}

/*
 * The chip answers to one address: the one the station interface owns. Frames addressed to awdl0 are dropped in
 * hardware before the driver ever sees them, so for the time the radio is in an AWDL window the address-1 match is
 * turned off — which is exactly what the driver's FIF_OTHER_BSS does (it clears B_AX_A_A1_MATCH in the receive
 * filter). It goes back on with the home channel, so outside AWDL windows the link receives exactly what it does
 * today. The cost of hearing everything on the channel for those 16 ms is not yet measured.
 */
/*
 * WE PASS A DELTA, AND THAT IS ONLY SAFE BECAUSE OF WHO WE CALL. mac80211's contract says `total_flags` is the
 *    authoritative set, so a caller passing only FIF_OTHER_BSS would clear every other filter bit the link held.
 *    rtw89 does not read it that way: rtw89_ops_configure_filter gates each bit on `changed_flags`
 *    (Linux/rtw89/mac80211.c:323/329/335/341 — ALLMULTI, FCSFAIL, OTHER_BSS, BCN_PRBRESP_PROMISC), so a changed
 *    mask of FIF_OTHER_BSS touches B_AX_A_A1_MATCH and nothing else. If the vendored rtw89 is ever updated,
 *    re-read that function before trusting this: the contract and the implementation disagree and we rely on the
 *    implementation.
 */
static void
up_awdl_other_bss(int on)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(up_awdl.hw)->ops;
	/*
	 * FIF_OTHER_BSS ALONE HEARD NOTHING. Observed in one run: 7,846 windows, 867 hops, 560 sync frames
	 *    out — and another Mac's awdl0 neighbour table listed this radio as a peer, so transmit worked —
	 *    but `rx af 0`. Every AWDL frame is a BROADCAST whose BSSID is 00:25:00:ff:94:73, and the receive filter
	 *    also holds B_AX_A_BC_CAM_MATCH (reg.h:3342, B_BE_ 8206): a broadcast is kept only if its address is in
	 *    the chip's CAM, which holds the home BSS only. rtw89 clears that bit (and B_AX_A_UC_CAM_MATCH) on
	 *    FIF_PROBE_REQ (mac80211.c:352-359) — the flag mac80211 itself sets for a P2P device listening off its
	 *    BSS. Same delta rule as below: each bit is gated on changed_flags, so nothing else moves.
	 */
	const unsigned int mask = FIF_OTHER_BSS | FIF_PROBE_REQ;
	unsigned int flags = on ? mask : 0;

	if (ops->configure_filter == NULL) {
		up_awdl.fltr_fail++;
		return;
	}
	wiphy_lock(up_awdl.hw->wiphy);
	ops->configure_filter(up_awdl.hw, mask, &flags, 0);
	wiphy_unlock(up_awdl.hw->wiphy);
	up_awdl.fltr++;
}

static int
up_awdl_set_channel(void *ctx, uint8_t channel)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(up_awdl.hw)->ops;
	struct linuxkpi_ieee80211_channel *c;
	int duration, rc;

	(void)ctx;
	if (channel == 0 || channel == up_awdl.home_channel) {
		if (!up_awdl.roc)
			return 0;
		wiphy_lock(up_awdl.hw->wiphy);
		rc = ops->cancel_remain_on_channel(up_awdl.hw, up_awdl.vif);
		wiphy_unlock(up_awdl.hw->wiphy);
		/* A FAILED CANCEL USED TO LEAVE THE RADIO OFF-CHANNEL WITH THE FILTER OPEN: this early return
		 *    skipped both `roc = 0` and the filter close, so only roc_fail++ showed it and no later tick
		 *    retried the hop — the link sat on an AWDL channel with B_AX_A_A1_MATCH off. Forget the ROC and
		 *    close the filter either way: a stale ROC inside the driver costs one window, a stuck one the link. */
		up_awdl.roc = 0;
		up_awdl_other_bss(0);
		if (rc != 0) {
			up_awdl.roc_fail++;
			return rc;
		}
		return 0;
	}
	c = lkpi_up_find_channel(up_awdl.hw, channel);
	if (c == NULL) {
		up_awdl.roc_fail++;
		return -ENOENT;
	}
	if (up_awdl.roc) {
		wiphy_lock(up_awdl.hw->wiphy);
		ops->cancel_remain_on_channel(up_awdl.hw, up_awdl.vif);
		wiphy_unlock(up_awdl.hw->wiphy);
		up_awdl.roc = 0;
	}
	duration = (int)(up_awdl.eng.clock.aw_us / 1000u) + 1;	/* one window, rounded up to whole milliseconds */
	wiphy_lock(up_awdl.hw->wiphy);
	rc = ops->remain_on_channel(up_awdl.hw, up_awdl.vif, c, duration, IEEE80211_ROC_TYPE_NORMAL);
	wiphy_unlock(up_awdl.hw->wiphy);
	if (rc != 0) {
		up_awdl.roc_fail++;
		return rc;
	}
	up_awdl.roc = 1;
	up_awdl_other_bss(1);
	return 0;
}

static int
up_awdl_tx_frame(void *ctx, const uint8_t *frame, size_t len)
{
	const struct ieee80211_ops *ops = lkpi_hw_get(up_awdl.hw)->ops;
	struct ieee80211_tx_info *info;
	struct ieee80211_tx_control ctl;
	struct sk_buff *skb;

	(void)ctx;
	if (len == 0 || len > AWDL_ENG_FRAME_MAX)
		return -EMSGSIZE;
	skb = dev_alloc_skb(up_awdl.hw->extra_tx_headroom + len);
	if (skb == NULL) {
		up_awdl.tx_fail++;
		return -ENOMEM;
	}
	skb_reserve(skb, up_awdl.hw->extra_tx_headroom);
	memcpy(skb_put(skb, (unsigned int)len), frame, len);
	info = IEEE80211_SKB_CB(skb);
	memset(info, 0, sizeof(*info));
	info->control.vif = up_awdl.vif;
	info->band = up_awdl.home != NULL ? up_awdl.home->band : NL80211_BAND_2GHZ;
	memset(&ctl, 0, sizeof(ctl));
	ops->tx(up_awdl.hw, &ctl, skb);
	return 0;
}

static int
up_awdl_tx_pop(void *ctx, uint8_t *frame, size_t cap)
{
	(void)ctx;
	return up_awdl.l2->awdl_tx_pop(up_awdl.l2->ctx, frame, (unsigned int)cap);
}

static int
up_awdl_rx_af(void *ctx, const struct rtwl_awdl_af *af)
{
	(void)ctx;
	return up_awdl.l2->awdl_rx_af(up_awdl.l2->ctx, af);
}

static int
up_awdl_rx_data(void *ctx, const uint8_t *eth, size_t len)
{
	(void)ctx;
	return up_awdl.l2->awdl_rx_data(up_awdl.l2->ctx, eth, (unsigned int)len);
}

static int
up_awdl_event(void *ctx, uint32_t msg, const void *data, size_t len)
{
	(void)ctx;
	return up_awdl.l2->awdl_event(up_awdl.l2->ctx, msg, data, (unsigned int)len);
}

int
lkpi_up_awdl_start(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_sta *sta,
    const struct lkpi_up_l2_ops *l2, struct linuxkpi_ieee80211_channel *home)
{
	struct awdl_eng_ops o;
	const struct ieee80211_ops *ops;
	int rc;

	/* THE NAPI THREAD MAY BE INSIDE lkpi_up_awdl_rx RIGHT NOW. Its first test is `up_awdl.on` and its box write
	 *    is under the box lock, so `on` is cleared first and the wipe is done holding that lock — otherwise the
	 *    memset zeroes box[]/boxN from under a frame being queued into it. The lock itself is a separate static. */
	__atomic_store_n(&up_awdl.on, 0, __ATOMIC_RELEASE);
	spin_lock(&up_awdl_box_lock);
	memset(&up_awdl, 0, sizeof(up_awdl));
	spin_unlock(&up_awdl_box_lock);
	if (hw == NULL || vif == NULL || l2 == NULL)
		return -EINVAL;
	if (l2->awdl_pop == NULL || l2->awdl_tx_pop == NULL || l2->awdl_rx_af == NULL || l2->awdl_rx_data == NULL ||
	    l2->awdl_event == NULL)
		return -ENOSYS;		/* the kernel side has no AWDL interface: nothing to serve */
	ops = lkpi_hw_get(hw)->ops;
	if (ops == NULL || ops->tx == NULL || ops->remain_on_channel == NULL || ops->cancel_remain_on_channel == NULL ||
	    ops->configure_filter == NULL) {
		/*
		 * Without a way off the home channel the engine would transmit AWDL frames into the infrastructure
		 * link's channel at AWDL's times. Refuse loudly instead: AWDL stays off, the link is untouched.
		 */
		printk(KERN_ERR "up: awdl: the driver cannot leave its channel or open its receive filter — AWDL is off\n");
		return -EOPNOTSUPP;
	}
	memset(&o, 0, sizeof(o));
	o.ctx = &up_awdl;
	o.set_channel = up_awdl_set_channel;
	o.tx_frame = up_awdl_tx_frame;
	o.tx_pop = up_awdl_tx_pop;
	o.rx_af = up_awdl_rx_af;
	o.rx_data = up_awdl_rx_data;
	o.event = up_awdl_event;
	o.tsf = up_awdl_tsf;
	up_awdl.hw = hw;
	up_awdl.vif = vif;
	up_awdl.sta = sta;
	up_awdl.home = home;
	up_awdl.l2 = l2;
	up_awdl.home_channel = (uint8_t)(home != NULL ? home->hw_value : 0);
	rc = awdl_eng_init(&up_awdl.eng, &o, up_awdl.home_channel);
	if (rc != 0)
		return rc;
	up_awdl.on = 1;
	printk(KERN_INFO "up: awdl: engine armed, home channel %u\n", up_awdl.home_channel);
	return 0;
}

void
lkpi_up_awdl_pump(void)
{
	struct rtwl_awdl_msg m;
	uint64_t now;
	int k;

	if (!up_awdl.on)
		return;
	now = up_awdl_now_us();
	/*
	 * Polling the kernel extension on every pass of the link loop (~265 calls a
	 * second) while no awdl0 existed coincided with airportd re-sending ASSOCIATE 8 times and tearing the link down
	 * 3 times on one boot; the previous daemon did 1-2 and 0. Each poll takes the extension's gate, the one
	 * airportd's own requests need. Until awdl0 exists, ask ten times a second and do nothing else.
	 */
	if (!up_awdl.eng.up) {
		if (up_awdl.last_idle_us != 0 && now - up_awdl.last_idle_us < 100000)
			return;
		up_awdl.last_idle_us = now;
	}
	/* a user client that just refused a pop is not asked again this instant (see the pop failure path) */
	if (up_awdl.pop_retry_us != 0 && now < up_awdl.pop_retry_us)
		return;
	/* drain what the napi thread boxed — on THIS thread, so the engine still has exactly one owner */
	for (;;) {
		struct up_awdl_frame e;

		spin_lock(&up_awdl_box_lock);
		if (up_awdl.boxN == 0) { spin_unlock(&up_awdl_box_lock); break; }
		e = up_awdl.box[up_awdl.boxHead];
		up_awdl.boxHead = (up_awdl.boxHead + 1) % UP_AWDL_BOX;
		up_awdl.boxN--;
		spin_unlock(&up_awdl_box_lock);
		awdl_eng_rx(&up_awdl.eng, e.f, e.len, now,
		    (uint8_t)(e.channel > 0 ? e.channel : up_awdl.home_channel), (int32_t)e.signal, 0,
		    (uint32_t)e.mactime);
	}
	for (k = 0; k < 8; k++) {
		int n = up_awdl.l2->awdl_pop(up_awdl.l2->ctx, &m);

		if (n < 0) {
			/* THIS USED TO TURN AWDL OFF FOR THE LIFE OF THE DAEMON, and only lkpi_up_awdl_start could
			 *    bring it back. One failed IOConnectCallStructMethod — the user client being re-established
			 *    is enough — killed AWDL permanently, and the log blamed the extension. The failure is
			 *    counted, the next poll backs off so we do not spin on it, and the window stays open. */
			up_awdl.pop_fail++;
			up_awdl.pop_fail_run++;
			up_awdl.pop_retry_us = now + 100000;	/* ten tries a second while it is failing */
			if (up_awdl.pop_fail_run == 1 || (up_awdl.pop_fail_run % 64) == 0)
				printk(KERN_INFO "up: awdl: the extension refused a pop (%lu in a row, %lu total) — "
				    "retrying, AWDL stays on\n", up_awdl.pop_fail_run, up_awdl.pop_fail);
			break;
		}
		up_awdl.pop_fail_run = 0;
		if (n == 0 || m.kind == RTWL_AWDL_K_NONE)
			break;
		awdl_eng_msg(&up_awdl.eng, &m, now);
		up_awdl.msgs++;
		if (m.kind == RTWL_AWDL_K_VIF)
			up_awdl.mac_now = 1;	/* the message carries the creation address: correct it at once */
		/*
		 * DIAGNOSTIC: the raw bytes of every setting and template the family sends, so each field's meaning
		 * is read from a real value instead of guessed. 219 (AWDL_ENCRYPTION_KEYS) is key material: never printed.
		 */
		if ((m.kind == RTWL_AWDL_K_STATE && m.type != 219) || m.kind == RTWL_AWDL_K_TEMPLATE) {
			/* printk lines are capped at 1024 bytes (LINE_MAX_LKPI): 256 bytes = 512 hex characters a line */
			char hx[2 * 256 + 1];
			unsigned off, i, n, tot = m.len < sizeof(m.data) ? m.len : sizeof(m.data);

			for (off = 0; off < tot || off == 0; off += 256) {
				n = tot - off < 256 ? tot - off : 256;
				for (i = 0; i < n; i++)
					snprintf(hx + 2 * i, 3, "%02x", m.data[off + i]);
				hx[2 * n] = 0;
				printk(KERN_INFO "up: awdl: raw %s %u len %u @%u: %s\n",
				    m.kind == RTWL_AWDL_K_TEMPLATE ? "template" : "state", m.type, m.len, off, hx);
				if (tot == 0)
					break;
			}
		}
	}
	/* awdl0's live address, once a second and right after awdl0 changes (the family rotates it) */
	if (up_awdl.eng.up && (up_awdl.mac_now || now - up_awdl.last_mac_us >= 1000000)) {
		uint8_t mac[6];

		up_awdl.mac_now = 0;
		up_awdl.last_mac_us = now;
		if (lkpi_host_netif_lladdr("awdl0", mac) == 0)
			awdl_eng_set_mac(&up_awdl.eng, mac, now);
	}
	awdl_eng_tick(&up_awdl.eng, now);
	up_awdl.ticks++;
	/*
	 * The done line is printed only when AWDL stops, so a running engine was invisible: the family
	 * enabled AWDL (template + SYNC_ENABLED arrived) and nothing could say whether the lattice ever started.
	 * One line every 5 s while awdl0 is up, and none while it is not.
	 */
	if (up_awdl.eng.up && now - up_awdl.last_state_us >= 5000000) {
		const struct awdl_eng *e = &up_awdl.eng;

		up_awdl.last_state_us = now;
		printk(KERN_INFO "up: awdl: state — composed %lu (%lu refused, last rc %d), mac moved %lu, "
		    "msgs %lu, tmpl %lu (len %u, %lu refused, %lu no-master), "
		    "master %02x:%02x:%02x:%02x:%02x:%02x%s, self %02x:%02x:%02x:%02x:%02x:%02x, clock %s "
		    "(aw %u us, %u chan), windows %lu, evt %lu, sync %lu (%lu refused), oob %lu (%lu refused), "
		    "state %lu (%lu refused), rx af %lu (self %lu, peer %lu, last peer "
		    "%02x:%02x:%02x:%02x:%02x:%02x x%lu rssi %d [%d..%d] ch %u), "
		    "adopt %lu/%lu/%lu, hops %lu, channel %d\n",
		    e->st.compose, e->st.compose_refused, e->compose_rc, e->st.mac_moved,
		    up_awdl.msgs, e->st.tmpl, e->tmpl_len, e->st.tmpl_refused, e->st.tmpl_no_master,
		    e->master[0], e->master[1], e->master[2], e->master[3], e->master[4], e->master[5],
		    e->self_master ? " (us)" : (e->have_master ? "" : " (none)"),
		    e->mac[0], e->mac[1], e->mac[2], e->mac[3], e->mac[4], e->mac[5],
		    e->clock.valid ? "valid" : "not started", e->clock.aw_us, e->clock.nchan,
		    e->st.aw, e->st.evt, e->st.psf, e->st.psf_refused, e->st.oob, e->st.oob_refused,
		    e->st.state_set, e->st.state_refused, e->st.rx_af,
		    e->st.af_self, e->st.af_peer,
		    e->st.last_peer[0], e->st.last_peer[1], e->st.last_peer[2],
		    e->st.last_peer[3], e->st.last_peer[4], e->st.last_peer[5], e->st.last_peer_n,
		    e->st.last_peer_rssi, e->st.last_peer_rssi_min, e->st.last_peer_rssi_max,
		    (unsigned)e->st.last_peer_chan,
		    e->st.adopt, e->st.adopt_refused,
		    e->st.adopt_skipped, e->st.hop, e->channel);
	}
}

/*
 * Offer one received frame to AWDL. Returns 1 when AWDL took it, so the infrastructure paths never see an AWDL
 * frame and AWDL never sees theirs.
 */
int
lkpi_up_awdl_rx(const uint8_t *d, unsigned len, int signal, uint64_t mactime, int channel)
{
	int kind;

	if (!up_awdl.on || d == NULL || len > AWDL_ENG_FRAME_MAX)
		return 0;
	/* THE DECISION IS PURE: awdl_rx_classify reads the frame bytes and nothing else, so it is safe on the
	 *    napi thread, and the engine is never entered from here. */
	kind = awdl_rx_classify(d, len);
	if (kind != AWDL_RX_ACTION && kind != AWDL_RX_DATA)
		return 0;
	spin_lock(&up_awdl_box_lock);
	if (up_awdl.boxN >= UP_AWDL_BOX) {
		up_awdl.boxDrop++;              /* bounded: a dropped AWDL frame is a lost frame, never a stall */
		spin_unlock(&up_awdl_box_lock);
		return 1;                       /* still ours: no link path may see an AWDL frame */
	}
	{
		struct up_awdl_frame *e = &up_awdl.box[(up_awdl.boxHead + up_awdl.boxN) % UP_AWDL_BOX];

		memcpy(e->f, d, len);
		e->len = len; e->signal = signal; e->mactime = mactime; e->channel = channel;
		up_awdl.boxN++;
	}
	spin_unlock(&up_awdl_box_lock);
	return 1;
}

void
lkpi_up_awdl_stop(void)
{
	if (!up_awdl.on)
		return;
	/* the napi thread stops boxing frames before anything below is torn down */
	__atomic_store_n(&up_awdl.on, 0, __ATOMIC_RELEASE);
	if (up_awdl.roc)
		up_awdl_set_channel(NULL, 0);
	printk(KERN_INFO "up: awdl: done — %lu ticks, %lu messages, windows %lu, sync frames %lu (%lu refused), "
	    "data tx %lu (%lu refused), rx af %lu, rx data %lu (%lu encrypted), hops %lu (%lu failed), "
	    "filter changes %lu (%lu failed), boxed drops %lu, refused pops %lu, templates withdrawn %lu\n",
	    up_awdl.ticks, up_awdl.msgs, up_awdl.eng.st.aw, up_awdl.eng.st.psf, up_awdl.eng.st.psf_refused,
	    up_awdl.eng.st.tx_data, up_awdl.eng.st.tx_refused, up_awdl.eng.st.rx_af, up_awdl.eng.st.rx_data,
	    up_awdl.eng.st.rx_protected, up_awdl.eng.st.hop, up_awdl.roc_fail, up_awdl.fltr, up_awdl.fltr_fail,
	    up_awdl.boxDrop, up_awdl.pop_fail, up_awdl.eng.st.tmpl_withdrawn);
}
