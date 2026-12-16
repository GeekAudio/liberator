/*
 * Output slots: with independent displays (nmxfb_outputs=1) every lit output has its own scan-out buffer and its own
 * framebuffer in macOS, so each is an extended display, not a mirror. A slot is a stable place for one connector: a
 * monitor that stays plugged in keeps its slot (and its framebuffer, and the windows on it) while others come and go.
 * Pure functions over plain types, shared with the host test (tools/test_fb_slots.py).
 */
#ifndef NMX_FB_SLOTS_H
#define NMX_FB_SLOTS_H

#include <stdint.h>

#define NMX_FB_MAXOUT 4
#define NMX_SLOT_EMPTY 0
#define NMX_SLOT_ACTIVE 1
#define NMX_SLOT_DRAINING 2     /* the output went away; its framebuffer must be taken out of macOS before the buffer is freed */

struct nmx_slots {
    uint32_t conn[NMX_FB_MAXOUT];       /* connector id the slot serves */
    uint8_t state[NMX_FB_MAXOUT];
};

/*
 * 'now' lists the connectors that are lit after a probe, in the order the driver gave them (the first is the primary
 * output). A connector that has a slot keeps it; one that does not takes the lowest empty slot, and one whose slot is
 * still draining is not given that slot until it is released. A connector with a slot that is not in 'now' makes its
 * slot DRAINING. Connectors beyond NMX_FB_MAXOUT are left without a slot. Returns the slot of each entry of 'now' in
 * 'assign' (-1 for none) and sets bit s of *added / *removed for each slot that became active / started draining.
 */
static inline void nmx_slots_reconcile(struct nmx_slots *s, const uint32_t *now, uint32_t n, int *assign,
                                       uint32_t *added, uint32_t *removed)
{
    uint32_t i, k;
    int slot;

    *added = *removed = 0;
    for (slot = 0; slot < NMX_FB_MAXOUT; slot++) {
        int found = 0;

        if (s->state[slot] != NMX_SLOT_ACTIVE)
            continue;
        for (i = 0; i < n; i++)
            if (now[i] == s->conn[slot])
                found = 1;
        if (!found) {
            s->state[slot] = NMX_SLOT_DRAINING;
            *removed |= 1u << slot;
        }
    }
    for (i = 0; i < n; i++) {
        assign[i] = -1;
        for (slot = 0; slot < NMX_FB_MAXOUT; slot++)
            if (s->state[slot] == NMX_SLOT_ACTIVE && s->conn[slot] == now[i])
                assign[i] = slot;
        if (assign[i] >= 0)
            continue;
        for (k = 0; k < NMX_FB_MAXOUT; k++)
            if (s->state[k] == NMX_SLOT_EMPTY) {
                s->state[k] = NMX_SLOT_ACTIVE;
                s->conn[k] = now[i];
                assign[i] = (int)k;
                *added |= 1u << k;
                break;
            }
    }
}

/*
 * A monitor swapped on the same connector keeps its connector id, so reconcile alone would keep its slot and its buffer,
 * sized for the old monitor. When the new monitor needs a larger buffer than the slot's, the slot is drained here (before
 * reconcile) and the connector takes a new slot with a new buffer; the framebuffer of the old one is terminated first,
 * exactly as for an unplugged output. Returns 1 when the slot was drained.
 */
static inline int nmx_slot_regrow(struct nmx_slots *s, int slot, uint32_t have_w, uint32_t have_h, uint32_t need_w,
                                  uint32_t need_h)
{
    if (s->state[slot] != NMX_SLOT_ACTIVE || (need_w <= have_w && need_h <= have_h))
        return 0;
    s->state[slot] = NMX_SLOT_DRAINING;
    return 1;
}

#endif
