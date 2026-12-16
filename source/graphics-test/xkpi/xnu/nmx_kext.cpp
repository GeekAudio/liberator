/*
 * The kext: one IOService per AMD or Intel GPU it is allowed to drive (amdgpu and i915 share one DRM core and one
 * port layer here). Compiled with Apple's headers only; everything else is reached through nmx_port.h.
 *
 * Opt-in only, per vendor. The service matches every AMD and Intel display-class device but declines in probe()
 * unless the user asked for that vendor: boot argument nmxamd=1 / nmxintel=1, or the device property
 * "nullmoth-gpu" (set through the bootloader's DeviceProperties). Without that, the device keeps whatever driver macOS
 * gives it. Taking a GPU that is lighting the boot display resets its display engine, so the opt-in is per user,
 * never a default.
 *
 * The port (the FreeBSD/Linux layer and the AMD driver) starts with the first device and stops when the kext
 * unloads; unloading is refused while any process still has a GPU device node open.
 */
#include <libkern/version.h>
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOUserClient.h>
#include <kern/clock.h>
#include <IOKit/IONVRAM.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSData.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <kern/thread.h>
#include <kern/thread_call.h>
#include <kern/task.h>          /* kernel_task: the display parameter handler's own requests */
#include <sys/kauth.h>
#include "nmx_port.h"
#include "nmx_wake_policy.h"
#include "nmx_freq_floor.h"
#include "nmx_xnu.h"
#include "nmx_intel_route.h"

#define AMD_VENDOR 0x1002
#define INTEL_VENDOR 0x8086

/* i915's own switch for leaving the display engine untouched (override/i915/i915_module.c) */
extern "C" void nmx_i915_keep_display_off(void);

/* Meteor/Arrow Lake to xe instead of i915 (nmx_intel_route.h): the boot argument nmxintelxe, read once */
static int nmx_intel_xe_takes_mtl(void)
{
    static int v = -1;
    if (v < 0) {
        int b = 0;
        v = (PE_parse_boot_argn("nmxintelxe", &b, sizeof(b)) && b != 0) ? 1 : 0;
    }
    return v;
}
/* safe attach for AMD (override/amd/nmx_amdgpu_safe_glue.c): the policy for the next attach, the end of the attach
   (stops its watchdog), and the hook that receives the one line naming the step that failed */
extern "C" void nmx_amdgpu_safe_set_policy(int console, int level, int allow_native, int registry_device);
extern "C" void nmx_amdgpu_safe_attach_end(int ok);
extern "C" void nmx_amdgpu_set_hang_policy(unsigned hang_ms, int force_recovery);
extern "C" void (*nmx_amdgpu_stage_hook)(const char *line);
/* the AMD IDs Apple's own drivers match on macOS 26 (override/amd/nmx_amdgpu_safe.c) */
extern "C" bool nmx_amd_apple_native(uint16_t device);

/* which Intel integrated GPUs macOS drives itself (override/src/nmx_intel_native.c); the owner values are
   the actions are those of nmx_intel_probe_action in nmx_intel_native.h */
extern "C" int nmx_intel_probe_action(uint16_t config_id, uint16_t registry_id, int force_native);
enum { INTEL_TAKE = 0, INTEL_LEAVE = 1, INTEL_TAKE_SPOOFED = 2 };

/* the display bridge (nmx_fb.cpp) */
IOService *nmx_fb_publish(IOService *gpu, void *dev);
void nmx_fb_unpublish(IOService *fb, IOService *gpu, void *dev);

class NMXGPU : public IOService {
    OSDeclareDefaultStructors(NMXGPU)
    void *dev_;
    IOService *fb_;
    IOPCIDevice *pci_;
    volatile int attach_;   /* 0 = attach pending on its thread, 1 = attached, -1 = not attached */
    /* dev_ and attach_ are read by requests from user space (setProperties) and by power changes while stop() frees the
       device. devLock_ is held by setPowerState for the whole transition, by a sensor read for the whole read, and by
       stop() while it clears dev_ and attach_ before the device is detached, so none of them can overlap another. */
    IOLock *devLock_;
    nmx_sensors sens_;          /* the last reading, handed out again for a second */
    uint64_t sensAt_;           /* when it was taken (ns since boot), 0 = never */
    bool pm_;
    bool suspended_;        /* this driver put the device to sleep; only then does a power-on mean resume */
    uint16_t vendor_;       /* the vendor id this driver attached to, for the wake check */
    bool wakeChecks() {     /* nmxamd_wake=1: check the device before resuming it */
        static int on = -1;
        if (on < 0) { int v = 0; on = (PE_parse_boot_argn("nmxamd_wake", &v, sizeof(v)) && v) ? 1 : 0; }
        return on == 1;
    }
    /* nmxintel_floor=<percent>: frames reported late raise the integrated GPU's minimum clock (nmx_freq_floor.h) */
    uint32_t floorPct_;
    nmx_floor floor_;
    thread_call_t floorCall_;
    bool floorStopping_;    /* set under devLock_ by stop(): from then on nothing may arm floorCall_ (it is about to be freed) */
    static uint64_t nowMs() { uint64_t a, ns; clock_get_uptime(&a); absolutetime_to_nanoseconds(a, &ns); return ns / 1000000ull; }
    void floorApply(nmx_floor_action a) {        /* devLock_ held */
        if (a == NMX_FLOOR_NONE || dev_ == nullptr || suspended_) return;
        int err = nmx_fb_gpu_floor(dev_, a == NMX_FLOOR_RAISE, floorPct_);
        IOLog("NullMoth GPU: minimum clock %s (%d)\n", a == NMX_FLOOR_RAISE ? "raised for late frames" : "put back", err);
    }
    /* devLock_ held: arms only while the service runs; stop() flips floorStopping_ and takes floorCall_ away under the same lock */
    void floorArm() {
        if (floorStopping_ || floorCall_ == nullptr || dev_ == nullptr) return;
        uint64_t d; clock_interval_to_deadline(250, kMillisecondScale, &d); thread_call_enter_delayed(floorCall_, d);
    }
    static void floorTick(thread_call_param_t p0, thread_call_param_t) {
        NMXGPU *me = (NMXGPU *)p0;
        IOLockLock(me->devLock_);
        if (!me->floorStopping_ && me->dev_ != nullptr) {
            me->floorApply(nmx_floor_tick(&me->floor_, nowMs()));
            if (me->floor_.raised) me->floorArm();
        }
        IOLockUnlock(me->devLock_);
    }
    uint32_t bl_max_;       /* the period, which is also the largest duty the panel accepts; 0 until asked */
    bool backlightRead(uint32_t *period, uint32_t *level);
    bool backlightWrite(uint32_t level, uint32_t *became);
    static void attachThread(void *arg, wait_result_t);
    void attachNow();
public:
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    IOReturn setPowerState(unsigned long state, IOService *device) override;
    void systemWillShutdown(IOOptionBits spec) override;
    IOReturn setProperties(OSObject *props) override;
};
OSDefineMetaClassAndStructors(NMXGPU, IOService)

