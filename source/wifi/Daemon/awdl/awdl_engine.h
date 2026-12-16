/*
 * awdl_engine.h
 * RTW89 for macOS
 *
 * The AWDL radio engine: the half of AWDL that a Broadcom-based Mac runs in host code and
 * that Realtek firmware has no idea about. Everything above it — elections, peers, services, every TLV, the contents
 * of the master-indication frame — belongs to macOS's own IO80211AWDLPeerManager and is NOT reimplemented here.
 *
 * What this engine does, and nothing more:
 *   · keeps the availability-window lattice (awdl_clock.h) of whichever device the family elected master,
 *   · puts the radio on the channel the current window asks for, and gives it back to the infrastructure link in
 *     the windows whose channel is zero,
 *   · stamps and transmits the family's sync/master-indication template once per action-frame period,
 *   · sends the family's one-shot (out-of-band) frames and its queued data frames inside a window,
 *   · hands received action frames and data up to the family, and reports each window start as an event.
 *
 * The engine's timing comes from the TEMPLATE, never from the opaque apple80211 state structs. The family rebuilds
 *    the template continuously and it carries the synchronization TLV — window period, action-frame period, channel
 *    sequence, master address, window sequence number — all of which were fitted against real Apple frames
 *    (awdl_frame.h). The 28 state types the family SETs are stored verbatim for readback and diagnosis; a field whose
 *    meaning is not proven is never acted on.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef AWDL_ENGINE_H
#define AWDL_ENGINE_H

#include "awdl_clock.h"
#include "awdl_data.h"
#include "rtwl_awdl.h"

/*
 * The largest frame the engine ever builds. 1600 was rtwl_awdl_tx's data size -- the bound on frames the family
 * queues to us -- used by mistake as the bound on frames we build ourselves. An out-of-band payload may be up to
 * RTWL_AWDL_OOB_MAX (0x6fe) and a template up to RTWL_AWDL_TMPL_MAX, and awdl_data.c needs 24 bytes of 802.11
 * header on top: anything above 1576 bytes was accepted by the kernel extension, refused here, counted as
 * oob_refused and never transmitted. The bound now follows the contract, with room for the header.
 */
#define AWDL_ENG_FRAME_HDR	0x40u
#define AWDL_ENG_FRAME_MAX	(RTWL_AWDL_OOB_MAX + AWDL_ENG_FRAME_HDR)

/* A bound that cannot carry what the contract allows is the bug above, so it is asserted, not trusted. */
_Static_assert(AWDL_ENG_FRAME_MAX >= RTWL_AWDL_OOB_MAX + 24u, "an OOB payload plus its 802.11 header must fit");
_Static_assert(AWDL_ENG_FRAME_MAX >= RTWL_AWDL_TMPL_MAX + 24u, "a sync template plus its 802.11 header must fit");
_Static_assert(AWDL_ENG_FRAME_MAX >= 1600u, "a data frame the family queues must still fit");
#define AWDL_ENG_TX_BUDGET	16	/* frames drained from the family per tick, as the data path does for en1 */

/*
 * The radio and the kernel, as the engine needs them. Every one is required: an engine with a missing operation
 * would silently stop doing part of AWDL, which is the failure that takes a week to find.
 *
 *   set_channel  put the radio on this channel (the engine passes the home channel when AWDL wants none)
 *   tx_frame     transmit one complete 802.11 frame on the current channel
 *   tx_pop       next frame the family queued on awdl0, >0 length, 0 none left, <0 the interface is gone
 *   rx_af        hand one received AWDL action frame to the family
 *   rx_data      hand one received AWDL data frame up as Ethernet
 *   event        post one event to the family (RTWL_AWDL_AW_START and friends)
 *   tsf          the radio clock in microseconds, which is what peers read in the frame's time fields
 */
struct awdl_eng_ops {
	void		*ctx;
	int		(*set_channel)(void *ctx, uint8_t channel);
	int		(*tx_frame)(void *ctx, const uint8_t *frame, size_t len);
	int		(*tx_pop)(void *ctx, uint8_t *frame, size_t cap);
	int		(*rx_af)(void *ctx, const struct rtwl_awdl_af *af);
	int		(*rx_data)(void *ctx, const uint8_t *eth, size_t len);
	int		(*event)(void *ctx, uint32_t msg, const void *data, size_t len);
	uint32_t	(*tsf)(void *ctx);
};

