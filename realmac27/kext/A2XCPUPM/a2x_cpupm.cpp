/* CPU speed for Intel Macs on macOS 27: our own driver, so the processor leaves its fixed speed.

   macOS 27 has no Intel power management of its own, and the older Apple driver for these processors does not
   run on its kernel. Without one, the processor stays at whatever speed the firmware left it at.

   What this driver does, for Intel processors with Enhanced SpeedStep (all cores of one package share a speed):
   every 50 ms it reads, on every logical CPU, how much of the interval the CPU was running (MPERF against the
   time-stamp counter), takes the busiest one, and asks every CPU for a speed step in proportion: the lowest step
   when idle, the highest non-turbo step near 70% busy, turbo above that. Speed goes up at once and comes down
   only after three lower readings in a row.

   It does nothing for the first 60 s after it loads, so a start-up never depends on it, and stops changing
   anything when sysctl nmxcpu.govern is set to 0 (the processor is put back at its highest non-turbo step).
   sysctl nmxcpu.* reports the steps, the current one and the busy figure. */
#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOLib.h>
#include <sys/sysctl.h>
#include <i386/proc_reg.h>

extern "C" {
void mp_rendezvous_no_intrs(void (*action_func)(void *), void *arg);
int cpu_number(void);
kern_return_t pmKextRegister(uint32_t version, void *cpuFuncs, void *callbacks);
}

/* Idle. Without a power-management driver the kernel idles every CPU with HLT (C1), so the processor counts every
   core as active and allows only its all-core turbo step. The kernel's dispatch table (osfmk/i386/pmCPU.h, version
   102 = what the macOS 27 kernel checks for) lets a driver supply MachineIdle; every other entry may be NULL and the
   kernel then keeps its own behaviour. Ours waits in MWAIT with the deepest C-state hint the processor lists (C6 on
   these Xeons), interrupts enabled for the wait as HLT does. Only with an always-running APIC timer (ARAT), so the
   timer keeps firing in deep states. sysctl nmxcpu.cstate=0 goes back to HLT at once. */
#define PM_DISPATCH_VERSION 102
static void *g_dispatch[29];          /* pmDispatch_t: 29 function pointers; [2] = MachineIdle */
static void *g_callbacks[64];         /* pmCallBacks_t, filled by the kernel; [2] = initComplete */
static volatile int s_cstate = 1;
static uint32_t g_hint;               /* MWAIT hint for the deepest state */
static int s_hint, s_pm;
static uint64_t g_monitor_line[8] __attribute__((aligned(64)));
static uint64_t a2x_machine_idle(uint64_t) {
    if (!s_cstate || !g_hint) { __asm__ volatile("sti; hlt; cli" ::: "memory"); return 0; }
    __asm__ volatile("monitor" :: "a"(g_monitor_line), "c"(0), "d"(0) : "memory");
    __asm__ volatile("sti; mwait; cli" :: "a"(g_hint), "c"(0) : "memory");
    return 0;
}

#define MSR_MPERF           0xE7
#define MSR_PERF_STATUS     0x198
#define MSR_PERF_CTL        0x199
#define MSR_MISC_ENABLE     0x1A0
#define MSR_TURBO_LIMIT     0x1AD
#define MSR_POWER_CTL       0x1FC
#define NCPU_MAX            128
#define TICK_MS             50
#define START_DELAY_MS      60000
#define BUSY_FULL           700      /* busy figure (per mille) that asks for the highest non-turbo step */
#define DOWN_TICKS          3

static inline uint64_t msr_read(uint32_t m) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m)); return ((uint64_t)hi << 32) | lo; }
static inline void msr_write(uint32_t m, uint64_t v) { __asm__ volatile("wrmsr" : : "c"(m), "a"((uint32_t)v), "d"((uint32_t)(v >> 32))); }
static inline uint64_t tsc_read(void) { uint32_t lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return ((uint64_t)hi << 32) | lo; }
static inline void cpuid4(uint32_t leaf, uint32_t r[4]) { __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(0)); }

/* per logical CPU, written only by that CPU inside the rendezvous */
static struct pcpu { uint64_t mperf, tsc; uint32_t busy; uint32_t seen; } g_pc[NCPU_MAX];
static volatile uint32_t g_want;           /* ratio every CPU asks for in this rendezvous; 0 = leave the request */

