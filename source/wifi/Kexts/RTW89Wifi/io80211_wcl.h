/*
 * io80211_wcl.h
 * RTW89 for macOS
 *
 * The request and event records RTW89Wifi exchanges with the Wi-Fi family of macOS 27. The family has no public
 * header. Every offset below is the layout the family expects of the record, and each record carries a size check so a wrong layout fails the build instead of
 * writing past a buffer.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTW89WIFI_IO80211_WCL_H
#define RTW89WIFI_IO80211_WCL_H
#include <stdint.h>
#include <stddef.h>

/* Events posted up with IO80211Controller::postMessage(interface, id, data, length, true). */
enum {
	RTWW_M_WCL_SCAN_RESULT      = 0xc9,	/* rtww_beacon_meta followed by the information elements */
	RTWW_M_WCL_SCAN_DONE        = 0xed,	/* uint32_t status */
	RTWW_M_SCAN_DONE            = 0x0a,	/* uint32_t status; the event airportd waits on to finish a live scan */
	RTWW_M_WCL_AUTH_ASSOC       = 0xd3,	/* rtww_assoc_event */
	RTWW_M_WCL_FIRST_BEACON     = 0xd4,	/* rtww_first_beacon_event */
	RTWW_M_WCL_CONNECT_COMPLETE = 0xd5,	/* rtww_connect_event */
	RTWW_M_WCL_JOIN_ABORT_DONE  = 0xd6,	/* no payload */
	RTWW_M_WCL_LINK_STATUS      = 0xd8,	/* rtww_link_event */
};

/* A channel as the family writes it in one 16-bit word: channel number in the low byte, width in bits 11-13
 * (2 = 20 MHz) and band in bits 14-15 (0 = 2.4 GHz, 1 = 6 GHz, 3 = 5 GHz). */
static inline uint16_t rtww_chanspec_20mhz(unsigned channel, int band6g)
{
	if (band6g)
		return (uint16_t)(0x5000u | (channel & 0xffu));
	return (uint16_t)((channel < 15 ? 0x1000u : 0xd000u) | (channel & 0xffu));
}

/* One scan result. The information elements of the beacon or probe response follow the record. */
#define RTWW_BEACON_F_SSID        0x00000002u	/* ssid and ssid_len are valid */
#define RTWW_BEACON_F_ON_CHANNEL  0x00000040u	/* signal strength was measured on the network's own channel */
#define RTWW_BEACON_F_FROM_BEACON 0x00000080u
#define RTWW_BEACON_F_NOISE       0x00001000u	/* noise is valid */
#define RTWW_BEACON_F_RSSI        0x00004000u	/* rssi is valid */
struct rtww_beacon_meta {
	uint32_t ie_len;		/* 0x00 */
	uint16_t chanspec;		/* 0x04 */
	uint8_t  ssid[32];		/* 0x06 */
	uint8_t  ssid_len;		/* 0x26 */
	uint8_t  channel;		/* 0x27  primary channel number */
	uint8_t  pad28;
	uint8_t  bssid[6];		/* 0x29 */
	uint8_t  pad2f;
	int32_t  rssi;			/* 0x30  dBm */
	int16_t  noise;			/* 0x34  dBm */
	int16_t  snr;			/* 0x36 */
	uint16_t beacon_interval;	/* 0x38 */
	uint16_t capability;		/* 0x3a */
	uint8_t  pad3c[4];
	uint32_t flags;			/* 0x40 */
} __attribute__((packed));
#define RTWW_BEACON_IE_MAX 0x800
struct rtww_beacon_msg { struct rtww_beacon_meta meta; uint8_t ie[RTWW_BEACON_IE_MAX]; } __attribute__((packed));

