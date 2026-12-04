#ifndef A2X_SAFE_BLOCK_PROBE_H
#define A2X_SAFE_BLOCK_PROBE_H
#include <stdint.h>
extern unsigned int mach_task_self_;
extern int mach_vm_read_overwrite(unsigned int, uint64_t, uint64_t, uint64_t, uint64_t *);
extern const void *(*a2x_block_probe_view)(unsigned long);
/* An opaque collection key may be an aligned integer rather than readable memory. */
static inline int a2x_read_block_isa(uint64_t address, uint64_t *isa) {
    if (address < 4096 || (address & 7)) return 0;
    if (a2x_block_probe_view)
        address = (uint64_t)(uintptr_t)a2x_block_probe_view((unsigned long)address);
    /* The kernel read below costs about 1.5 microseconds and ran for every object argument of every message
       (tools/oracles/calls.m). Memory that is known to stay readable is read directly: a live heap block, the
       shared library region, and a page of the translated image that the kernel read has confirmed once. */
    {
        extern size_t malloc_size(const void *);
        extern const void *_dyld_get_shared_cache_range(size_t *);
        extern unsigned long __arm_text_base;
        static uint64_t sc_lo, sc_hi; static _Atomic uint64_t seen[256];
        if (!sc_hi) { size_t n = 0; const void *b = _dyld_get_shared_cache_range(&n); sc_lo = (uint64_t)(uintptr_t)b; sc_hi = b ? sc_lo + n : 1; }
        uint64_t pg = address >> 12;
        int img = address >= __arm_text_base && address < __arm_text_base + (1UL << 32) && ((address + 7) >> 12) == pg;
        if (address >= sc_lo && address + 8 <= sc_hi && ((address + 7) >> 12) == pg) img = 1;   /* confirmed per page as well */
        if ((img && seen[pg & 255] == pg) || malloc_size((const void *)(uintptr_t)address) >= 8) {
            *isa = *(const uint64_t *)(uintptr_t)address; return 1;
        }
        uint64_t v0 = 0, c0 = 0;
        if (mach_vm_read_overwrite(mach_task_self_, address, sizeof v0, (uint64_t)(uintptr_t)&v0, &c0) || c0 != sizeof v0) return 0;
        if (img) seen[pg & 255] = pg;
        *isa = v0; return 1;
    }
    uint64_t value = 0, copied = 0;
    int kr = mach_vm_read_overwrite(mach_task_self_, address, sizeof value,
                                    (uint64_t)(uintptr_t)&value, &copied);
    if (kr || copied != sizeof value) return 0;
    *isa = value;
    return 1;
}
#endif
