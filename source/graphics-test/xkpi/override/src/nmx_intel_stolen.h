/*
 * Intel graphics stolen memory: what the firmware reserved for the integrated GPU, decoded from the IGD's PCI config
 * registers. Pure functions (no kernel types), so the kext and the host test (tools/test_intel_stolen.py) share them.
 *
 * The early quirk below is the Gen9 to Gen12 integrated-GPU case (FreeBSD sys/x86/pci/pci_early_quirks.c, BSD-2-Clause).
 * Meteor Lake, Arrow Lake and everything newer do not use it: i915 takes their stolen memory from the GPU's LMEM BAR
 * and the GGC register in MMIO (i915_gem_stolen_lmem_setup, HAS_LMEMBAR_SMEM_STOLEN), and xe reads its own
 * registers. A zero BSM there is normal, not a fault.
 */
#ifndef NMX_INTEL_STOLEN_H
#define NMX_INTEL_STOLEN_H

#ifdef _KERNEL
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define NMX_MiB(v) ((uint64_t)(v) << 20)
#define NMX_INTEL_BSM 0x5c
#define NMX_INTEL_GEN11_BSM_DW0 0xc0
#define NMX_INTEL_GEN11_BSM_DW1 0xc4
#define NMX_INTEL_BSM_MASK 0xfff00000u
#define NMX_SNB_GMCH_CTRL 0x50

struct nmx_stolen {
    uint64_t base;
    uint64_t size;
    const char *why;    /* set when size is 0: the reason, for the log */
};

/* parts whose stolen memory is not behind the PCI config registers: Meteor/Arrow Lake, Lunar Lake, Panther Lake,
   Battlemage, DG1/DG2 and the other discrete parts all keep it in local memory or in MMIO */
static inline int nmx_intel_stolen_in_bar(uint16_t device)
{
    uint16_t hi = device & 0xff00;
    return hi == 0x7d00                         /* Meteor Lake 7D40-7D67, Arrow Lake 7D51/7D55/7D67/7DD5 */
        || (device & 0xfff0) == 0x64a0 || (device & 0xfff0) == 0x6420   /* Lunar Lake */
        || hi == 0xb000                         /* Panther Lake B080-B0B0 */
        || hi == 0xe200                         /* Battlemage */
        || hi == 0x5600 || hi == 0x4f00 || hi == 0x5690 || hi == 0x4900;  /* DG2, DG1 */
}

/*
 * bsm5c: dword at 0x5C. bsm_c0/bsm_c4: the Gen11 64-bit BSM at 0xC0/0xC4. ggc: word at 0x50.
 * Gen11 and later keep a 64-bit base (the high dword is read first: a base on an exact 4 GiB multiple has a zero low
 * dword); earlier parts a 32-bit base at 0x5C. The size is GGC's GMS field: 0x00-0xEF in 32 MiB steps, 0xF0-0xFE in
 * 4 MiB steps from 4 MiB.
 */
static inline struct nmx_stolen nmx_intel_stolen_decode(uint16_t device, uint32_t bsm5c, uint32_t bsm_c0,
                                                        uint32_t bsm_c4, uint16_t ggc)
{
    struct nmx_stolen s = { 0, 0, 0 };
    uint64_t base = (uint64_t)bsm_c4 << 32 | (bsm_c0 & NMX_INTEL_BSM_MASK);
    uint32_t gms = (ggc >> 8) & 0xff;

    if (nmx_intel_stolen_in_bar(device)) {
        s.why = "this part takes stolen memory from its local-memory BAR, not from the early quirk";
        return s;
    }
    if (base == 0)
        base = bsm5c & NMX_INTEL_BSM_MASK;
    if (base == 0) {
        s.why = "the firmware reported no stolen memory base (BSM is zero)";
        return s;
    }
    if (gms == 0) {
        s.why = "the firmware reported no stolen memory size (GMS is zero)";
        return s;
    }
    s.base = base;
    s.size = gms < 0xf0 ? gms * NMX_MiB(32) : (gms - 0xf0) * NMX_MiB(4) + NMX_MiB(4);
    return s;
}

#endif
