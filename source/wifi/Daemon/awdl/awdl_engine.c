/*
 * awdl_engine.c
 * RTW89 for macOS
 *
 * See awdl_engine.h. The engine is pure: it touches the radio and the kernel only through its operations table, so
 * the whole schedule — window boundaries, channel hops, sync-frame cadence, transmit gating — runs on a host with a
 * simulated clock in the self-test.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "awdl_engine.h"

#include <errno.h>
#include <string.h>

static const uint8_t eng_bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
static const uint8_t eng_zero[6] = { 0, 0, 0, 0, 0, 0 };

static uint32_t
eng_be32(uint32_t v)
{
	return (v >> 24) | ((v >> 8) & 0xff00u) | ((v << 8) & 0xff0000u) | (v << 24);
}

/* The 28 state types the family SETs, in the order rtwl_awdl.h stores them. */
#define ENG_DESC(t, s)	{ (uint16_t)(t), (uint16_t)(s) },
static const struct { uint16_t type, len; } eng_desc[] = { RTWL_AWDL_SIZES(ENG_DESC) };

static int
eng_slot(uint32_t type, size_t *off, size_t *len)
{
	size_t o = 0;
	unsigned i;

	for (i = 0; i < sizeof(eng_desc) / sizeof(eng_desc[0]); i++) {
		if (eng_desc[i].type == type) {
			*off = o;
			*len = eng_desc[i].len;
			return 0;
		}
		o += eng_desc[i].len;
	}
	return -ENOENT;
}

int
awdl_eng_init(struct awdl_eng *e, const struct awdl_eng_ops *ops, uint8_t home_channel)
{
	if (e == NULL || ops == NULL)
		return -EINVAL;
	/* A missing operation is a silently half-working AWDL, so the engine refuses to exist without all of them. */
	if (ops->set_channel == NULL || ops->tx_frame == NULL || ops->tx_pop == NULL || ops->rx_af == NULL ||
	    ops->rx_data == NULL || ops->event == NULL || ops->tsf == NULL)
		return -EINVAL;
	memset(e, 0, sizeof(*e));
	e->ops = *ops;
	e->home_channel = home_channel;
	/*
	 * The radio is on the home channel when the engine is created (the link owns it), so that is where the engine
	 * believes it is. Starting from "unknown" made the first idle tick call the radio to go home.
	 */
	e->channel = home_channel;
	e->tx_tail_tu = 1;
	return 0;
}

void
awdl_eng_home_channel(struct awdl_eng *e, uint8_t channel)
{
	if (e != NULL)
		e->home_channel = channel;
}

int
awdl_eng_channel(const struct awdl_eng *e)
{
	return e == NULL ? -EINVAL : e->channel;
}

const uint8_t *
awdl_eng_state(const struct awdl_eng *e, uint32_t type, size_t *len)
{
	size_t off, l;

	if (e == NULL || len == NULL || eng_slot(type, &off, &l) != 0)
		return NULL;
	*len = l;
	return e->state + off;
}

static int
eng_want_channel(struct awdl_eng *e, uint8_t channel)
{
	uint8_t want = channel != 0 ? channel : e->home_channel;

	if ((int)want == e->channel)
		return 0;
	if (e->ops.set_channel(e->ops.ctx, want) != 0)
		return 0;		/* the radio refused: keep asking on the next tick rather than lying */
	e->channel = (int)want;
	e->st.hop++;
	return 1;
}

/*
 * The template tells us who the family elected and how the lattice is shaped. When it elected us, our own clock is
 * the reference and is started here; when it elected a peer, the clock follows that peer's frames (awdl_eng_rx) and
 * is NOT started from the template — a self-started lattice would transmit on the wrong boundaries until the first
 * frame from the master arrived.
 */