static IOLock *g_lock;
/*
 * One attach at a time. Each GPU attaches on its own thread, and at boot those threads wake on the same firmware-folder
 * poll. Safe attach keeps one policy (console, level), one watchdog and one NVRAM stage line per attach; two AMD GPUs
 * attaching together would swap console decisions (a reset or a display start on the console GPU) and stop each
 * other's watchdog. The NVRAM marker and error lines are per attach too.
 */
static IOLock *g_attach_lock;
static bool g_started;
static int g_devices;

static bool opted_in(IOPCIDevice *pci, uint16_t vendor)
{
    int v = 0;
    /* the boot picker's "Start once without NVIDIA driver" entry (-nvoff) parks every NullMoth GPU driver for that start */
    if (PE_parse_boot_argn("-nvoff", &v, sizeof(v)))
        return false;
    if (PE_parse_boot_argn(vendor == AMD_VENDOR ? "nmxamd" : "nmxintel", &v, sizeof(v)) && v != 0)
        return true;
#ifdef NMX_TESTBED_D300_GFX1
    /* Test bed build only (a 2013 Mac Pro): the slot-1 D300 (1002:6810, subsystem 106b:012b), which shows no display.
     * That Mac has no bootloader for DeviceProperties and its kernel flags do not come from NVRAM, so this build opts
     * that one device in itself; the slot-2 D300 (subsystem 106b:012a) keeps Apple's driver and the screen. */
    if (vendor == AMD_VENDOR && pci->configRead16(kIOPCIConfigDeviceID) == 0x6810 &&
        pci->configRead16(kIOPCIConfigSubSystemVendorID) == 0x106b && pci->configRead16(kIOPCIConfigSubSystemID) == 0x012b)
        return true;
#endif
    OSObject *p = pci->getProperty("nullmoth-gpu");
    if (OSBoolean *b = OSDynamicCast(OSBoolean, p))
        return b->isTrue();
    if (OSData *d = OSDynamicCast(OSData, p))
        return d->getLength() > 0 && ((const uint8_t *)d->getBytesNoCopy())[0] != 0;
    return false;
}

/*
 * How far the user asked this driver to go with a GPU: 1 (the default) claims the device and hands its outputs
 * to macOS; 2 claims it for rendering and leaves the screen with the firmware. On a laptop whose panel the
 * firmware lit, handing the outputs over is the step that can end in a black screen, and the device is still
 * worth claiming without it.
 */
static int nmx_opt_level(uint16_t vendor)
{
    int v = 0;
    if (PE_parse_boot_argn(vendor == AMD_VENDOR ? "nmxamd" : "nmxintel", &v, sizeof(v)) && v > 0)
        return v;
#ifdef NMX_TESTBED_D300_GFX1
    return 2;   /* test bed: rendering only, the outputs stay with the firmware */
#endif
    return 1;
}

/* the device-id the registry shows: what Apple's IOPCIMatch compares, and what OpenCore/WhateverGreen spoof */
static uint16_t registry_device_id(IOPCIDevice *pci)
{
    OSData *d = OSDynamicCast(OSData, pci->getProperty("device-id"));
    if (d == nullptr || d->getLength() < 2)
        return 0;
    const uint8_t *b = (const uint8_t *)d->getBytesNoCopy();
    return (uint16_t)(b[0] | (b[1] << 8));
}

IOService *NMXGPU::probe(IOService *provider, SInt32 *score)
{
    /* the 2.x line supports macOS 15 (Darwin 24) and macOS 26 (Darwin 25) only; no boot-arg overrides it */
    if (version_major != 24 && version_major != 25)
        return nullptr;
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    uint16_t vendor = pci ? pci->configRead16(kIOPCIConfigVendorID) : 0;
    if (vendor != AMD_VENDOR && vendor != INTEL_VENDOR)
        return nullptr;
    if (!opted_in(pci, vendor))
        return nullptr;     /* not asked for: leave the device to macOS */
    /*
     * A Polaris, Vega, Navi 1x or the Navi 21/23 parts Apple ships drivers for are left to Apple's driver even when
     * the AMD lane is turned on: Metal, display and power management already work there, and two drivers on one
     * device is how a working card stops working. nmxamd_native=1 overrides it, for testing on such a card.
     */
    if (vendor == AMD_VENDOR && (nmx_amd_apple_native(pci->configRead16(kIOPCIConfigDeviceID)) ||
                                 nmx_amd_apple_native(registry_device_id(pci)))) {
        int v = 0;
        if (!PE_parse_boot_argn("nmxamd_native", &v, sizeof(v)) || v == 0) {
            IOLog("NullMoth GPU: %04x:%04x is driven by Apple's own AMD driver; left to it\n", AMD_VENDOR,
                  pci->configRead16(kIOPCIConfigDeviceID));
            return nullptr;
        }
    }
    /*
     * The same for Intel: Apple drives Kaby Lake, Coffee Lake, Comet Lake and Ice Lake graphics (display, Metal, power),
     * so NMXGPU leaves those alone unless nmxintel_native=1. A Tiger Lake or newer GPU that the bootloader shows as one
     * of them is not left to Apple: its accelerator has no SKU for the silicon and panics ("Failed to map Device ID to
     * GPU SKU"), so the driver that can run takes it, and the log says how to stop Apple's from also matching.
     */
    if (vendor == INTEL_VENDOR) {
        uint16_t cfg = pci->configRead16(kIOPCIConfigDeviceID);
        uint16_t reg = registry_device_id(pci);
        int v = 0;
        int force = PE_parse_boot_argn("nmxintel_native", &v, sizeof(v)) && v != 0;
        int action = nmx_intel_probe_action(cfg, reg, force);
        if (action == INTEL_LEAVE) {
            IOLog("NullMoth GPU: %04x:%04x is driven by Apple's own Intel driver; left to it\n", INTEL_VENDOR, cfg);
            return nullptr;
        }
        if (action == INTEL_TAKE_SPOOFED)
            IOLog("NullMoth GPU: %04x:%04x is shown to macOS as %04x, an id Apple's Intel driver matches; that driver "
                  "has no SKU for this GPU and panics. Remove the device-id override for this GPU.\n",
                  INTEL_VENDOR, cfg, reg);
    }
    return IOService::probe(provider, score);
}

