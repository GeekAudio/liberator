/*
 * netif_route_policy.h
 * RTW89 for macOS
 *
 * Narrowly scoped routing for the userspace radio interface.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTW_NETIF_ROUTE_POLICY_H
#define RTW_NETIF_ROUTE_POLICY_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef int (*rtw_route_exec)(const char *const [], char *, size_t, void *);
struct rtw_route_view {
    char interface[16], gateway[64], destination[64];
    unsigned up, host, scoped, via_gateway, reject;
};
struct rtw_route_guard {
    char name[16], dst[16];
    struct rtw_route_view original_default, original_target;
    rtw_route_exec exec;
    void *context;
    int prepared, owned, verified;
};

static int rtw_utun_name(const char *s)
{
    size_t n;
    if (!s || strncmp(s, "utun", 4)) return 0;
    for (n = 4; n < 16 && s[n]; ++n)
        if (s[n] < '0' || s[n] > '9') return 0;
    return n > 4 && n < 16;
}
static int rtw_unicast4(uint32_t a)
{
    return a != 0 && (a >> 24) != 0 && (a >> 24) != 127 && (a >> 28) < 14;
}
static void rtw_quad(uint32_t a, char *out, size_t n)
{
    snprintf(out, n, "%u.%u.%u.%u", (a >> 24) & 255, (a >> 16) & 255,
        (a >> 8) & 255, a & 255);
}

static unsigned rtw_route_flag(const char *s, const char *word)
{
    size_t n = strlen(word);
    for (; *s; ++s)
        if ((s[0] == '<' || s[0] == ',' || s[0] == ' ') &&
            !strncmp(s + 1, word, n) &&
            (s[n + 1] == ',' || s[n + 1] == '>' || s[n + 1] == ' ')) return 1;
    return 0;
}
static int rtw_route_parse(const char *text, struct rtw_route_view *v)
{
    unsigned seen = 0;
    memset(v, 0, sizeof(*v));
    if (!text) return 5;
    while (*text) {
        const char *end = strchr(text, '\n');
        const char *p = text, *value;
        char line[512];
        size_t len = end ? (size_t)(end - text) : strlen(text);
        if (len >= sizeof(line)) return 5;
        memcpy(line, text, len); line[len] = 0;
        p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (!strncmp(p, "route:", 6)) return 5;
        value = strchr(p, ':');
        if (value) {
            size_t key = (size_t)(value - p);
            ++value;
            while (*value == ' ' || *value == '\t') ++value;
            char *last = line + strlen(line);
            while (last > value && (last[-1] == ' ' || last[-1] == '\r' || last[-1] == '\t')) *--last = 0;
#define FIELD(k, f, bit) \
            if (key == sizeof(k)-1 && !memcmp(p, k, sizeof(k)-1)) { \
                if ((seen & bit) || !*value || strlen(value) >= sizeof(v->f)) return 5; \
                strcpy(v->f, value); seen |= bit; \
            } else
            FIELD("interface", interface, 1u)
            FIELD("gateway", gateway, 2u)
            FIELD("destination", destination, 4u)
            if (key == 5 && !memcmp(p, "flags", 5)) {
                if (seen & 8u || *value != '<' || !strchr(value, '>')) return 5;
                v->up = rtw_route_flag(value, "UP");
                v->host = rtw_route_flag(value, "HOST");
                v->scoped = rtw_route_flag(value, "IFSCOPE");
                v->via_gateway = rtw_route_flag(value, "GATEWAY");
                v->reject = rtw_route_flag(value, "REJECT") | rtw_route_flag(value, "BLACKHOLE");
                seen |= 8u;
            }
#undef FIELD
        }
        if (!end) break;
        text = end + 1;
    }
    if ((seen & 13u) != 13u || !v->up || v->reject ||
        (v->via_gateway && !(seen & 2u))) return 5;
    return 0;
}

static int rtw_route_tool_status(const char *const argv[], const char *out, int rc)
{
    char expected[160];
    if (rc) return rc;
    if (!argv || !argv[2] || !out) return 5;
    if (!strcmp(argv[2], "get")) {
        if (!strcmp(out,"route: writing to routing socket: not in table\n")) return 3;

        return 0;
    }
    if (strcmp(argv[2],"add") && strcmp(argv[2],"delete")) return 22;
    if (!argv[5] || !argv[7]) return 22;
    snprintf(expected,sizeof(expected),"%s host %s: gateway %s\n",argv[2],argv[5],argv[7]);
    return strcmp(out,expected) ? 5 : 0;
}
static int rtw_route_get(struct rtw_route_guard *g, int scoped, int def,
    struct rtw_route_view *v)
{
    char buf[4096];
    const char *plain[] = { "/sbin/route", "-n", "get", "-inet", def ? "default" : g->dst, NULL };
    const char *bound[] = { "/sbin/route", "-n", "get", "-inet", "-ifscope", g->name,
        "-host", g->dst, NULL };
    int rc;
    memset(buf, 0, sizeof(buf));
    rc = g->exec(scoped ? bound : plain, buf, sizeof(buf), g->context);
    if (rc) return rc;
    if (!memchr(buf, 0, sizeof(buf))) return 5;
    return rtw_route_parse(buf, v);
}

static int rtw_route_same_path(const struct rtw_route_view *a, const struct rtw_route_view *b)
{
    return !strcmp(a->interface, b->interface) && a->via_gateway == b->via_gateway &&
        (!a->via_gateway || !strcmp(a->gateway, b->gateway)) && b->up && !b->reject;
}
static int rtw_route_check_protected(struct rtw_route_guard *g)
{
    struct rtw_route_view v;
    int rc;
    rc = rtw_route_get(g, 0, 1, &v);
    if (rc) return rc;
    if (!rtw_route_same_path(&g->original_default, &v)) return 16;
    rc = rtw_route_get(g, 0, 0, &v);
    if (rc) return rc;
    return rtw_route_same_path(&g->original_target, &v) ? 0 : 16;
}
static int rtw_route_is_owned(const struct rtw_route_guard *g, const struct rtw_route_view *v)
{
    return !strcmp(v->interface, g->name) && !strcmp(v->destination, g->dst) &&
        v->up && v->host && v->scoped && !v->via_gateway && !v->reject;
}
static int rtw_route_prepare(struct rtw_route_guard *g, const char *name,
    uint32_t ip, uint32_t dst, rtw_route_exec exec, void *ctx)
{
    int rc;
    if (!g) return 22;
    memset(g, 0, sizeof(*g));
    if (!rtw_utun_name(name) || !exec || !rtw_unicast4(ip) ||
        !rtw_unicast4(dst) || ip == dst) return 22;
    strcpy(g->name, name); rtw_quad(dst, g->dst, sizeof(g->dst));
    g->exec = exec; g->context = ctx;
    rc = rtw_route_get(g, 0, 1, &g->original_default);
    if (rc) return rc;
    rc = rtw_route_get(g, 0, 0, &g->original_target);
    if (rc) return rc;
    if (!strcmp(g->original_default.interface, name) ||
        !strcmp(g->original_target.interface, name)) return 16;
    g->prepared = 1;
    return 0;
}
static int rtw_route_apply(struct rtw_route_guard *g)
{
    char out[1024];
    struct rtw_route_view v;
    const char *argv[] = { "/sbin/route", "-n", "add", "-inet", "-host", g ? g->dst : "",
        "-interface", g ? g->name : "", "-ifscope", g ? g->name : "", NULL };
    int rc;
    if (!g || !g->prepared || g->owned) return 22;
    rc = rtw_route_check_protected(g);
    if (rc) return rc;

    rc = rtw_route_get(g, 1, 0, &v);
    if (!rc && rtw_route_is_owned(g, &v)) return 17;
    if (rc && rc != 3) return rc;
    rc = g->exec(argv, out, sizeof(out), g->context);
    if (rc) return rc;
    g->owned = 1;
    rc = rtw_route_get(g, 1, 0, &v);
    if (rc) return rc;
    if (!rtw_route_is_owned(g, &v)) return 5;
    rc = rtw_route_check_protected(g);
    if (rc) return rc;
    g->verified = 1;
    return 0;
}
static int rtw_route_finish(struct rtw_route_guard *g)
{
    char out[1024];
    struct rtw_route_view v;
    int rc = 0, final_rc;
    const char *argv[] = { "/sbin/route", "-n", "delete", "-inet", "-host", g ? g->dst : "",
        "-interface", g ? g->name : "", "-ifscope", g ? g->name : "", NULL };
    if (!g || !g->prepared) return 22;
    if (g->owned) {
        rc = rtw_route_get(g, 1, 0, &v);
        if (rc == 3) rc = 0;
        else if (!rc) {
            if (!rtw_route_is_owned(g, &v)) rc = 16;
            else rc = g->exec(argv, out, sizeof(out), g->context);
        }

        if (!rc) {
            int after = rtw_route_get(g, 1, 0, &v);
            if (after && after != 3) rc = after;
            else if (!after && rtw_route_is_owned(g, &v)) rc = 5;
        }
    }
    final_rc = rtw_route_check_protected(g);
    g->verified = 0; g->prepared = 0;
    return rc ? rc : final_rc;
}
#endif
