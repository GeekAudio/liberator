/*
 * mac80211_ext_selftest.c
 * RTW89 for macOS
 *
 * Gates for find_sta_by_ifaddr, tx_status_ext and send_bar (Daemon/rt/mac80211/lkpi_80211_iter.c and _rxtx.c), on the real skb and
 * host layers with a fake upper half and a fake driver tx. No system header here: see idr_tasklet_selftest.c.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include "../Daemon/rt/mac80211/lkpi_80211.h"

extern void say(const char *s);
extern void say_n(const char *s, int n, int f);
extern void *fake_calloc(unsigned long n);

static int failures, checks;
#define CHECK(name, cond) do { checks++; if (!(cond)) { failures++; say("  FAIL: " name); } else say("  ok    " name); } while (0)

/* what the linked files expect from the rest of the layer */
struct lkpi80211_stats lkpi80211_stats;
int linuxkpi_debug_80211;
const char *lkpi_dev_name(const struct device *d) { (void)d; return "gate"; }
void *lkpi_arena_alloc(size_t n, u64 *handle, dma_addr_t *iova) { *handle = 0; *iova = 0; return fake_calloc(n); }
void lkpi_arena_free(u64 handle) { (void)handle; }
void lkpi80211_nosink(const char *fn, unsigned long *n, const char *what) { (void)fn; (void)n; (void)what; }
struct ieee80211_txq *lkpi80211_add_txq(struct ieee80211_hw *h, struct ieee80211_vif *v, struct ieee80211_sta *s, uint8_t t, int ac)
{ (void)h; (void)v; (void)s; (void)t; (void)ac; return NULL; }
void lkpi80211_del_txq(struct ieee80211_txq *q) { (void)q; }
void lkpi80211_unschedule_txq(struct ieee80211_hw *h, struct ieee80211_txq *q) { (void)h; (void)q; }
int lkpi80211_ac_from_tid(uint8_t tid) { (void)tid; return 0; }

static struct sk_buff *status_skb;
static bool status_acked;
static void fake_tx_status(struct ieee80211_hw *hw, struct sk_buff *skb, bool acked) { (void)hw; status_skb = skb; status_acked = acked; }
static struct lkpi80211_upper upper = { .name = "gate", .tx_status = fake_tx_status };
const struct lkpi80211_upper *lkpi80211_upper(void) { return &upper; }

static struct sk_buff *tx_skb;
static struct ieee80211_sta *tx_sta;
static void fake_tx(struct ieee80211_hw *hw, struct ieee80211_tx_control *c, struct sk_buff *skb) { (void)hw; tx_sta = c->sta; tx_skb = skb; }
static const struct ieee80211_ops ops = { .tx = fake_tx };

