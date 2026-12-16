/*
 * rtwb_metadata.h
 * RTW89 for macOS
 *
 * Registry metadata that RTW89Bridge publishes for its userspace client.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTWB_METADATA_H
#define RTWB_METADATA_H
#include <stdint.h>

#define RTWB_META_ABI 1u
#define RTWB_META_INFO 0x100u
#define RTWB_META_PUBLISH_MAC 0x101u
#define RTWB_META_FEAT_MAC 1u
#define RTWB_META_ABI_PROPERTY "rtwb-metadata-abi"
#define RTWB_MAC_PROPERTY "rtwb-mac"

static inline int rtwb_metadata_mac_valid(const uint8_t *mac)
{
    unsigned any = 0;
    if (!mac || (mac[0] & 1u)) return 0;
    for (unsigned i = 0; i != 6; ++i) any |= mac[i];
    return any != 0;
}

static inline int rtwb_metadata_decode_mac(const uint64_t *in, unsigned count,
                                          uint8_t *out)
{
    uint8_t tmp[6];
    if (!in || !out || count != 6) return 0;
    for (unsigned i = 0; i != 6; ++i) {
        if (in[i] > 255) return 0;
        tmp[i] = (uint8_t)in[i];
    }
    if (!rtwb_metadata_mac_valid(tmp)) return 0;
    for (unsigned i = 0; i != 6; ++i) out[i] = tmp[i];
    return 1;
}

static inline int rtwb_metadata_mac_equal(const uint8_t *a, const uint8_t *b)
{
    unsigned different = 0;
    if (!a || !b) return 0;
    for (unsigned i = 0; i != 6; ++i) different |= a[i] ^ b[i];
    return different == 0;
}
#endif