static int s_govern = 1, s_min, s_max, s_turbo, s_now, s_busy, s_target, s_ticks, s_c1e, s_eist, s_ncpu;
SYSCTL_NODE(, OID_AUTO, nmxcpu, CTLFLAG_RW | CTLFLAG_LOCKED, 0, "CPU speed (NullMoth)");
SYSCTL_INT(_nmxcpu, OID_AUTO, govern, CTLFLAG_RW | CTLFLAG_LOCKED, &s_govern, 0, "1 = change the speed with load");
SYSCTL_INT(_nmxcpu, OID_AUTO, min_ratio, CTLFLAG_RD | CTLFLAG_LOCKED, &s_min, 0, "lowest step");
SYSCTL_INT(_nmxcpu, OID_AUTO, max_ratio, CTLFLAG_RD | CTLFLAG_LOCKED, &s_max, 0, "highest non-turbo step");
SYSCTL_INT(_nmxcpu, OID_AUTO, turbo_ratio, CTLFLAG_RD | CTLFLAG_LOCKED, &s_turbo, 0, "one-core turbo step");
SYSCTL_INT(_nmxcpu, OID_AUTO, ratio_now, CTLFLAG_RD | CTLFLAG_LOCKED, &s_now, 0, "step the package runs at");
SYSCTL_INT(_nmxcpu, OID_AUTO, target, CTLFLAG_RD | CTLFLAG_LOCKED, &s_target, 0, "step asked for");
SYSCTL_INT(_nmxcpu, OID_AUTO, busy_permille, CTLFLAG_RD | CTLFLAG_LOCKED, &s_busy, 0, "busiest CPU, last interval");
SYSCTL_INT(_nmxcpu, OID_AUTO, ticks, CTLFLAG_RD | CTLFLAG_LOCKED, &s_ticks, 0, "intervals measured");
SYSCTL_INT(_nmxcpu, OID_AUTO, c1e, CTLFLAG_RD | CTLFLAG_LOCKED, &s_c1e, 0, "C1E enabled by the firmware");
SYSCTL_INT(_nmxcpu, OID_AUTO, eist, CTLFLAG_RD | CTLFLAG_LOCKED, &s_eist, 0, "Enhanced SpeedStep available");
SYSCTL_INT(_nmxcpu, OID_AUTO, ncpu, CTLFLAG_RD | CTLFLAG_LOCKED, &s_ncpu, 0, "logical CPUs seen");
static int s_cst_cfg, s_c6_pm, s_pc6_pm;
SYSCTL_INT(_nmxcpu, OID_AUTO, cst_config, CTLFLAG_RD | CTLFLAG_LOCKED, &s_cst_cfg, 0, "MSR 0xE2 low bits (C-state limit, lock bit 15)");
SYSCTL_INT(_nmxcpu, OID_AUTO, core_c6_permille, CTLFLAG_RD | CTLFLAG_LOCKED, &s_c6_pm, 0, "core C6 residency of the timer CPU, last interval");
SYSCTL_INT(_nmxcpu, OID_AUTO, pkg_c6_permille, CTLFLAG_RD | CTLFLAG_LOCKED, &s_pc6_pm, 0, "package C6 residency, last interval");
SYSCTL_INT(_nmxcpu, OID_AUTO, cstate, CTLFLAG_RW | CTLFLAG_LOCKED, (int *)&s_cstate, 0, "1 = idle CPUs sleep deep (MWAIT)");
SYSCTL_INT(_nmxcpu, OID_AUTO, mwait_hint, CTLFLAG_RD | CTLFLAG_LOCKED, &s_hint, 0, "MWAIT hint used for idle");
SYSCTL_INT(_nmxcpu, OID_AUTO, idle_registered, CTLFLAG_RD | CTLFLAG_LOCKED, &s_pm, 0, "idle handler given to the kernel");

static void on_cpu(void *) {
    int c = cpu_number();
    if (c < 0 || c >= NCPU_MAX) return;
    uint64_t m = msr_read(MSR_MPERF), t = tsc_read();
    struct pcpu *p = &g_pc[c];
    if (p->seen) {
        uint64_t dt = t - p->tsc, dm = m - p->mperf;
        p->busy = dt ? (uint32_t)(dm >= dt ? 1000 : (dm * 1000) / dt) : 0;
    }
    p->mperf = m; p->tsc = t; p->seen = 1;
    uint32_t w = g_want;
    if (w) {
        uint64_t ctl = msr_read(MSR_PERF_CTL);
        uint64_t nv = (ctl & ~0xffffULL & ~(1ULL << 32)) | ((uint64_t)w << 8);
        if (nv != ctl) msr_write(MSR_PERF_CTL, nv);
    }
}

/* The kernel takes one power-management dispatch and panics on a second ("Attempt to re-register power management
   interface"). Another one is present when Apple's older CPU driver is loaded or the kernel's own XCPM runs (it
   manages speed and idle itself): then this driver changes nothing at all. */
static bool other_pm_present(void) {
    int mode = 0; size_t len = sizeof mode;
    if (sysctlbyname("machdep.xcpm.mode", &mode, &len, NULL, 0) == 0 && mode != 0) return true;
    OSDictionary *m = IOService::serviceMatching("AppleIntelCPUPowerManagement");
    if (!m) return false;
    OSIterator *it = IOService::getMatchingServices(m);
    m->release();
    bool found = false;
    if (it) { found = it->getNextObject() != NULL; it->release(); }
    return found;
}

