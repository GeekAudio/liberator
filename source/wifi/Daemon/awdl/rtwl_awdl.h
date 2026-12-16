/*
 * rtwl_awdl.h — the awdl0 contract between RTW89Legacy.kext and rtw89d. Both sides include THIS file.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * The split macOS expects between family and driver: IO80211FamilyLegacy's IO80211AWDLPeerManager runs
 *    the AWDL protocol (election, peers, TLVs, channel sequence choice, master-indication content). The driver is the
 *    radio: it stores what the family SETs, sends the template every availability window, sends one-shot frames,
 *    hops channels on the sequence, and reports AW start / sync / TX status back. The kext stores and relays;
 *    rtw89d is the radio.
 *
 * Every size below is the req_len the family's own handler demands. A type that is not in
 *    this table is never copied in either direction — a guessed size here is a kernel stack overrun.
 */
#ifndef RTWL_AWDL_H
#define RTWL_AWDL_H

#include <stdint.h>

#define RTWL_AWDL_ROLE        6u      /* VIRTUAL_IF_CREATE: role 6 == AWDL */
#define RTWL_AWDL_TMPL_MAX    0x722u  /* the family's buffer is 0x724 bytes, the template goes in at +2 with no bound of its own; we bound it */
/* The source is smaller than that destination: the family builds the template in a 0x200-byte stack buffer and
 * bounds it with a compare against 0x200, so a length accepted above 0x200 reads adjacent kernel stack. This is
 * the accept bound, and it must stay in this file: the kernel extension's copy carries it and both sides share
 * this contract, and an ABI gate compares the two copies token for token. */
#define RTWL_AWDL_TMPL_SRC    0x200u
#define RTWL_AWDL_OOB_MAX     0x6feu  /* the family refuses a longer OOB payload with -27 */
#define RTWL_AWDL_OOB_AUTO_MAX 0x6f6u  /* the periodic request (225): the family refuses a payload of this length or more */
#define RTWL_AWDL_OOB_HDR     0x38u
#define RTWL_AWDL_AF_MAX      0x700u
#define RTWL_AWDL_EVT_PAD     0x100u  /* events are posted from a zero-padded buffer this long */
#define RTWL_AWDL_AW_START    41u     /* the AW-start event of the family's data-path event reporting */
#define RTWL_AWDL_AW_START_SZ 0x24u   /* the AW-start event (msg 0x29) is exactly 0x24 bytes */
#define RTWL_AWDL_DLT_AF      12u     /* the family routes ONLY dlt 12 to its action-frame input */
#define RTWL_AWDL_AF_HDR      0x48u   /* the header macOS expects with each received action frame */
#define RTWL_AWDL_TXREQ_SZ    0x60u   /* TxPacketRequest: exactly 0x60 bytes */
#define RTWL_AWDL_TXCHAINS    8u      /* TxPacketRequest +0x18 + 8*i, i < 8 */

/* type → exact size. Order is the storage order inside the kext. */
#define RTWL_AWDL_SIZES(X) \
	X(116, 0x18)  /* AWDL_SYNC_PARAMS */                      X(117, 0x0c)  /* AWDL_SYNC_ENABLED */ \
	X(118, 0x14)  /* AWDL_EXTENSION_STATE_MACHINE_PARAMETERS */ X(122, 0x08) /* AWDL_ELECTION_ID */ \
	X(125, 0x10)  /* AWDL_BSSID */                             X(126, 0x0c)  /* AWDL_ELECTION_METRIC */ \
	X(127, 0x10)  /* AWDL_AVAILABILITY_WINDOW_AP_ALIGNMENT */  X(129, 0x190) /* AWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE */ \
	X(131, 0x08)  /* AWDL_OUI */                               X(132, 0x08)  /* AWDL_MASTER_CHANNEL */ \
	X(134, 0x18)  /* AWDL_SYNC_STATE */                        X(135, 0x14)  /* AWDL_ELECTION_RSSI_THRESHOLDS */ \
	X(136, 0x08)  /* AWDL_PRESENCE_MODE */                     X(138, 0x08)  /* AWDL_PERIODIC_SYNC_FRAME_PACKET_LIFETIME */ \
	X(139, 0x08)  /* AWDL_MASTER_MODE_SYNC_FRAME_PERIOD */     X(154, 0x20)  /* HT_CAPABILITY */ \
	X(155, 0x38)  /* AWDL_ELECTION_PARAMS */                   X(164, 0xb8)  /* AWDL_PEER_TRAFFIC_REGISTRATION */ \
	X(167, 0x10)  /* AWDL_FORCED_ROAM_CONFIG */                X(189, 0x08)  /* OFFLOAD_BEACONS */ \
	X(205, 0x08)  /* AWDL_SECONDARY_MASTER_CHANNEL */          X(208, 0x08)  /* AWDL_AF_TX_MODE */ \
	X(213, 0x08)  /* AWDL_MIN_RATE */                          X(214, 0x14)  /* VHT_CAPABILITY */ \
	X(219, 0x94)  /* AWDL_ENCRYPTION_KEYS — key material: rtw89d only, never logged */ \
	X(220, 0x08)  /* AWDL_ENCRYPTION_TYPE */                   X(233, 0x08)  /* AWDL_BLOCK_SET_COMMANDS */ \
	X(344, 0x2c)  /* LLW_PARAMS */