bool NMXGPU::start(IOService *provider)
{
    if (version_major != 24 && version_major != 25)
        return false;
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    if (pci == nullptr || g_lock == nullptr || !IOService::start(provider))
        return false;
    IOLockLock(g_lock);
    if (!g_started) {
        int err = nmx_port_start();
        if (err) {
            IOLockUnlock(g_lock);
            IOLog("NullMoth GPU: the driver layer did not start (%d)\n", err);
            IOService::stop(provider);
            return false;
        }
        g_started = true;
    }
    g_devices++;
    IOLockUnlock(g_lock);

    /*
     * amdgpu, i915 and xe load firmware while they attach. During boot matching that read would come before the root and
     * Data volumes are mounted, and mounting waits for matching to settle: the Mac would stop at the logo (seen with the
     * NPU kext on the same layer). The attach runs on its own thread once the firmware folder exists; the firmware
     * framebuffer keeps the screen until then.
     */
    pci_ = pci;
    vendor_ = pci->configRead16(kIOPCIConfigVendorID);
    devLock_ = IOLockAlloc();
    if (devLock_ == nullptr) {
        IOService::stop(provider);
        return false;
    }
    sensAt_ = 0;
    dev_ = nullptr;
    fb_ = nullptr;
    pm_ = false;
    suspended_ = false;
    floorPct_ = 0; floorCall_ = nullptr; floorStopping_ = false; bzero(&floor_, sizeof(floor_));
    {
        uint32_t pct = 0;
        if (vendor_ == INTEL_VENDOR && PE_parse_boot_argn("nmxintel_floor", &pct, sizeof(pct)) && pct > 0)
            floorPct_ = pct > 100 ? 100 : pct;
        if (floorPct_) floorCall_ = thread_call_allocate(&NMXGPU::floorTick, this);
        if (floorPct_ && floorCall_) setProperty("nullmoth-floor-percent", (unsigned long long)floorPct_, 32);   /* the plugin reports late frames only when it sees this */
    }
    attach_ = 0;
    retain();
    thread_t t = THREAD_NULL;
    if (kernel_thread_start(&NMXGPU::attachThread, this, &t) != KERN_SUCCESS) {
        IOLog("NullMoth GPU: could not start the attach thread\n");
        attach_ = -1;
        release();
        return true;
    }
    thread_deallocate(t);
    return true;
}

void NMXGPU::attachThread(void *arg, wait_result_t)
{
    NMXGPU *self = (NMXGPU *)arg;
    self->attachNow();
    self->release();
}

/*
 * Boot guard, as in NMXNPU: the NPU kext on this layer once panicked 7 s into every start until its boot argument was
 * removed from Linux. The attach, the modeset and the hand-over to macOS run between setting an NVRAM marker
 * and clearing it; a start that finds the marker still set follows an attach that never returned (a panic or a hang),
 * so this GPU stays with macOS and the driver says so. Turning the test driver off and on in the app clears it.
 */
static const char *const kAttachMarker = "nullmoth-gpu-attaching";

static IODTNVRAM *nmx_nvram()
{
    IORegistryEntry *e = IORegistryEntry::fromPath("/options", gIODTPlane);
    IODTNVRAM *n = OSDynamicCast(IODTNVRAM, e);
    if (n == nullptr && e != nullptr)
        e->release();
    return n;
}

static bool nmx_marker_set()
{
    IODTNVRAM *n = nmx_nvram();
    if (n == nullptr)
        return false;
    OSObject *v = n->copyProperty(kAttachMarker);
    bool set = v != nullptr;
    if (v)
        v->release();
    n->release();
    return set;
}

static void nmx_marker_write(bool on)
{
    IODTNVRAM *n = nmx_nvram();
    if (n == nullptr) {
        IOLog("NullMoth GPU: no NVRAM; the boot guard is off\n");
        return;
    }
    const OSSymbol *k = OSSymbol::withCString(kAttachMarker);
    if (k != nullptr) {
        if (on) {
            OSData *d = OSData::withBytes("1", 1);
            if (d == nullptr || !n->setProperty(k, d))
                IOLog("NullMoth GPU: could not set the boot guard\n");
            if (d)
                d->release();
        } else {
            n->removeProperty(k);
        }
        k->release();
    }
    n->sync();
    n->release();
}

/*
 * The attach's error lines, kept in NVRAM. A panic or a hang during the attach loses the log, and with it the reason
 * (seen on an RX 9060 XT: five attaches, each log ending at "register mmio size", the error itself never written).
 * The print hook (nmx_misc.c) sees every line; lines from the attach thread that read as errors are appended here,
 * the first three only (the first error is usually the cause, the rest its consequences). The hook may run with a
 * spinlock held, so it only appends and schedules; a thread call writes NVRAM. The next start logs what it finds.
 */
extern "C" void (*nmx_print_hook)(const char *line);
static const char *const kLastErrors = "nullmoth-gpu-errors";
static thread_t g_attach_thread;
static char g_errors[240];
static volatile int g_error_lines;
static thread_call_t g_errors_call;
static volatile int g_errors_writing;

static bool nmx_contains_ci(const char *s, const char *word)
{
    for (; *s; s++) {
        size_t i = 0;
        while (word[i] && s[i] && (s[i] | 0x20) == word[i])
            i++;
        if (word[i] == 0)
            return true;
    }
    return false;
}

static bool nmx_line_is_error(const char *s)
{
    static const char *const words[] = { "fail", "error", "timeout", "timed out", "not supported", "unsupported",
                                         "unable", "invalid", "cannot", "can't" };
    for (const char *w : words)
        if (nmx_contains_ci(s, w))
            return true;
    return false;
}

static void nmx_errors_write(thread_call_param_t, thread_call_param_t)
{
    g_errors_writing = 1;
    IODTNVRAM *n = nmx_nvram();
    if (n == nullptr) {
        g_errors_writing = 0;
        return;
    }
    const OSSymbol *k = OSSymbol::withCString(kLastErrors);
    OSData *d = OSData::withBytes(g_errors, (unsigned)strnlen(g_errors, sizeof(g_errors)));
    if (k != nullptr && d != nullptr)
        n->setProperty(k, d);
    if (d)
        d->release();
    if (k)
        k->release();
    n->sync();
    n->release();
    g_errors_writing = 0;
}

/*
 * The waiting form of cancel is not exported to kexts, and the kernel collection build refuses any driver that
 * binds it. Cancelling removes a call that has not started; one already running is waited out on its own flag.
 * The wait is bounded, so a wedged callback delays the attach by a second instead of holding it forever. Without
 * this wait an NVRAM write could land after the errors were cleared and the next start would read a stale reason.
 */
static void nmx_errors_settle(void)
{
    if (g_errors_call == nullptr)
        return;
    thread_call_cancel(g_errors_call);
    for (int i = 0; g_errors_writing && i < 200; i++)
        IOSleep(5);
}

static void nmx_attach_print(const char *line)
{
    if (current_thread() != g_attach_thread || g_error_lines >= 3 || !nmx_line_is_error(line))
        return;
    size_t used = strnlen(g_errors, sizeof(g_errors));
    snprintf(g_errors + used, sizeof(g_errors) - used, "%s%s", used ? " | " : "", line);
    for (size_t i = strnlen(g_errors, sizeof(g_errors)); i > 0 && (g_errors[i - 1] == '\n' || g_errors[i - 1] == ' '); i--)
        g_errors[i - 1] = 0;
    g_error_lines++;
    thread_call_enter(g_errors_call);
}

