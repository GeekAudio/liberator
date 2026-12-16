/*
 * GPU frequency floor for late frames. Pure functions over plain types, shared by the kext (xnu/nmx_kext.cpp) and the host
 * test (tools/test_freq_floor.py).
 *
 * An integrated GPU that is told to save power may sit at a low clock while a frame is already late, and ramps only after
 * the next evaluation interval, so a window drag or a game stutters until it catches up. A client that sees frames miss
 * their deadline (the Metal plugin, or a tool) reports them to the GPU service; after a few late frames within a short
 * window the GPU's minimum clock is raised to a fraction of its range, and it is released after a quiet period so the
 * machine does not stay hot. Opt-in: boot-arg nmxintel_floor=<percent of the clock range, 1-100>.
 * The mechanism (raising a minimum clock when frames come late) is the one described by Mountainatic/ArrowWhatever for
 * Arrow Lake; the code and the policy numbers here are our own.
 */
#ifndef NMX_FREQ_FLOOR_H
#define NMX_FREQ_FLOOR_H

#include <stdint.h>

#define NMX_FLOOR_LATE_FRAMES 3u      /* late frames inside the window that raise the floor */
#define NMX_FLOOR_WINDOW_MS 500u
#define NMX_FLOOR_HOLD_MS 2000u       /* quiet time (no late frame) before the floor is released */

struct nmx_floor {
    int raised;                       /* the floor is up */
    uint32_t late;                    /* late frames counted in the current window */
    uint64_t window_start_ms;
    uint64_t last_late_ms;
};

enum nmx_floor_action { NMX_FLOOR_NONE = 0, NMX_FLOOR_RAISE = 1, NMX_FLOOR_RELEASE = 2 };

/* a report of `count` late frames at time now_ms */
static inline enum nmx_floor_action nmx_floor_late(struct nmx_floor *s, uint32_t count, uint64_t now_ms)
{
    if (count == 0)
        return NMX_FLOOR_NONE;
    if (s->late == 0 || now_ms - s->window_start_ms > NMX_FLOOR_WINDOW_MS) {
        s->window_start_ms = now_ms;
        s->late = 0;
    }
    s->late = s->late + count > 1000u ? 1000u : s->late + count;
    s->last_late_ms = now_ms;
    if (!s->raised && s->late >= NMX_FLOOR_LATE_FRAMES) {
        s->raised = 1;
        return NMX_FLOOR_RAISE;
    }
    return NMX_FLOOR_NONE;
}

/* a timer tick at now_ms: release once the quiet period has passed */
static inline enum nmx_floor_action nmx_floor_tick(struct nmx_floor *s, uint64_t now_ms)
{
    if (s->raised && now_ms - s->last_late_ms >= NMX_FLOOR_HOLD_MS) {
        s->raised = 0;
        s->late = 0;
        return NMX_FLOOR_RELEASE;
    }
    return NMX_FLOOR_NONE;
}

/* the clock to ask for: percent of the way from the hardware minimum to its maximum (MHz); 0 when the range is unknown */
static inline uint32_t nmx_floor_target_mhz(uint32_t min_mhz, uint32_t max_mhz, uint32_t percent)
{
    if (max_mhz == 0 || max_mhz < min_mhz)
        return 0;
    if (percent < 1)
        percent = 1;
    if (percent > 100)
        percent = 100;
    return min_mhz + (uint32_t)(((uint64_t)(max_mhz - min_mhz) * percent + 50) / 100);
}

#endif
