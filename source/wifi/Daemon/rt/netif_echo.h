/*
 * netif_echo.h
 * RTW89 for macOS
 *
 * ICMP echo checks across the radio interface.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTW_NETIF_ECHO_H
#define RTW_NETIF_ECHO_H
#ifndef RTW_ECHO_FREESTANDING
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#endif
#define RTW_ECHO_SLOTS 32
#define RTW_ECHO_MAX 1480
struct rtw_echo_book {
    struct { unsigned len, used; uint8_t body[RTW_ECHO_MAX]; } pending[RTW_ECHO_SLOTS];
};
static unsigned rtw_echo_u16(const uint8_t *p) { return ((unsigned)p[0] << 8) | p[1]; }
static uint32_t rtw_echo_u32(const uint8_t *p)
{
    return ((uint32_t)p[0]<<24) | ((uint32_t)p[1]<<16) | ((uint32_t)p[2]<<8) | p[3];
}
static unsigned rtw_echo_sum(const uint8_t *p, unsigned n)
{
    unsigned sum = 0;
    while (n >= 2) { sum += rtw_echo_u16(p); p += 2; n -= 2; }
    if (n) sum += (unsigned)*p << 8;
    while (sum >> 16) sum = (sum & 65535) + (sum >> 16);
    return (~sum) & 65535;
}
static const uint8_t *rtw_echo_parse(const uint8_t *p, unsigned n,
    uint32_t src, uint32_t dst, unsigned type, unsigned *length)
{
    unsigned h;
    if (!p || n < 28 || n > 1500 || (p[0]>>4) != 4) return NULL;
    h = (p[0] & 15u) * 4;
    if (h < 20 || h > n-8 || rtw_echo_u16(p+2) != n || p[9] != 1 ||
        (rtw_echo_u16(p+6) & 0x3fff) || rtw_echo_u32(p+12) != src ||
        rtw_echo_u32(p+16) != dst || rtw_echo_sum(p,h) || p[h] != type ||
        p[h+1] || rtw_echo_sum(p+h,n-h)) return NULL;
    *length = n-h-4;
    return p+h+4;
}
static int rtw_echo_sent(struct rtw_echo_book *b, const uint8_t *p, unsigned n,
    uint32_t src, uint32_t dst)
{
    unsigned len=0, i;
    const uint8_t *body = rtw_echo_parse(p,n,src,dst,8,&len);
    if (!body || !b || len > RTW_ECHO_MAX) return 0;
    for (i=0; i<RTW_ECHO_SLOTS; ++i)
        if (b->pending[i].used && b->pending[i].len == len &&
            !memcmp(b->pending[i].body,body,len)) return 0;
    for (i=0; i<RTW_ECHO_SLOTS; ++i) if (!b->pending[i].used) {
        b->pending[i].len=len; b->pending[i].used=1;
        memcpy(b->pending[i].body,body,len); return 1;
    }
    return 0;
}
static int rtw_echo_received(struct rtw_echo_book *b, const uint8_t *p, unsigned n,
    uint32_t src, uint32_t dst)
{
    unsigned len=0, i;
    const uint8_t *body = rtw_echo_parse(p,n,src,dst,0,&len);
    if (!body || !b) return 0;
    for (i=0; i<RTW_ECHO_SLOTS; ++i)
        if (b->pending[i].used && b->pending[i].len == len &&
            !memcmp(b->pending[i].body,body,len)) {
            b->pending[i].used=0; return 1;
        }
    return 0;
}
#endif
