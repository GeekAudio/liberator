/*
 * Intel graphics stolen memory for i915 (the RAM the firmware reserves for the integrated GPU). FreeBSD finds it in
 * its early PCI quirks (sys/x86/pci/pci_early_quirks.c, BSD-2-Clause, Copyright (c) 2018 Johannes Lundberg); this is
 * the Gen9-and-later part of that logic, read from the IGD at 00:02.0 before i915 initialises.
 *   base: Gen11+ keeps a 64-bit BSM at 0xC0/0xC4; earlier parts a 32-bit BSM at 0x5C (1 MiB aligned).
 *   size: GGC (0x50) GMS field: 0x00-0xEF in 32 MiB steps, 0xF0-0xFE in 4 MiB steps from 4 MiB.
 */
#include <linux/kernel.h>
#include <linux/ioport.h>
#include <sys/kernel.h>
#include "nmx_xnu.h"
#include "nmx_intel_stolen.h"

vm_paddr_t intel_graphics_stolen_base;
vm_paddr_t intel_graphics_stolen_size;
/* intel_graphics_stolen_res itself is i915's (i915_module.c), filled from these two at i915_init */

static void nmx_intel_stolen_init(void *arg)
{
    void *igd = nmx_xnu_pci_find(0, 0, 2, 0);
    if (igd == NULL || nmx_xnu_pci_read(igd, 0x00, 2) != 0x8086)
        return;
    struct nmx_stolen s = nmx_intel_stolen_decode((uint16_t)nmx_xnu_pci_read(igd, 0x02, 2),
        nmx_xnu_pci_read(igd, NMX_INTEL_BSM, 4), nmx_xnu_pci_read(igd, NMX_INTEL_GEN11_BSM_DW0, 4),
        nmx_xnu_pci_read(igd, NMX_INTEL_GEN11_BSM_DW1, 4), (uint16_t)nmx_xnu_pci_read(igd, NMX_SNB_GMCH_CTRL, 2));
    intel_graphics_stolen_base = s.base;
    intel_graphics_stolen_size = s.size;
    if (s.size == 0)
        printf("NullMoth Intel: no stolen memory from the early quirk (%s)\n", s.why);
    else
        printf("NullMoth Intel: stolen memory 0x%llx, %llu MiB\n", (unsigned long long)s.base,
               (unsigned long long)(s.size >> 20));
}
/* before every driver's module init (SI_SUB_DRIVERS), as FreeBSD's early quirks run before i915 loads */
SYSINIT(nmx_intel_stolen, SI_SUB_KLD, SI_ORDER_ANY, nmx_intel_stolen_init, NULL);
