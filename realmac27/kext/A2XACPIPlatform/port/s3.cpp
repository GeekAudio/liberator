// SPDX-License-Identifier: BSD-3-Clause
//
// s3.cpp - ACPI S3 (suspend to RAM) for the platform expert.
//
// On Intel the system sleeps inside the boot CPU's haltCPU() (IOCPUSleepKernel): the platform calls the kernel's
// acpi_sleep_kernel(), which saves the processor and calls back with interrupts off; the callback writes SLP_TYP and
// SLP_EN. The firmware resumes at the FACS waking vector, the kernel's real-mode stub from
// acpi_install_wake_handler(), and acpi_sleep_kernel() returns on the woken machine.
//
// What the kernel does not restore and this file does: the I/O APIC redirection tables (the firmware hands them back
// reset), the legacy 8259 masks, and the ACPI side (_PTS before, _WAK after, wake status and GPE enables via ACPICA).
//
// Off by default: sysctl debug.a2x_s3=1 arms it for this boot only, so a failed resume (the machine resets) comes
// back with it off. debug.a2x_s3_rtcwake=N (1-59) also sets the CMOS alarm so the machine wakes itself after N s.
// debug.a2x_s3_state reports the last attempt (see kS3*).

#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <IOKit/IOMessage.h>
#include <architecture/i386/pio.h>
#include <sys/sysctl.h>
extern "C" {
#include "acpi.h"   // C library: unwrapped it imports C++-mangled names the kernel cannot resolve
}
#include "s3.h"

extern "C" {
typedef void (*a2x_acpi_sleep_callback)(void *refcon);
void acpi_sleep_kernel(a2x_acpi_sleep_callback func, void *refcon);
vm_offset_t acpi_install_wake_handler(void);
boolean_t ml_set_interrupts_enabled(boolean_t enable);
boolean_t ml_get_interrupts_enabled(void);
}

enum {
    kS3Never = 0,          // no attempt this boot
    kS3Prepared = 1,       // _PTS ran and the waking vector is set
    kS3PrepFailed = 2,     // AcpiEnterSleepStatePrep or the vector failed: sleep runs without S3 (as before)
    kS3EnterReturned = 3,  // AcpiEnterSleepState came back: the chipset did not power down
    kS3Resumed = 4,        // woke through the waking vector; tables restored, _WAK pending
    kS3Woke = 5,           // _WAK ran: a full S3 cycle completed
};

static int s_enable = 0, s_rtcwake = 0, s_state = kS3Never, s_cycles = 0, s_intsAtHalt = -1;
SYSCTL_INT(_debug, OID_AUTO, a2x_s3, CTLFLAG_RW | CTLFLAG_LOCKED, &s_enable, 0, "1 = system sleep enters ACPI S3");
SYSCTL_INT(_debug, OID_AUTO, a2x_s3_rtcwake, CTLFLAG_RW | CTLFLAG_LOCKED, &s_rtcwake, 0, "1-59 = CMOS alarm wakes after N s");
SYSCTL_INT(_debug, OID_AUTO, a2x_s3_state, CTLFLAG_RD | CTLFLAG_LOCKED, &s_state, 0, "last S3 attempt");
SYSCTL_INT(_debug, OID_AUTO, a2x_s3_cycles, CTLFLAG_RD | CTLFLAG_LOCKED, &s_cycles, 0, "completed S3 cycles");
SYSCTL_INT(_debug, OID_AUTO, a2x_s3_ints, CTLFLAG_RD | CTLFLAG_LOCKED, &s_intsAtHalt, 0, "interrupts at boot haltCPU");

// ---------------------------------------------------------------- I/O APIC tables
#define kMaxIOAPIC 8
#define kMaxPins   120
struct IOAPICSave {
    IOMemoryMap *map;
    volatile UInt32 *base;   // IOREGSEL at +0, IOWIN at +0x10
    UInt32 id, pins;
    UInt32 lo[kMaxPins], hi[kMaxPins];
};
static IOAPICSave s_ioapic[kMaxIOAPIC];
static UInt32 s_ioapicCount;
static vm_offset_t s_wakeVector;
static bool s_armed;          // prepared for this sleep
static IONotifier *s_notifier;

static inline UInt32 ioapicRead(IOAPICSave &a, UInt32 reg) { a.base[0] = reg; return a.base[4]; }
static inline void ioapicWrite(IOAPICSave &a, UInt32 reg, UInt32 v) { a.base[0] = reg; a.base[4] = v; }