struct awdl_eng_stats {
	unsigned long	aw;		/* availability windows entered */
	unsigned long	hop;		/* channel changes asked of the radio */
	unsigned long	psf;		/* sync/master-indication frames transmitted */
	unsigned long	psf_refused;	/* … and the ones the stamp, the builder or the radio refused */
	unsigned long	oob, oob_refused;
	unsigned long	tx_data, tx_refused;
	unsigned long	rx_af, rx_data, rx_other;
	unsigned long	rx_protected;	/* AWDL data we cannot read yet: the peer encrypted it (see awdl_eng_rx) */
	unsigned long	adopt;		/* the master's frame moved our lattice */
	unsigned long	adopt_refused;	/* the master's frame could not be used (bad timestamps) */
	unsigned long	adopt_skipped;	/* a frame from someone who is not the master: never followed */
	unsigned long	evt;
	unsigned long	state_set, state_refused;
	unsigned long	tmpl, tmpl_refused, tmpl_withdrawn;
	unsigned long	tmpl_no_master;	/* a template whose master is not an address yet: no election has settled */
	unsigned long	compose, compose_refused;	/* frames built from the family's TLV-only template */
	unsigned long	mac_moved;	/* awdl0's address changed under us (the family rotates it) */
	unsigned long	mif, mif_refused;	/* master-indication frames from the family's periodic payload (225) */
	unsigned long	mi_set, mi_withdrawn;
	/*
	 * WHO IS TALKING. rx_af alone cannot tell "a peer is audible and we ignore it" from "we only hear our
	 *    own echo", and those need opposite fixes. af_self counts frames whose source is our own address --
	 *    a radio hearing its own TX, which would silently inflate rx_af.
	 */
	unsigned long	af_self;
	unsigned long	af_peer;
	unsigned char	last_peer[6];	/* the most recent foreign sender, or all-zero if none has ever been heard */
	unsigned long	last_peer_n;
	/*
	 * THE TWO FIELDS THE FAMILY ACTUALLY READS, as we reported them. +0x2c of the AF header is RSSI and
	 *    the family compares it against AWDL_ELECTION_RSSI_THRESHOLDS (-70 dBm as measured), so a wrong sign
	 *    or unit here silently costs us every peer. Signed, because dBm is negative and an unsigned
	 *    print is exactly how a -78 becomes a plausible-looking 4294967218.
	 */
	int		last_peer_rssi;
	unsigned char	last_peer_chan;
	int		last_peer_rssi_min, last_peer_rssi_max;
};

struct awdl_eng {
	struct awdl_eng_ops	ops;
	struct awdl_clock	clock;

	int			up;		/* awdl0 exists */
	uint8_t			mac[6];		/* awdl0's own address */
	uint8_t			home_channel;	/* where the infrastructure link lives; 0 = not associated */
	int			channel;	/* what the radio was last asked for; -1 = never asked */

	uint8_t			tmpl[RTWL_AWDL_TMPL_MAX];
	uint16_t		tmpl_len;
	/* the family's own template as it sent it (TLVs only), kept so a later setting can recompose the frame */
	uint8_t			apl[AWDL_COMPOSE_TLVS_MAX];
	uint16_t		apl_len;
	int			apl_have;
	int			compose_rc;	/* the last composer result, for the state line */
	/*
	 * The family's periodic master indication (AWDL_OOB_AUTO_REQUEST 225):
	 * payload TLVs, the destination, and when to send — "bitmap 0x%X at offset %uus" in the family's own log.
	 */
	uint8_t			mi[AWDL_COMPOSE_PAYLOAD_MAX];
	uint16_t		mi_len;
	int			mi_have;
	uint8_t			mi_dest[6];
	uint32_t		mi_bitmap;	/* req +0x10: family default 0xffffffff */
	uint32_t		mi_offset_us;	/* req +0x0c: microseconds into the window */
	uint16_t		mi_seq;		/* the window the last MIF went out in */
	int			mi_sent;

	uint8_t			master[6];
	int			have_master;
	int			self_master;	/* the family elected US: our lattice is the reference */

	uint16_t		aw_period_tu;
	uint16_t		af_period_tu;
	uint64_t		last_psf_us;
	uint16_t		aw_seq;
	int			have_aw;
	uint16_t		data_seq;
	int			txready;

	/*
	 * NOT MEASURED: how long before a window ends the radio must stop starting transmits. It is the frame's
	 *    air time plus the transmit turnaround, and only the radio can say. Until a live run measures it this is
	 *    1 TU and the engine says so; the number to replace it with is the largest gap seen between a transmit
	 *    request and its status on this chip.
	 */
	uint16_t		tx_tail_tu;

	uint8_t			state[RTWL_AWDL_STORE];
	struct awdl_eng_stats	st;
};

int	awdl_eng_init(struct awdl_eng *e, const struct awdl_eng_ops *ops, uint8_t home_channel);
int	awdl_eng_msg(struct awdl_eng *e, const struct rtwl_awdl_msg *m, uint64_t now_us);
int	awdl_eng_rx(struct awdl_eng *e, const uint8_t *frame, size_t len, uint64_t now_us, uint8_t channel,
	    int32_t rssi, uint32_t rate, uint32_t mactime);
int	awdl_eng_tick(struct awdl_eng *e, uint64_t now_us);
int	awdl_eng_channel(const struct awdl_eng *e);
void	awdl_eng_set_mac(struct awdl_eng *e, const uint8_t mac[6], uint64_t now_us);
void	awdl_eng_home_channel(struct awdl_eng *e, uint8_t channel);
const uint8_t *awdl_eng_state(const struct awdl_eng *e, uint32_t type, size_t *len);

#endif /* AWDL_ENGINE_H */