static void nmx_errors_arm(bool on)
{
    if (on) {
        if (g_errors_call == nullptr)
            g_errors_call = thread_call_allocate(nmx_errors_write, nullptr);
        if (g_errors_call == nullptr)
            return;
        g_errors[0] = 0;
        g_error_lines = 0;
        g_attach_thread = current_thread();
        nmx_print_hook = nmx_attach_print;
    } else {
        nmx_print_hook = nullptr;
        g_attach_thread = THREAD_NULL;
        /* a pending write still runs and leaves the errors of a failed attach for the next start to report */
    }
}

/*
 * The step a safe attach stopped at (AMD RDNA 4: "nmxgpu stage=psp step=hw_init result=timeout boot=cold reg=...").
 * One line, the first failure only, written to NVRAM so that a hang or a panic after it still leaves the reason for
 * the next start. The hook can run on the attach thread or the watchdog's work thread; a thread call writes NVRAM.
 */
static const char *const kLastStage = "nullmoth-gpu-stage";
static char g_stage[192];
static thread_call_t g_stage_call;

static void nmx_stage_write(thread_call_param_t, thread_call_param_t)
{
    IODTNVRAM *n = nmx_nvram();
    if (n == nullptr)
        return;
    const OSSymbol *k = OSSymbol::withCString(kLastStage);
    OSData *d = OSData::withBytes(g_stage, (unsigned)strnlen(g_stage, sizeof(g_stage)));
    if (k != nullptr && d != nullptr)
        n->setProperty(k, d);
    if (d)
        d->release();
    if (k)
        k->release();
    n->sync();
    n->release();
}

static void nmx_stage_hook(const char *line)
{
    if (g_stage_call == nullptr || g_stage[0] != 0)
        return;     /* the first failure is the cause */
    strlcpy(g_stage, line, sizeof(g_stage));
    thread_call_enter(g_stage_call);
}

static void nmx_stage_arm(void)
{
    if (g_stage_call == nullptr)
        g_stage_call = thread_call_allocate(nmx_stage_write, nullptr);
    g_stage[0] = 0;
    nmx_amdgpu_stage_hook = g_stage_call ? nmx_stage_hook : nullptr;
}

/* the step the last attach stopped at, if it left one; logged, published, and removed */
static void nmx_stage_report_clear(IOService *svc)
{
    IODTNVRAM *n = nmx_nvram();
    if (n == nullptr)
        return;
    OSObject *v = n->copyProperty(kLastStage);
    OSData *d = OSDynamicCast(OSData, v);
    if (d != nullptr && d->getLength() > 0) {
        char buf[sizeof(g_stage) + 1] = {};
        memcpy(buf, d->getBytesNoCopy(), d->getLength() < sizeof(g_stage) ? d->getLength() : sizeof(g_stage));
        IOLog("NullMoth GPU: the last attach stopped at: %s\n", buf);
        svc->setProperty("nullmoth-gpu-stage", buf);
    }
    if (v != nullptr) {
        v->release();
        const OSSymbol *k = OSSymbol::withCString(kLastStage);
        if (k) {
            n->removeProperty(k);
            k->release();
        }
        n->sync();
    }
    n->release();
}

/* the errors a previous attach left; logged and published so Send logs carries them */
static void nmx_errors_report(IOService *svc)
{
    IODTNVRAM *n = nmx_nvram();
    if (n == nullptr)
        return;
    OSObject *v = n->copyProperty(kLastErrors);
    OSData *d = OSDynamicCast(OSData, v);
    if (d != nullptr && d->getLength() > 0) {
        char buf[sizeof(g_errors) + 1] = {};
        memcpy(buf, d->getBytesNoCopy(), d->getLength() < sizeof(g_errors) ? d->getLength() : sizeof(g_errors));
        IOLog("NullMoth GPU: errors of the last attach: %s\n", buf);
        svc->setProperty("nullmoth-gpu-errors", buf);
    }
    if (v)
        v->release();
    n->release();
}

static void nmx_errors_clear()
{
    IODTNVRAM *n = nmx_nvram();
    if (n == nullptr)
        return;
    OSObject *v = n->copyProperty(kLastErrors);
    if (v != nullptr) {
        v->release();
        const OSSymbol *k = OSSymbol::withCString(kLastErrors);
        if (k) {
            n->removeProperty(k);
            k->release();
        }
        n->sync();
    }
    n->release();
}

/*
 * The framebuffer the Mac booted on stays in use by the boot display (and by the verbose console) until this driver
 * lights the outputs itself. When it lies in this GPU's video memory the driver must allocate around it, so it is
 * recorded for the port before the attach, and logged either way so an upload shows where it is. On an RX 9060 XT
 * the first allocations (the GART table, the PSP's command and fence buffers) went to video memory offset 0, under
 * the console; the text drawn there overwrote them and the PSP's firmware loads failed with page faults.
 */
/*
 * True when the screen in front of the user right now is being drawn through this GPU's own memory window.
 * Publishing our outputs in that case resets the display engine the firmware is scanning out of, which is the
 * one step that can leave a laptop dark; the caller keeps the console where it is unless asked otherwise.
 */
/* ---- the panel's brightness ------------------------------------------------------------------------------------ */
/* Two controllers, 0x100 apart; controller 0 is the built-in panel. CTL holds the enable bit, FREQ the period
   (and so the maximum duty), DUTY the current level. Setting DUTY does not disturb the display engine. */
#define NMX_BLC_CTL(c)    (0xC8250u + (c) * 0x100u)
#define NMX_BLC_FREQ(c)   (0xC8254u + (c) * 0x100u)
#define NMX_BLC_DUTY(c)   (0xC8258u + (c) * 0x100u)
#define NMX_BLC_ENABLE    (1u << 31)
/* The panel is never driven all the way to zero: a duty of 0 is an unlit screen that looks exactly like a dead
   machine, and a single bad value from anywhere would cost the user their display. One twentieth of the period is
   the floor, which is dim and still visible. */
#define NMX_BLC_FLOOR(max) ((max) / 20u + 1u)

static inline uint32_t nmx_reg_read(void *base, uint32_t off)
{
    return *(volatile uint32_t *)((uintptr_t)base + off);
}

static inline void nmx_reg_write(void *base, uint32_t off, uint32_t v)
{
    *(volatile uint32_t *)((uintptr_t)base + off) = v;
}

