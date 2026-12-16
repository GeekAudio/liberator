/*
 * lease_policy.h
 * RTW89 for macOS
 *
 * RFC 2131 4.4.5: sleep-inclusive deadlines, RENEW -> REBIND -> EXPIRE.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTW_LEASE_POLICY_H
#define RTW_LEASE_POLICY_H
struct rtw_lease_clock {
    unsigned long long start, t1, t2, end, next;
    int infinite, sent_phase;
};
enum { RTW_LEASE_BOUND=0, RTW_LEASE_RENEW=1, RTW_LEASE_REBIND=2, RTW_LEASE_EXPIRED=-1 };
static int rtw_lease_bind(struct rtw_lease_clock *c, unsigned long long start,
    unsigned lease, unsigned t1, unsigned t2)
{
    unsigned long long ms = (unsigned long long)lease * 1000ULL;
    unsigned long long one = (unsigned long long)t1 * 1000ULL;
    unsigned long long two = (unsigned long long)t2 * 1000ULL;
    if (!c || !lease || start > ~0ULL - ms) return -1;
    c->start = start; c->infinite = lease == 0xffffffffu; c->sent_phase = 0;
    if (!one || !two || one >= two || two >= ms) { one = ms / 2; two = ms * 7 / 8; }
    c->t1 = start + one; c->t2 = start + two; c->end = start + ms; c->next = c->t1;
    return 0;
}
static int rtw_lease_phase(const struct rtw_lease_clock *c, unsigned long long now)
{
    if (!c || now < c->start) return RTW_LEASE_EXPIRED;
    if (c->infinite) return RTW_LEASE_BOUND;
    if (now >= c->end) return RTW_LEASE_EXPIRED;
    if (now >= c->t2) return RTW_LEASE_REBIND;
    if (now >= c->t1) return RTW_LEASE_RENEW;
    return RTW_LEASE_BOUND;
}
static int rtw_lease_due(const struct rtw_lease_clock *c, unsigned long long now)
{
    int phase = rtw_lease_phase(c, now);
    if (phase <= 0) return phase;
    return phase != c->sent_phase || now >= c->next ? phase : 0;
}
static void rtw_lease_sent(struct rtw_lease_clock *c, unsigned long long now)
{
    int phase = rtw_lease_phase(c, now);
    unsigned long long boundary, delay;
    if (phase <= 0) return;
    boundary = phase == RTW_LEASE_RENEW ? c->t2 : c->end;
    delay = (boundary - now) / 2;
    if (delay < 60000ULL) delay = 60000ULL;
    if (delay > boundary - now) delay = boundary - now;
    c->next = now + delay; c->sent_phase = phase;
}
#endif
