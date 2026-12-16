/*
 * awdl_frame.c
 * RTW89 for macOS
 *
 * Apple Wireless Direct Link action frames: validation, TLV access, and transmit-time stamping.
 * Every read is bounded by the frame length; a malformed frame is refused, never partially used.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "awdl_frame.h"

#include <errno.h>
#include <string.h>

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
uint32_t awdl_get_u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

int
awdl_af_check(const uint8_t *body, size_t len)
{
	if (body == NULL || len < AWDL_FIXED_LEN)
		return -EINVAL;
	if (body[0] != AWDL_CATEGORY || body[1] != 0x00 || body[2] != 0x17 || body[3] != 0xf2 || body[4] != AWDL_TYPE)
		return -EPROTO;
	if (body[5] == 0)		/* the family treats a zero version as not an AWDL frame */
		return -EPROTO;
	return 0;
}

int
awdl_tlv_find(const uint8_t *body, size_t len, uint8_t type, size_t *off, size_t *vlen)
{
	size_t p = AWDL_FIXED_LEN;

	if (awdl_af_check(body, len) != 0)
		return -EINVAL;
	while (p + 3 <= len) {
		size_t l = get16(body + p + 1);

		if (l > len - p - 3)
			return -EMSGSIZE;	/* a TLV running past the frame ends the walk: the frame is malformed */
		if (body[p] == type) {
			*off = p + 3;
			*vlen = l;
			return 0;
		}
		p += 3 + l;
	}
	return -ENOENT;
}

/*
 * Channel sequence entries are (flags, channel). The low two flag bits place the control channel relative to the
 * listed center: 1 lower, 2 upper, 3 none. Measured on Apple's frames: (0x1e, 38) is control channel 40 and matches
 * the frame's own next-AW channel; (0x1d, 151) is 149; (0x2b, 6) is 6.
 */
uint8_t
awdl_control_channel(uint8_t flags, uint8_t channel)
{
	if (channel == 0)
		return 0;
	switch (flags & 3) {
	case 1:
		return channel > 2 ? (uint8_t)(channel - 2) : 0;
	case 2:
		return channel < 252 ? (uint8_t)(channel + 2) : 0;
	default:
		return channel;
	}
}

int
awdl_sync_read(const uint8_t *body, size_t len, struct awdl_sync_fields *out)
{
	size_t off, vlen;
	const uint8_t *v;
	int rc;

	if (out == NULL)
		return -EINVAL;
	memset(out, 0, sizeof(*out));
	rc = awdl_tlv_find(body, len, AWDL_TLV_SYNC_PARAMS, &off, &vlen);
	if (rc != 0)
		return rc;
	if (vlen < AWDL_SP_MIN_LEN)
		return -EMSGSIZE;
	v = body + off;
	out->next_aw_channel = v[AWDL_SP_NEXT_AW_CHANNEL];
	out->tx_counter = get16(v + AWDL_SP_TX_COUNTER);
	out->master_channel = v[AWDL_SP_MASTER_CHANNEL];
	out->aw_period = get16(v + AWDL_SP_AW_PERIOD);
	out->af_period = get16(v + AWDL_SP_AF_PERIOD);
	out->remaining = get16(v + AWDL_SP_REMAINING);
	memcpy(out->master, v + AWDL_SP_MASTER, 6);
	out->aw_seq = get16(v + AWDL_SP_AW_SEQ);
	out->step = 1;
	if (vlen >= AWDL_SP_CHAN_LIST && v[AWDL_SP_CHAN_ENCODING] == 1) {
		unsigned n = (unsigned)v[AWDL_SP_CHAN_COUNT] + 1, i;

		if (n <= AWDL_CHAN_MAX && vlen >= AWDL_SP_CHAN_LIST + 2 * n) {
			out->nchan = (uint8_t)n;
			out->step = (uint8_t)(v[AWDL_SP_CHAN_STEP] + 1);
			for (i = 0; i < n; i++)
				out->channel[i] = awdl_control_channel(v[AWDL_SP_CHAN_LIST + 2 * i], v[AWDL_SP_CHAN_LIST + 2 * i + 1]);
		}
	}
	if (out->aw_period == 0)
		return -EINVAL;		/* a zero period would divide by zero in every schedule computed from it */
	return 0;
}

/* Walk a bare TLV list (no fixed header). The whole chain must be well formed or nothing is returned. */
static int
tlv_walk(const uint8_t *b, size_t len, uint8_t type, size_t *off, size_t *vlen)
{
	size_t p = 0;
	int found = 0;

	while (p < len) {
		size_t l;

		if (p + 3 > len)
			return -EMSGSIZE;
		l = get16(b + p + 1);
		if (l > len - p - 3)
			return -EMSGSIZE;
		if (!found && b[p] == type) {
			*off = p + 3;
			*vlen = l;
			found = 1;
		}
		p += 3 + l;
	}
	return found ? 0 : -ENOENT;
}