static void
eng_template_body(struct awdl_eng *e, const uint8_t *body, size_t len, uint64_t now_us)
{
	struct awdl_sync_fields f;

	/*
	 * A zero length is the family WITHDRAWING the template, not a malformed one: type 151 with len 0 passes the
	 * kernel extension's own check and arrives here. Treating it as malformed left e->tmpl_len alone, so the
	 * engine went on transmitting the withdrawn master-indication frame every AF period -- announcing a lattice
	 * the family had just taken down. A withdrawal clears the template; a malformed one keeps the last good.
	 */
	if (len == 0) {
		e->tmpl_len = 0;
		e->have_master = 0;
		e->self_master = 0;
		e->st.tmpl_withdrawn++;
		return;
	}
	if (len > RTWL_AWDL_TMPL_MAX || awdl_af_check(body, len) != 0 || awdl_sync_read(body, len, &f) != 0) {
		e->st.tmpl_refused++;
		return;
	}
	memcpy(e->tmpl, body, len);
	e->tmpl_len = (uint16_t)len;
	e->aw_period_tu = f.aw_period;
	e->af_period_tu = f.af_period;
	memcpy(e->master, f.master, 6);
	/*
	 * Until an election settles, the template can name no master at all. A zero or group address is NOT a device
	 * to follow: we would wait for frames from an address no one transmits from, which looks exactly like a radio
	 * that is not working. Counted, and the radio stays with the infrastructure link until a master appears.
	 */
	e->have_master = (f.master[0] & 1) == 0 && memcmp(f.master, eng_zero, 6) != 0;
	e->self_master = e->have_master && memcmp(f.master, e->mac, 6) == 0;
	e->st.tmpl++;
	if (!e->have_master)
		e->st.tmpl_no_master++;
	if (e->self_master && !e->clock.valid) {
		if (awdl_clock_init(&e->clock, now_us, f.aw_period, f.step) != 0)
			return;
		e->clock.base_seq = f.aw_seq;
		awdl_clock_set_sequence(&e->clock, f.nchan ? f.channel : NULL, f.nchan, f.step);
	} else if (e->clock.valid && f.nchan) {
		awdl_clock_set_sequence(&e->clock, f.channel, f.nchan, f.step);
	}
}

/*
 * The family's template is TLVs only (see AWDL_TLV_ELECTION_V2 in awdl_frame.h): build the frame the firmware would
 * send from it and the settings it depends on — 116 timing, 129 sequence, 132 master channel. Until all three have
 * arrived the composer refuses (zero period / zero channels) and the count says so; the next setting retries.
 */
static void
eng_recompose(struct awdl_eng *e, uint64_t now_us)
{
	struct awdl_compose c;
	uint8_t body[RTWL_AWDL_TMPL_MAX];
	const uint8_t *s116, *s129, *s132;
	size_t l;
	int n;

	if (!e->apl_have)
		return;
	s116 = awdl_eng_state(e, 116, &l);
	s129 = awdl_eng_state(e, 129, &l);
	s132 = awdl_eng_state(e, 132, &l);
	n = awdl_compose_from_state(&c, s116, s129, s132, e->apl, e->apl_len);
	if (n == 0)
		n = awdl_compose_sync_body(&c, body, sizeof(body));
	e->compose_rc = n < 0 ? n : 0;
	if (n < 0) {
		e->st.compose_refused++;
		return;
	}
	e->st.compose++;
	eng_template_body(e, body, (size_t)n, now_us);
}

static void
eng_template(struct awdl_eng *e, const uint8_t *body, size_t len, uint64_t now_us)
{
	/* a whole frame (category byte first) is used as it is; the family's TLV-only template is composed */
	if (len == 0 || body[0] == AWDL_CATEGORY) {
		if (len == 0)
			e->apl_have = 0;
		eng_template_body(e, body, len, now_us);
		return;
	}
	if (len > sizeof(e->apl)) {
		e->st.tmpl_refused++;
		return;
	}
	memcpy(e->apl, body, len);
	e->apl_len = (uint16_t)len;
	e->apl_have = 1;
	eng_recompose(e, now_us);
}

/*
 * awdl0's own address. The kext names it once in the K_VIF message, but the family ROTATES it afterwards and does not
 * tell the driver, so the family's election could name the rotated address while the engine still held
 * the interface's creation address and so never recognised itself as master. The caller reads the
 * interface's live address and hands it here.
 */
void
awdl_eng_set_mac(struct awdl_eng *e, const uint8_t mac[6], uint64_t now_us)
{
	if (e == NULL || mac == NULL || memcmp(e->mac, mac, 6) == 0)
		return;
	memcpy(e->mac, mac, 6);
	e->st.mac_moved++;
	e->self_master = e->have_master && memcmp(e->master, e->mac, 6) == 0;
	eng_recompose(e, now_us);
}

/*
 * One out-of-band frame: the family built a complete AWDL body and named the peer to send it to. The message holds
 * the 0x38-byte request followed by its payload, which is where the kext put the bytes the family passes by pointer.
 */