static void ioapicSave(void)
{
    for (UInt32 i = 0; i < s_ioapicCount; i++) {
        IOAPICSave &a = s_ioapic[i];
        a.id = ioapicRead(a, 0);
        for (UInt32 p = 0; p < a.pins; p++) { a.lo[p] = ioapicRead(a, 0x10 + 2 * p); a.hi[p] = ioapicRead(a, 0x11 + 2 * p); }
    }
}

static void ioapicRestore(void)
{
    for (UInt32 i = 0; i < s_ioapicCount; i++) {
        IOAPICSave &a = s_ioapic[i];
        ioapicWrite(a, 0, a.id);
        // Masked first, destination next, then the saved low word: no pin can fire half-written.
        for (UInt32 p = 0; p < a.pins; p++) {
            ioapicWrite(a, 0x10 + 2 * p, a.lo[p] | 0x10000);
            ioapicWrite(a, 0x11 + 2 * p, a.hi[p]);
            ioapicWrite(a, 0x10 + 2 * p, a.lo[p]);
        }
    }
}

static void mapIOAPICs(void)
{
    ACPI_TABLE_HEADER *hdr = NULL;
    if (ACPI_FAILURE(AcpiGetTable((char *)ACPI_SIG_MADT, 1, &hdr)) || !hdr) return;
    UInt8 *p = (UInt8 *)hdr + sizeof(ACPI_TABLE_MADT), *end = (UInt8 *)hdr + hdr->Length;
    while (p + sizeof(ACPI_SUBTABLE_HEADER) <= end && s_ioapicCount < kMaxIOAPIC) {
        ACPI_SUBTABLE_HEADER *sh = (ACPI_SUBTABLE_HEADER *)p;
        if (sh->Length < sizeof(ACPI_SUBTABLE_HEADER) || p + sh->Length > end) break;
        if (sh->Type == ACPI_MADT_TYPE_IO_APIC) {
            ACPI_MADT_IO_APIC *io = (ACPI_MADT_IO_APIC *)p;
            IOMemoryDescriptor *md = IOMemoryDescriptor::withPhysicalAddress(io->Address, 0x20, kIODirectionInOut);
            IOMemoryMap *m = md ? md->map(kIOMapInhibitCache) : NULL;
            if (md) md->release();
            if (m) {
                IOAPICSave &a = s_ioapic[s_ioapicCount];
                a.map = m;
                a.base = (volatile UInt32 *)m->getVirtualAddress();
                UInt32 pins = ((ioapicRead(a, 1) >> 16) & 0xff) + 1;
                a.pins = pins > kMaxPins ? kMaxPins : pins;
                IOLog("ACPI S3: I/O APIC %u at 0x%x, %u pins saved across sleep\n", io->Id, io->Address, a.pins);
                s_ioapicCount++;
            }
        }
        p += sh->Length;
    }
}

// ---------------------------------------------------------------- CMOS alarm (test wake)
static UInt8 cmosRead(UInt8 r) { outb(0x70, r); return inb(0x71); }
static void cmosWrite(UInt8 r, UInt8 v) { outb(0x70, r); outb(0x71, v); }

static void rtcAlarmArm(int secs)
{
    for (int i = 0; i < 10000 && (cmosRead(0x0A) & 0x80); i++) IODelay(10);   // wait out an update cycle
    UInt8 b = cmosRead(0x0B);
    UInt8 s = cmosRead(0x00);
    if (!(b & 0x04)) s = (UInt8)((s >> 4) * 10 + (s & 0x0f));                 // BCD -> binary
    UInt8 t = (UInt8)((s + secs) % 60);
    if (!(b & 0x04)) t = (UInt8)(((t / 10) << 4) | (t % 10));
    cmosWrite(0x01, t);        // alarm seconds
    cmosWrite(0x03, 0xC0);     // alarm minutes: any
    cmosWrite(0x05, 0xC0);     // alarm hours: any
    (void)cmosRead(0x0C);      // clear pending flags
    cmosWrite(0x0B, (UInt8)(b | 0x20));   // AIE
    AcpiClearEvent(ACPI_EVENT_RTC);
    AcpiEnableEvent(ACPI_EVENT_RTC, 0);
}

static void rtcAlarmDisarm(void)
{
    cmosWrite(0x0B, (UInt8)(cmosRead(0x0B) & ~0x20));
    (void)cmosRead(0x0C);
    AcpiDisableEvent(ACPI_EVENT_RTC, 0);
    AcpiClearEvent(ACPI_EVENT_RTC);
}