/*
 * The family's settings, read at the offsets each one was measured at (see struct awdl_compose). The 129 entries
 * are apple80211_channel { version, channel, flags }: the channel is the u32 at +4 of each 12-byte entry, and the
 * family leaves the flags zero, so the bandwidth is the radio's to state (20 MHz here, see awdl_compose_sync_body).
 */
int
awdl_compose_from_state(struct awdl_compose *c, const uint8_t *s116, const uint8_t *s129, const uint8_t *s132,
    const uint8_t *tlvs, size_t tlvs_len)
{
	unsigned i;

	if (c == NULL || s116 == NULL || s129 == NULL || s132 == NULL)
		return -EINVAL;
	memset(c, 0, sizeof(*c));
	c->aw_period = (uint16_t)awdl_get_u32(s116 + 0x04);
	c->aw_length = (uint16_t)awdl_get_u32(s116 + 0x08);
	c->ext_length = (uint16_t)awdl_get_u32(s116 + 0x0c);
	c->af_period = (uint16_t)awdl_get_u32(s116 + 0x10);
	c->master_channel = (uint8_t)awdl_get_u32(s132 + 0x04);
	c->nchan = s129[0x05];
	c->step = s129[0x07];
	c->dup = s129[0x08];
	if (c->nchan == 0 || c->nchan > AWDL_CHAN_MAX)
		return -ERANGE;
	for (i = 0; i < c->nchan; i++) {
		uint32_t ch = awdl_get_u32(s129 + 0x0c + 12 * i + 4);

		if (ch > 196)
			return -ERANGE;
		c->channel[i] = (uint8_t)ch;
	}
	c->tlvs = tlvs;
	c->tlvs_len = tlvs_len;
	return 0;
}

/*
 * Channel encodings. Both are read off frames captured on the air from Apple devices:
 *   TLV 04 entries are (flags, channel): 0x2b = 2.4 GHz | 20 MHz | no secondary (seen: 0x2b,6); 0x1d/0x1e = 5 GHz |
 *     40 MHz | secondary below/above (seen: 0x1d,151 and 0x1e,38). This radio's AWDL stays on the 20 MHz control
 *     channel, so 5 GHz is 0x10 | 0x08 | 3 = 0x1b — the same bits as 0x2b with the band bit swapped.
 *   TLV 12 entries are (channel, global operating class): (6, 81) seen; 20 MHz 5 GHz classes are 115/118/121/125.
 */
static void
chan_flags(uint8_t ch, uint8_t *p)
{
	p[0] = ch == 0 ? 0 : (ch <= 14 ? 0x2b : 0x1b);
	p[1] = ch;
}

static uint8_t
chan_opclass(uint8_t ch)
{
	if (ch == 0)
		return 0;
	if (ch <= 13)
		return 81;
	if (ch == 14)
		return 82;
	if (ch <= 48)
		return 115;
	if (ch <= 64)
		return 118;
	if (ch <= 144)
		return 121;
	return 125;
}

/*
 * Header + 04 + 12 + 05 + the family's TLVs. Timing words (tx counter, remaining, sequence, next channel, the two
 * transmit times) are left zero: awdl_sync_stamp writes them at every transmit, as the firmware does.
 * The master and both metrics come from the family's election v2 TLV — the family's election is the only one; a
 * template that names no master yet is refused (-ENOENT) rather than announcing a lattice nobody elected.
 * Three values have no setting behind them and are copied from captured frames of Apple devices: flags 0x1000, extension
 *    limits 3/3/3/3 and presence mode 4. They are what Apple's devices send; their meaning is not proven.
 */