int main(void)
{
	static struct lkpi_hw lhw;
	static struct lkpi_vif lv1, lv2;
	static struct lkpi_sta ls1, ls2, ls3;
	static const uint8_t a1[6] = { 2, 0, 0, 0, 0, 1 }, a2[6] = { 2, 0, 0, 0, 0, 2 }, peer[6] = { 4, 0, 0, 0, 0, 9 }, other[6] = { 4, 0, 0, 0, 0, 8 };

	lhw.ops = &ops;
	INIT_LIST_HEAD(&lhw.stas);
	lv1.lhw = lv2.lhw = &lhw;
	memcpy(lv1.vif.addr, a1, 6);
	memcpy(lv2.vif.addr, a2, 6);
	ls1.vif = &lv1.vif; memcpy(ls1.sta.addr, peer, 6);
	ls2.vif = &lv2.vif; memcpy(ls2.sta.addr, peer, 6);	/* the same peer address on the second interface */
	ls3.vif = &lv2.vif; memcpy(ls3.sta.addr, other, 6);
	list_add_tail(&ls1.entry, &lhw.stas);
	list_add_tail(&ls2.entry, &lhw.stas);
	list_add_tail(&ls3.entry, &lhw.stas);

	say("== find_sta_by_ifaddr");
	CHECK("the peer on the first interface", linuxkpi_ieee80211_find_sta_by_ifaddr(&lhw.hw, peer, a1) == &ls1.sta);
	CHECK("the same peer address on the second interface is another station", linuxkpi_ieee80211_find_sta_by_ifaddr(&lhw.hw, peer, a2) == &ls2.sta);
	CHECK("no interface address: the first match", linuxkpi_ieee80211_find_sta_by_ifaddr(&lhw.hw, other, NULL) == &ls3.sta);
	CHECK("a peer that is on the other interface is not found", linuxkpi_ieee80211_find_sta_by_ifaddr(&lhw.hw, other, a1) == NULL);
	CHECK("an unknown address or a NULL one is not found", linuxkpi_ieee80211_find_sta_by_ifaddr(&lhw.hw, a1, NULL) == NULL &&
	    linuxkpi_ieee80211_find_sta_by_ifaddr(&lhw.hw, NULL, NULL) == NULL);

	say("== tx_status_ext");
	{
		struct sk_buff *skb = dev_alloc_skb(64);
		struct ieee80211_tx_info other_info;
		struct ieee80211_tx_status st;

		memset(&st, 0, sizeof(st));
		memset(&other_info, 0, sizeof(other_info));
		IEEE80211_SKB_CB(skb)->flags = 0;
		st.skb = skb;
		st.info = NULL;
		linuxkpi_ieee80211_tx_status_ext(&lhw.hw, &st);
		CHECK("a frame goes to the upper half, not acked when its own info says so", status_skb == skb && !status_acked);
		status_skb = NULL;
		other_info.flags = IEEE80211_TX_STAT_ACK;
		st.info = &other_info;
		linuxkpi_ieee80211_tx_status_ext(&lhw.hw, &st);
		CHECK("the ACK is read from the info the driver passed, not the frame's", status_skb == skb && status_acked);
		status_skb = NULL;
		st.skb = NULL;
		linuxkpi_ieee80211_tx_status_ext(&lhw.hw, &st);
		CHECK("a report without a frame is counted and settles nothing", status_skb == NULL && lkpi80211_stats.txstat_ext_no_skb == 1);
		linuxkpi_ieee80211_tx_status_ext(&lhw.hw, NULL);
		CHECK("a NULL report is ignored", status_skb == NULL);
	}

	say("== send_bar");
	{
		uint8_t ra[6];
		const uint8_t *p;

		memcpy(ra, peer, 6);
		linuxkpi_ieee80211_send_bar(&lv1.vif, ra, 5, 0x123);
		CHECK("the driver's tx is called with a frame", tx_skb != NULL && tx_skb->len == 20);
		p = tx_skb ? tx_skb->data : (const uint8_t *)ra;
		CHECK("frame control is control frame, subtype block ack request (0x0084)", p[0] == 0x84 && p[1] == 0x00);
		CHECK("duration 0, receiver is the peer, transmitter is the interface", p[2] == 0 && p[3] == 0 && memcmp(p + 4, peer, 6) == 0 && memcmp(p + 10, a1, 6) == 0);
		CHECK("BAR control: compressed bitmap, normal ack, TID 5 (0x5004)", p[16] == 0x04 && p[17] == 0x50);
		CHECK("starting sequence 0x123 sits in the high 12 bits (0x1230)", p[18] == 0x30 && p[19] == 0x12);
		CHECK("the transmit control names the station", tx_sta == &ls1.sta);
		CHECK("the frame is tied to its interface", IEEE80211_SKB_CB(tx_skb)->control.vif == &lv1.vif);
		tx_skb = NULL;
		linuxkpi_ieee80211_send_bar(NULL, ra, 0, 0);
		linuxkpi_ieee80211_send_bar(&lv1.vif, NULL, 0, 0);
		CHECK("a NULL interface or address sends nothing", tx_skb == NULL);
	}
	say_n("checks and failures:", checks, failures);
	return failures ? 1 : 0;
}