class A2XCPUPM : public IOService {
    OSDeclareDefaultStructors(A2XCPUPM)
    IOWorkLoop *wl = nullptr;
    IOTimerEventSource *tm = nullptr;
    int low_run = 0;
    bool registered = false;
    void tick(IOTimerEventSource *);
public:
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
};
OSDefineMetaClassAndStructors(A2XCPUPM, IOService)

void A2XCPUPM::tick(IOTimerEventSource *) {
    if (!s_pm && g_hint && !other_pm_present()) {   /* once, after the start delay */
        g_dispatch[2] = (void *)a2x_machine_idle;
        pmKextRegister(PM_DISPATCH_VERSION, g_dispatch, g_callbacks);
        void (*done)(void) = (void (*)(void))g_callbacks[2];
        if (done) done();
        s_pm = 1;
        IOLog("A2XCPUPM: idle handler registered (MWAIT hint 0x%x)\n", g_hint);
    }
    int want = 0;
    if (s_govern) {
        int b = s_busy, span = s_max - s_min;
        int t = b >= BUSY_FULL ? s_turbo : s_min + (span * b + BUSY_FULL - 1) / BUSY_FULL;
        if (t > s_turbo) t = s_turbo;
        if (t < s_min) t = s_min;
        if (t >= s_target || !s_target) { s_target = t; low_run = 0; }
        else if (++low_run >= DOWN_TICKS) { s_target = t; low_run = 0; }
        want = s_target;
    } else if (s_target != s_max) {
        s_target = s_max; want = s_max;              /* switched off: back to the highest non-turbo step */
    }
    g_want = (uint32_t)want;
    mp_rendezvous_no_intrs(on_cpu, nullptr);
    uint32_t mx = 0; int n = 0;
    for (int i = 0; i < NCPU_MAX; i++) if (g_pc[i].seen) { n++; if (g_pc[i].busy > mx) mx = g_pc[i].busy; }
    s_busy = (int)mx; s_ncpu = n; s_ticks++;
    s_now = (int)((msr_read(MSR_PERF_STATUS) >> 8) & 0xff);
    {   static uint64_t lt, lc6, lp6;
        uint64_t t = tsc_read(), c6 = msr_read(0x3FD), p6 = msr_read(0x3F9);
        if (lt && t > lt) { s_c6_pm = (int)((c6 - lc6) * 1000 / (t - lt)); s_pc6_pm = (int)((p6 - lp6) * 1000 / (t - lt)); }
        lt = t; lc6 = c6; lp6 = p6; }
    tm->setTimeoutMS(TICK_MS);
}