int
awdl_compose_sync_body(const struct awdl_compose *c, uint8_t *out, size_t cap)
{
	size_t eoff, elen, chk, n, need, i, l4, l12;
	const uint8_t *v2;
	uint8_t *v;
	int rc;

	if (c == NULL || out == NULL || c->tlvs == NULL || c->tlvs_len > AWDL_COMPOSE_PAYLOAD_MAX)
		return -EINVAL;
	if (c->subtype != AWDL_SUBTYPE_PSF && c->subtype != AWDL_SUBTYPE_MIF)
		return -EINVAL;
	if (c->aw_period == 0 || c->af_period == 0 || c->nchan == 0 || c->nchan > AWDL_CHAN_MAX)
		return -EINVAL;
	rc = tlv_walk(c->tlvs, c->tlvs_len, AWDL_TLV_SYNC_PARAMS, &chk, &elen);
	if (rc == 0)
		return -EEXIST;		/* the family's buffer already carries timing: not the template this composes */
	if (rc != -ENOENT)
		return rc;		/* malformed chain */
	rc = tlv_walk(c->tlvs, c->tlvs_len, AWDL_TLV_ELECTION_V2, &eoff, &elen);
	if (rc != 0)
		return rc;
	if (elen < 28)
		return -EMSGSIZE;
	v2 = c->tlvs + eoff;
	n = c->nchan;
	l4 = 39 + 2 * n + 2;
	l12 = 6 + 2 * n + 3;
	need = AWDL_FIXED_LEN + (3 + l4) + (3 + l12) + (3 + 21) + c->tlvs_len;
	if (need > cap)
		return -EMSGSIZE;
	memset(out, 0, need);
	/* fixed header: category, OUI, type, version 1.0, subtype, reserved, phy/target tx time (stamped) */
	out[0] = AWDL_CATEGORY; out[1] = 0x00; out[2] = 0x17; out[3] = 0xf2; out[4] = AWDL_TYPE;
	out[5] = 0x10; out[6] = c->subtype; out[7] = 0;
	v = out + AWDL_FIXED_LEN;
	/* 04 synchronization parameters */
	v[0] = AWDL_TLV_SYNC_PARAMS; put16(v + 1, (uint16_t)l4); v += 3;
	v[AWDL_SP_NEXT_AW_CHANNEL] = c->channel[0];
	v[AWDL_SP_MASTER_CHANNEL] = c->master_channel;
	put16(v + AWDL_SP_AW_PERIOD, c->aw_period);
	put16(v + AWDL_SP_AF_PERIOD, c->af_period);
	put16(v + 9, 0x1000);			/* flags, as Apple's devices send them */
	put16(v + 11, c->ext_length);
	put16(v + 13, c->aw_length);
	v[17] = 3; v[18] = 3; v[19] = 3; v[20] = 3;	/* min / max multicast / max unicast / max AF extension */
	memcpy(v + AWDL_SP_MASTER, v2, 6);
	v[27] = 4;				/* presence mode */
	v[AWDL_SP_CHAN_COUNT] = (uint8_t)(n - 1);
	v[AWDL_SP_CHAN_ENCODING] = 1;
	v[35] = c->dup;
	v[AWDL_SP_CHAN_STEP] = c->step;
	put16(v + 37, 0xffff);			/* fill channel */
	for (i = 0; i < n; i++)
		chan_flags(c->channel[i], v + AWDL_SP_CHAN_LIST + 2 * i);
	v += l4;
	/* 12 channel sequence, (channel, operating class) */
	v[0] = AWDL_TLV_CHAN_SEQ; put16(v + 1, (uint16_t)l12); v += 3;
	v[0] = (uint8_t)(n - 1); v[1] = 3; v[2] = c->dup; v[3] = c->step; put16(v + 4, 0xffff);
	for (i = 0; i < n; i++) {
		v[6 + 2 * i] = c->channel[i];
		v[6 + 2 * i + 1] = chan_opclass(c->channel[i]);
	}
	v += l12;
	/* 05 election parameters: master and both metrics from the family's own election (v2 +0, +20, +24) */
	v[0] = AWDL_TLV_ELECTION; put16(v + 1, 21); v += 3;
	memcpy(v + 5, v2, 6);
	memcpy(v + 11, v2 + 20, 4);
	memcpy(v + 15, v2 + 24, 4);
	v += 21;
	memcpy(v, c->tlvs, c->tlvs_len);
	return (int)need;
}

int
awdl_sync_stamp(uint8_t *body, size_t len, const struct awdl_stamp *s)
{
	size_t off, vlen;
	uint8_t *v;
	int rc;

	if (s == NULL)
		return -EINVAL;
	rc = awdl_tlv_find(body, len, AWDL_TLV_SYNC_PARAMS, &off, &vlen);
	if (rc != 0)
		return rc;
	if (vlen < AWDL_SP_MIN_LEN)
		return -EMSGSIZE;
	v = body + off;
	put32(body + 8, s->phy_tx_time);
	put32(body + 12, s->target_tx_time);
	if (s->next_aw_channel != 0)		/* 0 keeps the family's value: its meaning is not proven */
		v[AWDL_SP_NEXT_AW_CHANNEL] = s->next_aw_channel;
	put16(v + AWDL_SP_TX_COUNTER, s->tx_counter);
	put16(v + AWDL_SP_REMAINING, s->remaining);
	put16(v + AWDL_SP_AW_SEQ, s->aw_seq);
	return 0;
}
