/*
 * awdl_clock.c
 * RTW89 for macOS
 *
 * The availability-window clock: where we are in the AW lattice, how to follow a master's lattice, and how to stamp
 * an outgoing frame so peers can follow ours.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "awdl_clock.h"

#include <errno.h>
#include <string.h>

int
awdl_clock_init(struct awdl_clock *c, uint64_t now_us, uint16_t aw_period_tu, uint8_t step)
{
	if (c == NULL || aw_period_tu == 0)
		return -EINVAL;
	memset(c, 0, sizeof(*c));
	c->base_us = now_us;
	c->aw_us = (uint32_t)aw_period_tu * AWDL_TU_US;
	c->step = step ? step : 1;
	c->valid = 1;
	return 0;
}

void
awdl_clock_set_sequence(struct awdl_clock *c, const uint8_t *channel, uint8_t nchan, uint8_t step)
{
	if (c == NULL)
		return;
	if (nchan > AWDL_CHAN_MAX)
		nchan = AWDL_CHAN_MAX;
	c->nchan = channel ? nchan : 0;
	if (c->nchan)
		memcpy(c->channel, channel, c->nchan);
	c->step = step ? step : 1;
}

int
awdl_clock_at(const struct awdl_clock *c, uint64_t t_us, struct awdl_slot *out)
{
	int64_t d;
	int64_t k;
	uint64_t end;
	unsigned pos;

	if (c == NULL || out == NULL || !c->valid || c->aw_us == 0)
		return -EINVAL;
	d = (int64_t)(t_us - c->base_us);
	k = d >= 0 ? d / (int64_t)c->aw_us : -((-d + (int64_t)c->aw_us - 1) / (int64_t)c->aw_us);
	out->seq = (uint16_t)(c->base_seq + (uint16_t)k);
	out->aw_start_us = c->base_us + (uint64_t)(k * (int64_t)c->aw_us);
	end = out->aw_start_us + c->aw_us;
	out->remaining = (uint16_t)((end - t_us) / AWDL_TU_US);
	pos = out->seq % c->step;
	out->tx_counter = (uint16_t)(out->remaining + (c->step - 1 - pos) * (c->aw_us / AWDL_TU_US));
	out->channel = c->nchan ? c->channel[(out->seq / c->step) % c->nchan] : 0;
	return 0;
}

/*
 * Follow the lattice of the frame's sender. The sender's current AW ends `remaining` TU after its target_tx_time,
 * and its target_tx_time happened (phy_tx_time - target_tx_time) before the frame left the antenna, which is when we
 * received it. So in our clock the next AW (aw_seq + 1) starts at rx - (phy - target) + remaining * 1024.
 *
 * Measured on Apple's frames, that estimate is exact to a few microseconds for most frames and LATE by up to ~300 µs
 * for the rest (a frame whose fields were computed after its scheduled instant); it is never early. So the clock
 * follows the minimum of the last AWDL_CLOCK_HIST estimates, projected to a common AW. The history restarts when the
 * sender changes or when an estimate disagrees with it by more than half an AW (a real resynchronization).
 */
int
awdl_clock_adopt(struct awdl_clock *c, uint64_t rx_us, const uint8_t *src, const uint8_t *body, size_t len,
    int64_t *moved_us)
{
	struct awdl_sync_fields f;
	uint32_t delay;
	uint64_t next_start;
	uint64_t old = 0;
	int had, rc;

	if (c == NULL)
		return -EINVAL;
	rc = awdl_sync_read(body, len, &f);
	if (rc != 0)
		return rc;
	delay = awdl_get_u32(body + 8) - awdl_get_u32(body + 12);
	if (delay > 100000u)
		return -ERANGE;		/* 100 ms between computing and sending a frame is not a timestamp we can use */
	if (f.remaining > f.aw_period)
		return -ERANGE;
	had = c->valid;
	if (had) {
		struct awdl_slot s;

		if (awdl_clock_at(c, rx_us, &s) == 0)
			old = s.aw_start_us;
	}
	next_start = rx_us - delay + (uint64_t)f.remaining * AWDL_TU_US;
	{
		uint32_t aw_us = (uint32_t)f.aw_period * AWDL_TU_US;
		uint16_t seq = (uint16_t)(f.aw_seq + 1);
		uint64_t best = next_start;
		int restart = !had || src == NULL || memcmp(c->src, src, 6) != 0 || c->aw_us != aw_us;
		unsigned i;

		if (!restart) {
			for (i = 0; i < c->nhist; i++) {
				int64_t p = (int64_t)c->hist_us[i] + (int64_t)(int16_t)(seq - c->hist_seq[i]) * (int64_t)aw_us;
				int64_t diff = p - (int64_t)next_start;

				if (diff > (int64_t)aw_us / 2 || diff < -(int64_t)aw_us / 2) {
					restart = 1;	/* the sender moved its lattice: start over from this frame */
					break;
				}
				if ((uint64_t)p < best)
					best = (uint64_t)p;
			}
		}
		if (restart) {
			c->nhist = 0;
			c->hhead = 0;
			best = next_start;
			if (src != NULL)
				memcpy(c->src, src, 6);
		}
		c->hist_seq[c->hhead] = seq;
		c->hist_us[c->hhead] = next_start;
		c->hhead = (uint8_t)((c->hhead + 1) % AWDL_CLOCK_HIST);
		if (c->nhist < AWDL_CLOCK_HIST)
			c->nhist++;
		c->aw_us = aw_us;
		c->base_us = best;
		c->base_seq = seq;
		c->valid = 1;
	}
	if (f.nchan)
		awdl_clock_set_sequence(c, f.channel, f.nchan, f.step);
	if (moved_us != NULL) {
		struct awdl_slot s;

		*moved_us = 0;
		if (had && awdl_clock_at(c, rx_us, &s) == 0)
			*moved_us = (int64_t)(s.aw_start_us - old);
	}
	return 0;
}

/*
 * Stamp an outgoing frame for transmission now. target_clock_us is `now` expressed in the clock the peers see in the
 * time fields (the radio's TSF); phy_tx_time starts equal to the target and the transmit path may correct it.
 */
int
awdl_clock_stamp(const struct awdl_clock *c, uint64_t now_us, uint32_t target_clock_us, uint8_t *body, size_t len)
{
	struct awdl_slot s;
	struct awdl_stamp st;
	int rc;

	rc = awdl_clock_at(c, now_us, &s);
	if (rc != 0)
		return rc;
	memset(&st, 0, sizeof(st));
	st.target_tx_time = target_clock_us;
	st.phy_tx_time = target_clock_us;
	st.tx_counter = s.tx_counter;
	st.remaining = s.remaining;
	st.aw_seq = s.seq;
	return awdl_sync_stamp(body, len, &st);
}
