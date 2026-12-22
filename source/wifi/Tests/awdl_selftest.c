/*
 * awdl_selftest.c
 * RTW89 for macOS
 *
 * Host self-test of the AWDL frame layer and availability-window clock. Each check is a named sentence; the process
 * exits non-zero if any fails.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "../Daemon/awdl/awdl_clock.h"
#include "../Daemon/awdl/awdl_data.h"
#include "../Daemon/awdl/awdl_engine.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

static int failures, checks;

static void
check(const char *name, int ok, long got, long want)
{
	checks++;
	if (!ok)
		failures++;
	printf("  %s %s (got %ld, want %ld)\n", ok ? "ok  " : "FAIL", name, got, want);
}

/* A master-indication frame with a 73-byte synchronization TLV and a 16-entry, 4-AW-per-slot sequence. */
static size_t
build_mif(uint8_t *b, uint16_t seq, uint16_t remaining, uint16_t tx_counter, uint32_t phy, uint32_t target)
{
	static const uint8_t seqch[16][2] = {
		{ 0x1e, 38 }, { 0x1e, 38 }, { 0x1d, 151 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0x1e, 38 },
		{ 0x2b, 6 }, { 0x1e, 38 }, { 0x1d, 151 }, { 0x1e, 38 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0x1e, 38 },
	};
	uint8_t *v;
	size_t n = 0;
	int i;

	memset(b, 0, 256);
	b[n++] = 0x7f; b[n++] = 0x00; b[n++] = 0x17; b[n++] = 0xf2; b[n++] = 0x08; b[n++] = 0x10; b[n++] = 3; b[n++] = 0;
	memcpy(b + 8, &phy, 4); memcpy(b + 12, &target, 4); n = 16;
	b[n++] = 2; b[n++] = 2; b[n++] = 0; b[n++] = 0xaa; b[n++] = 0xbb;	/* an unrelated TLV first */
	b[n++] = AWDL_TLV_SYNC_PARAMS; b[n++] = 73; b[n++] = 0;
	v = b + n;
	v[AWDL_SP_NEXT_AW_CHANNEL] = 40;
	memcpy(v + AWDL_SP_TX_COUNTER, &tx_counter, 2);
	v[AWDL_SP_MASTER_CHANNEL] = 6;
	v[AWDL_SP_AW_PERIOD] = 16;
	v[AWDL_SP_AF_PERIOD] = 110;
	memcpy(v + AWDL_SP_REMAINING, &remaining, 2);
	memcpy(v + AWDL_SP_AW_SEQ, &seq, 2);
	v[AWDL_SP_CHAN_COUNT] = 15; v[AWDL_SP_CHAN_ENCODING] = 1; v[AWDL_SP_CHAN_STEP] = 3;
	for (i = 0; i < 16; i++) { v[AWDL_SP_CHAN_LIST + 2 * i] = seqch[i][0]; v[AWDL_SP_CHAN_LIST + 2 * i + 1] = seqch[i][1]; }
	return n + 73;
}


/* ---------------------------------------------------------------------------------------------------------------
 * The engine: the window schedule, the channel policy, the sync-frame cadence and both data directions, all driven
 * by a simulated clock through the operations table. No radio and no kernel take part.
 */

#define ARM_HOME	4u	/* the infrastructure link's channel in these arms */

