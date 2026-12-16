/*
 * awdl_data.c
 * RTW89 for macOS
 *
 * Conversion between 802.11 frames on the AWDL channel and the macOS AWDL interface. Every function bounds its reads
 * and writes by the lengths it is given and refuses rather than truncates.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "awdl_data.h"
#include "awdl_frame.h"

#include <errno.h>
#include <string.h>

const uint8_t awdl_bssid[6] = { 0x00, 0x25, 0x00, 0xff, 0x94, 0x73 };
static const uint8_t awdl_snap[8] = { 0xaa, 0xaa, 0x03, 0x00, 0x17, 0xf2, 0x08, 0x00 };

#define FC_TYPE(fc)	(((fc) >> 2) & 3)
#define FC_SUBTYPE(fc)	(((fc) >> 4) & 15)
#define FC_DS(fc)	(((fc) >> 8) & 3)
#define FC_PROTECTED	0x4000

static unsigned
data_hdrlen(uint16_t fc)
{
	return (FC_SUBTYPE(fc) & 8) ? AWDL_QOS_HDR_LEN : AWDL_HDR_LEN;
}

int
awdl_rx_classify(const uint8_t *f, size_t len)
{
	uint16_t fc;

	if (f == NULL || len < AWDL_HDR_LEN)
		return AWDL_RX_OTHER;
	fc = (uint16_t)(f[0] | f[1] << 8);
	if (FC_DS(fc) != 0 || memcmp(f + 16, awdl_bssid, 6) != 0)
		return AWDL_RX_OTHER;
	if (FC_TYPE(fc) == 0 && FC_SUBTYPE(fc) == 0xd)
		return awdl_af_check(f + AWDL_HDR_LEN, len - AWDL_HDR_LEN) == 0 ? AWDL_RX_ACTION : AWDL_RX_OTHER;
	if (FC_TYPE(fc) == 2 && !(fc & FC_PROTECTED)) {
		unsigned h = data_hdrlen(fc);

		if (len >= h + AWDL_DATA_PREFIX_LEN && memcmp(f + h, awdl_snap, 8) == 0 && f[h + 8] == 0x03 && f[h + 9] == 0x04)
			return AWDL_RX_DATA;
	}
	return AWDL_RX_OTHER;
}

int
awdl_data_decap(const uint8_t *f, size_t len, uint8_t *eth, size_t cap)
{
	uint16_t fc;
	unsigned h;
	size_t plen;

	if (awdl_rx_classify(f, len) != AWDL_RX_DATA || eth == NULL)
		return -EINVAL;
	fc = (uint16_t)(f[0] | f[1] << 8);
	h = data_hdrlen(fc);
	plen = len - h - AWDL_DATA_PREFIX_LEN;
	if (cap < AWDL_ETH_LEN || plen > cap - AWDL_ETH_LEN)
		return -EMSGSIZE;
	memcpy(eth, f + 4, 6);				/* destination = address 1 */
	memcpy(eth + 6, f + 10, 6);			/* source = address 2 */
	memcpy(eth + 12, f + h + 14, 2);		/* ethertype */
	memcpy(eth + AWDL_ETH_LEN, f + h + AWDL_DATA_PREFIX_LEN, plen);
	return (int)(AWDL_ETH_LEN + plen);
}

/*
 * An Ethernet frame from the AWDL interface becomes a QoS Data frame. If the family has already placed the AWDL
 * header after the Ethernet header, that header is kept as it is; otherwise it is built here
 * with the caller's sequence number. *had_snap reports which.
 */
int
awdl_data_encap(const uint8_t *eth, size_t len, uint16_t seq, uint8_t tid, uint8_t *f, size_t cap, int *had_snap)
{
	size_t need, body;
	int snap;

	if (eth == NULL || f == NULL || len < AWDL_ETH_LEN)
		return -EINVAL;
	snap = len >= AWDL_ETH_LEN + AWDL_DATA_PREFIX_LEN && memcmp(eth + AWDL_ETH_LEN, awdl_snap, 8) == 0;
	body = snap ? len - AWDL_ETH_LEN : AWDL_DATA_PREFIX_LEN + (len - AWDL_ETH_LEN);
	need = AWDL_QOS_HDR_LEN + body;
	if (need > cap)
		return -EMSGSIZE;
	memset(f, 0, AWDL_QOS_HDR_LEN);
	f[0] = 0x88;					/* QoS Data, no DS bits */
	memcpy(f + 4, eth, 6);
	memcpy(f + 10, eth + 6, 6);
	memcpy(f + 16, awdl_bssid, 6);
	f[24] = (uint8_t)(tid & 7);
	if (snap) {
		memcpy(f + AWDL_QOS_HDR_LEN, eth + AWDL_ETH_LEN, body);
	} else {
		uint8_t *b = f + AWDL_QOS_HDR_LEN;

		memcpy(b, awdl_snap, 8);
		b[8] = 0x03; b[9] = 0x04;
		b[10] = (uint8_t)seq; b[11] = (uint8_t)(seq >> 8);
		b[12] = 0; b[13] = 0;
		memcpy(b + 14, eth + 12, 2);
		memcpy(b + AWDL_DATA_PREFIX_LEN, eth + AWDL_ETH_LEN, len - AWDL_ETH_LEN);
	}
	if (had_snap != NULL)
		*had_snap = snap;
	return (int)need;
}

int
awdl_action_frame(const uint8_t *da, const uint8_t *sa, const uint8_t *body, size_t blen, uint8_t *f, size_t cap)
{
	if (da == NULL || sa == NULL || f == NULL || awdl_af_check(body, blen) != 0)
		return -EINVAL;
	if (blen > cap || cap - blen < AWDL_HDR_LEN)
		return -EMSGSIZE;
	memset(f, 0, AWDL_HDR_LEN);
	f[0] = 0xd0;					/* management, Action */
	memcpy(f + 4, da, 6);
	memcpy(f + 10, sa, 6);
	memcpy(f + 16, awdl_bssid, 6);
	memcpy(f + AWDL_HDR_LEN, body, blen);
	return (int)(AWDL_HDR_LEN + blen);
}

const uint8_t *
awdl_action_body(const uint8_t *f, size_t len, size_t *blen)
{
	if (awdl_rx_classify(f, len) != AWDL_RX_ACTION || blen == NULL)
		return NULL;
	*blen = len - AWDL_HDR_LEN;
	return f + AWDL_HDR_LEN;
}
