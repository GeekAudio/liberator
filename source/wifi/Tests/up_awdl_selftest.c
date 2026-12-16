/*
 * up_awdl_selftest.c
 * RTW89 for macOS
 *
 * Host self-test of the AWDL RADIO half -- lkpi_up_awdl.c, the file that turns the engine's decisions into
 * remain_on_channel, cancel_remain_on_channel and configure_filter calls, and that polls the kernel extension.
 * The driver, the kernel extension and the radio are all mocked; only this file's own policy is under test.
 *
 * Why it exists: this file had NO tests. Two defects found in review lived here and neither could have been
 * caught -- a failed cancel_remain_on_channel left the radio off its home channel with the receive filter open,
 * and one failed pop from the kernel extension turned AWDL off for the life of the daemon. Each is an arm below
 * whose name says what must be true, and each fails on the code as it was.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
/*
 * The file under test is INCLUDED, not linked: its state and its policy functions are static, and the
 * alternative is test-only entry points in shipping code. Nothing in lkpi_up_awdl.c knows about this test.
 */
#include "lkpi_up_int.h"
#include "lkpi_80211.h"
#include "rtwl_awdl.h"

/*
 * NO <stdio.h> OR <string.h> HERE: this translation unit is built with the daemon's own -nostdinc
 *    compat include tree, where the SDK's <strings.h> does not compile. printk is the runtime's real one
 *    (Daemon/rt/lkpi_printf.c) and the locks are the runtime's real ones (Daemon/rt/lkpi_sync.c), both
 *    linked in -- the test replaces the driver and the kernel extension, not the compat layer.
 */

static int checks, failures;

static void
check(const char *name, int ok, long got, long want)
{
	checks++;
	if (!ok)
		failures++;
	printk("  %s %s (got %ld, want %ld)\n", ok ? "ok  " : "FAIL", name, got, want);
}

/* ─── the radio the driver would be ────────────────────────────────────────────────────────────────────── */
static struct {
	int	roc_calls, cancel_calls, filter_calls;
	int	roc_rc, cancel_rc;		/* what the driver answers */
	int	last_channel;
	unsigned last_changed, last_total;
	int	no_filter_op;
} radio;

static int
mock_roc(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ieee80211_channel *c, int dur,
    enum ieee80211_roc_type t)
{
	(void)hw; (void)vif; (void)dur; (void)t;
	radio.roc_calls++;
	radio.last_channel = c != NULL ? c->hw_value : -1;
	return radio.roc_rc;
}

static int
mock_cancel(struct ieee80211_hw *hw, struct ieee80211_vif *vif)
{
	(void)hw; (void)vif;
	radio.cancel_calls++;
	return radio.cancel_rc;
}

/* start() refuses a driver that cannot transmit, so the radio needs this too; AWDL frames do not go out here */
static void
mock_tx(struct ieee80211_hw *hw, struct ieee80211_tx_control *ctl, struct sk_buff *skb)
{
	(void)hw; (void)ctl; (void)skb;
}

static void
mock_filter(struct ieee80211_hw *hw, unsigned int changed, unsigned int *total, u64 mc)
{
	(void)hw; (void)mc;
	radio.filter_calls++;
	radio.last_changed = changed;
	radio.last_total = total != NULL ? *total : 0u;
}

/* ─── the kernel extension the user client would be ────────────────────────────────────────────────────── */
static struct {
	int		pop_calls, pop_rc;
	unsigned	served;
	struct rtwl_awdl_msg next;
} kext;

static int
l2_awdl_pop(void *ctx, struct rtwl_awdl_msg *m)
{
	(void)ctx;
	kext.pop_calls++;
	if (kext.pop_rc < 0)
		return kext.pop_rc;
	if (kext.next.kind == RTWL_AWDL_K_NONE)
		return 0;
	*m = kext.next;
	kext.next.kind = RTWL_AWDL_K_NONE;
	kext.served++;
	return 1;
}
static int l2_awdl_tx_pop(void *c, unsigned char *f, unsigned n) { (void)c; (void)f; (void)n; return 0; }
static int l2_awdl_rx_af(void *c, const struct rtwl_awdl_af *a) { (void)c; (void)a; return 0; }
static int l2_awdl_rx_data(void *c, const unsigned char *e, unsigned n) { (void)c; (void)e; (void)n; return 0; }
static int l2_awdl_event(void *c, unsigned m, const void *d, unsigned n)
{ (void)c; (void)m; (void)d; (void)n; return 0; }

/*
 * The channel list the real lkpi_up_find_channel walks, and the real monotonic clock: NEITHER is stubbed.
 * A stub for either would have collided with the runtime object that defines it, and the real ones cost only
 * one band here -- so the arms exercise the actual lookup, and the back-off arm waits on the actual clock.
 */
#define HOME_CH		4
static struct linuxkpi_ieee80211_channel chans[3];
static struct ieee80211_supported_band band;

#include "../Daemon/rt/up/lkpi_up_awdl.c"	/* the file under test, with its statics in reach */

/* ─── the arms ──────────────────────────────────────────────────────────────────────────────────────────── */
static struct ieee80211_ops mops;
static struct lkpi_hw *lh;
static struct wiphy *wip;
static struct ieee80211_vif vif;
static struct ieee80211_sta sta;
static struct lkpi_up_l2_ops l2;

static void
arm_setup(void)
{
	memset(&radio, 0, sizeof(radio));
	memset(&kext, 0, sizeof(kext));
	radio.roc_rc = 0;
	radio.cancel_rc = 0;
	kext.pop_rc = 0;
	kext.next.kind = RTWL_AWDL_K_NONE;
}