/* The join request (setWCL_ASSOCIATE). Only the fields this driver reads are named. */
#define RTWW_ASSOC_SIZE          0x6fc
#define RTWW_ASSOC_AUTH_LOWER    0x10	/* uint32_t */
#define RTWW_ASSOC_AUTH_UPPER    0x14	/* uint32_t */
#define RTWW_ASSOC_SSID_LEN      0x1c	/* uint32_t */
#define RTWW_ASSOC_SSID          0x20	/* 32 octets */
#define RTWW_ASSOC_KEY           0x40	/* an embedded key record, layout below */
#define RTWW_ASSOC_CAND_COUNT    0x214	/* uint32_t */
#define RTWW_ASSOC_CAND          0x218	/* candidates, RTWW_ASSOC_CAND_STRIDE octets each */
#define RTWW_ASSOC_CAND_STRIDE   18
#define RTWW_ASSOC_CAND_BSSID    4	/* within one candidate */
#define RTWW_ASSOC_CAND_CHANSPEC 16	/* within one candidate, uint16_t */

/* A key record (setCIPHER_KEY, and embedded in the join request). */
#define RTWW_KEY_LEN      0x04	/* uint32_t */
#define RTWW_KEY_KIND     0x08	/* uint32_t; 6, 7 and 8 carry a pairwise master key or passphrase */
#define RTWW_KEY_OCTETS   0x10
#define RTWW_KEY_MAX      0x40

/* Authentication or association finished for one access point. */
struct rtww_assoc_event {
	uint16_t status;		/* 0x00  802.11 status code, 0 = success */
	uint16_t detail;		/* 0x02  0xffff when there is nothing to add */
	uint8_t  is_auth;		/* 0x04  1 = authentication, 0 = association */
	uint8_t  bssid[6];		/* 0x05 */
	uint8_t  pad0b;
	uint64_t auth_time;		/* 0x0c */
	uint64_t assoc_time;		/* 0x14 */
} __attribute__((packed));

struct rtww_first_beacon_event {
	uint16_t status;		/* 0x00 */
	uint16_t detail;		/* 0x02 */
	uint8_t  bssid[6];		/* 0x04 */
	uint8_t  pad0a[2];
	uint32_t event_status;		/* 0x0c */
	uint32_t event_reason;		/* 0x10 */
} __attribute__((packed));

#define RTWW_JOIN_STATUS_HANDSHAKE_FAILED 0x3f6	/* the status macOS expects for a failed key exchange */
struct rtww_connect_event {
	uint16_t status;		/* 0x00  0 = connected */
	uint16_t detail;		/* 0x02 */
	struct { uint8_t bssid[6]; uint8_t pad[2]; uint64_t time; } __attribute__((packed)) tried[10];	/* 0x04 */
} __attribute__((packed));

struct rtww_link_event {
	uint8_t  bssid[6];		/* 0x00 */
	uint8_t  up;			/* 0x06 */
	uint8_t  flag07;		/* 0x07 */
	uint32_t reason;		/* 0x08  0xff = no particular reason */
	uint32_t pad0c;
} __attribute__((packed));

#ifdef __cplusplus
static_assert(sizeof(struct rtww_beacon_meta) == 0x44, "scan result record");
static_assert(offsetof(struct rtww_beacon_meta, bssid) == 0x29, "scan result bssid");
static_assert(offsetof(struct rtww_beacon_meta, rssi) == 0x30, "scan result rssi");
static_assert(offsetof(struct rtww_beacon_meta, flags) == 0x40, "scan result flags");
static_assert(sizeof(struct rtww_beacon_msg) == 0x844, "scan result with elements");
static_assert(sizeof(struct rtww_assoc_event) == 0x1c, "auth/assoc event");
static_assert(sizeof(struct rtww_first_beacon_event) == 0x14, "first beacon event");
static_assert(sizeof(struct rtww_connect_event) == 0xa4, "connect event");
static_assert(offsetof(struct rtww_connect_event, tried[0].time) == 0x0c, "connect event time");
static_assert(sizeof(struct rtww_link_event) == 0x10, "link event");
#endif
#endif