static const uint8_t bcast6[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

struct mock {
	uint8_t		chan;
	int		nhop;
	uint8_t		chanlog[80];
	int		nchanlog;
	uint8_t		tx[AWDL_ENG_FRAME_MAX];
	size_t		txlen;
	int		ntx_action, ntx_data;
	uint8_t		txq[4][64];
	size_t		txqlen[4];
	int		txn, txi;
	int		naf, ndata;
	uint8_t		afsrc[6];
	uint32_t	afchan, aflen;
	uint8_t		up[64];
	size_t		uplen;
	int		nev;
	struct rtwl_awdl_aw_start aw;
	uint32_t	tsf;
};

static int
mock_set_channel(void *ctx, uint8_t channel)
{
	struct mock *m = ctx;

	m->chan = channel;
	m->nhop++;
	if (m->nchanlog < (int)sizeof(m->chanlog))
		m->chanlog[m->nchanlog++] = channel;
	return 0;
}

static int
mock_tx_frame(void *ctx, const uint8_t *frame, size_t len)
{
	struct mock *m = ctx;
	int kind;

	if (len > sizeof(m->tx))
		return -EMSGSIZE;
	memcpy(m->tx, frame, len);
	m->txlen = len;
	kind = awdl_rx_classify(frame, len);
	if (kind == AWDL_RX_ACTION)
		m->ntx_action++;
	else if (kind == AWDL_RX_DATA)
		m->ntx_data++;
	return 0;
}

static int
mock_tx_pop(void *ctx, uint8_t *frame, size_t cap)
{
	struct mock *m = ctx;
	size_t n;

	if (m->txi >= m->txn)
		return 0;
	n = m->txqlen[m->txi];
	if (n > cap)
		return -EMSGSIZE;
	memcpy(frame, m->txq[m->txi], n);
	m->txi++;
	return (int)n;
}

static int
mock_rx_af(void *ctx, const struct rtwl_awdl_af *af)
{
	struct mock *m = ctx;

	memcpy(m->afsrc, af->src, 6);
	m->afchan = af->channel;
	m->aflen = af->len;
	m->naf++;
	return 0;
}

static int
mock_rx_data(void *ctx, const uint8_t *eth, size_t len)
{
	struct mock *m = ctx;

	m->uplen = len > sizeof(m->up) ? sizeof(m->up) : len;
	memcpy(m->up, eth, m->uplen);
	m->ndata++;
	return 0;
}

static int
mock_event(void *ctx, uint32_t msg, const void *data, size_t len)
{
	struct mock *m = ctx;

	if (msg == RTWL_AWDL_AW_START && len == sizeof(m->aw))
		memcpy(&m->aw, data, len);
	m->nev++;
	return 0;
}

static uint32_t
mock_tsf(void *ctx)
{
	return ((struct mock *)ctx)->tsf;
}

static void
mock_ops(struct awdl_eng_ops *o, struct mock *m)
{
	memset(o, 0, sizeof(*o));
	memset(m, 0, sizeof(*m));
	o->ctx = m;
	o->set_channel = mock_set_channel;
	o->tx_frame = mock_tx_frame;
	o->tx_pop = mock_tx_pop;
	o->rx_af = mock_rx_af;
	o->rx_data = mock_rx_data;
	o->event = mock_event;
	o->tsf = mock_tsf;
}

/* One message as the kext hands it over. */
static void
msg_init(struct rtwl_awdl_msg *m, uint32_t kind, uint32_t type, const void *data, size_t len)
{
	memset(m, 0, sizeof(*m));
	m->kind = kind;
	m->type = type;
	m->len = (uint32_t)len;
	if (len > 0)
		memcpy(m->data, data, len);
}

/* Name the master inside a built frame's synchronization TLV, as the family does in its template. */
static void
set_master(uint8_t *body, size_t len, const uint8_t *mac)
{
	size_t off, vlen;

	if (awdl_tlv_find(body, len, AWDL_TLV_SYNC_PARAMS, &off, &vlen) == 0 && vlen >= AWDL_SP_MASTER + 6)
		memcpy(body + off + AWDL_SP_MASTER, mac, 6);
}

static void
engine_arms(void)
{
	static const uint8_t mac[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	static const uint8_t peer[6] = { 0x06, 0xaa, 0xbb, 0xcc, 0xdd, 0xee };
	static const uint8_t stranger[6] = { 0x0a, 0x99, 0x88, 0x77, 0x66, 0x55 };
	/* The control channel of each slot of build_mif's sequence; four windows per slot. */
	static const uint8_t slotch[16] = { 40, 40, 149, 0, 0, 0, 0, 40, 6, 40, 149, 40, 0, 0, 0, 40 };
	struct awdl_eng_ops o;
	struct awdl_eng e;
	struct mock m;
	struct rtwl_awdl_msg msg;
	struct awdl_slot s;
	struct awdl_sync_fields sf;
	uint8_t body[256], vif[7], frame[AWDL_ENG_FRAME_MAX], eth[60];
	uint64_t t0 = 5000000, now;
	size_t len, blen;
	const uint8_t *bp;
	int i, n, bad = 0, had = 0;

	printf("awdl engine\n");

	mock_ops(&o, &m);
	{
		struct awdl_eng_ops half = o;

		half.tx_frame = NULL;
		check("an engine missing a radio operation refuses to start", awdl_eng_init(&e, &half, ARM_HOME) == -EINVAL,
		    awdl_eng_init(&e, &half, ARM_HOME), -EINVAL);
	}
	check("an engine with every operation starts", awdl_eng_init(&e, &o, ARM_HOME) == 0,
	    awdl_eng_init(&e, &o, ARM_HOME), 0);
	{
		int i;

		for (i = 0; i < 5000; i++)
			awdl_eng_tick(&e, t0 + (uint64_t)i * 1000);
	}
	/* the old engine called the radio on its first idle tick; with no awdl0 it must not */
	check("with no awdl0, 5000 ticks make ZERO radio calls", m.nhop == 0, m.nhop, 0);
	check("an idle engine believes it is on the home channel", awdl_eng_channel(&e) == ARM_HOME, awdl_eng_channel(&e), ARM_HOME);

	/* awdl0 appears and the family hands down a template naming US as master. */
	vif[0] = 1;
	memcpy(vif + 1, mac, 6);
	msg_init(&msg, RTWL_AWDL_K_VIF, 0, vif, sizeof(vif));
	check("awdl0 coming up is accepted", awdl_eng_msg(&e, &msg, t0) == 0, awdl_eng_msg(&e, &msg, t0), 0);
	len = build_mif(body, 0, 16, 64, 0, 0);
	set_master(body, len, mac);
	msg_init(&msg, RTWL_AWDL_K_TEMPLATE, 151, body, len);
	awdl_eng_msg(&e, &msg, t0);
	check("the template starts the window clock when the family elected us master", e.st.tmpl == 1 && e.clock.valid,
	    (long)e.st.tmpl, 1);
	{
		struct awdl_eng_ops o3;
		struct mock m3;
		struct awdl_eng e3;
		uint8_t none[256];
		size_t nl;

		mock_ops(&o3, &m3);
		awdl_eng_init(&e3, &o3, ARM_HOME);
		msg_init(&msg, RTWL_AWDL_K_VIF, 0, vif, sizeof(vif));
		awdl_eng_msg(&e3, &msg, t0);
		nl = build_mif(none, 0, 16, 64, 0, 0);		/* build_mif leaves the master address zero */
		msg_init(&msg, RTWL_AWDL_K_TEMPLATE, 151, none, nl);
		awdl_eng_msg(&e3, &msg, t0);
		awdl_eng_tick(&e3, t0 + 100);
		check("a template with no master yet is counted and the radio is left alone",
		    e3.st.tmpl_no_master == 1 && !e3.clock.valid && awdl_eng_channel(&e3) == ARM_HOME && m3.nhop == 0,
		    (long)e3.st.tmpl_no_master, 1);
	}
	msg.len = RTWL_AWDL_TMPL_MAX + 1;
	awdl_eng_msg(&e, &msg, t0);
	check("a template longer than the family's own buffer is refused", e.st.tmpl_refused == 1 && e.st.tmpl == 1,
	    (long)e.st.tmpl_refused, 1);

	/* Walk one whole channel sequence: 16 slots of 4 windows of 16 TU = 1.048 s. */
	m.nchanlog = 0;
	for (i = 0; i < 64; i++) {
		now = t0 + (uint64_t)i * 16 * AWDL_TU_US + 200;
		m.tsf = (uint32_t)now;
		awdl_eng_tick(&e, now);
	}
	check("one availability window is entered per window of the lattice", e.st.aw == 64, (long)e.st.aw, 64);
	awdl_eng_tick(&e, t0 + 63 * 16 * (uint64_t)AWDL_TU_US + 400);
	check("a second tick inside the same window does not enter it twice", e.st.aw == 64, (long)e.st.aw, 64);
	check("one window-start event per window", e.st.evt == 64, (long)e.st.evt, 64);
	check("the last window-start event is numbered by that window's sequence", m.aw.aw_counter == 63,
	    (long)m.aw.aw_counter, 63);
	/* The family byte-swaps this field on the way in, so it leaves here big-endian. */
	check("the window-start event carries the radio clock big-endian",
	    m.aw.fw_time == (((m.tsf >> 24) | ((m.tsf >> 8) & 0xff00u) | ((m.tsf << 8) & 0xff0000u) | (m.tsf << 24))),
	    (long)m.aw.fw_time, (long)m.tsf);
	check("the window-start event names this window's channel and the elected master",
	    m.aw.channel == 40 && memcmp(m.aw.master, mac, 6) == 0, (long)m.aw.channel, 40);
	for (i = 0; i < 64; i++)
		if (awdl_clock_at(&e.clock, t0 + (uint64_t)i * 16 * AWDL_TU_US + 200, &s) != 0 || s.channel != slotch[i / 4])
			bad++;
	check("the channel sequence advances one slot every four windows", bad == 0, bad, 0);
	check("the radio hopped once per channel change, not once per window", m.nchanlog == 10, m.nchanlog, 10);
	check("a window with no channel gives the radio back to the infrastructure link",
	    m.chanlog[1] == 149 && m.chanlog[2] == ARM_HOME, m.chanlog[2], ARM_HOME);

	/*
	 * The action-frame period is 110 TU and a window is 16 TU, so a sync frame becomes due every 6.9 windows and
	 * is held back in the windows the sequence leaves empty: 6 frames over this sequence.
	 */
	check("the sync frame goes out on the action-frame period, not every window", e.st.psf == 6, (long)e.st.psf, 6);
	check("no sync frame was refused", e.st.psf_refused == 0, (long)e.st.psf_refused, 0);
	check("every transmitted frame so far was an action frame", m.ntx_action == (int)e.st.psf && m.ntx_data == 0,
	    m.ntx_action, (long)e.st.psf);
	bp = awdl_action_body(m.tx, m.txlen, &blen);
	check("the frame goes out from awdl0's own address", bp != NULL && memcmp(m.tx + 10, mac, 6) == 0, m.tx[10], mac[0]);
	if (bp != NULL && awdl_sync_read(bp, blen, &sf) == 0 && awdl_clock_at(&e.clock, e.last_psf_us, &s) == 0) {
		struct awdl_slot next;

		check("the frame carries the sequence number of the window it left in", sf.aw_seq == s.seq, sf.aw_seq, s.seq);
		check("the frame carries this window's remaining time", sf.remaining == s.remaining, sf.remaining, s.remaining);
		check("the frame carries this window's counter to the next channel slot", sf.tx_counter == s.tx_counter,
		    sf.tx_counter, s.tx_counter);
		awdl_clock_at(&e.clock, s.aw_start_us + e.clock.aw_us, &next);
		check("the frame names the next window's channel", sf.next_aw_channel == next.channel, sf.next_aw_channel,
		    next.channel);
	} else {
		check("the transmitted frame reads back", 0, 0, 1);
	}

	/* Data the family queued: wrapped, sent inside the window, refused in the window's tail. */
	memset(eth, 0, sizeof(eth));
	memcpy(eth, peer, 6);
	memcpy(eth + 6, mac, 6);
	eth[12] = 0x08;
	eth[13] = 0x00;
	for (i = 0; i < 20; i++)
		eth[14 + i] = (uint8_t)i;
	m.txn = 1;
	m.txi = 0;
	m.txqlen[0] = 34;
	memcpy(m.txq[0], eth, 34);
	msg_init(&msg, RTWL_AWDL_K_TXREADY, 0, NULL, 0);
	awdl_eng_msg(&e, &msg, t0);
	now = t0 + 64 * 16 * (uint64_t)AWDL_TU_US + 200;	/* window 64: slot 0, channel 40 */
	m.tsf = (uint32_t)now;
	awdl_eng_tick(&e, now);
	check("data the family queued is sent inside the window", e.st.tx_data == 1, (long)e.st.tx_data, 1);
	check("what went out is an AWDL data frame", m.ntx_data == 1, m.ntx_data, 1);
	n = awdl_data_decap(m.tx, m.txlen, frame, sizeof(frame));
	check("that frame carries the family's bytes unchanged", n == 34 && memcmp(frame, eth, 34) == 0, n, 34);
	m.txn = 1;
	m.txi = 0;
	msg_init(&msg, RTWL_AWDL_K_TXREADY, 0, NULL, 0);
	awdl_eng_msg(&e, &msg, t0);
	awdl_clock_at(&e.clock, now, &s);
	m.tsf = (uint32_t)(s.aw_start_us + e.clock.aw_us - 500);
	awdl_eng_tick(&e, s.aw_start_us + e.clock.aw_us - 500);
	check("a transmit is refused in the window's last microseconds", e.st.tx_refused == 1 && e.st.tx_data == 1,
	    (long)e.st.tx_refused, 1);

	/* A one-shot frame from the family: it must go to the peer the family named, at +0x04. */
	{
		uint8_t oob[0x38 + 24];

		memset(oob, 0, sizeof(oob));
		memcpy(oob + 0x04, peer, 6);		/* the destination, per sendUnicastMI */
		memcpy(oob + 0x16, bcast6, 6);		/* the AWDL BSSID sits here — never the destination */
		oob[0x28] = 24;
		memcpy(oob + 0x38, body, 24 > len ? len : 24);
		len = build_mif(body, 0, 16, 64, 0, 0);
		memcpy(oob + 0x38, body, 24);
		msg_init(&msg, RTWL_AWDL_K_OOB, 149, oob, sizeof(oob));
		m.ntx_action = 0;
		awdl_eng_msg(&e, &msg, t0);
		check("a one-shot frame is addressed to the peer the family named, not to the BSSID",
		    e.st.oob == 1 && memcmp(m.tx + 4, peer, 6) == 0, m.tx[4], peer[0]);
		check("and it is sent from awdl0's own address", memcmp(m.tx + 10, mac, 6) == 0, m.tx[10], mac[0]);
	}

	/* Reception, with the family's master elected elsewhere. */
	{
		struct awdl_eng_ops o2;
		struct mock m2;
		struct awdl_eng e2;
		uint64_t base;

		mock_ops(&o2, &m2);
		awdl_eng_init(&e2, &o2, ARM_HOME);
		vif[0] = 1;
		memcpy(vif + 1, mac, 6);
		msg_init(&msg, RTWL_AWDL_K_VIF, 0, vif, sizeof(vif));
		awdl_eng_msg(&e2, &msg, t0);
		len = build_mif(body, 0, 16, 64, 0, 0);
		set_master(body, len, peer);
		msg_init(&msg, RTWL_AWDL_K_TEMPLATE, 151, body, len);
		awdl_eng_msg(&e2, &msg, t0);
		check("a template naming a peer as master does not start a lattice of our own", !e2.clock.valid,
		    e2.clock.valid, 0);
		awdl_eng_tick(&e2, t0 + 100);
		check("with no lattice yet the radio is left on the infrastructure channel",
		    awdl_eng_channel(&e2) == ARM_HOME && m2.nhop == 0, awdl_eng_channel(&e2), ARM_HOME);

		len = build_mif(body, 100, 9, 25, 2000400, 2000000);
		set_master(body, len, peer);
		n = awdl_action_frame(bcast6, peer, body, len, frame, sizeof(frame));
		check("the master's frame is taken in and passed up",
		    awdl_eng_rx(&e2, frame, (size_t)n, t0 + 1000, 40, -40, 12, 1) == AWDL_RX_ACTION, (long)e2.st.rx_af, 1);
		check("the frame handed up names the sender, the channel and the body length",
		    memcmp(m2.afsrc, peer, 6) == 0 && m2.afchan == 40 && m2.aflen == len, (long)m2.aflen, (long)len);
		check("the master's frame moved our clock", e2.st.adopt == 1 && e2.clock.valid, (long)e2.st.adopt, 1);
		base = e2.clock.base_us;

		len = build_mif(body, 500, 9, 25, 3000400, 3000000);
		set_master(body, len, stranger);
		n = awdl_action_frame(bcast6, stranger, body, len, frame, sizeof(frame));
		awdl_eng_rx(&e2, frame, (size_t)n, t0 + 2000, 40, -40, 12, 2);
		check("a stranger's frame is passed up but never moves our clock",
		    e2.st.adopt_skipped == 1 && e2.clock.base_us == base && e2.st.rx_af == 2, (long)e2.st.adopt_skipped, 1);

		n = awdl_data_encap(eth, 34, 7, 0, frame, sizeof(frame), &had);
		check("a received AWDL data frame is handed up as Ethernet",
		    awdl_eng_rx(&e2, frame, (size_t)n, t0 + 3000, 40, -40, 12, 3) == AWDL_RX_DATA && m2.ndata == 1 &&
		    m2.uplen == 34 && memcmp(m2.up, eth, 34) == 0, (long)m2.uplen, 34);
		frame[21] ^= 1;
		check("a frame on another BSSID is not AWDL to the engine",
		    awdl_eng_rx(&e2, frame, (size_t)n, t0 + 4000, 40, -40, 12, 4) == AWDL_RX_OTHER, (long)e2.st.rx_other, 1);
		frame[21] ^= 1;		/* the AWDL BSSID back, and now the peer has encrypted the frame */
		frame[1] |= 0x40;
		awdl_eng_rx(&e2, frame, (size_t)n, t0 + 4100, 40, -40, 12, 5);
		check("an encrypted AWDL data frame is counted, never silently dropped", e2.st.rx_protected == 1,
		    (long)e2.st.rx_protected, 1);

		memset(body, 0xa5, 0x18);
		msg_init(&msg, RTWL_AWDL_K_STATE, 116, body, 0x18);
		check("a state set of the family's own size is stored",
		    awdl_eng_msg(&e2, &msg, t0) == 0 && e2.st.state_set == 1, (long)e2.st.state_set, 1);
		bp = awdl_eng_state(&e2, 116, &blen);
		check("that state reads back byte for byte", bp != NULL && blen == 0x18 && memcmp(bp, body, 0x18) == 0,
		    (long)blen, 0x18);
		msg_init(&msg, RTWL_AWDL_K_STATE, 116, body, 0x17);
		check("a state set whose length disagrees with the family's size is refused",
		    awdl_eng_msg(&e2, &msg, t0) == -EINVAL && e2.st.state_refused == 1, (long)e2.st.state_refused, 1);
		msg_init(&msg, RTWL_AWDL_K_STATE, 999, body, 8);
		check("a type that is not in the size table is never copied",
		    awdl_eng_msg(&e2, &msg, t0) == -EINVAL && e2.st.state_refused == 2, (long)e2.st.state_refused, 2);

		vif[0] = 0;
		msg_init(&msg, RTWL_AWDL_K_VIF, 0, vif, sizeof(vif));
		awdl_eng_msg(&e2, &msg, t0);
		awdl_eng_tick(&e2, t0 + 5000);
		check("awdl0 going away gives the radio back and forgets the lattice",
		    awdl_eng_channel(&e2) == ARM_HOME && m2.nhop == 0 && !e2.clock.valid && !e2.up, awdl_eng_channel(&e2), ARM_HOME);
	}

	/* awdl0 disappearing while the radio is AWAY must bring it home with a real call */
	{
		uint64_t tt = t0 + (uint64_t)64 * 16 * AWDL_TU_US;
		int k, before;

		for (k = 0; k < 20000 && awdl_eng_channel(&e) == ARM_HOME; k++)
			awdl_eng_tick(&e, tt + (uint64_t)k * 1000);
		check("the running engine does leave home for an AWDL channel", awdl_eng_channel(&e) != ARM_HOME,
		    awdl_eng_channel(&e), 40);
		before = m.nhop;
		vif[0] = 0;
		msg_init(&msg, RTWL_AWDL_K_VIF, 0, vif, sizeof(vif));
		awdl_eng_msg(&e, &msg, tt);
		check("awdl0 going away while the radio is away calls it home", m.nhop == before + 1 && m.chan == ARM_HOME &&
		    awdl_eng_channel(&e) == ARM_HOME, m.chan, ARM_HOME);
		for (k = 0; k < 2000; k++)
			awdl_eng_tick(&e, tt + 30000000 + (uint64_t)k * 1000);
		check("after awdl0 is gone, further ticks make no radio calls", m.nhop == before + 1, m.nhop - before, 1);
	}

	/*
	 * Two arms for two defects found in review. (1) AWDL_ENG_FRAME_MAX was 1600 -- the size of a data frame the
	 * family queues -- used as the bound on frames the engine BUILDS, so a one-shot payload the kernel extension
	 * accepts (up to RTWL_AWDL_OOB_MAX) was refused here, counted, and never transmitted. (2) a type 151 of
	 * length 0 is the family WITHDRAWING the template; it was counted as malformed, which left tmpl_len alone and
	 * went on announcing a lattice the family had just taken down.
	 */
	{
		struct awdl_eng_ops o5;
		struct mock m5;
		struct awdl_eng e5;
		static uint8_t big[RTWL_AWDL_OOB_HDR + RTWL_AWDL_OOB_MAX];
		unsigned long psf_before;
		int k;

		mock_ops(&o5, &m5);
		awdl_eng_init(&e5, &o5, ARM_HOME);
		vif[0] = 1;
		memcpy(vif + 1, mac, 6);
		msg_init(&msg, RTWL_AWDL_K_VIF, 0, vif, sizeof(vif));
		awdl_eng_msg(&e5, &msg, t0);
		len = build_mif(body, 0, 16, 64, 0, 0);
		set_master(body, len, mac);
		msg_init(&msg, RTWL_AWDL_K_TEMPLATE, 151, body, len);
		awdl_eng_msg(&e5, &msg, t0);

		memset(big, 0, sizeof(big));
		memcpy(big + 0x04, peer, 6);
		big[0x28] = (uint8_t)(RTWL_AWDL_OOB_MAX & 0xff);
		big[0x29] = (uint8_t)(RTWL_AWDL_OOB_MAX >> 8);
		memcpy(big + RTWL_AWDL_OOB_HDR, body, len);	/* a real AWDL body, then zero padding to the maximum */
		msg_init(&msg, RTWL_AWDL_K_OOB, 149, big, sizeof(big));
		awdl_eng_msg(&e5, &msg, t0);
		check("a one-shot frame at the contract's maximum payload is built and sent",
		    e5.st.oob == 1 && e5.st.oob_refused == 0 && m5.txlen == RTWL_AWDL_OOB_MAX + 24,
		    (long)m5.txlen, (long)RTWL_AWDL_OOB_MAX + 24);

		for (k = 0; k < 4000; k++)
			awdl_eng_tick(&e5, t0 + (uint64_t)k * 1000);
		check("the lattice did transmit sync frames before the withdrawal", e5.st.psf > 0, (long)e5.st.psf, 1);
		psf_before = e5.st.psf;
		msg_init(&msg, RTWL_AWDL_K_TEMPLATE, 151, body, 0);
		awdl_eng_msg(&e5, &msg, t0 + 4000000);
		check("a type 151 of length 0 is a withdrawal, not a malformed template",
		    e5.st.tmpl_withdrawn == 1 && e5.tmpl_len == 0 && e5.st.tmpl_refused == 0,
		    (long)e5.st.tmpl_withdrawn, 1);
		for (k = 0; k < 4000; k++)
			awdl_eng_tick(&e5, t0 + 4000000 + (uint64_t)k * 1000);
		check("and the withdrawn frame is never transmitted again", e5.st.psf == psf_before,
		    (long)(e5.st.psf - psf_before), 0);

		/* The OOB length bands nothing used to feed: a payload above the contract, and a length field that
		 * disagrees with the message. Both must be refused, and the refusal must be the counted one. */
		{
			unsigned long ref = e5.st.oob_refused;

			big[0x28] = (uint8_t)((RTWL_AWDL_OOB_MAX + 1) & 0xff);
			big[0x29] = (uint8_t)((RTWL_AWDL_OOB_MAX + 1) >> 8);
			msg_init(&msg, RTWL_AWDL_K_OOB, 149, big, sizeof(big));
			awdl_eng_msg(&e5, &msg, t0);
			check("a one-shot payload above the contract is refused, not clamped",
			    e5.st.oob_refused == ref + 1 && e5.st.oob == 1, (long)e5.st.oob_refused, (long)ref + 1);

			big[0x28] = 24; big[0x29] = 0;		/* says 24 bytes; the message carries far more */
			msg_init(&msg, RTWL_AWDL_K_OOB, 149, big, sizeof(big));
			awdl_eng_msg(&e5, &msg, t0);
			check("a length field that disagrees with the message is refused",
			    e5.st.oob_refused == ref + 2, (long)e5.st.oob_refused, (long)ref + 2);

			msg_init(&msg, RTWL_AWDL_K_OOB, 149, big, RTWL_AWDL_OOB_HDR - 1);
			awdl_eng_msg(&e5, &msg, t0);
			check("an OOB message shorter than its own header is refused",
			    e5.st.oob_refused == ref + 3, (long)e5.st.oob_refused, (long)ref + 3);
		}
	}
}

/* ---------------------------------------------------------------------------------------------------------------
 * The composer: what the firmware adds to the family's TLV-only template. Inputs are the EXACT bytes the family
 * sent (rtw89d raw dump); the reference is a frame captured on the air from an Apple device.
 */
static const uint8_t st116[24] = {
	0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
	0x6e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static const uint8_t st132[8] = {
	0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00,
};
static uint8_t st129[400];
static const uint8_t st129_head[208] = {
	0x01, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x03, 0x00, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x95, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x95, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x95, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x95, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x95, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x95, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x95, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static const uint8_t st_tmpl[136] = {
	0x06, 0x09, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x28, 0x00, 0x06,
	0x90, 0x43, 0x57, 0x2b, 0xa8, 0x06, 0x90, 0x43, 0x57, 0x2b, 0xa8, 0x08, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x41, 0x00, 0x00, 0x00, 0x41, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x0c, 0x2f, 0x00, 0x23, 0x9f, 0x55, 0x53, 0x00, 0x07,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x06, 0x90, 0x43, 0x57, 0x2b, 0xa8, 0x04,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x6d, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x6e, 0x00, 0x00, 0x00, 0x11, 0x0e, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x15, 0x02, 0x00, 0x71, 0x01, 0x14,
	0x06, 0x00, 0x06, 0x90, 0x43, 0x57, 0x2b, 0xa8,
};

/* TLV 04 from a frame captured on the air from an Apple device (frame 1, whose sender address is inside the bytes): the constants we copy are checked against it */
static const uint8_t apple04[73] = {
	0x28, 0x18, 0x00, 0x06, 0x00, 0x10, 0x00, 0x6e, 0x00, 0x00, 0x10, 0x10, 0x00, 0x10, 0x00, 0x08,
	0x00, 0x03, 0x03, 0x03, 0x03, 0x52, 0xcc, 0xad, 0xb9, 0xbb, 0x9f, 0x04, 0x00, 0x02, 0x00, 0x00,
	0x00, 0x0f, 0x01, 0x00, 0x03, 0xff, 0xff,
};

static void
compose_arms(void)
{
	static const uint8_t old_mac[6] = { 0xe2, 0xa3, 0x88, 0x0b, 0x68, 0x2d };	/* creation address */
	static const uint8_t live_mac[6] = { 0x06, 0x90, 0x43, 0x57, 0x2b, 0xa8 };	/* after rotation */
	static const uint8_t want_ch[16] = { 149, 149, 149, 149, 0, 0, 0, 0, 6, 149, 149, 149, 0, 0, 0, 0 };
	static const uint8_t want_order[] = { 0x04, 0x12, 0x05, 0x06, 0x18, 0x0c, 0x11, 0x15, 0x14 };
	struct awdl_compose c;
	struct awdl_sync_fields sf;
	struct awdl_eng_ops o;
	struct awdl_eng e;
	struct mock m;
	struct rtwl_awdl_msg msg;
	uint8_t body[RTWL_AWDL_TMPL_MAX], bad[256], vif[7];
	size_t off, vlen, p;
	int n, rc, i, same, order_ok, k;
	uint64_t t0 = 9000000, now;

	printf("awdl composer\n");
	memset(st129, 0, sizeof(st129));
	memcpy(st129, st129_head, sizeof(st129_head));

	rc = awdl_compose_from_state(&c, st116, st129, st132, st_tmpl, sizeof(st_tmpl));
	check("the family's settings read at their measured offsets", rc == 0 && c.aw_period == 16 && c.af_period == 110 &&
	    c.master_channel == 6 && c.nchan == 16 && c.step == 3, c.af_period, 110);
	n = awdl_compose_sync_body(&c, body, sizeof(body));
	check("the TLV-only template composes into a whole frame", n > 0, n, 16 + 76 + 44 + 24 + (long)sizeof(st_tmpl));
	check("  of exactly header + 04 + 12 + 05 + the family's bytes", n == 16 + 76 + 44 + 24 + (int)sizeof(st_tmpl),
	    n, 16 + 76 + 44 + 24 + (long)sizeof(st_tmpl));
	check("the composed frame passes the AWDL header check", awdl_af_check(body, (size_t)n) == 0,
	    awdl_af_check(body, (size_t)n), 0);
	rc = awdl_sync_read(body, (size_t)n, &sf);
	check("its sync TLV reads back the family's timing (AW 16 TU, AF 110 TU)", rc == 0 && sf.aw_period == 16 &&
	    sf.af_period == 110 && sf.master_channel == 6, sf.af_period, 110);
	check("its master is the one the family elected (election v2 +0)", memcmp(sf.master, live_mac, 6) == 0,
	    sf.master[0], live_mac[0]);
	same = sf.nchan == 16 && sf.step == 4;
	for (i = 0; i < 16; i++)
		same = same && sf.channel[i] == want_ch[i];
	check("its channel sequence is the family's 129, slot for slot, 4 windows per slot", same, sf.nchan, 16);
	p = AWDL_FIXED_LEN; k = 0; order_ok = 1;
	while (p + 3 <= (size_t)n && k < (int)sizeof(want_order)) {
		order_ok = order_ok && body[p] == want_order[k];
		k++;
		p += 3 + (size_t)(body[p + 1] | body[p + 2] << 8);
	}
	check("TLV order is Apple's on-air order: 04 12 05, then the family's 06 18 0c 11 15 14",
	    order_ok && k == (int)sizeof(want_order) && p == (size_t)n, k, (long)sizeof(want_order));
	awdl_tlv_find(body, (size_t)n, AWDL_TLV_SYNC_PARAMS, &off, &vlen);
	check("TLV 04 is Apple's length for 16 slots (73)", vlen == 73, (long)vlen, 73);
	check("  and its copied constants equal Apple's frame (flags, extension limits, presence, encoding, fill)",
	    memcmp(body + off + 9, apple04 + 9, 2) == 0 && memcmp(body + off + 17, apple04 + 17, 4) == 0 &&
	    body[off + 27] == apple04[27] && memcmp(body + off + 33, apple04 + 33, 6) == 0, body[off + 27], apple04[27]);
	check("  and every timing word is left for the stamp (counter, remaining, sequence zero)",
	    body[off + 1] == 0 && body[off + 2] == 0 && body[off + 15] == 0 && body[off + 16] == 0 &&
	    body[off + 29] == 0 && body[off + 30] == 0, body[off + 15], 0);
	awdl_tlv_find(body, (size_t)n, AWDL_TLV_CHAN_SEQ, &off, &vlen);
	check("TLV 12 is Apple's length for 16 slots (41), with (6, class 81) where Apple has it",
	    vlen == 41 && body[off + 6 + 16] == 6 && body[off + 6 + 17] == 81, (long)vlen, 41);
	awdl_tlv_find(body, (size_t)n, AWDL_TLV_ELECTION, &off, &vlen);
	check("TLV 05 carries the elected master and the family's metrics (65 and 65)", vlen == 21 &&
	    memcmp(body + off + 5, live_mac, 6) == 0 && body[off + 11] == 0x41 && body[off + 15] == 0x41, body[off + 15], 0x41);

	/* refusals: each must fire */
	memcpy(bad, st_tmpl, sizeof(st_tmpl));
	bad[12] = 0x77;		/* the template's second TLV (after 06 of 9 bytes) is election v2: rename it */
	c.tlvs = bad;
	check("a template that names no master (no election v2) is refused",
	    awdl_compose_sync_body(&c, body, sizeof(body)) == -ENOENT, awdl_compose_sync_body(&c, body, sizeof(body)), -ENOENT);
	memcpy(bad, st_tmpl, sizeof(st_tmpl));
	bad[0] = AWDL_TLV_SYNC_PARAMS;
	check("a template that already carries timing is not double-composed",
	    awdl_compose_sync_body(&c, body, sizeof(body)) == -EEXIST, awdl_compose_sync_body(&c, body, sizeof(body)), -EEXIST);
	memcpy(bad, st_tmpl, sizeof(st_tmpl));
	bad[1] = 0xff;
	check("a template whose TLV chain runs past its end is refused",
	    awdl_compose_sync_body(&c, body, sizeof(body)) == -EMSGSIZE, awdl_compose_sync_body(&c, body, sizeof(body)), -EMSGSIZE);
	c.tlvs = st_tmpl;
	c.aw_period = 0;
	check("a zero AW period (116 not yet sent) is refused",
	    awdl_compose_sync_body(&c, body, sizeof(body)) == -EINVAL, awdl_compose_sync_body(&c, body, sizeof(body)), -EINVAL);
	check("a buffer too small for the frame is refused", (c.aw_period = 16,
	    awdl_compose_sync_body(&c, body, 100) == -EMSGSIZE), awdl_compose_sync_body(&c, body, 100), -EMSGSIZE);
	{
		uint8_t z129[400];

		memset(z129, 0, sizeof(z129));
		check("a channel sequence with no slots is refused",
		    awdl_compose_from_state(&c, st116, z129, st132, st_tmpl, sizeof(st_tmpl)) == -ERANGE,
		    awdl_compose_from_state(&c, st116, z129, st132, st_tmpl, sizeof(st_tmpl)), -ERANGE);
	}

	/* the engine, in the order the family actually sent things */
	mock_ops(&o, &m);
	awdl_eng_init(&e, &o, ARM_HOME);
	vif[0] = 1;
	memcpy(vif + 1, old_mac, 6);
	msg_init(&msg, RTWL_AWDL_K_VIF, 0, vif, sizeof(vif));
	awdl_eng_msg(&e, &msg, t0);
	msg_init(&msg, RTWL_AWDL_K_TEMPLATE, 151, st_tmpl, sizeof(st_tmpl));
	awdl_eng_msg(&e, &msg, t0);
	check("a TLV-only template before its settings waits (counted, no clock, no radio call)",
	    e.st.compose == 0 && e.st.compose_refused == 1 && !e.clock.valid && m.nhop == 0, (long)e.st.compose_refused, 1);
	msg_init(&msg, RTWL_AWDL_K_STATE, 116, st116, sizeof(st116));
	awdl_eng_msg(&e, &msg, t0);
	msg_init(&msg, RTWL_AWDL_K_STATE, 132, st132, sizeof(st132));
	awdl_eng_msg(&e, &msg, t0);
	msg_init(&msg, RTWL_AWDL_K_STATE, 129, st129, sizeof(st129));
	awdl_eng_msg(&e, &msg, t0);
	check("the last setting arriving composes the frame", e.st.compose >= 1 && e.tmpl_len > 0, (long)e.st.compose, 1);
	for (i = 0; i < 200; i++)
		awdl_eng_tick(&e, t0 + (uint64_t)i * 1000);
	check("NEGATIVE: with the stale creation address the engine does not think it is master (no clock, no frames)",
	    !e.self_master && !e.clock.valid && e.st.psf == 0, (long)e.st.psf, 0);
	awdl_eng_set_mac(&e, live_mac, t0 + 200000);
	check("awdl0's live address makes the family's election ours and starts the clock",
	    e.self_master && e.clock.valid && e.st.mac_moved == 1, (long)e.clock.valid, 1);
	m.ntx_action = 0;
	for (i = 0; i < 2000; i++) {
		now = t0 + 200000 + (uint64_t)i * 1000;
		m.tsf = (uint32_t)now;
		awdl_eng_tick(&e, now);
	}
	/* 110 TU = 112.6 ms, but half the sequence's slots are idle (channel 0) and no frame goes out in an idle
	 * window: three per 262 ms active stretch, two stretches per 1.048 s sequence → 11-12 in 2 s. */
	check("sync frames go out on the family's 110 TU cadence, only in AWDL windows (11-12 in 2 s)",
	    e.st.psf >= 11 && e.st.psf <= 12, (long)e.st.psf, 12);
	{
		size_t blen = 0;
		const uint8_t *bp = m.ntx_action ? awdl_action_body(m.tx, m.txlen, &blen) : NULL;

		check("each one is sent FROM awdl0's live address", m.ntx_action > 0 && memcmp(m.tx + 10, live_mac, 6) == 0,
		    m.ntx_action, 1);
		check("  and carries the family's TLVs byte for byte after ours", bp != NULL && blen >= sizeof(st_tmpl) &&
		    memcmp(bp + blen - sizeof(st_tmpl), st_tmpl, sizeof(st_tmpl)) == 0, (long)blen, 16 + 144 + (long)sizeof(st_tmpl));
	}
	awdl_eng_set_mac(&e, live_mac, now);
	check("reading the same address again changes nothing", e.st.mac_moved == 1, (long)e.st.mac_moved, 1);
}

/* One OOB message as the kext forwards it: the 0x38 request (fields Brcm reads) then the payload. */
static void
oob_msg(struct rtwl_awdl_msg *m, uint32_t type, const uint8_t *dest, uint32_t offset_us, uint32_t bitmap,
    const uint8_t *payload, uint16_t plen)
{
	uint8_t d[RTWL_AWDL_OOB_HDR + 0x200];

	memset(d, 0, sizeof(d));
	memcpy(d + 0x04, dest, 6);
	memcpy(d + 0x0c, &offset_us, 4);
	memcpy(d + 0x10, &bitmap, 4);
	memcpy(d + 0x28, &plen, 2);
	memcpy(d + RTWL_AWDL_OOB_HDR, payload, plen);
	msg_init(m, RTWL_AWDL_K_OOB, type, d, RTWL_AWDL_OOB_HDR + plen);
}

static void
mi_arms(void)
{
	static const uint8_t live_mac[6] = { 0x06, 0x90, 0x43, 0x57, 0x2b, 0xa8 };
	static const uint8_t peer[6] = { 0x52, 0xcc, 0xad, 0xb9, 0xbb, 0x9f };
	/* the family's MI payload: its sync TLVs plus one service response (02), as buildMasterIndicationTemplate */
	uint8_t pay[sizeof(st_tmpl) + 8];
	struct awdl_eng_ops o;
	struct awdl_eng e;
	struct mock m;
	struct rtwl_awdl_msg msg;
	uint8_t vif[7];
	uint64_t t0 = 20000000, now, base;
	size_t blen = 0;
	const uint8_t *bp;
	int i, sent_early;

	printf("awdl master indication\n");
	memcpy(pay, st_tmpl, sizeof(st_tmpl));
	pay[sizeof(st_tmpl)] = 0x02; pay[sizeof(st_tmpl) + 1] = 5; pay[sizeof(st_tmpl) + 2] = 0;
	memcpy(pay + sizeof(st_tmpl) + 3, "\x11\x22\x33\x44\x55", 5);

	mock_ops(&o, &m);
	awdl_eng_init(&e, &o, ARM_HOME);
	vif[0] = 1;
	memcpy(vif + 1, live_mac, 6);
	msg_init(&msg, RTWL_AWDL_K_VIF, 0, vif, sizeof(vif));
	awdl_eng_msg(&e, &msg, t0);
	oob_msg(&msg, 149, peer, 0, 0, pay, sizeof(pay));
	awdl_eng_msg(&e, &msg, t0);
	check("a one-shot MI before the lattice runs is refused, not sent malformed", e.st.oob_refused == 1 &&
	    m.ntx_action == 0, (long)e.st.oob_refused, 1);
	msg_init(&msg, RTWL_AWDL_K_STATE, 116, st116, sizeof(st116)); awdl_eng_msg(&e, &msg, t0);
	msg_init(&msg, RTWL_AWDL_K_STATE, 132, st132, sizeof(st132)); awdl_eng_msg(&e, &msg, t0);
	msg_init(&msg, RTWL_AWDL_K_STATE, 129, st129, sizeof(st129)); awdl_eng_msg(&e, &msg, t0);
	msg_init(&msg, RTWL_AWDL_K_TEMPLATE, 151, st_tmpl, sizeof(st_tmpl)); awdl_eng_msg(&e, &msg, t0);
	check("the lattice runs (we are the family's master)", e.clock.valid && e.self_master, e.clock.valid, 1);

	m.ntx_action = 0;
	oob_msg(&msg, 149, peer, 0, 0, pay, sizeof(pay));
	awdl_eng_msg(&e, &msg, t0 + 100);
	bp = awdl_action_body(m.tx, m.txlen, &blen);
	check("a one-shot MI (149, TLVs only) goes out composed: to the named peer, subtype MIF, 04 12 05 + payload",
	    e.st.oob == 1 && bp != NULL && memcmp(m.tx + 4, peer, 6) == 0 && bp[6] == AWDL_SUBTYPE_MIF &&
	    bp[16] == 0x04 && blen == 160 + sizeof(pay) && memcmp(bp + 160, pay, sizeof(pay)) == 0, (long)blen,
	    160 + (long)sizeof(pay));

	/* the periodic one, family defaults: every window, 1500 us in */
	oob_msg(&msg, 225, bcast6, 1500, 0xffffffffu, pay, sizeof(pay));
	awdl_eng_msg(&e, &msg, t0 + 200);
	check("the periodic MI (225) is taken", e.mi_have && e.st.mi_set == 1, (long)e.st.mi_set, 1);
	base = e.clock.base_us;
	while (base < t0 + 1000000)
		base += e.clock.aw_us;
	e.st.mif = 0;
	sent_early = 0;
	for (i = 0; i < 64 * 17; i++) {		/* one whole sequence, 17 ticks per 16 TU window (~1 ms each) */
		unsigned long before = e.st.mif;
		uint64_t into;

		now = base + (uint64_t)i * (e.clock.aw_us / 17);
		m.tsf = (uint32_t)now;
		awdl_eng_tick(&e, now);
		into = (now - base) % e.clock.aw_us;
		if (e.st.mif != before && into < 1500)
			sent_early++;
	}
	check("one MIF per AWDL window over a whole sequence: 32 of 64 windows (half are idle)", e.st.mif == 32,
	    (long)e.st.mif, 32);
	check("  none before the family's offset into the window", sent_early == 0, sent_early, 0);
	bp = awdl_action_body(m.tx, m.txlen, &blen);
	check("  broadcast, subtype MIF, from awdl0's address, ending in the family's payload", bp != NULL &&
	    memcmp(m.tx + 4, bcast6, 6) == 0 && memcmp(m.tx + 10, live_mac, 6) == 0 && bp[6] == AWDL_SUBTYPE_MIF &&
	    memcmp(bp + blen - sizeof(pay), pay, sizeof(pay)) == 0, bp ? bp[6] : -1, AWDL_SUBTYPE_MIF);

	/* NEGATIVE: an empty bitmap sends nothing */
	oob_msg(&msg, 225, bcast6, 1500, 0, pay, sizeof(pay));
	awdl_eng_msg(&e, &msg, now);
	e.st.mif = 0;
	for (i = 0; i < 64 * 17; i++)
		awdl_eng_tick(&e, now + (uint64_t)i * (e.clock.aw_us / 17));
	check("NEGATIVE: a zero bitmap sends no MIF at all", e.st.mif == 0, (long)e.st.mif, 0);
	now += (uint64_t)64 * 17 * (e.clock.aw_us / 17);

	/* withdrawn */
	oob_msg(&msg, 225, bcast6, 1500, 0xffffffffu, pay, sizeof(pay));
	awdl_eng_msg(&e, &msg, now);
	oob_msg(&msg, 225, bcast6, 0, 0, pay, 0);
	awdl_eng_msg(&e, &msg, now);
	e.st.mif = 0;
	for (i = 0; i < 64 * 17; i++)
		awdl_eng_tick(&e, now + (uint64_t)i * (e.clock.aw_us / 17));
	check("a zero-length 225 withdraws it: no MIF after", !e.mi_have && e.st.mi_withdrawn == 1 && e.st.mif == 0,
	    (long)e.st.mif, 0);
}

int
main(void)
{
	uint8_t f[256], g[256];
	size_t len, off, vlen;
	struct awdl_sync_fields sf;
	struct awdl_clock a, b;
	struct awdl_slot s;
	int64_t moved;
	int rc, i, worst;

	printf("awdl selftest\n");

	len = build_mif(f, 29, 5, 37, 1000499, 1000000);
	check("a well-formed master indication frame is accepted", awdl_af_check(f, len) == 0, awdl_af_check(f, len), 0);
	check("a frame shorter than the fixed header is refused", awdl_af_check(f, 15) == -EINVAL, awdl_af_check(f, 15), -EINVAL);
	memcpy(g, f, len); g[3] = 0xf3;
	check("a frame with another OUI is refused", awdl_af_check(g, len) == -EPROTO, awdl_af_check(g, len), -EPROTO);
	memcpy(g, f, len); g[5] = 0;
	check("a zero version is refused, as the family refuses it", awdl_af_check(g, len) == -EPROTO, awdl_af_check(g, len), -EPROTO);
	memcpy(g, f, len); g[17] = 0xff;
	rc = awdl_tlv_find(g, len, AWDL_TLV_SYNC_PARAMS, &off, &vlen);
	check("a TLV that runs past the frame ends the walk as malformed", rc == -EMSGSIZE, rc, -EMSGSIZE);
	rc = awdl_tlv_find(f, len - 1, AWDL_TLV_SYNC_PARAMS, &off, &vlen);
	check("a truncated synchronization TLV is not returned", rc == -EMSGSIZE, rc, -EMSGSIZE);

	rc = awdl_sync_read(f, len, &sf);
	check("the synchronization TLV is found behind another TLV", rc == 0, rc, 0);
	check("aw_seq reads back", sf.aw_seq == 29, sf.aw_seq, 29);
	check("remaining reads back", sf.remaining == 5, sf.remaining, 5);
	check("tx_counter reads back", sf.tx_counter == 37, sf.tx_counter, 37);
	check("the AW period is 16 TU", sf.aw_period == 16, sf.aw_period, 16);
	check("the sequence has 16 slots", sf.nchan == 16, sf.nchan, 16);
	check("each slot is 4 AWs (step count 3)", sf.step == 4, sf.step, 4);
	check("(0x1e, 38) is control channel 40", sf.channel[0] == 40, sf.channel[0], 40);
	check("(0x1d, 151) is control channel 149", sf.channel[2] == 149, sf.channel[2], 149);
	check("(0x2b, 6) is channel 6", sf.channel[8] == 6, sf.channel[8], 6);
	check("an empty slot is channel 0", sf.channel[3] == 0, sf.channel[3], 0);

	/* the measured relation: tx_counter - remaining = (step - 1 - seq % step) * aw_period */
	awdl_clock_init(&a, 0, 16, 4);
	for (i = 0; i < 8; i++) {
		uint64_t t = (uint64_t)i * 16 * AWDL_TU_US + 11 * AWDL_TU_US;
		long want = (long)(3 - i % 4) * 16;

		awdl_clock_at(&a, t, &s);
		check("tx_counter - remaining follows seq mod 4", (long)s.tx_counter - s.remaining == want,
		    (long)s.tx_counter - s.remaining, want);
	}
	awdl_clock_at(&a, 11 * AWDL_TU_US + 300, &s);
	check("remaining counts whole TU to the end of the AW", s.remaining == 4, s.remaining, 4);
	awdl_clock_at(&a, 16 * AWDL_TU_US, &s);
	check("the first microsecond of an AW belongs to that AW", s.seq == 1 && s.remaining == 16, s.seq * 100 + s.remaining, 116);
	awdl_clock_at(&a, (uint64_t)0 - 1, &s);
	check("a time before the base lands in the previous AW", s.seq == 0xffff, s.seq, 0xffff);
	awdl_clock_set_sequence(&a, sf.channel, sf.nchan, sf.step);
	awdl_clock_at(&a, (uint64_t)(8 * 4) * 16 * AWDL_TU_US, &s);
	check("the channel of an AW is channel[(seq / step) % n]", s.channel == 6, s.channel, 6);

	/* round trip: A stamps at t, the frame leaves after a delay, B adopts it on reception and must agree with A */
	worst = 0;
	for (i = 0; i < 64; i++) {
		uint64_t t = 5000000 + (uint64_t)i * 7919, delay = 300 + (uint64_t)(i * 131) % 8000;
		struct awdl_slot sa, sb;

		awdl_clock_init(&a, 1234567, 16, 4);
		awdl_clock_set_sequence(&a, sf.channel, sf.nchan, sf.step);
		memcpy(g, f, len);
		awdl_clock_stamp(&a, t, (uint32_t)t, g, len);
		g[8] = (uint8_t)(t + delay); g[9] = (uint8_t)((t + delay) >> 8); g[10] = (uint8_t)((t + delay) >> 16); g[11] = (uint8_t)((t + delay) >> 24);
		memset(&b, 0, sizeof(b));
		rc = awdl_clock_adopt(&b, 90000000 + t + delay, NULL, g, len, NULL);
		if (rc != 0) { worst = 1 << 30; break; }
		/* compare in the MIDDLE of a later AW: the adopted lattice may sit up to one TU early (remaining is whole TU),
		 * so a point next to a boundary can fall either side of it — that is the tolerance, not a disagreement. */
		awdl_clock_at(&a, t + 40000, &sa);
		awdl_clock_at(&a, sa.aw_start_us + a.aw_us / 2, &sa);
		awdl_clock_at(&b, 90000000 + sa.aw_start_us + a.aw_us / 2, &sb);
		if (sa.seq != sb.seq) { worst = 1 << 29; break; }
		{
			long e = (long)((sb.aw_start_us - 90000000) - sa.aw_start_us);

			if (e < 0) e = -e;
			if (e > worst) worst = (int)e;
		}
	}
	check("a receiver adopting a stamped frame lands on the sender's lattice within one TU", worst < (int)AWDL_TU_US, worst, 0);

	/* tracking: exact frames and late frames from one sender; the clock must follow the exact ones */
	{
		static const uint8_t m1[6] = { 2, 0, 0, 0, 0, 1 }, m2[6] = { 2, 0, 0, 0, 0, 2 };
		static const uint32_t late[6] = { 0, 0, 290, 0, 150, 0 };
		uint64_t truth = 3000000;	/* start of AW 100 in our clock */
		uint64_t worst_us = 0;

		memset(&b, 0, sizeof(b));
		for (i = 0; i < 6; i++) {
			uint16_t seq = (uint16_t)(100 + 4 * i), rem = (uint16_t)(5 + i);
			uint64_t boundary = truth + (uint64_t)(seq + 1 - 100) * 16 * AWDL_TU_US;
			uint64_t target = boundary - (uint64_t)rem * AWDL_TU_US + late[i];
			struct awdl_slot sb;
			uint64_t e;

			len = build_mif(g, seq, rem, 0, (uint32_t)(target + 500), (uint32_t)target);
			awdl_clock_adopt(&b, target + 500, m1, g, len, NULL);
			awdl_clock_at(&b, boundary + 100, &sb);
			e = sb.aw_start_us > boundary ? sb.aw_start_us - boundary : boundary - sb.aw_start_us;
			if (i >= 1 && e > worst_us)
				worst_us = e;
		}
		check("a late frame never pulls the tracked lattice late (min of recent estimates)", worst_us == 0, (long)worst_us, 0);
		len = build_mif(g, 200, 5, 0, 9000500, 9000000);
		awdl_clock_adopt(&b, 9000500 + 4000, m2, g, len, NULL);
		awdl_clock_at(&b, 9000000 + 5 * AWDL_TU_US + 4000 + 100, &s);
		check("a different sender restarts tracking from its own frame", s.seq == 201, s.seq, 201);
		len = build_mif(g, 204, 5, 0, 9000500, 9000000);
		awdl_clock_adopt(&b, 9000500 + 4 * 16 * AWDL_TU_US + 9000, m2, g, len, NULL);
		awdl_clock_at(&b, 9000000 + 4 * 16 * AWDL_TU_US + 9000 + 5 * AWDL_TU_US + 100, &s);
		check("a jump of more than half an AW restarts tracking instead of being ignored", s.seq == 205, s.seq, 205);
		len = build_mif(f, 29, 5, 37, 1000499, 1000000);
	}

	memcpy(g, f, len); g[8] = 0xff; g[9] = 0xff; g[10] = 0xff; g[11] = 0x7f;
	memset(&b, 0, sizeof(b));
	rc = awdl_clock_adopt(&b, 1000000, NULL, g, len, &moved);
	check("a frame claiming a 2-second send delay is not adopted", rc == -ERANGE, rc, -ERANGE);
	len = build_mif(g, 29, 17, 37, 1000499, 1000000);
	rc = awdl_clock_adopt(&b, 1000000, NULL, g, len, &moved);
	check("remaining longer than the AW period is not adopted", rc == -ERANGE, rc, -ERANGE);
	check("a clock with a zero period cannot be created", awdl_clock_init(&b, 0, 0, 4) == -EINVAL, awdl_clock_init(&b, 0, 0, 4), -EINVAL);

	/* frame conversion */
	{
		static const uint8_t da[6] = { 2, 1, 1, 1, 1, 1 }, sa[6] = { 2, 2, 2, 2, 2, 2 };
		uint8_t eth[200], f80[300], back[300], af[300];
		size_t plen = 40, blen;
		const uint8_t *bp;
		int n, m, had;

		memcpy(eth, da, 6); memcpy(eth + 6, sa, 6); eth[12] = 0x86; eth[13] = 0xdd;
		for (i = 0; i < (int)plen; i++) eth[14 + i] = (uint8_t)(i * 7);
		n = awdl_data_encap(eth, 14 + plen, 0x0e4e, 6, f80, sizeof(f80), &had);
		check("an Ethernet frame becomes a QoS Data frame of header + 16 + payload", n == 26 + 16 + (int)plen, n, 26 + 16 + (long)plen);
		check("the AWDL header is built when the family did not add one", had == 0, had, 0);
		check("the frame is QoS Data with no DS bits", f80[0] == 0x88 && f80[1] == 0, f80[0] | f80[1] << 8, 0x88);
		check("address 3 is the AWDL BSSID", memcmp(f80 + 16, awdl_bssid, 6) == 0, f80[16 + 5], 0x73);
		check("the body starts with Apple's SNAP and head 03 04", f80[26] == 0xaa && f80[31] == 0xf2 && f80[34] == 3 && f80[35] == 4, f80[35], 4);
		check("the sequence is little-endian", f80[36] == 0x4e && f80[37] == 0x0e, f80[36] | f80[37] << 8, 0x0e4e);
		check("the ethertype follows two zero bytes", f80[38] == 0 && f80[39] == 0 && f80[40] == 0x86 && f80[41] == 0xdd, f80[40] << 8 | f80[41], 0x86dd);
		check("an AWDL data frame is classified as data", awdl_rx_classify(f80, (size_t)n) == AWDL_RX_DATA, awdl_rx_classify(f80, (size_t)n), AWDL_RX_DATA);
		m = awdl_data_decap(f80, (size_t)n, back, sizeof(back));
		check("decapsulation gives back the same Ethernet frame", m == 14 + (int)plen && memcmp(back, eth, (size_t)m) == 0, m, 14 + (long)plen);
		check("decapsulation into a buffer too small is refused", awdl_data_decap(f80, (size_t)n, back, 20) == -EMSGSIZE, awdl_data_decap(f80, (size_t)n, back, 20), -EMSGSIZE);
		f80[1] = 0x40;
		check("a protected frame is not taken as AWDL data", awdl_rx_classify(f80, (size_t)n) == AWDL_RX_OTHER, awdl_rx_classify(f80, (size_t)n), AWDL_RX_OTHER);
		f80[1] = 0x01;
		check("a To-DS frame is not AWDL", awdl_rx_classify(f80, (size_t)n) == AWDL_RX_OTHER, awdl_rx_classify(f80, (size_t)n), AWDL_RX_OTHER);
		f80[1] = 0; f80[21] ^= 1;
		check("another BSSID is not AWDL", awdl_rx_classify(f80, (size_t)n) == AWDL_RX_OTHER, awdl_rx_classify(f80, (size_t)n), AWDL_RX_OTHER);
		f80[21] ^= 1;

		memcpy(back, eth, 14); memcpy(back + 14, f80 + 26, (size_t)n - 26);
		m = awdl_data_encap(back, 14 + (size_t)n - 26, 0x1111, 6, af, sizeof(af), &had);
		check("a frame the family already wrapped keeps its own AWDL header", had == 1 && m == n && memcmp(af + 26, f80 + 26, (size_t)n - 26) == 0, had, 1);
		check("a frame that does not fit is refused, not truncated", awdl_data_encap(eth, 14 + plen, 0, 0, f80, 50, &had) == -EMSGSIZE,
		    awdl_data_encap(eth, 14 + plen, 0, 0, f80, 50, &had), -EMSGSIZE);

		len = build_mif(g, 7, 3, 3, 10, 10);
		n = awdl_action_frame(da, sa, g, len, af, sizeof(af));
		check("an action frame is header + body", n == 24 + (int)len, n, 24 + (long)len);
		check("a built action frame is classified as AWDL action", awdl_rx_classify(af, (size_t)n) == AWDL_RX_ACTION, awdl_rx_classify(af, (size_t)n), AWDL_RX_ACTION);
		bp = awdl_action_body(af, (size_t)n, &blen);
		check("the body comes back from the frame unchanged", bp != NULL && blen == len && memcmp(bp, g, len) == 0, (long)blen, (long)len);
		g[1] = 0x55;
		check("a body that is not AWDL is never sent", awdl_action_frame(da, sa, g, len, af, sizeof(af)) == -EINVAL,
		    awdl_action_frame(da, sa, g, len, af, sizeof(af)), -EINVAL);
	}

	engine_arms();
	compose_arms();
	mi_arms();

	printf("awdl selftest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
