/*
 * awdl_frame.h
 * RTW89 for macOS
 *
 * Apple Wireless Direct Link action frames: validation, TLV access, and the time fields the radio stamps at
 * transmit. The macOS Wi-Fi family builds the frame contents; the driver only checks them, stamps them and sends them.
 *
 * Frame body layout (category byte first, no 802.11 header):
 *   0 category 0x7f | 1..3 OUI 00:17:f2 | 4 type 0x08 | 5 version | 6 subtype | 7 reserved
 *   8 phy_tx_time (u32 LE, µs) | 12 target_tx_time (u32 LE, µs) | 16.. TLVs (u8 type, u16 LE length, value)
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef AWDL_FRAME_H
#define AWDL_FRAME_H

#include <stddef.h>
#include <stdint.h>

#define AWDL_CATEGORY		0x7f
#define AWDL_TYPE		0x08
#define AWDL_FIXED_LEN		16
#define AWDL_SUBTYPE_PSF	0
#define AWDL_SUBTYPE_MIF	3
#define AWDL_TLV_SYNC_PARAMS	4

/* Offsets inside the synchronization parameters TLV value. */
#define AWDL_SP_NEXT_AW_CHANNEL	0
#define AWDL_SP_TX_COUNTER	1
#define AWDL_SP_MASTER_CHANNEL	3
#define AWDL_SP_AW_PERIOD	5
#define AWDL_SP_AF_PERIOD	7
#define AWDL_SP_REMAINING	15
#define AWDL_SP_MASTER		21
#define AWDL_SP_AW_SEQ		29
#define AWDL_SP_CHAN_COUNT	33	/* number of entries minus one */
#define AWDL_SP_CHAN_ENCODING	34
#define AWDL_SP_CHAN_STEP	36	/* availability windows per channel slot minus one */
#define AWDL_SP_CHAN_LIST	39	/* entries of two bytes: flags, channel */
#define AWDL_SP_MIN_LEN		(AWDL_SP_AW_SEQ + 2)
#define AWDL_CHAN_MAX		16

struct awdl_sync_fields {
	uint8_t		next_aw_channel;
	uint8_t		master_channel;
	uint16_t	tx_counter;
	uint16_t	aw_period;	/* TU */
	uint16_t	af_period;	/* TU */
	uint16_t	remaining;	/* TU */
	uint16_t	aw_seq;
	uint8_t		master[6];
	uint8_t		nchan;		/* 0 when the frame carries no channel sequence */
	uint8_t		step;		/* availability windows per channel slot (1 when absent) */
	uint8_t		channel[AWDL_CHAN_MAX];	/* control channel per slot, 0 = no channel */
};

struct awdl_stamp {
	uint32_t	target_tx_time;
	uint32_t	phy_tx_time;
	uint16_t	tx_counter;
	uint16_t	remaining;
	uint16_t	aw_seq;
	uint8_t		next_aw_channel;
};

/*
 * WHAT THE FIRMWARE ADDS. The family's sync-frame template (type 151) is NOT a frame: its 136 bytes start at the
 * first TLV (06 service params, 18 election v2, 0c data path, 11, 15, 14) — the family builds it from the
 * service-parameters TLV onward and it has no fixed header and no synchronization TLV at all. On Apple's hardware the Broadcom firmware owns those: it is told
 * the timing (116), the channel sequence (129) and the master channel (132) as separate settings and writes the
 * header, TLV 04 (sync params), TLV 12 (channel sequence) and TLV 05 (election) itself. Apple's own devices send
 * exactly that order on air: 04 12 05, then the family's TLVs (51 captured frames).
 * rtw89d is this radio's firmware, so it composes them here.
 */
#define AWDL_TLV_ELECTION	0x05
#define AWDL_TLV_CHAN_SEQ	0x12
#define AWDL_TLV_ELECTION_V2	0x18
#define AWDL_COMPOSE_TLVS_MAX	0x200	/* the family builds its sync template in a 0x200-byte buffer */
#define AWDL_COMPOSE_PAYLOAD_MAX 0x6fe	/* a master-indication payload: the family's out-of-band payload bound */

struct awdl_compose {
	uint16_t	aw_period;	/* 116 +0x04, TU (wdutil "AW Period") */
	uint16_t	aw_length;	/* 116 +0x08 ("AW Length") */
	uint16_t	ext_length;	/* 116 +0x0c ("Extension Length") */
	uint16_t	af_period;	/* 116 +0x10 ("Sync Frame Period") */
	uint8_t		master_channel;	/* 132 +0x04 */
	uint8_t		nchan;		/* 129 +0x05 */
	uint8_t		step;		/* 129 +0x07: windows per slot minus one */
	uint8_t		dup;		/* 129 +0x08 */
	uint8_t		channel[AWDL_CHAN_MAX];	/* 129 entries (apple80211_channel at +0x0c, stride 12): 0 = none */
	const uint8_t	*tlvs;		/* the family's template, TLVs only */
	size_t		tlvs_len;
	/*
	 * PSF (0) for the sync template; MIF (3) for the family's master-indication payload, which
	 * the family also builds as TLVs only — MIFs on air from Apple devices are 04 12 05 + it.
	 */
	uint8_t		subtype;
};

int	awdl_compose_from_state(struct awdl_compose *c, const uint8_t *s116, const uint8_t *s129,
	    const uint8_t *s132, const uint8_t *tlvs, size_t tlvs_len);
int	awdl_compose_sync_body(const struct awdl_compose *c, uint8_t *out, size_t cap);
int	awdl_af_check(const uint8_t *body, size_t len);
int	awdl_tlv_find(const uint8_t *body, size_t len, uint8_t type, size_t *off, size_t *vlen);
int	awdl_sync_read(const uint8_t *body, size_t len, struct awdl_sync_fields *out);
int	awdl_sync_stamp(uint8_t *body, size_t len, const struct awdl_stamp *s);
uint8_t	awdl_control_channel(uint8_t flags, uint8_t channel);
uint32_t awdl_get_u32(const uint8_t *p);

#endif /* AWDL_FRAME_H */