/*
 * A master-indication frame for this instant: 04 12 05 composed from the family's settings with the subtype MIF,
 * then the family's payload, stamped like a sync frame. Needs a running lattice (the stamp reads the window).
 */
static int
eng_compose_mif(struct awdl_eng *e, const uint8_t *tlvs, size_t len, uint64_t now_us, uint8_t *out, size_t cap)
{
	struct awdl_compose c;
	struct awdl_slot s, next;
	struct awdl_stamp st;
	size_t l;
	int n;

	if (!e->clock.valid || awdl_clock_at(&e->clock, now_us, &s) != 0)
		return -EAGAIN;
	n = awdl_compose_from_state(&c, awdl_eng_state(e, 116, &l), awdl_eng_state(e, 129, &l),
	    awdl_eng_state(e, 132, &l), tlvs, len);
	if (n != 0)
		return n;
	c.subtype = AWDL_SUBTYPE_MIF;
	n = awdl_compose_sync_body(&c, out, cap);
	if (n < 0)
		return n;
	memset(&st, 0, sizeof(st));
	st.target_tx_time = e->ops.tsf(e->ops.ctx);
	st.phy_tx_time = st.target_tx_time;
	st.tx_counter = s.tx_counter;
	st.remaining = s.remaining;
	st.aw_seq = s.seq;
	if (awdl_clock_at(&e->clock, s.aw_start_us + e->clock.aw_us, &next) == 0)
		st.next_aw_channel = next.channel;
	if (awdl_sync_stamp(out, (size_t)n, &st) != 0)
		return -EINVAL;
	return n;
}

static void
eng_oob(struct awdl_eng *e, const struct rtwl_awdl_msg *m, uint64_t now_us)
{
	uint8_t frame[AWDL_ENG_FRAME_MAX];
	const uint8_t *peer, *body;
	size_t plen;
	int n;

	if (m->len < RTWL_AWDL_OOB_HDR) {
		e->st.oob_refused++;
		return;
	}
	plen = (size_t)m->data[0x28] | (size_t)m->data[0x29] << 8;
	/*
	 * The destination is at +0x04, NOT +0x16: the family puts the peer's own address at +0x04 and the AWDL
	 * BSSID at +0x16. Reading +0x16 would address every one-shot frame to the BSSID instead of the peer, so no
	 * peer would ever answer one.
	 */
	peer = m->data + 0x04;
	body = m->data + RTWL_AWDL_OOB_HDR;
	if (plen > RTWL_AWDL_OOB_MAX || m->len != RTWL_AWDL_OOB_HDR + plen) {
		e->st.oob_refused++;
		return;
	}
	if (m->type == 225) {
		/*
		 * The PERIODIC master indication. Fields read: +0x10 bitmap, +0x0c offset, +0x04 destination,
		 * +0x28 length, payload. A payload of 0x6f6 or more is refused, as on Apple devices. A zero length
		 * stops it.
		 */
		if (plen == 0) {
			e->mi_have = 0;
			e->st.mi_withdrawn++;
			return;
		}
		if (plen >= 0x6f6) {
			e->st.oob_refused++;
			return;
		}
		memcpy(e->mi, body, plen);
		e->mi_len = (uint16_t)plen;
		memcpy(e->mi_dest, peer, 6);
		e->mi_bitmap = awdl_get_u32(m->data + 0x10);
		e->mi_offset_us = awdl_get_u32(m->data + 0x0c);
		e->mi_have = 1;
		e->mi_sent = 0;
		e->st.mi_set++;
		return;
	}
	if (plen > 0 && body[0] != AWDL_CATEGORY) {
		/* the family's one-shot master indication is TLVs only, like the periodic one */
		uint8_t mif[RTWL_AWDL_TMPL_MAX + RTWL_AWDL_OOB_MAX];
		int k = eng_compose_mif(e, body, plen, now_us, mif, sizeof(mif));

		if (k < 0) {
			e->st.oob_refused++;
			return;
		}
		n = awdl_action_frame(peer, e->mac, mif, (size_t)k, frame, sizeof(frame));
		if (n < 0 || e->ops.tx_frame(e->ops.ctx, frame, (size_t)n) != 0) {
			e->st.oob_refused++;
			return;
		}
		e->st.oob++;
		return;
	}
	n = awdl_action_frame(peer, e->mac, body, plen, frame, sizeof(frame));
	if (n < 0 || e->ops.tx_frame(e->ops.ctx, frame, (size_t)n) != 0) {
		e->st.oob_refused++;
		return;
	}
	e->st.oob++;
}

