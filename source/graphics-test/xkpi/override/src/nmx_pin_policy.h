/*
 * How many bytes of user-mapped GPU buffers an ordinary process may keep pinned. Pure C, so
 * xkpi/test_nmx_pin_policy.py compiles and runs it on the host.
 *
 * Every TTM buffer mapped through NMX_DRM_IOCTL_MMAP is pinned for the life of the mapping (nmx_linux_cdev.c), because a
 * mapping made this way cannot be re-faulted if the buffer moves. A pinned buffer is never evicted, so without a limit
 * one process could map buffer after buffer until nothing it holds could move and nothing else could be placed. An
 * ordinary process may hold half of physical memory pinned (at least 1 GiB), and all ordinary processes together three
 * quarters of it; root and the window server are not limited. Both numbers are ours: far above what a game maps at
 * once, below the point the rest of the system stops making progress.
 */
#ifndef NMX_PIN_POLICY_H
#define NMX_PIN_POLICY_H
#include <stdint.h>

static inline uint64_t nmx_pin_cap_process(uint64_t ram_bytes)
{
    const uint64_t floor = (uint64_t)1 << 30;
    uint64_t cap = ram_bytes / 2;
    return cap < floor ? floor : cap;
}
static inline uint64_t nmx_pin_cap_total(uint64_t ram_bytes)
{
    return ram_bytes - ram_bytes / 4;
}
/* 1 when `add` more bytes may be pinned by a process holding `held`, with `total` held by all ordinary processes */
static inline int nmx_pin_admit(uint64_t held, uint64_t total, uint64_t add, uint64_t ram_bytes, int unlimited)
{
    if (unlimited)
        return 1;
    const uint64_t cp = nmx_pin_cap_process(ram_bytes), ct = nmx_pin_cap_total(ram_bytes);
    if (add > cp || held > cp - add)
        return 0;
    if (add > ct || total > ct - add)
        return 0;
    return 1;
}
#endif