#define RTWL_AWDL_COUNT_(t, s) + 1
#define RTWL_AWDL_BYTES_(t, s) + (s)
enum { RTWL_AWDL_NSLOT = 0 RTWL_AWDL_SIZES(RTWL_AWDL_COUNT_), RTWL_AWDL_STORE = 0 RTWL_AWDL_SIZES(RTWL_AWDL_BYTES_) };

/* AWDL_POP (selector 7): what changed since the daemon last asked, one item per call. */
enum {
	RTWL_AWDL_K_NONE     = 0,
	RTWL_AWDL_K_VIF      = 1,   /* data[0] = 1 up / 0 down, data[1..6] = awdl0's MAC */
	RTWL_AWDL_K_STATE    = 2,   /* type = the SET's type, data = its exact bytes (len = table size) */
	RTWL_AWDL_K_TEMPLATE = 3,   /* type 151, data = the sync/MI frame body to send every AW */
	RTWL_AWDL_K_OOB      = 4,   /* type 149: the 0x38 request then the payload. Destination MAC at +0x04;
	                             * +0x16 is the AWDL BSSID, not a peer. */
	RTWL_AWDL_K_TXREADY  = 5,   /* the family rang requestPacketTx: AWDL_TX_POP has frames */
};
struct rtwl_awdl_msg { uint32_t seq, kind, type, len; uint8_t data[0x800]; };

/* AWDL_TX_POP (selector 8): one frame the family queued on awdl0, as the family queued it. len 0 = none. */
struct rtwl_awdl_tx { uint32_t chain, len; uint8_t frame[1600]; };

/* AWDL_RX_AF (selector 9): one received AWDL action frame, body from the category byte (0x7f 00:17:f2 0x08 …). */
struct rtwl_awdl_af {
	uint8_t  src[6]; uint16_t pad;
	uint32_t channel, chflags;
	int32_t  rssi;
	uint32_t rate, mactime, len;
	uint8_t  body[RTWL_AWDL_AF_MAX];
};

/* AWDL_EVENT (selector 11): one event for IO80211AWDLPeerManager::reportDataPathEvents. */
struct rtwl_awdl_evt { uint32_t msg, len; uint8_t data[RTWL_AWDL_EVT_PAD]; };

/* The AW-start payload as macOS expects it (msg 41, 0x24 bytes). */
struct rtwl_awdl_aw_start {
	uint32_t aw_counter;     /* +0x00  firmware event +0xa (u16) */
	uint32_t sync_role;      /* +0x04  firmware 0/1/2 maps to 2/3/1; the family reads it only for its log */
	uint8_t  master[6];      /* +0x08  firmware +4 */
	uint8_t  top_master[6];  /* +0x0e  firmware +0x16 */
	uint32_t fw_time;        /* +0x14  BIG-endian: the family byte-swaps it (a Broadcom firmware word) */
	uint32_t reserved18;     /* +0x18  left 0 */
	uint32_t channel;        /* +0x1c  control channel of the firmware chanspec */
	uint32_t reserved20;     /* +0x20  left 0 */
};

#define RTWL_AWDL_SEL_POP     7
#define RTWL_AWDL_SEL_TX_POP  8
#define RTWL_AWDL_SEL_RX_AF   9
#define RTWL_AWDL_SEL_RX_DATA 10
#define RTWL_AWDL_SEL_EVENT   11

#ifdef __cplusplus
static_assert(sizeof(struct rtwl_awdl_aw_start) == RTWL_AWDL_AW_START_SZ, "AW start is 0x24 bytes");
static_assert(sizeof(struct rtwl_awdl_af) == 0x20 + RTWL_AWDL_AF_MAX, "rtwl_awdl_af ABI");
static_assert(RTWL_AWDL_NSLOT == 28, "28 sized types");
#else
_Static_assert(sizeof(struct rtwl_awdl_aw_start) == RTWL_AWDL_AW_START_SZ, "AW start is 0x24 bytes");
_Static_assert(sizeof(struct rtwl_awdl_af) == 0x20 + RTWL_AWDL_AF_MAX, "rtwl_awdl_af ABI");
#endif

#endif /* RTWL_AWDL_H */