int
awdl_eng_msg(struct awdl_eng *e, const struct rtwl_awdl_msg *m, uint64_t now_us)
{
	size_t off, len;

	if (e == NULL || m == NULL)
		return -EINVAL;
	if (m->len > sizeof(m->data))
		return -EMSGSIZE;
	switch (m->kind) {
	case RTWL_AWDL_K_NONE:
		return 0;
	case RTWL_AWDL_K_VIF:
		if (m->len < 7)
			return -EMSGSIZE;
		if (m->data[0] == 0) {
			/* awdl0 went away: forget the lattice and give the radio back to the infrastructure link. */
			e->up = 0;
			e->tmpl_len = 0;
			e->apl_have = 0;
			e->mi_have = 0;
			e->have_aw = 0;
			e->txready = 0;
			e->have_master = 0;
			e->self_master = 0;
			memset(&e->clock, 0, sizeof(e->clock));
			eng_want_channel(e, 0);
			return 0;
		}
		e->up = 1;
		memcpy(e->mac, m->data + 1, 6);
		return 0;
	case RTWL_AWDL_K_STATE:
		if (eng_slot(m->type, &off, &len) != 0 || m->len != len) {
			/* A type whose exact size is not in the table, or a length that disagrees with it, is never
			 *    copied: that is how a kernel-sized struct overruns a daemon buffer. */
			e->st.state_refused++;
			return -EINVAL;
		}
		memcpy(e->state + off, m->data, len);
		e->st.state_set++;
		if (m->type == 116 || m->type == 129 || m->type == 132)
			eng_recompose(e, now_us);
		return 0;
	case RTWL_AWDL_K_TEMPLATE:
		eng_template(e, m->data, m->len, now_us);
		return 0;
	case RTWL_AWDL_K_OOB:
		eng_oob(e, m, now_us);
		return 0;
	case RTWL_AWDL_K_TXREADY:
		e->txready = 1;
		return 0;
	default:
		return -ENOTSUP;
	}
}

/* The event the family's peer manager waits for at every window start. */
static void
eng_aw_start(struct awdl_eng *e, const struct awdl_slot *s)
{
	struct rtwl_awdl_aw_start a;

	memset(&a, 0, sizeof(a));
	a.aw_counter = s->seq;
	/*
	 * Of this payload the family reads the counter at +0, the two addresses at +8
	 * and +0xe (against its previous copy, to notice a master change), the time at +0x14, the channel byte at
	 * +0x1c and the word at +0x20. It reads the role at +4 only for its log, so zero costs nothing until
	 * the mapping of the three synchronization states is known.
	 */
	a.sync_role = 0;
	memcpy(a.master, e->master, 6);
	memcpy(a.top_master, e->master, 6);
	/*
	 * The time goes out BIG-endian. The family byte-swaps this field on the way in because on Apple's
	 * hardware it arrives verbatim from Broadcom firmware, whose event words are big-endian. Written host-order it reads back as a time jumping by 16 million.
	 */
	a.fw_time = eng_be32(e->ops.tsf(e->ops.ctx));
	a.channel = s->channel;
	if (e->ops.event(e->ops.ctx, RTWL_AWDL_AW_START, &a, sizeof(a)) == 0)
		e->st.evt++;
}

/* Stamp a copy of the family's template for this instant and send it to every peer on this channel. */
static void
eng_psf(struct awdl_eng *e, uint64_t now_us, const struct awdl_slot *s)
{
	uint8_t body[RTWL_AWDL_TMPL_MAX];
	uint8_t frame[AWDL_ENG_FRAME_MAX];
	struct awdl_slot next;
	struct awdl_stamp st;
	int n;

	memcpy(body, e->tmpl, e->tmpl_len);
	memset(&st, 0, sizeof(st));
	st.target_tx_time = e->ops.tsf(e->ops.ctx);
	st.phy_tx_time = st.target_tx_time;
	st.tx_counter = s->tx_counter;
	st.remaining = s->remaining;
	st.aw_seq = s->seq;
	if (awdl_clock_at(&e->clock, s->aw_start_us + e->clock.aw_us, &next) == 0)
		st.next_aw_channel = next.channel;
	if (awdl_sync_stamp(body, e->tmpl_len, &st) != 0) {
		e->st.psf_refused++;
		return;
	}
	n = awdl_action_frame(eng_bcast, e->mac, body, e->tmpl_len, frame, sizeof(frame));
	if (n < 0 || e->ops.tx_frame(e->ops.ctx, frame, (size_t)n) != 0) {
		e->st.psf_refused++;
		return;
	}
	e->st.psf++;
	e->last_psf_us = now_us;
}