static bool nmx_console_on_this_gpu(IOPCIDevice *pci, int *windows_read)
{
    if (windows_read != nullptr)
        *windows_read = 0;
    PE_Video v;
    bzero(&v, sizeof(v));
    if (IOService::getPlatform()->getConsoleInfo(&v) != kIOReturnSuccess || v.v_baseAddr == 0 ||
        v.v_rowBytes == 0 || v.v_height == 0)
        return false;
    /*
     * Every memory window the device exposes, not just the first: BAR0 on an Intel GPU is the register window
     * and the framebuffer the firmware scans out sits in the graphics aperture. Testing BAR0 alone reported a
     * live console as "not mine", the outputs were handed over anyway, and the laptop's panel went dark.
     */
    static const uint8_t offsets[] = { 0x10, 0x18, 0x20, 0x24 };
    int read = 0;
    for (unsigned i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
        uint64_t bar = 0, len = 0;
        int io = 0;
        if (!nmx_xnu_pci_bar_info(pci, offsets[i], &bar, &len, &io) || len == 0) {
            IOLog("NullMoth GPU: window at register 0x%02x could not be read\n", offsets[i]);
            continue;
        }
        if (io) {
            IOLog("NullMoth GPU: window at register 0x%02x is an I/O window, not memory\n", offsets[i]);
            continue;
        }
        read++;
        if (v.v_baseAddr >= bar && v.v_baseAddr < bar + len) {
            IOLog("NullMoth GPU: the console at 0x%llx is inside this GPU's window at 0x%llx (+0x%llx)\n",
                  (uint64_t)v.v_baseAddr, bar, len);
            if (windows_read != nullptr)
                *windows_read = read;
            return true;
        }
        IOLog("NullMoth GPU: the console at 0x%llx is outside this GPU's window at 0x%llx (+0x%llx)\n",
              (uint64_t)v.v_baseAddr, bar, len);
    }
    if (windows_read != nullptr)
        *windows_read = read;
    return false;
}

static void note_boot_framebuffer(IOPCIDevice *pci)
{
    PE_Video v;
    bzero(&v, sizeof(v));
    if (IOService::getPlatform()->getConsoleInfo(&v) != kIOReturnSuccess || v.v_baseAddr == 0 || v.v_rowBytes == 0 || v.v_height == 0) {
        IOLog("NullMoth GPU: no boot framebuffer is known to the platform\n");
        return;
    }
    uint64_t phys = v.v_baseAddr, size = (uint64_t)v.v_rowBytes * v.v_height;
    uint64_t bar = 0, len = 0;
    int io = 0;
    nmx_boot_fb_note(phys, size);
    if (nmx_xnu_pci_bar_info(pci, 0x10, &bar, &len, &io) && !io && phys >= bar && phys < bar + len)
        IOLog("NullMoth GPU: boot framebuffer phys 0x%llx rowbytes %lu height %lu = VRAM offset 0x%llx-0x%llx\n",
              phys, v.v_rowBytes, v.v_height, phys - bar, phys - bar + size);
    else
        IOLog("NullMoth GPU: boot framebuffer phys 0x%llx rowbytes %lu height %lu: not on this GPU (BAR0 0x%llx, 0x%llx bytes)\n",
              phys, v.v_rowBytes, v.v_height, bar, len);
}

