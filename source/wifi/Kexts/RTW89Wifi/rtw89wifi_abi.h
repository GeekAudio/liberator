/*
 * rtw89wifi_abi.h
 * RTW89 for macOS
 *
 * What the radio daemon and a kernel front end exchange. RTW89Legacy, RTW89Ether and RTW89Wifi all answer the same
 * seven selectors with these records, so the daemon is the same binary whichever one it finds.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTW89WIFI_ABI_H
#define RTW89WIFI_ABI_H
#include <stdint.h>

#define RTWL_SEL_GET_COMMAND 0	/* out: struct rtwl_cmd */
#define RTWL_SEL_SCAN_RECORD 1	/* in:  struct rtwl_bss_rec, one network */
#define RTWL_SEL_SCAN_DONE   2
#define RTWL_SEL_GET_ASSOC   3	/* out: struct rtwl_assoc */
#define RTWL_SEL_LINK        4	/* in:  struct rtwl_link */
#define RTWL_SEL_TX_POP      5	/* out: one Ethernet frame, or nothing */
#define RTWL_SEL_RX_PUSH     6	/* in:  one Ethernet frame */
#define RTWL_SEL_STEPS       7	/* out: struct rtwl_steps, the steps the driver has reached. RTW89Wifi only */
#define RTWL_SEL_DEBUG       8	/* in: one scalar, the debug flags below; out: one scalar, the received-frame
				 * count. RTW89Wifi only, served without the command gate */
#define RTWL_DBG_PORT_GO     4u	/* test builds: the network port goes to the network stack only when this is set, so a
				 * step reader can be attached before the attach runs */
#define RTWL_DBG_RX_HOLD     1u	/* received frames are counted and marked, then dropped instead of being handed
				 * to the system - so the receive handoff can be told apart from everything else */

/* The steps a join and the data path go through, in the order they are expected. A reader records the last ones
 * the driver reached, which is exactly what a machine that has stopped answering can no longer tell anyone. */
#define RTWL_STEP_JOIN_ASKED      10
#define RTWL_STEP_JOIN_QUEUED     11
#define RTWL_STEP_JOIN_TAKEN      12
#define RTWL_STEP_LINK_REPORTED   20
#define RTWL_STEP_AUTH_POSTED     21
#define RTWL_STEP_ASSOC_POSTED    22
#define RTWL_STEP_BEACON_POSTED   23
#define RTWL_STEP_LINK_POSTED     24
#define RTWL_STEP_CONNECT_POSTED  25
#define RTWL_STEP_LINK_UP_DONE    26
#define RTWL_STEP_IF_ENABLE       30
#define RTWL_STEP_QUEUES_ON       31
#define RTWL_STEP_QUEUES_ON_DONE  32
#define RTWL_STEP_IF_DISABLE      33
#define RTWL_STEP_PORT_CREATED    34	/* the classic network port exists */
#define RTWL_STEP_PORT_ATTACH     35	/* the network stack is attaching it */
#define RTWL_STEP_PORT_BOUND      36	/* the Wi-Fi interface is bound to its BSD interface */
#define RTWL_STEP_PORT_REFUSED    37	/* the binding was refused; the port was taken back off the stack */
#define RTWL_STEP_TX_IN           40
#define RTWL_STEP_TX_COPIED       41
#define RTWL_STEP_TX_COMPLETED    42
#define RTWL_STEP_TX_OUT          43
#define RTWL_STEP_RX_IN           50
#define RTWL_STEP_RX_GOT_PACKET   51
#define RTWL_STEP_RX_ENQUEUED     52
#define RTWL_STEP_RX_DELIVER      53
#define RTWL_STEP_BSS_ASKED       60
#define RTWL_STEP_EXT_BSS_ASKED   61
#define RTWL_STEP_MAC_ASKED       62
#define RTWL_STEP_LEAVE_ASKED     70
#define RTWL_STEP_LINK_DOWN       71

#define RTWL_STEP_SLOTS 128
struct rtwl_step_rec { uint32_t seq; uint32_t step; uint64_t when; };
/* `written` counts every step the driver has ever marked, so a reader can tell how many it missed between two
 * reads; the ring holds the last RTWL_STEP_SLOTS of them. */
struct rtwl_steps { uint32_t written, slots; struct rtwl_step_rec rec[RTWL_STEP_SLOTS]; };

#define RTWL_CMD_NONE     0
#define RTWL_CMD_SCAN     1
#define RTWL_CMD_ASSOC    2
#define RTWL_CMD_DISASSOC 3

#define RTWL_FRAME 1600		/* largest frame either direction carries */

struct rtwl_cmd { uint32_t cmd; uint32_t seq; uint8_t ssid_len; uint8_t ssid[32]; uint8_t pad[3]; };

/* The join request. The daemon reads these out of it: the network name (length at raw+0x0c, octets at raw+0x10),
 * an optional access point address (raw+0x30, all zero for "any"), an optional station address (raw+0x200), and
 * the key (length at key_raw+4, kind at key_raw+8, octets at key_raw+0x10). A 32-octet key is the pairwise master
 * key; 8 to 63 octets is a passphrase. */
struct rtwl_assoc { uint32_t seq; uint32_t raw_len; uint8_t raw[0x210]; uint32_t key_len; uint8_t key_raw[0x80]; };
#define RTWL_ASSOC_SSID_LEN 0x0c
#define RTWL_ASSOC_SSID     0x10
#define RTWL_ASSOC_BSSID    0x30
#define RTWL_ASSOC_STA_ADDR 0x200	/* the address the station should use; all zero = the chip's own. RTW89Wifi only */
#define RTWL_KEY_LEN        0x04
#define RTWL_KEY_KIND       0x08
#define RTWL_KEY_OCTETS     0x10

struct rtwl_link {
	uint32_t up; uint8_t bssid[6]; uint16_t channel; uint16_t chflags; int16_t rssi; uint32_t rate_mbps;
	uint8_t ssid_len; uint8_t ssid[32]; uint8_t pad[3]; uint8_t mac[6]; uint8_t pad2[2];
};

struct rtwl_bss_rec {
	uint8_t bssid[6]; uint8_t ssid_len; uint8_t nrates; uint8_t ssid[32];
	uint16_t channel; uint16_t chflags; int16_t rssi; int16_t noise; uint16_t beacon_int; uint16_t cap;
	uint8_t rates[15]; uint8_t pad; uint16_t ie_len; uint8_t ie[1024];
};

#ifdef __cplusplus
static_assert(sizeof(struct rtwl_cmd) == 44, "rtwl_cmd");
static_assert(sizeof(struct rtwl_assoc) == 0x29c, "rtwl_assoc");
static_assert(sizeof(struct rtwl_link) == 64, "rtwl_link");
static_assert(sizeof(struct rtwl_bss_rec) == 1094, "rtwl_bss_rec");
#endif
#endif