bool A2XCPUPM::start(IOService *provider) {
    if (!IOService::start(provider)) return false;
    uint32_t r[4]; char v[13];
    cpuid4(0, r); memcpy(v, &r[1], 4); memcpy(v + 4, &r[3], 4); memcpy(v + 8, &r[2], 4); v[12] = 0;
    cpuid4(1, r);
    uint32_t fam = (r[0] >> 8) & 0xf;
    s_eist = (r[2] >> 7) & 1;
    if (strcmp(v, "GenuineIntel") || fam != 6 || !s_eist) {
        IOLog("A2XCPUPM: not an Intel processor with Enhanced SpeedStep (%s family %u eist %d); not managing\n", v, fam, s_eist);
        return false;
    }
    cpuid4(6, r);
    if (r[0] & (1u << 7)) {          /* the processor has Hardware P-states and picks its own speed */
        IOLog("A2XCPUPM: processor manages its own speed (HWP); not managing\n");
        return false;
    }
    cpuid4(6, r);
    int arat = (r[0] >> 2) & 1;
    cpuid4(1, r);
    int mon = (r[2] >> 3) & 1;
    if (mon && arat) {
        cpuid4(5, r);                 /* EDX: number of MWAIT sub-states for C0..C7, 4 bits each */
        uint32_t ed = r[3];
        for (int c = 7; c >= 1; c--) if ((ed >> (4 * c)) & 0xf) { g_hint = (uint32_t)((c - 1) << 4); break; }
        /* hint for C(n) is (n-1)<<4: C1 0x00, C2 0x10, C3 0x20 ... in the MWAIT numbering, where these Xeons list
           their C6 as the third state */
    }
    s_hint = (int)g_hint;
    if (other_pm_present()) {
        IOLog("A2XCPUPM: the kernel's XCPM or Apple's CPU driver manages this processor; not managing\n");
        return false;
    }
    uint64_t pi = msr_read(MSR_PLATFORM_INFO);
    s_max = (int)((pi >> 8) & 0xff);
    s_min = (int)((pi >> 40) & 0xff);
    bool turbo_off = (msr_read(MSR_MISC_ENABLE) >> 38) & 1;
    s_turbo = turbo_off ? s_max : (int)(msr_read(MSR_TURBO_LIMIT) & 0xff);
    if (s_turbo < s_max) s_turbo = s_max;
    s_c1e = (int)((msr_read(MSR_POWER_CTL) >> 1) & 1);
    s_cst_cfg = (int)(msr_read(0xE2) & 0xffff);
    s_now = (int)((msr_read(MSR_PERF_STATUS) >> 8) & 0xff);
    if (!s_min || !s_max || s_min > s_max) {
        IOLog("A2XCPUPM: steps not readable (min %d max %d); not managing\n", s_min, s_max);
        return false;
    }
    sysctl_register_oid(&sysctl__nmxcpu);
    sysctl_register_oid(&sysctl__nmxcpu_govern); sysctl_register_oid(&sysctl__nmxcpu_min_ratio);
    sysctl_register_oid(&sysctl__nmxcpu_max_ratio); sysctl_register_oid(&sysctl__nmxcpu_turbo_ratio);
    sysctl_register_oid(&sysctl__nmxcpu_ratio_now); sysctl_register_oid(&sysctl__nmxcpu_target);
    sysctl_register_oid(&sysctl__nmxcpu_busy_permille); sysctl_register_oid(&sysctl__nmxcpu_ticks);
    sysctl_register_oid(&sysctl__nmxcpu_c1e); sysctl_register_oid(&sysctl__nmxcpu_eist);
    sysctl_register_oid(&sysctl__nmxcpu_ncpu); sysctl_register_oid(&sysctl__nmxcpu_cstate);
    sysctl_register_oid(&sysctl__nmxcpu_cst_config); sysctl_register_oid(&sysctl__nmxcpu_core_c6_permille); sysctl_register_oid(&sysctl__nmxcpu_pkg_c6_permille);
    sysctl_register_oid(&sysctl__nmxcpu_mwait_hint); sysctl_register_oid(&sysctl__nmxcpu_idle_registered);
    registered = true;
    wl = IOWorkLoop::workLoop();
    tm = wl ? IOTimerEventSource::timerEventSource(this, OSMemberFunctionCast(IOTimerEventSource::Action, this, &A2XCPUPM::tick)) : nullptr;
    if (!tm || wl->addEventSource(tm) != kIOReturnSuccess) { IOLog("A2XCPUPM: no timer\n"); stop(provider); return false; }
    tm->setTimeoutMS(START_DELAY_MS);
    IOLog("A2XCPUPM: steps %d-%d, turbo %d, now %d, C1E %d; managing in %d s\n", s_min, s_max, s_turbo, s_now, s_c1e, START_DELAY_MS / 1000);
    registerService();
    return true;
}

void A2XCPUPM::stop(IOService *provider) {
    if (tm) { tm->cancelTimeout(); if (wl) wl->removeEventSource(tm); tm->release(); tm = nullptr; }
    if (wl) { wl->release(); wl = nullptr; }
    if (s_max) { g_want = (uint32_t)s_max; mp_rendezvous_no_intrs(on_cpu, nullptr); g_want = 0; }
    if (registered) {
        sysctl_unregister_oid(&sysctl__nmxcpu_idle_registered); sysctl_unregister_oid(&sysctl__nmxcpu_mwait_hint);
        sysctl_unregister_oid(&sysctl__nmxcpu_cstate); sysctl_unregister_oid(&sysctl__nmxcpu_cst_config);
        sysctl_unregister_oid(&sysctl__nmxcpu_core_c6_permille); sysctl_unregister_oid(&sysctl__nmxcpu_pkg_c6_permille);
        sysctl_unregister_oid(&sysctl__nmxcpu_ncpu); sysctl_unregister_oid(&sysctl__nmxcpu_eist);
        sysctl_unregister_oid(&sysctl__nmxcpu_c1e); sysctl_unregister_oid(&sysctl__nmxcpu_ticks);
        sysctl_unregister_oid(&sysctl__nmxcpu_busy_permille); sysctl_unregister_oid(&sysctl__nmxcpu_target);
        sysctl_unregister_oid(&sysctl__nmxcpu_ratio_now); sysctl_unregister_oid(&sysctl__nmxcpu_turbo_ratio);
        sysctl_unregister_oid(&sysctl__nmxcpu_max_ratio); sysctl_unregister_oid(&sysctl__nmxcpu_min_ratio);
        sysctl_unregister_oid(&sysctl__nmxcpu_govern); sysctl_unregister_oid(&sysctl__nmxcpu);
        registered = false;
    }
    IOService::stop(provider);
}