int
main(void)
{
	static unsigned char lhbuf[1 << 16], wipbuf[1 << 16];
	int rc;

	printk("awdl radio half\n");
	lh = (struct lkpi_hw *)lhbuf;
	wip = (struct wiphy *)wipbuf;
	mutex_init(&wip->mtx);
	lh->ops = &mops;
	lh->hw.wiphy = wip;
	mops.tx = mock_tx;
	mops.remain_on_channel = mock_roc;
	mops.cancel_remain_on_channel = mock_cancel;
	mops.configure_filter = mock_filter;
	chans[0].hw_value = HOME_CH;
	chans[1].hw_value = 40;
	chans[2].hw_value = 149;
	band.channels = chans;
	band.n_channels = 3;
	wip->bands[NL80211_BAND_2GHZ] = &band;
	l2.awdl_pop = l2_awdl_pop;
	l2.awdl_tx_pop = l2_awdl_tx_pop;
	l2.awdl_rx_af = l2_awdl_rx_af;
	l2.awdl_rx_data = l2_awdl_rx_data;
	l2.awdl_event = l2_awdl_event;

	/* 1 — it refuses to arm without the kernel-extension operations it must have */
	arm_setup();
	{
		struct lkpi_up_l2_ops half = l2;

		half.awdl_rx_data = NULL;
		check("the radio half refuses to arm with an incomplete l2 contract",
		    lkpi_up_awdl_start(&lh->hw, &vif, &sta, &half, &chans[0]) != 0,
		    lkpi_up_awdl_start(&lh->hw, &vif, &sta, &half, &chans[0]), -1);
	}

	/* 2 — armed, and nothing has been asked of the radio yet */
	arm_setup();
	rc = lkpi_up_awdl_start(&lh->hw, &vif, &sta, &l2, &chans[0]);
	check("it arms on the home channel", rc == 0 && radio.roc_calls == 0 && radio.filter_calls == 0,
	    radio.roc_calls, 0);

	/* 3 — a hop to an AWDL channel takes the radio AND opens the receive filter */
	{
		rc = up_awdl_set_channel(NULL, 40);
		check("a hop asks the driver for the channel and opens the filter",
		    rc == 0 && radio.roc_calls == 1 && radio.last_channel == 40 && radio.filter_calls == 1 &&
		    (radio.last_changed & FIF_OTHER_BSS) && (radio.last_total & FIF_OTHER_BSS),
		    radio.last_channel, 40);
		/* FIF_OTHER_BSS alone left B_AX_A_BC_CAM_MATCH set and every AWDL broadcast was dropped */
		check("  including FIF_PROBE_REQ, which lifts the CAM match that drops AWDL's broadcasts",
		    radio.last_changed == (FIF_OTHER_BSS | FIF_PROBE_REQ) && radio.last_total == (FIF_OTHER_BSS | FIF_PROBE_REQ),
		    (long)radio.last_total, (long)(FIF_OTHER_BSS | FIF_PROBE_REQ));

		/* 4 — coming home cancels the stay and CLOSES the filter */
		rc = up_awdl_set_channel(NULL, 0);
		check("coming home cancels the stay and closes the filter (both bits named, both cleared)",
		    rc == 0 && radio.cancel_calls == 1 && radio.filter_calls == 2 && radio.last_total == 0 &&
		    radio.last_changed == (FIF_OTHER_BSS | FIF_PROBE_REQ),
		    (long)radio.last_total, 0);

		/* 5 — THE DEFECT: a FAILED cancel must still close the filter and forget the stay */
		radio.cancel_rc = -5;
		up_awdl_set_channel(NULL, 40);			/* away again */
		radio.filter_calls = 0;
		rc = up_awdl_set_channel(NULL, 0);
		check("a failed cancel still closes the filter, so the link is never left wide open",
		    radio.filter_calls == 1 && radio.last_total == 0, (long)radio.last_total, 0);
		radio.cancel_rc = 0;
		radio.roc_calls = 0;
		up_awdl_set_channel(NULL, 40);
		check("and the stay is forgotten, so the next hop is actually requested", radio.roc_calls == 1,
		    radio.roc_calls, 1);
		up_awdl_set_channel(NULL, 0);
	}

	/* 6 — THE SECOND DEFECT: one refused pop must NOT end AWDL */
	arm_setup();
	lkpi_up_awdl_start(&lh->hw, &vif, &sta, &l2, &chans[0]);
	kext.pop_rc = -1;
	lkpi_up_awdl_pump();
	check("a refused pop does not turn AWDL off", up_awdl.on == 1, up_awdl.on, 1);
	check("and it is counted", up_awdl.pop_fail == 1, (long)up_awdl.pop_fail, 1);

	/* 7 — and it backs off instead of spinning on the failing user client */
	{
		int before = kext.pop_calls;

		lkpi_up_awdl_pump();			/* at once: inside the back-off window */
		check("it backs off instead of spinning on a failing user client", kext.pop_calls == before,
		    kext.pop_calls - before, 0);
		msleep(120);				/* past the 100 ms back-off, on the real clock */
		kext.pop_rc = 0;
		lkpi_up_awdl_pump();
		check("and it comes back on its own once the extension answers again", kext.pop_calls > before,
		    kext.pop_calls - before, 1);
	}
	lkpi_up_awdl_stop();

	printk("awdl radio selftest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
