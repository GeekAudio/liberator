/*
 * What to do with a GPU on a wake, judged from what its PCI configuration space says. Pure functions over plain types,
 * shared by the kext (xnu/nmx_kext.cpp) and the host test (tools/test_wake_policy.py).
 *
 * A laptop whose firmware has no S3 sleeps by hibernation (S4): memory goes to disk, the machine powers off, and the
 * firmware starts the GPU from cold on the way back, then macOS restores memory. The GPU then answers like a freshly
 * powered device, not like one that slept: its decode and bus-master bits may be clear until the driver sets them, and
 * a driver that touches a device that is not there reads all ones and can hang the bus. amdgpu's resume reinitialises the
 * hardware from scratch either way (it is the same entry as an S3 resume of a dGPU, whose power was cut); what has to be
 * decided first is whether there is a device to resume:
 *   GONE     vendor id reads all ones (or not the vendor this driver attached to): do not resume, stay suspended and say so
 *   COLD     present, but memory decode or bus mastering is off: turn them on, then resume
 *   WARM     present and enabled: resume as before
 * Behind boot-arg nmxamd_wake=1 (and the Intel equivalent via the same path); without it the resume is exactly as before.
 * The hibernation architecture (the GPU is parked on sleep, rings and queues are rebuilt on wake) is the one found in
 * luuumi-dev/nullarc; the code is ours and uses the resume amdgpu already has.
 */
#ifndef NMX_WAKE_POLICY_H
#define NMX_WAKE_POLICY_H

#include <stdint.h>

enum nmx_wake_verdict { NMX_WAKE_WARM = 0, NMX_WAKE_COLD = 1, NMX_WAKE_GONE = 2 };

#define NMX_PCI_CMD_MEMORY 0x0002u
#define NMX_PCI_CMD_MASTER 0x0004u

static inline enum nmx_wake_verdict nmx_wake_verdict(uint16_t vendor_read, uint16_t vendor_expected, uint16_t command)
{
    if (vendor_read == 0xffffu || vendor_read != vendor_expected)
        return NMX_WAKE_GONE;
    if ((command & (NMX_PCI_CMD_MEMORY | NMX_PCI_CMD_MASTER)) != (NMX_PCI_CMD_MEMORY | NMX_PCI_CMD_MASTER))
        return NMX_WAKE_COLD;
    return NMX_WAKE_WARM;
}

/* the command register to write for a COLD device: its own bits kept, memory decode and bus mastering added */
static inline uint16_t nmx_wake_command_for_cold(uint16_t command)
{
    return (uint16_t)(command | NMX_PCI_CMD_MEMORY | NMX_PCI_CMD_MASTER);
}

#endif
