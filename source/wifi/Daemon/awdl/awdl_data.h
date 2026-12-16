/*
 * awdl_data.h
 * RTW89 for macOS
 *
 * Conversion between 802.11 frames on the AWDL channel and what the macOS AWDL interface sends and receives.
 *
 * On the air (measured on Apple devices): AWDL data is a QoS Data frame with neither To-DS nor From-DS, address 3 the
 * AWDL BSSID 00:25:00:ff:94:73, and a body of
 *     aa aa 03 00 17 f2 08 00 | 03 04 | u16 LE sequence | 00 00 | ethertype (big-endian) | payload
 * AWDL action frames are management Action frames to the same BSSID with an AWDL body (awdl_frame.h).
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef AWDL_DATA_H
#define AWDL_DATA_H

#include <stddef.h>
#include <stdint.h>

#define AWDL_HDR_LEN		24
#define AWDL_QOS_HDR_LEN	26
#define AWDL_DATA_PREFIX_LEN	16	/* SNAP 8 + head 2 + sequence 2 + pad 2 + ethertype 2 */
#define AWDL_ETH_LEN		14

extern const uint8_t awdl_bssid[6];

enum { AWDL_RX_OTHER = 0, AWDL_RX_ACTION = 1, AWDL_RX_DATA = 2 };

int	awdl_rx_classify(const uint8_t *f, size_t len);
int	awdl_data_decap(const uint8_t *f, size_t len, uint8_t *eth, size_t cap);
int	awdl_data_encap(const uint8_t *eth, size_t len, uint16_t seq, uint8_t tid, uint8_t *f, size_t cap, int *had_snap);
int	awdl_action_frame(const uint8_t *da, const uint8_t *sa, const uint8_t *body, size_t blen, uint8_t *f, size_t cap);
const uint8_t *awdl_action_body(const uint8_t *f, size_t len, size_t *blen);

#endif /* AWDL_DATA_H */
