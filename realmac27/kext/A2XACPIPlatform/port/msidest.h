// msidest.h - the local APIC the platform aims PCI messages (MSI) and the I/O APICs at.
//
// The boot processor's own id, read from its local APIC, when it can be read and fits the 8-bit destination field of
// an x86 message address. Otherwise the MADT's first enabled Local APIC entry, as before. That entry is the boot
// processor only by convention, and a MADT that lists its processors only as x2APIC entries (some firmware does) has
// none at all: every message address was then refused, no device got MSI, and a GPU driver that needs MSI never started.
//
// Pure C, no kernel headers: compiled into the kext AND into msidest_selftest.c on the build host.
#pragma once
#include <stdint.h>

enum { A2X_DEST_NONE = 0, A2X_DEST_MADT = 1, A2X_DEST_OWN = 2 };

// Returns which source gave *dest: MADT when the MADT's entry is used (or agrees with the processor), OWN when the
// processor's own id replaced or stood in for it, NONE when there is no usable id (*dest is left alone).
static inline int a2x_msi_dest(int ownKnown, uint32_t own, int madtKnown, uint32_t madt, uint32_t *dest)
{
    if (ownKnown && own <= 0xff) { *dest = own; return madtKnown && madt == own ? A2X_DEST_MADT : A2X_DEST_OWN; }
    if (madtKnown) { *dest = madt; return A2X_DEST_MADT; }
    return A2X_DEST_NONE;
}
