/*
 * GPU hang policy for the AMD driver: how long a stuck job may hold the GPU before amdgpu resets it, and whether the
 * reset is allowed at all. Pure functions over plain types, shared by the glue (override/amd/nmx_amdgpu_safe_glue.c), the
 * kext (xnu/nmx_kext.cpp) and the host test (tools/test_hang_policy.py).
 *
 * amdgpu's defaults suit Linux: a graphics job may run 10 s and a compute job 60 s before the scheduler's timeout fires, and
 * on GCN 1-3 and Carrizo/Stoney GPU recovery is off. On macOS WindowServer waits on the same GPU, and its own watchdog
 * ends the session long before 60 s, so one hung compute job takes the desktop with it. With boot-arg nmxamd_hang_ms=N
 * the four job timeouts become N ms (gfx, compute, sdma, video) and, with nmxamd_recover=1, recovery is switched on for
 * the ASICs that default it off, so the scheduler's soft recovery (kill the hung job's waves) and then the reset run.
 * Both are off unless asked for: with neither boot-arg amdgpu behaves exactly as before.
 * The failure this addresses was found in luuumi-dev/nullarc, whose own kernel driver kills a hung submission's waves
 * after 3 s (a Geekbench OpenCL test hung the GPU and the watchdog took the session); this is our own implementation,
 * through the hang handling amdgpu already has.
 */
#ifndef NMX_HANG_POLICY_H
#define NMX_HANG_POLICY_H

#include <stddef.h>
#include <stdint.h>

#define NMX_HANG_MIN_MS 500u
#define NMX_HANG_MAX_MS 60000u
#define NMX_HANG_PARAM_MAX 32      /* "60000,60000,60000,60000" and its terminator fit */

/* The lockup_timeout parameter for a requested limit: "N,N,N,N" (gfx, compute, sdma, video), N clamped to 500..60000 ms.
   0 means "not asked for" and writes an empty string, which leaves amdgpu's own defaults in place. Returns the length. */
static inline size_t nmx_hang_timeout_param(unsigned ms, char *out, size_t cap)
{
    unsigned v;
    char digits[12];
    size_t n = 0, i, len = 0, k;

    if (cap == 0)
        return 0;
    out[0] = 0;
    if (ms == 0)
        return 0;
    v = ms < NMX_HANG_MIN_MS ? NMX_HANG_MIN_MS : (ms > NMX_HANG_MAX_MS ? NMX_HANG_MAX_MS : ms);
    while (v) {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    if (cap < 4 * n + 4)
        return 0;
    for (k = 0; k < 4; k++) {
        if (k)
            out[len++] = ',';
        for (i = n; i > 0; i--)
            out[len++] = digits[i - 1];
    }
    out[len] = 0;
    return len;
}

/* amdgpu_gpu_recovery: -1 is amdgpu's automatic choice (off on SI, CIK-APU, Carrizo, Stoney), 1 forces it on */
static inline int nmx_hang_recovery_param(int forced)
{
    return forced ? 1 : -1;
}

#endif
