#include <stddef.h>
#include "nmx_pins.h"

struct pin_row { uint32_t codec; uint16_t layout; uint16_t nid; uint32_t config; };
static const struct pin_row g_rows[] = {
#include "nmx_pin_table.inc"
};
static uint32_t g_layout;

void nmx_pins_set_layout(uint32_t layout) { g_layout = layout; }

int nmx_pins_lookup(uint32_t codec, uint32_t layout, uint32_t nid, uint32_t *config)
{
    size_t lo = 0, hi = sizeof g_rows / sizeof g_rows[0];
    while (lo < hi) {      /* sorted by codec, layout, nid */
        size_t mid = (lo + hi) / 2;
        const struct pin_row *r = &g_rows[mid];
        int c = r->codec != codec ? (r->codec < codec ? -1 : 1) : r->layout != layout ? (r->layout < layout ? -1 : 1)
              : r->nid != nid ? (r->nid < nid ? -1 : 1) : 0;
        if (c == 0) { *config = r->config; return 1; }
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return 0;
}

static int parse_u32(const char **p, uint32_t *v)
{
    uint32_t x = 0; int n = 0;
    while (**p >= '0' && **p <= '9') { x = x * 10 + (uint32_t)(**p - '0'); (*p)++; n++; }
    *v = x;
    return n;
}

int nmx_pins_resource(const char *key, const char **result)
{
    static char buf[16];
    uint32_t codec, nid, cfg;
    const char *p = key;
    if (g_layout == 0 || p[0] != 'c' || p[1] != 'a' || p[2] != 'd') return 2;
    p += 3;
    if (!parse_u32(&p, &codec)) return 2;
    if (p[0] != '.' || p[1] != 'n' || p[2] != 'i' || p[3] != 'd') return 2;
    p += 4;
    if (!parse_u32(&p, &nid)) return 2;
    const char *tail = ".config";
    for (int i = 0; tail[i]; i++) if (p[i] != tail[i]) return 2;
    if (p[7] != 0) return 2;
    if (!nmx_pins_lookup(codec, g_layout, nid, &cfg)) return 2;
    static const char hex[] = "0123456789abcdef";
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 8; i++) buf[2 + i] = hex[(cfg >> (28 - 4 * i)) & 15];
    buf[10] = 0;
    *result = buf;
    return 0;
}