static void
eng_mif(struct awdl_eng *e, uint64_t now_us)
{
	uint8_t body[RTWL_AWDL_TMPL_MAX + RTWL_AWDL_OOB_MAX];
	uint8_t frame[AWDL_ENG_FRAME_MAX];
	int k, n;

	k = eng_compose_mif(e, e->mi, e->mi_len, now_us, body, sizeof(body));
	if (k < 0) {
		e->st.mif_refused++;
		return;
	}
	n = awdl_action_frame(e->mi_dest, e->mac, body, (size_t)k, frame, sizeof(frame));
	if (n < 0 || e->ops.tx_frame(e->ops.ctx, frame, (size_t)n) != 0) {
		e->st.mif_refused++;
		return;
	}
	e->st.mif++;
}

static int
eng_tx_data(struct awdl_eng *e, uint64_t now_us, const struct awdl_slot *s)
{
	uint8_t eth[AWDL_ENG_FRAME_MAX];
	uint8_t frame[AWDL_ENG_FRAME_MAX];
	uint64_t cut;
	int k, sent = 0;

	if (!e->txready)
		return 0;
	cut = s->aw_start_us + e->clock.aw_us;
	/* Do not start a transmit that the window cannot hold: after the boundary the radio is somewhere else. */
	if (now_us + (uint64_t)e->tx_tail_tu * AWDL_TU_US >= cut) {
		e->st.tx_refused++;
		return 0;
	}
	for (k = 0; k < AWDL_ENG_TX_BUDGET; k++) {
		int n = e->ops.tx_pop(e->ops.ctx, eth, sizeof(eth));
		int had = 0, m;

		if (n < 0) {
			e->txready = 0;
			return sent;
		}
		if (n == 0) {
			e->txready = 0;	/* the family's queue is empty until it rings again */
			break;
		}
		m = awdl_data_encap(eth, (size_t)n, e->data_seq, 0, frame, sizeof(frame), &had);
		if (m < 0 || e->ops.tx_frame(e->ops.ctx, frame, (size_t)m) != 0) {
			e->st.tx_refused++;
			continue;
		}
		e->data_seq++;
		e->st.tx_data++;
		sent++;
	}
	return sent;
}

int
awdl_eng_tick(struct awdl_eng *e, uint64_t now_us)
{
	struct awdl_slot s;
	int acts = 0;

	if (e == NULL)
		return -EINVAL;
	if (!e->up)
		return 0;		/* no awdl0: the engine does nothing at all, and never touches the radio */
	if (e->tmpl_len == 0 || !e->clock.valid) {
		/* Nothing to be present for: the infrastructure link keeps the radio. */
		acts += eng_want_channel(e, 0);
		return acts;
	}
	if (awdl_clock_at(&e->clock, now_us, &s) != 0)
		return -EINVAL;
	if (!e->have_aw || s.seq != e->aw_seq) {
		e->have_aw = 1;
		e->aw_seq = s.seq;
		e->st.aw++;
		eng_aw_start(e, &s);
		acts++;
	}
	acts += eng_want_channel(e, s.channel);
	if (s.channel == 0)
		return acts;		/* this window belongs to no AWDL channel */
	if (e->af_period_tu != 0 &&
	    (e->last_psf_us == 0 || now_us - e->last_psf_us >= (uint64_t)e->af_period_tu * AWDL_TU_US)) {
		eng_psf(e, now_us, &s);
		acts++;
	}
	/*
	 * The family's periodic master indication: once in each window whose bit is set (bit = aw_seq mod 32 — the
	 * family's default bitmap is all ones, so today every AWDL window), at the family's offset into the window.
	 * The offset is bounded to half the window so the frame still leaves while the radio is here.
	 */
	if (e->mi_have && (!e->mi_sent || e->mi_seq != s.seq) && (e->mi_bitmap >> (s.seq % 32)) & 1u) {
		uint64_t at = (uint64_t)(e->mi_offset_us < e->clock.aw_us / 2 ? e->mi_offset_us : e->clock.aw_us / 2);

		if (now_us >= s.aw_start_us + at) {
			eng_mif(e, now_us);
			e->mi_sent = 1;
			e->mi_seq = s.seq;
			acts++;
		}
	}
	acts += eng_tx_data(e, now_us, &s);
	return acts;
}

