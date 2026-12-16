/*
 * NMXAudio boot guard, as a small state machine with the NVRAM access passed in, so the kext and a host test run the
 * same code (tools: test_nmx_guard.c).
 *
 * A driver that panics or hangs while it attaches at boot would do it again on every boot. Before the first attach of
 * a boot the marker is set and written out. It comes off again once the boot is known to have got past audio start:
 * two minutes after the devices are up, or a clean shutdown or restart before that. A boot that finds the marker still
 * set follows one that ended without either - a panic, a hang, a forced power-off - and audio stays off for that boot
 * only (the marker is removed, so the boot after it tries again).
 *
 * The clean-shutdown clear is the fix for a false strike: the marker used to come off ONLY after two minutes of uptime,
 * so a machine restarted sooner than that (an installer's follow-up restart, a user checking a fresh install) booted
 * next time with audio parked and no output device, on healthy hardware.
 */
#ifndef NMX_GUARD_H
#define NMX_GUARD_H

enum {
    NMX_GUARD_UNCHECKED = 0,   /* no attach this boot yet */
    NMX_GUARD_ARMED = 1,       /* this boot set the marker and has not cleared it */
    NMX_GUARD_PARKED = -1,     /* the marker was found set: audio stays off this boot */
    NMX_GUARD_SETTLED = 2,     /* this boot cleared its own marker (two minutes up, or a clean shutdown) */
};

typedef struct {
    int (*marker_set)(void *ctx);              /* 1 when the NVRAM marker is present */
    void (*marker_write)(void *ctx, int on);   /* set (1) or remove (0) the marker and sync NVRAM */
    void *ctx;
} nmx_guard_io;

/* First attach of a boot: decides once, under the caller's lock. Returns the state, PARKED meaning stay off. */
static inline int nmx_guard_check(int *state, const nmx_guard_io *io)
{
    if (*state == NMX_GUARD_UNCHECKED) {
        if (io->marker_set(io->ctx)) {
            *state = NMX_GUARD_PARKED;
            io->marker_write(io->ctx, 0);      /* the next boot tries again */
        } else {
            *state = NMX_GUARD_ARMED;
            io->marker_write(io->ctx, 1);
        }
    }
    return *state;
}

/* The boot got past audio start (two minutes up, or a clean shutdown/restart). Clears the marker once, only when this
 * boot armed it; returns 1 when it did the clear. Safe from any thread: the transition is a single compare-and-swap. */
static inline int nmx_guard_settle(int *state, const nmx_guard_io *io)
{
    int want = NMX_GUARD_ARMED;
    if (!__atomic_compare_exchange_n(state, &want, NMX_GUARD_SETTLED, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return 0;
    io->marker_write(io->ctx, 0);
    return 1;
}

#endif