void NMXGPU::attachNow()
{
    int err = nmx_xnu_wait_firmware_root(300);
    if (err) {
        IOLog("NullMoth GPU: the firmware folder never appeared (%d); this GPU stays with macOS\n", err);
        attach_ = -1;
        return;
    }
    if (nmx_marker_set()) {
        IOLog("NullMoth GPU: the last attach of %04x:%04x never returned (the Mac stopped or restarted); this GPU stays "
              "with macOS. Send logs, then turn the test driver off and on to try again\n",
              pci_->configRead16(kIOPCIConfigVendorID), pci_->configRead16(kIOPCIConfigDeviceID));
        setProperty("nullmoth-gpu-state", "parked: the last attach never returned");
        nmx_errors_report(this);
        nmx_stage_report_clear(this);
        attach_ = -1;
        return;
    }
    /* a previous attach that failed cleanly left its reason; say it before it is cleared */
    nmx_errors_report(this);
    nmx_stage_report_clear(this);
    nmx_errors_clear();
    note_boot_framebuffer(pci_);
    bl_max_ = 0;        /* the panel's period is read the first time someone asks, never during matching */
    /*
     * Decide about the screen before the driver comes up, not after: i915's init resets the display engine the
     * firmware is scanning out of, so a console that has to stay where it is means bringing i915 up with its
     * display support switched off entirely. Level 3 is the deliberate handover and leaves it on.
     */
    int policy_console = 2, policy_level = 0;
    {
        const int level = nmx_opt_level(pci_->configRead16(kIOPCIConfigVendorID));
        int windows = 0;
        const bool console_here = nmx_console_on_this_gpu(pci_, &windows);
        /* safe attach: on this GPU (1), elsewhere (0), or unknown because no window was readable (2) */
        policy_console = console_here ? 1 : (windows == 0 ? 2 : 0);
        policy_level = level;
        /*
         * i915's display init resets the display engine the firmware is scanning out of and drives the panel's
         * power sequencing, so it stays switched off for every level below the deliberate handover - whatever the
         * console check was able to see. Keying this on the check left a laptop without its screen: the probe-time call
         * reported "not on this GPU" while the same check after the claim found the console in this device's own
         * 256 MB window, and by then i915 had already taken the panel down.
         */
        if (level < 3)
            nmx_i915_keep_display_off();
        /*
         * A window this driver could not read is not evidence that the console is somewhere else. If nothing could
         * be read, the honest answer is "I cannot tell", and the default is to leave a live console alone.
         */
        if (level < 2 && (console_here || windows == 0)) {
            if (console_here)
                IOLog("NullMoth GPU: the firmware is drawing the screen through this GPU, so the driver leaves this "
                      "GPU to macOS by default. Ask for level 2 (rendering) or 3 (take the screen) to claim it.\n");
            else
                IOLog("NullMoth GPU: none of this GPU's memory windows could be read, so whether it is drawing the "
                      "live console is unknown; the driver leaves it to macOS. Ask for level 2 or 3 to claim it.\n");
            setProperty("nullmoth-gpu-state", console_here
                            ? "left to macOS: it is drawing the live console"
                            : "left to macOS: could not tell whether it is drawing the live console");
            attach_ = -1;
            return;
        }
        if (level < 3)
            IOLog("NullMoth GPU: bringing the driver up for rendering with its display support off, so the screen "
                  "stays as it is\n");
    }
    IOLockLock(g_attach_lock);
    nmx_marker_write(true);
    nmx_errors_arm(true);
    nmx_stage_arm();
    {
        int native = 0;
        if (!PE_parse_boot_argn("nmxamd_native", &native, sizeof(native)))
            native = 0;
        nmx_amdgpu_safe_set_policy(policy_console, policy_level, native, registry_device_id(pci_));
        /* nmxamd_hang_ms=N: job timeouts of N ms instead of 10 s / 60 s; nmxamd_recover=1: recovery on for every ASIC */
        {
            uint32_t hang = 0; int recover = 0;
            if (!PE_parse_boot_argn("nmxamd_hang_ms", &hang, sizeof(hang))) hang = 0;
            if (!PE_parse_boot_argn("nmxamd_recover", &recover, sizeof(recover))) recover = 0;
            nmx_amdgpu_set_hang_policy(hang, recover);
        }
    }
    /*
     * xe on Meteor/Arrow Lake (nmxintelxe=1) or Lunar Lake below the deliberate handover: the same rule as i915 above.
     * xe comes up with its display code off, and the GGTT range the firmware's plane scans out of stays mapped
     * (override/xe/nmx_xe_bootfb.c), since with display off xe would otherwise point it at its scratch page.
     */
    const uint16_t nmx_dev = pci_->configRead16(kIOPCIConfigDeviceID);
    const bool xe_render_only = pci_->configRead16(kIOPCIConfigVendorID) == INTEL_VENDOR && policy_level < 3 &&
        (nmx_intel_is_lnl(nmx_dev) || (nmx_intel_is_mtl_arl(nmx_dev) && nmx_intel_xe_takes_mtl()));
    nmx_intel_xe_mtl = nmx_intel_xe_takes_mtl();     /* linux_pci_find offers Meteor/Arrow Lake by it */
    if (xe_render_only)
        nmx_xe_next_attach_render_only(1);
    dev_ = nmx_port_attach(pci_);
    if (xe_render_only)
        nmx_xe_next_attach_render_only(0);
    nmx_amdgpu_safe_attach_end(dev_ != nullptr);
    if (dev_ == nullptr) {
        nmx_errors_arm(false);
        nmx_marker_write(false);
        IOLockUnlock(g_attach_lock);
        IOLog("NullMoth GPU: no driver took %04x:%04x\n", pci_->configRead16(kIOPCIConfigVendorID),
              pci_->configRead16(kIOPCIConfigDeviceID));
        attach_ = -1;
        return;
    }

    static IOPMPowerState states[2] = {
        { kIOPMPowerStateVersion1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
        { kIOPMPowerStateVersion1, kIOPMPowerOn, kIOPMPowerOn, kIOPMPowerOn, 0, 0, 0, 0, 0, 0, 0, 0 },
    };
    PMinit();
    pci_->joinPMtree(this);
    registerPowerDriver(this, states, 2);
    pm_ = true;
    registerService();
    /* NMXAccel (the Metal accelerator for this GPU) starts only on a device this driver has claimed; it declined while
       the claim was pending, so matching on the device runs again now that it is set */
    pci_->setProperty("nmxgpu-claimed", kOSBooleanTrue);
    pci_->registerService();
    /* light the outputs and hand them to macOS; without it the device still renders, with no screen of its own */
    {
        const int level = nmx_opt_level(pci_->configRead16(kIOPCIConfigVendorID));
        const bool console_here = nmx_console_on_this_gpu(pci_, nullptr);
        if (level == 2 || (console_here && level < 3)) {
            fb_ = nullptr;
            if (console_here && level < 3)
                IOLog("NullMoth GPU: the firmware is drawing the screen through this GPU, so it keeps it; the device "
                      "is claimed for rendering only. Ask for level 3 to hand the outputs over.\n");
            else
                IOLog("NullMoth GPU: asked for rendering only; the firmware keeps the screen\n");
        } else {
            fb_ = nmx_fb_publish(this, dev_);
        }
    }
    nmx_errors_arm(false);
    nmx_errors_settle();
    nmx_errors_clear();
    nmx_marker_write(false);
    IOLockUnlock(g_attach_lock);
    IOLog("NullMoth GPU: driving %04x:%04x\n", pci_->configRead16(kIOPCIConfigVendorID),
          pci_->configRead16(kIOPCIConfigDeviceID));
    OSSynchronizeIO();
    attach_ = 1;
}

/*
 * Read the panel's period and current level, mapping the register window only for the moment it takes.
 *
 * Nothing here runs while the device is being matched: mapping this window during the display probe cost the
 * machine its display object, with the framebuffer and its mode otherwise intact. The window is borrowed and
 * given straight back.
 */
bool NMXGPU::backlightRead(uint32_t *period, uint32_t *level)
{
    if (pci_ == nullptr || pci_->configRead16(kIOPCIConfigVendorID) != 0x8086)
        return false;                           /* these registers are Intel's */
    uint64_t phys = 0, size = 0;
    void *handle = nullptr;
    void *base = nmx_xnu_pci_map_bar(pci_, 0x10, NMX_CACHE_UC, &phys, &size, &handle);
    if (base == nullptr)
        return false;
    if (size < NMX_BLC_DUTY(1) + 4) {
        ((IOMemoryMap *)handle)->release();
        return false;
    }
    const uint32_t ctl = nmx_reg_read(base, NMX_BLC_CTL(0));
    const uint32_t freq = nmx_reg_read(base, NMX_BLC_FREQ(0));
    const uint32_t duty = nmx_reg_read(base, NMX_BLC_DUTY(0));
    ((IOMemoryMap *)handle)->release();
    if (freq == 0 || (ctl & NMX_BLC_ENABLE) == 0)
        return false;                           /* this controller is not driving a panel */
    *period = freq;
    *level = duty;
    return true;
}

/* Set the level, clamped, and report what the register actually became. */
bool NMXGPU::backlightWrite(uint32_t level, uint32_t *became)
{
    uint32_t period = 0, now = 0;
    if (!backlightRead(&period, &now))
        return false;
    const uint32_t floor = NMX_BLC_FLOOR(period);
    if (level > period)
        level = period;
    if (level < floor)
        level = floor;
    uint64_t phys = 0, size = 0;
    void *handle = nullptr;
    void *base = nmx_xnu_pci_map_bar(pci_, 0x10, NMX_CACHE_UC, &phys, &size, &handle);
    if (base == nullptr)
        return false;
    nmx_reg_write(base, NMX_BLC_DUTY(0), level);
    *became = nmx_reg_read(base, NMX_BLC_DUTY(0));
    ((IOMemoryMap *)handle)->release();
    return true;
}

/*
 * Who may set the panel's brightness: the kernel itself (IODisplay's parameter handler, nmx_fb.cpp), an administrator,
 * the window server's account (88: IODisplay parameter changes it forwards run on its threads), or a process of the
 * user at the console (the app, the brightness keys in that user's session). Any other process -
 * another account over ssh, a daemon of another user - could otherwise dim or flash the console user's screen.
 */
static bool nmx_brightness_caller_ok(void)
{
    task_t t = current_task();
    if (t == kernel_task || kauth_getuid() == 88)
        return true;
    return IOUserClient::clientHasPrivilege(t, kIOClientPrivilegeAdministrator) == kIOReturnSuccess ||
           IOUserClient::clientHasPrivilege(t, kIOClientPrivilegeLocalUser) == kIOReturnSuccess;
}

/*
 * The register window is mapped and touched under devLock_, and never once stop() has begun (attach_ -1) or while this
 * driver has the device asleep: setPowerState and stop() hold the same lock, so a request cannot land on a device that
 * is powering down or being released. 0 when the request may go on, with the lock held; the caller unlocks.
 */
static IOReturn nmx_backlight_enter(IOLock *lock, const volatile int *attach, const volatile bool *suspended)
{
    if (lock == nullptr)
        return kIOReturnNotReady;
    IOLockLock(lock);
    if (*attach == -1 || *suspended) {
        IOLockUnlock(lock);
        return kIOReturnNotReady;
    }
    return kIOReturnSuccess;
}

/*
 * Brightness is the only thing anyone may set, and asking is a separate request from setting so that reading the
 * panel never changes it. The level published is always read back from the register, never copied from what was
 * asked for: a value the hardware clamped must not sit in the registry looking as though it took.
 */
IOReturn NMXGPU::setProperties(OSObject *props)
{
    OSDictionary *d = OSDynamicCast(OSDictionary, props);
    if (d == nullptr)
        return kIOReturnBadArgument;

    /* a client reports `n` frames that missed their deadline; after a few the minimum clock goes up, and a quiet spell puts it back */
    if (OSNumber *late = OSDynamicCast(OSNumber, d->getObject("nullmoth-frame-late"))) {
        if (floorPct_ == 0 || devLock_ == nullptr)
            return kIOReturnUnsupported;
        /* Any client may report: the plugin runs inside ordinary applications and WindowServer, none of them administrators.
           The effect is bounded here instead: a report counts at most 16 frames, the policy caps the window's count, and the
           raised clock goes back by itself after two quiet seconds (the opt-in is the boot-arg). */
        IOLockLock(devLock_);
        if (floorStopping_ || floorCall_ == nullptr || dev_ == nullptr) {   /* stop() has begun: nothing to raise */
            IOLockUnlock(devLock_);
            return kIOReturnNotReady;
        }
        const bool was = floor_.raised;
        { uint32_t n = late->unsigned32BitValue(); floorApply(nmx_floor_late(&floor_, n > 16 ? 16 : n, nowMs())); }
        if (floor_.raised && !was) floorArm();
        IOLockUnlock(devLock_);
        return kIOReturnSuccess;
    }
    if (d->getObject("nullmoth-backlight-probe") != nullptr) {
        uint32_t period = 0, level = 0;
        if (nmx_backlight_enter(devLock_, &attach_, &suspended_) != kIOReturnSuccess)
            return kIOReturnNotReady;
        const bool have = backlightRead(&period, &level);
        IOLockUnlock(devLock_);
        if (!have) {
            IOLog("NullMoth GPU: this GPU is not driving a panel's brightness\n");
            return kIOReturnUnsupported;
        }
        bl_max_ = period;
        setProperty("nullmoth-backlight-max", (unsigned long long)period, 32);
        setProperty("nullmoth-backlight-level", (unsigned long long)level, 32);
        IOLog("NullMoth GPU: this GPU drives the panel's brightness: 0 to %u, now %u (floor %u)\n", period, level,
              NMX_BLC_FLOOR(period));
        return kIOReturnSuccess;
    }

    /*
     * Read-only telemetry (AMD only; the Intel iGPU has no sensor of its own that i915 exposes here). Power draw is a side
     * channel, so the probe is for administrators, the power is rounded to a watt, and one reading is reused for a second.
     * devLock_ is held across the read: stop() and a power transition wait for it, and it waits for them.
     */
    if (d->getObject("nullmoth-sensors-probe") != nullptr) {
        if (IOUserClient::clientHasPrivilege(current_task(), kIOClientPrivilegeAdministrator) != kIOReturnSuccess)
            return kIOReturnNotPrivileged;
        if (devLock_ == nullptr)
            return kIOReturnUnsupported;
        IOReturn rc = kIOReturnUnsupported;
        nmx_sensors s;
        IOLockLock(devLock_);
        if (dev_ != nullptr && attach_ == 1 && pci_->configRead16(kIOPCIConfigVendorID) == AMD_VENDOR) {
            uint64_t abs, now;
            clock_get_uptime(&abs);
            absolutetime_to_nanoseconds(abs, &now);
            if (nmx_sens_cache_ok(now, sensAt_)) {
                rc = kIOReturnSuccess;
            } else if (nmx_telemetry(dev_, &sens_) == 0) {
                nmx_sens_coarsen(&sens_);
                sensAt_ = now ? now : 1;
                rc = kIOReturnSuccess;
            }
            s = sens_;
        }
        IOLockUnlock(devLock_);
        if (rc != kIOReturnSuccess)
            return rc;
        if (s.valid & NMX_SENS_TEMP) setProperty("nullmoth-sensor-temp-mc", (unsigned long long)(uint32_t)s.temp_mc, 32);
        if (s.valid & NMX_SENS_LOAD) setProperty("nullmoth-sensor-load-pct", (unsigned long long)s.load_pct, 32);
        if (s.valid & NMX_SENS_SCLK) setProperty("nullmoth-sensor-sclk-mhz", (unsigned long long)s.sclk_mhz, 32);
        if (s.valid & NMX_SENS_MCLK) setProperty("nullmoth-sensor-mclk-mhz", (unsigned long long)s.mclk_mhz, 32);
        if (s.valid & NMX_SENS_VDDGFX) setProperty("nullmoth-sensor-vddgfx-mv", (unsigned long long)s.vddgfx_mv, 32);
        if (s.valid & NMX_SENS_POWER) setProperty("nullmoth-sensor-power-mw", (unsigned long long)s.power_mw, 32);
        if (s.valid & NMX_SENS_FAN) setProperty("nullmoth-sensor-fan-rpm", (unsigned long long)s.fan_rpm, 32);
        setProperty("nullmoth-sensor-valid", (unsigned long long)s.valid, 32);
        return kIOReturnSuccess;
    }

    OSNumber *want = OSDynamicCast(OSNumber, d->getObject("nullmoth-backlight-level"));
    if (want == nullptr)
        return kIOReturnUnsupported;
    if (!nmx_brightness_caller_ok())
        return kIOReturnNotPrivileged;
    uint32_t became = 0;
    if (nmx_backlight_enter(devLock_, &attach_, &suspended_) != kIOReturnSuccess)
        return kIOReturnNotReady;
    const bool wrote = backlightWrite(want->unsigned32BitValue(), &became);
    IOLockUnlock(devLock_);
    if (!wrote) {
        IOLog("NullMoth GPU: the panel's brightness could not be set\n");
        return kIOReturnNotReady;
    }
    setProperty("nullmoth-backlight-level", (unsigned long long)became, 32);
    IOLog("NullMoth GPU: panel brightness asked for %u, reads back %u\n", want->unsigned32BitValue(), became);
    return kIOReturnSuccess;
}

void NMXGPU::stop(IOService *provider)
{
    /* an attach still running on its thread finishes first (it holds a reference on this object meanwhile) */
    for (int i = 0; attach_ == 0 && i < 6000; i++)
        IOSleep(100);
    bl_max_ = 0;        /* no register window is held between requests, so there is nothing to give back */
    if (devLock_ != nullptr) {
        /* 1. under the lock, with the device still attached: nothing may arm the call from now on, the raised clock is put
              back, and the call is taken out of reach of tick and setProperties */
        thread_call_t call;
        IOLockLock(devLock_);
        floorStopping_ = true;
        if (floor_.raised && dev_ != nullptr && !suspended_) nmx_fb_gpu_floor(dev_, 0, floorPct_);
        floor_.raised = 0;
        call = floorCall_;
        floorCall_ = nullptr;
        IOLockUnlock(devLock_);
        /* 2. outside the lock (a tick in flight takes it, sees floorStopping_, and returns): cancel and free */
        if (call) {
            thread_call_cancel(call);
            while (!thread_call_free(call)) { thread_call_cancel(call); IOSleep(5); }
        }
    }
    /* from here no request or power change can reach the device: they see attach_ -1 and no dev_ under the same lock */
    void *dev = nullptr;
    if (devLock_ != nullptr)
        IOLockLock(devLock_);
    dev = dev_;
    dev_ = nullptr;
    attach_ = -1;
    if (devLock_ != nullptr)
        IOLockUnlock(devLock_);
    provider->removeProperty("nmxgpu-claimed");
    if (fb_ != nullptr)
        nmx_fb_unpublish(fb_, this, dev);
    fb_ = nullptr;
    if (pm_)
        PMstop();
    pm_ = false;
    nmx_port_detach(dev);
    IOLockLock(g_lock);
    g_devices--;
    IOLockUnlock(g_lock);
    if (devLock_ != nullptr) {
        IOLockFree(devLock_);
        devLock_ = nullptr;
    }
    IOService::stop(provider);
}

/* the value of a numeric boot argument, for the i915 module glue: 1 when present (and *value is set), else 0 */
extern "C" int nmx_xnu_bootarg_int(const char *name, int *value)
{
    int v = 0;
    if (name == nullptr || value == nullptr || !PE_parse_boot_argn(name, &v, sizeof v))
        return 0;
    *value = v;
    return 1;
}

/* state 0 = sleep, 1 = on */
IOReturn NMXGPU::setPowerState(unsigned long state, IOService *device)
{
    if (devLock_ == nullptr)
        return kIOPMAckImplied;
    IOLockLock(devLock_);       /* held for the whole transition: a sensor read waits for it, and stop() too */
    /*
     * IOKit sets the initial "on" state as soon as the power driver is registered, and repeats a state the device is
     * already in. Forwarding those as a resume restarted a running GPU: the second restart left the scheduler's
     * stopped count at -1, so every queue created afterwards started paused and its jobs never reached the firmware.
     * Only a power-on that follows a suspend this driver performed is a resume, and a suspend of a device that is
     * already asleep is ignored.
     */
    bool on = state != 0;
    bool wakeGone = false;
    if (dev_ != nullptr && on && suspended_ && wakeChecks()) {
        /* nmxamd_wake=1: look at the device before resuming it (nmx_wake_policy.h) */
        const uint16_t vendor = pci_->configRead16(kIOPCIConfigVendorID);
        const uint16_t command = pci_->configRead16(kIOPCIConfigCommand);
        const uint16_t expect = vendor_;
        switch (nmx_wake_verdict(vendor, expect, command)) {
        case NMX_WAKE_GONE:
            IOLog("NullMoth GPU: the device does not answer after the wake (vendor id 0x%04x); it is left suspended\n", vendor);
            setProperty("nullmoth-wake", "gone");
            wakeGone = true;
            break;
        case NMX_WAKE_COLD:
            pci_->configWrite16(kIOPCIConfigCommand, nmx_wake_command_for_cold(command));
            IOLog("NullMoth GPU: the device woke cold (command 0x%04x): decode and bus mastering turned on before the resume\n", command);
            setProperty("nullmoth-wake", "cold");
            break;
        case NMX_WAKE_WARM:
            setProperty("nullmoth-wake", "warm");
            break;
        }
    }
    if (dev_ != nullptr && on == suspended_ && !wakeGone) {
        int err = nmx_port_power(dev_, on);
        if (err)
            IOLog("NullMoth GPU: %s returned %d\n", on ? "resume" : "suspend", err);
        suspended_ = !on;
    }
    IOLockUnlock(devLock_);
    return kIOPMAckImplied;
}

void NMXGPU::systemWillShutdown(IOOptionBits spec)
{
    if (dev_ != nullptr)
        nmx_port_shutdown(dev_);
    IOService::systemWillShutdown(spec);
}

/* ---- module start/stop: the stop refuses while device nodes are open ------------------------------------------------- */

extern "C" {
kern_return_t nmx_kmod_start(kmod_info_t *ki, void *data);
kern_return_t nmx_kmod_stop(kmod_info_t *ki, void *data);
}

kern_return_t nmx_kmod_start(kmod_info_t *ki, void *data)
{
    g_lock = IOLockAlloc();
    g_attach_lock = IOLockAlloc();
    /* a module whose start routine fails is reported by kmutil only as "start/stop routine failed"
       (kOSKextReturnStartStopError, 0xdc008017); this line says whether the failure was ours */
    if (g_lock == nullptr || g_attach_lock == nullptr) {
        IOLog("NullMoth GPU: module start failed: no memory for its locks\n");
        return KERN_FAILURE;
    }
    IOLog("NullMoth GPU: module started (kernel %d.%d)\n", version_major, version_minor);
    return KERN_SUCCESS;
}

kern_return_t nmx_kmod_stop(kmod_info_t *ki, void *data)
{
    IOLockLock(g_lock);
    if (g_started) {
        if (g_devices > 0 || nmx_port_busy() > 0) {
            IOLockUnlock(g_lock);
            IOLog("NullMoth GPU: still in use; not unloading\n");
            return KERN_FAILURE;
        }
        nmx_port_stop();
        g_started = false;
    }
    IOLockUnlock(g_lock);
    IOLockFree(g_lock);
    g_lock = nullptr;
    if (g_attach_lock) {
        IOLockFree(g_attach_lock);
        g_attach_lock = nullptr;
    }
    if (g_errors_call != nullptr) {
        nmx_errors_settle();
        /* free refuses while the call is still queued: cancel again and retry, as nmx_fb.cpp does */
        while (!thread_call_free(g_errors_call)) {
            thread_call_cancel(g_errors_call);
            IOSleep(5);
        }
        g_errors_call = nullptr;
    }
    return KERN_SUCCESS;
}

/* libkmod's entry points; they call _realmain/_antimain below */
extern "C" {
kern_return_t _start(kmod_info_t *ki, void *data);
kern_return_t _stop(kmod_info_t *ki, void *data);
KMOD_EXPLICIT_DECL(com.nullmoth.NMXGPU, "1.0.0", _start, _stop)
__private_extern__ kmod_start_func_t *_realmain = nmx_kmod_start;
__private_extern__ kmod_stop_func_t *_antimain = nmx_kmod_stop;
}