int
awdl_eng_rx(struct awdl_eng *e, const uint8_t *frame, size_t len, uint64_t now_us, uint8_t channel, int32_t rssi,
    uint32_t rate, uint32_t mactime)
{
	int kind;

	if (e == NULL || frame == NULL)
		return -EINVAL;
	kind = awdl_rx_classify(frame, len);
	/*
	 * A peer may encrypt AWDL data (the family sets AWDL_ENCRYPTION_KEYS 219 and AWDL_ENCRYPTION_TYPE 220, whose
	 * layouts are not proven, and nothing here decrypts yet). Such a frame must be a NUMBER, not a silent drop:
	 * a rising rx_protected shows that decryption is the missing piece.
	 */
	if (kind == AWDL_RX_OTHER && len >= AWDL_HDR_LEN && ((frame[0] >> 2) & 3) == 2 &&
	    (frame[1] & 0x40) != 0 && memcmp(frame + 16, awdl_bssid, 6) == 0) {
		e->st.rx_protected++;
		return AWDL_RX_OTHER;
	}
	if (kind == AWDL_RX_ACTION) {
		struct rtwl_awdl_af af;
		const uint8_t *body;
		size_t blen;

		body = awdl_action_body(frame, len, &blen);
		if (body == NULL || blen > RTWL_AWDL_AF_MAX) {
			e->st.rx_other++;
			return -EMSGSIZE;
		}
		/*
		 * Only the master the FAMILY elected moves our clock. The election is the family's job; following
		 *    any sender that happened to be heard would hand our timing to a stranger.
		 */
		/*
		 * COUNT THE SENDER FIRST, unconditionally, so the number survives every branch below. frame + 10
		 *    is addr2 (the transmitter) of the 802.11 header, the same field the master test compares.
		 */
		if (memcmp(frame + 10, e->mac, 6) == 0) {
			e->st.af_self++;
		} else {
			e->st.af_peer++;
			if (memcmp(e->st.last_peer, frame + 10, 6) != 0) {
				memcpy(e->st.last_peer, frame + 10, 6);
				e->st.last_peer_n = 0;
			}
			e->st.last_peer_n++;
			e->st.last_peer_rssi = rssi;
			e->st.last_peer_chan = channel;
			/* the RANGE, not just the latest: one sample cannot distinguish "weak" from "wrong". */
			if (e->st.last_peer_n == 1 || rssi < e->st.last_peer_rssi_min)
				e->st.last_peer_rssi_min = rssi;
			if (e->st.last_peer_n == 1 || rssi > e->st.last_peer_rssi_max)
				e->st.last_peer_rssi_max = rssi;
		}
		if (e->have_master && !e->self_master && memcmp(frame + 10, e->master, 6) == 0) {
			if (awdl_clock_adopt(&e->clock, now_us, frame + 10, body, blen, NULL) == 0)
				e->st.adopt++;
			else
				e->st.adopt_refused++;
		} else {
			e->st.adopt_skipped++;
		}
		memset(&af, 0, sizeof(af));
		memcpy(af.src, frame + 10, 6);
		af.channel = channel;
		af.chflags = channel != 0 && channel <= 14 ? 0x0a : 0x12;	/* 2 GHz vs 5 GHz, as the link record does */
		af.rssi = rssi;
		af.rate = rate;
		af.mactime = mactime;
		af.len = (uint32_t)blen;
		memcpy(af.body, body, blen);
		if (e->ops.rx_af(e->ops.ctx, &af) != 0)
			return -EIO;
		e->st.rx_af++;
		return AWDL_RX_ACTION;
	}
	if (kind == AWDL_RX_DATA) {
		uint8_t eth[AWDL_ENG_FRAME_MAX];
		int n = awdl_data_decap(frame, len, eth, sizeof(eth));

		if (n < 0) {
			e->st.rx_other++;
			return n;
		}
		if (e->ops.rx_data(e->ops.ctx, eth, (size_t)n) != 0)
			return -EIO;
		e->st.rx_data++;
		return AWDL_RX_DATA;
	}
	e->st.rx_other++;
	return AWDL_RX_OTHER;
}