// ---------------------------------------------------------------- the sleep itself
// Runs on the boot CPU with interrupts off, everything else quiesced (acpi_hibernate -> here).
static void s3Enter(void *)
{
    ioapicSave();
    if (s_rtcwake > 0 && s_rtcwake < 60) rtcAlarmArm(s_rtcwake);
    __asm__ volatile("wbinvd" ::: "memory");   // ACPI_FLUSH_CPU_CACHE is empty in this ACPICA build
    AcpiEnterSleepState(ACPI_STATE_S3);
    s_state = kS3EnterReturned;                  // only reached when the chipset did not power down
}

// Boot CPU haltCPU. Returns true when it handled the sleep (S3 attempted), false to keep the old behaviour.
bool A2XS3SleepBootCPU(void)
{
    s_intsAtHalt = ml_get_interrupts_enabled() ? 1 : 0;
    if (!s_armed) return false;
    s_armed = false;
    boolean_t ints = ml_set_interrupts_enabled(FALSE);
    // The waking vector shares the real-mode page the kernel starts the other processors from (slave_pstart);
    // it may only be installed now, with them parked, and the kernel puts slave_pstart back on the way out.
    // Installing it at driver start made every processor started afterwards boot into the wake stub (12-03 panic).
    s_wakeVector = acpi_install_wake_handler();
    if (!s_wakeVector || ACPI_FAILURE(AcpiSetFirmwareWakingVector((ACPI_PHYSICAL_ADDRESS)s_wakeVector, 0))) {
        s_state = kS3PrepFailed;
        ml_set_interrupts_enabled(ints);
        return false;
    }
    s_state = kS3Prepared;
    acpi_sleep_kernel(s3Enter, NULL);
    if (s_state != kS3EnterReturned) s_state = kS3Resumed;
    ioapicRestore();
    outb(0x21, 0xff); outb(0xa1, 0xff);         // 8259s stay masked; the firmware may hand them back open
    rtcAlarmDisarm();
    AcpiLeaveSleepStatePrep(ACPI_STATE_S3);
    ml_set_interrupts_enabled(ints);
    return true;
}

// Thread context, interrupts on: _PTS and the waking vector before, _WAK after.
static IOReturn s3Interest(void *, void *, UInt32 messageType, IOService *, void *arg, vm_size_t)
{
    if (messageType == kIOMessageSystemWillSleep) {
        s_armed = false;
        if (s_enable == 1) {
            ACPI_STATUS p = AcpiEnterSleepStatePrep(ACPI_STATE_S3);
            s_armed = ACPI_SUCCESS(p);
            s_state = s_armed ? kS3Prepared : kS3PrepFailed;
            IOLog("ACPI S3: prepare %s\n", AcpiFormatException(p));
        }
    } else if (messageType == kIOMessageSystemWillPowerOn || messageType == kIOMessageSystemHasPoweredOn) {
        if (s_state == kS3Resumed || s_state == kS3EnterReturned || (s_state == kS3Prepared && !s_armed) || s_state == kS3PrepFailed) {
            ACPI_STATUS w = AcpiLeaveSleepState(ACPI_STATE_S3);
            IOLog("ACPI S3: wake %s, state %d\n", AcpiFormatException(w), s_state);
            if (s_state == kS3Resumed) { s_state = kS3Woke; s_cycles++; }
            else s_state = kS3Never;
        }
        s_armed = false;
    }
    // Kernel priority clients answer by returning: returnValue stays 0 = no delay asked (pmTellClientWithResponse).
    return kIOReturnSuccess;
}

void A2XS3Start(void)
{
    sysctl_register_oid(&sysctl__debug_a2x_s3);
    sysctl_register_oid(&sysctl__debug_a2x_s3_rtcwake);
    sysctl_register_oid(&sysctl__debug_a2x_s3_state);
    sysctl_register_oid(&sysctl__debug_a2x_s3_cycles);
    sysctl_register_oid(&sysctl__debug_a2x_s3_ints);
    UInt8 a, b;
    if (ACPI_FAILURE(AcpiGetSleepTypeData(ACPI_STATE_S3, &a, &b))) { IOLog("ACPI S3: no \\_S3 package, S3 unavailable\n"); return; }
    mapIOAPICs();
    s_notifier = registerPrioritySleepWakeInterest(s3Interest, NULL, NULL);
    IOLog("ACPI S3: _S3 %u/%u, %s (off until sysctl debug.a2x_s3=1)\n", a, b, s_notifier ? "sleep notices registered" : "NO sleep notices");
}
