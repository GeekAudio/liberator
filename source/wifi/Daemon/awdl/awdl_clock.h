/*
 * awdl_clock.h
 * RTW89 for macOS
 *
 * The availability-window clock. Time is divided into availability windows (AWs) of aw_period TU; consecutive AWs
 * are numbered by a 16-bit sequence; every `step` AWs form one slot of the channel sequence, and the channel for an
 * AW is channel[(seq / step) % nchan].
 *
 * The fields a transmitter stamps, as measured on Apple's frames:
 *   remaining   TU from target_tx_time to the end of the current AW
 *   tx_counter  TU from target_tx_time to the start of the next channel slot
 *   aw_seq      the current AW's sequence number
 * and a receiver places the sender's lattice in its own clock with rx_time - (phy_tx_time - target_tx_time).
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef AWDL_CLOCK_H
#define AWDL_CLOCK_H

#include "awdl_frame.h"

#define AWDL_TU_US	1024u
#define AWDL_CLOCK_HIST	4	/* measured on Apple frames: the minimum over 4 tracks the lattice to -14..+11 µs */

struct awdl_clock {
	uint64_t	base_us;	/* local time at which AW base_seq starts */
	uint16_t	base_seq;
	uint32_t	aw_us;
	uint8_t		step;
	uint8_t		nchan;
	uint8_t		channel[AWDL_CHAN_MAX];
	int		valid;
	uint8_t		src[6];		/* the sender being followed */
	uint8_t		nhist;
	uint8_t		hhead;
	uint16_t	hist_seq[AWDL_CLOCK_HIST];
	uint64_t	hist_us[AWDL_CLOCK_HIST];	/* recent boundary estimates: start of AW hist_seq */
};

struct awdl_slot {
	uint16_t	seq;
	uint64_t	aw_start_us;
	uint16_t	remaining;
	uint16_t	tx_counter;
	uint8_t		channel;	/* 0 when the sequence has no channel for this AW */
};

int	awdl_clock_init(struct awdl_clock *c, uint64_t now_us, uint16_t aw_period_tu, uint8_t step);
void	awdl_clock_set_sequence(struct awdl_clock *c, const uint8_t *channel, uint8_t nchan, uint8_t step);
int	awdl_clock_at(const struct awdl_clock *c, uint64_t t_us, struct awdl_slot *out);
int	awdl_clock_adopt(struct awdl_clock *c, uint64_t rx_us, const uint8_t *src, const uint8_t *body, size_t len,
	    int64_t *moved_us);
int	awdl_clock_stamp(const struct awdl_clock *c, uint64_t now_us, uint32_t target_clock_us, uint8_t *body, size_t len);

#endif /* AWDL_CLOCK_H */
