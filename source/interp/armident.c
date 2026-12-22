/* armident.c - an arm64 program asks what machine it runs on, and is answered as Apple silicon.
   reuses: host.c a2x_late_wrapper (the name -> host function table every GUEST bind consults first). This file answers
     its misses for the machine-identity calls; anything not named here binds exactly as before.
   new-because: on the x86 kernel every arm64 program that asks the CPU type is told x86. Measured on 27.2:
     hw.cputype 7, hw.optional.arm64 absent, uname -m x86_64. Rosetta does the mirror image of this on Apple silicon:
     an x86_64 process there is told hw.cputype 7, hw.cpufamily 0x573b5eec, hw.machine x86_64, proc_translated 1,
     while hw.model, the brand string, the core counts and the memory size stay the machine's own (measured on an
     Apple M6 under Rosetta, 27.2). This file is that, in reverse: the instruction-set answers change, the machine
     answers do not.

   THE RULE
     - Only GUEST imports are rebound. Native code in the same process (every x86_64 framework from the system cache)
       and every x86_64 process keep the kernel's own answers. A guest call into a native framework that itself asks
       the kernel is answered by the kernel; that is deliberate (native code must see the CPU it runs on).
     - Writes (newp != NULL) always go to the kernel untouched.
     - Counts that size thread pools and memory (hw.ncpu, hw.physicalcpu, hw.logicalcpu, hw.memsize, the perflevel
       core counts) are NEVER changed: they describe what the guest really runs on.
     - hw.pagesize and hw.cachelinesize stay the kernel's. The guest runs on 4 KB pages; the arm64 commpage this host
       maps already says page shift 12 (host.c map_arm64_commpage), and the two must agree.
     - No optional instruction feature is promised beyond the base arm64 set (arm64, floating point, Advanced SIMD).
       hw.optional.arm.FEAT_* and the armv8_* names stay absent until the instruction certifier proves each one, the
       same choice the arm64 commpage makes for _COMM_PAGE_CPU_CAPABILITIES.

   VALUES AND WHERE THEY COME FROM (measured on 27.2 unless marked)
     hw.cputype       0x0100000c CPU_TYPE_ARM64           M6, M4, M1 Pro native
     hw.cpusubtype    2 CPU_SUBTYPE_ARM64E                M4 and M1 Pro native say 2; the M6 says 12 (ARM64E_X1).
                                                          2 is what this engine executes (host.c prefers the
                                                          subtype-2 slice of a fat file), so 2 is the answer.
     hw.cpufamily     by brand string, table g_fam below   M1 Pro 0x1b588bb3, M4 0x6f5129ac, M6 0x6d0ccb0c measured;
                                                          M5 rows derived from the 27.2 kernel's part table
     hw.cpusubfamily  by brand tier                        M1 Pro 4 (HS), M4 2 (HG), M6 2 (HG) measured; Max/Ultra 5
                                                          (HC_HD) from mach/machine.h and the kernel subfamily table
     hw.optional.arm64 1, .floatingpoint 1, .neon 1        M6 native; every other hw.optional.* name is absent
     hw.optional.x86_64           absent                   M6 native: "unknown oid"
     hw.cpufrequency(_max)        absent                   M6 native
     hw.machine, uname machine    "arm64"                  M6 native
     machdep.cpu.*                only brand_string, core_count, thread_count, cores_per_package,
                                  logical_per_package      the five names the M6 kernel has; the x86 ones are absent
     machdep.ptrauth_enabled      1                        M6 native (0 under Rosetta)
     sysctl.proc_translated       0, sysctl.proc_native 1  M6 native. The x86 kernel has no proc_translated at all.
     hw.perflevel<N>.name         "Standard" -> "Performance"  the x86 kernel has one level named "Standard"
                                  (an Intel Mac, 26.7.1); Apple-silicon readers know only Super/Performance/Efficiency
                                  (SPPlatformReporter logs "Unrecognized hw.perflevel%u.name" and falls back).
     host_info(HOST_BASIC_INFO)   cpu_type/cpu_subtype as hw.cputype/hw.cpusubtype
     ASI_GetCurrentCPUDescriptionWithFormat  the brand string when it starts with "Apple " (the M6's arm64
                                  AppleSystemInfo returns "Apple M6" for formats 0 and 1; its x86_64 build returns ""
                                  on the same machine under Rosetta; an x86 kernel shows it as "Unknown")
     ASI_CopyComputerModelName(0) the marketing name: IODeviceTree:/product "product-name" without its "(...)" suffix,
                                  else the system's own UTType description for hw.model (CoreTypes maps Mac17,15 to
                                  com.apple.macstudio-m5-ultra and its marketing name, 27.2). The x86_64 build answers "Mac"
                                  for any model missing from its legacy table, on the M6 too.
                                  ASI_CopyComputerModelName(1) is the model identifier and is already right natively.

   ARM2X86_NO_ARMIDENT=1 turns all of it off (binds go native exactly as before). Diagnostic builds only, like every
     other switch; a shipped host has no switches, so rollback there is the previous host binary.
   Selftest (x86_64, any Intel Mac or Rosetta):
     clang -arch x86_64 -include a2x_flavour.h -DARMIDENT_SELFTEST armident.c -framework CoreFoundation -o aidt && ./aidt
*/
#include <dlfcn.h>
#include <errno.h>
#include <mach/mach.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>
#include <CoreFoundation/CoreFoundation.h>

#define AI_CPU_TYPE_ARM64      0x0100000c
#define AI_CPU_SUBTYPE_ARM64E  2
/* a top-level MIB number no kernel uses (CTL_MAXID is 9): names the x86 kernel lacks get a MIB here */
#define AI_SYNTH_TOP           0x7a2a0000

/* ── the brand string -> cpufamily / cpusubfamily ───────────────────────────────────────────────────────────── */
/* Tier: 0 base, 1 Pro, 2 Max, 3 Ultra. Subfamily by tier: base HG (2), Pro HS (4), Max and Ultra HC_HD (5)
   (mach/machine.h CPUSUBFAMILY_ARM_*; measured: M1 Pro 4, M4 2, M6 2).
   Family rows: M1 Pro, M4 and M6 measured on real machines. M5 derived from the 27.2 kernels' part -> family table
     (every kernel.release.t* carries it): HIDRA has ONE part pair, as DONAN (M4) and KOMODO (M6) do for the base chips,
     and SOTRA has THREE, as BRAVA has two for M4 Pro and M4 Max; an Ultra is two Max dies and shares their family
     (M1 Ultra is FIRESTORM_ICESTORM like every M1). M2 and M3 rows are the xnu names, not measured on this bench.
   A brand that matches no row answers 0, which is what xnu itself answers for a part it does not know. */
static const struct { int gen, tier_lo, tier_hi; uint32_t fam; } g_fam[] = {
    { 1, 0, 3, 0x1b588bb3 },   /* FIRESTORM_ICESTORM  (measured: M1 Pro) */
    { 2, 0, 3, 0xda33d83d },   /* BLIZZARD_AVALANCHE */
    { 3, 0, 0, 0xfa33415e },   /* IBIZA */
    { 3, 1, 1, 0x5f4dea93 },   /* LOBOS */
    { 3, 2, 3, 0x72015832 },   /* PALMA */
    { 4, 0, 0, 0x6f5129ac },   /* DONAN               (measured: M4) */
    { 4, 1, 2, 0x17d5b93a },   /* BRAVA */
    { 5, 0, 0, 0x1d5a87e8 },   /* HIDRA               (derived, see above) */
    { 5, 1, 3, 0xf76c5b1a },   /* SOTRA               (derived, see above) */
    { 6, 0, 0, 0x6d0ccb0c },   /* KOMODO              (measured: M6) */
};
/* "Apple M5 Ultra" -> gen 5 tier 3; returns 0 when the string is not an Apple M-series brand */
static int ai_parse_brand(const char *b, int *gen, int *tier) {
    if (!b || strncmp(b, "Apple M", 7)) return 0;
    char *e = 0;
    long g = strtol(b + 7, &e, 10);
    if (g <= 0 || g > 99 || !e) return 0;
    while (*e == ' ') e++;
    int t = -1;
    if (!*e) t = 0;
    else if (!strcmp(e, "Pro")) t = 1;
    else if (!strcmp(e, "Max")) t = 2;
    else if (!strcmp(e, "Ultra")) t = 3;
    if (t < 0) return 0;
    *gen = (int)g; *tier = t;
    return 1;
}
static uint32_t ai_family_for(const char *brand) {
    int g, t;
    if (!ai_parse_brand(brand, &g, &t)) return 0;
    for (unsigned i = 0; i < sizeof g_fam / sizeof g_fam[0]; i++)
        if (g_fam[i].gen == g && t >= g_fam[i].tier_lo && t <= g_fam[i].tier_hi) return g_fam[i].fam;
    return 0;
}
static uint32_t ai_subfamily_for(const char *brand) {
    int g, t;
    if (!ai_parse_brand(brand, &g, &t)) return 0;
    static const uint32_t sub[4] = { 2, 4, 5, 5 };
    return sub[t];
}

#ifdef ARMIDENT_SELFTEST
static const char *g_brand_override;          /* the selftest plays an Apple brand on any machine */
#endif
/* the kernel's brand string (the identity extension writes the Apple chip name into it) */
static void ai_brand(char *out, size_t n) {
#ifdef ARMIDENT_SELFTEST
    if (g_brand_override) { snprintf(out, n, "%s", g_brand_override); return; }
#endif
    size_t l = n;
    if (sysctlbyname("machdep.cpu.brand_string", out, &l, 0, 0) != 0) out[0] = 0;
    out[n - 1] = 0;
}

/* ── the name table ───────────────────────────────────────────────────────────────────────────────────────────── */
enum { AI_PASS, AI_INT, AI_STR, AI_HIDE, AI_FAMILY, AI_SUBFAMILY, AI_PERFNAME };
static const struct { const char *name; int kind; int ival; const char *sval; } g_tab[] = {
    { "hw.cputype",              AI_INT, AI_CPU_TYPE_ARM64, 0 },
    { "hw.cpusubtype",           AI_INT, AI_CPU_SUBTYPE_ARM64E, 0 },
    { "hw.cpufamily",            AI_FAMILY, 0, 0 },
    { "hw.cpusubfamily",         AI_SUBFAMILY, 0, 0 },
    { "hw.optional.arm64",       AI_INT, 1, 0 },
    { "hw.optional.floatingpoint", AI_INT, 1, 0 },
    { "hw.optional.neon",        AI_INT, 1, 0 },
    { "hw.machine",              AI_STR, 0, "arm64" },
    { "hw.cpufrequency",         AI_HIDE, 0, 0 },
    { "hw.cpufrequency_max",     AI_HIDE, 0, 0 },
    { "machdep.ptrauth_enabled", AI_INT, 1, 0 },
    { "sysctl.proc_translated",  AI_INT, 0, 0 },
    { "sysctl.proc_native",      AI_INT, 1, 0 },
    /* the machdep.cpu names an Apple-silicon kernel has; every other machdep.cpu.* is absent (ai_kind) */
    { "machdep.cpu.brand_string",        AI_PASS, 0, 0 },
    { "machdep.cpu.core_count",          AI_PASS, 0, 0 },
    { "machdep.cpu.thread_count",        AI_PASS, 0, 0 },
    { "machdep.cpu.cores_per_package",   AI_PASS, 0, 0 },
    { "machdep.cpu.logical_per_package", AI_PASS, 0, 0 },
};
#define AI_NTAB (sizeof g_tab / sizeof g_tab[0])

/* the row for a name, or -1; *kind gets the kind (prefix rules included) */
static int ai_lookup(const char *name, int *kind) {
    *kind = AI_PASS;
    if (!name) return -1;
    for (unsigned i = 0; i < AI_NTAB; i++) if (!strcmp(name, g_tab[i].name)) { *kind = g_tab[i].kind; return (int)i; }
    if (!strncmp(name, "hw.optional.", 12)) { *kind = AI_HIDE; return -1; }      /* not in the base set above */
    if (!strncmp(name, "machdep.cpu.", 12)) { *kind = AI_HIDE; return -1; }      /* an x86 machdep.cpu name */
    if (!strncmp(name, "hw.perflevel", 12)) {
        const char *d = strrchr(name, '.');
        if (d && !strcmp(d, ".name")) *kind = AI_PERFNAME;
    }
    return -1;
}

static int ai_out(const void *v, size_t need, void *oldp, size_t *oldlenp) {
    if (!oldlenp) { errno = EINVAL; return -1; }
    if (!oldp) { *oldlenp = need; return 0; }                          /* a size query */
    if (*oldlenp < need) {                                             /* the kernel's SYSCTL_OUT: partial copy + ENOMEM */
        memcpy(oldp, v, *oldlenp);
        *oldlenp = need;
        errno = ENOMEM;
        return -1;
    }
    memcpy(oldp, v, need);
    *oldlenp = need;
    return 0;
}

/* 1 = answered here (the return code is in *rc); 0 = the kernel answers */
static int ai_answer(const char *name, void *oldp, size_t *oldlenp, int *rc) {
    int kind, i = ai_lookup(name, &kind);
    char b[256];
    int v;
    switch (kind) {
    case AI_INT:
        v = g_tab[i].ival;
        *rc = ai_out(&v, sizeof v, oldp, oldlenp);
        return 1;
    case AI_STR:
        *rc = ai_out(g_tab[i].sval, strlen(g_tab[i].sval) + 1, oldp, oldlenp);
        return 1;
    case AI_HIDE:
        errno = ENOENT; *rc = -1;
        return 1;
    case AI_FAMILY: case AI_SUBFAMILY:
        ai_brand(b, sizeof b);
        v = (int)(kind == AI_FAMILY ? ai_family_for(b) : ai_subfamily_for(b));
        *rc = ai_out(&v, sizeof v, oldp, oldlenp);
        return 1;
    case AI_PERFNAME: {
        size_t l = sizeof b;
        if (sysctlbyname(name, b, &l, 0, 0) != 0) return 0;            /* the kernel's own error */
        b[sizeof b - 1] = 0;
        if (strcmp(b, "Standard")) return 0;                            /* Performance/Efficiency/... pass */
        static const char perf[] = "Performance";
        *rc = ai_out(perf, sizeof perf, oldp, oldlenp);
        return 1;
    }
    default:
        return 0;
    }
}

/* ── the bound functions ──────────────────────────────────────────────────────────────────────────────────────── */
static int w_sysctlbyname(const char *name, void *oldp, size_t *oldlenp, void *newp, size_t newlen) {
    int rc;
    if (!newp && ai_answer(name, oldp, oldlenp, &rc)) return rc;
    return sysctlbyname(name, oldp, oldlenp, newp, newlen);
}

/* the name the kernel gives a MIB ({0,1,mib...}, what sysctl(8) uses); 0 when it has none */
static int ai_mib_name(const int *mib, u_int n, char *out, size_t on) {
    if (n < 1 || n > CTL_MAXNAME) return 0;
    int q[CTL_MAXNAME + 2];
    q[0] = 0; q[1] = 1;
    memcpy(q + 2, mib, n * sizeof *mib);
    size_t l = on - 1;
    if (sysctl(q, n + 2, out, &l, 0, 0) != 0) return 0;
    out[l < on ? l : on - 1] = 0;
    return out[0] != 0;
}

static int w_sysctl(int *mib, u_int n, void *oldp, size_t *oldlenp, void *newp, size_t newlen) {
    int rc;
    char nm[256];
    if (mib && n == 2 && (uint32_t)mib[0] == AI_SYNTH_TOP + 0u) {         /* a MIB this file handed out */
        if (newp) { errno = EPERM; return -1; }
        unsigned i = (unsigned)mib[1];
        if (i < AI_NTAB && ai_answer(g_tab[i].name, oldp, oldlenp, &rc)) return rc;
        errno = ENOENT; return -1;
    }
    /* {0,1,MIB} (the MIB's name) and {0,4,MIB} (its kind and format) for a MIB this file handed out: sysctl(8) asks
       both for every name it prints, and without them it stops at the first name only this file knows
       ("couldn't find format of oid 'hw.optional.arm64'"). The kind word is CTLTYPE | CTLFLAG_RD, as the kernel's. */
    if (mib && n == 4 && mib[0] == 0 && (mib[1] == 1 || mib[1] == 4) && (uint32_t)mib[2] == AI_SYNTH_TOP + 0u) {
        unsigned i = (unsigned)mib[3];
        if (i >= AI_NTAB || (g_tab[i].kind != AI_INT && g_tab[i].kind != AI_STR)) { errno = ENOENT; return -1; }
        if (mib[1] == 1) return ai_out(g_tab[i].name, strlen(g_tab[i].name) + 1, oldp, oldlenp);
        unsigned char fb[sizeof(uint32_t) + 4];
        uint32_t k = (g_tab[i].kind == AI_STR ? CTLTYPE_STRING : CTLTYPE_INT) | CTLFLAG_RD;
        memcpy(fb, &k, sizeof k);
        const char *f = g_tab[i].kind == AI_STR ? "A" : "I";
        memcpy(fb + sizeof k, f, 2);
        return ai_out(fb, sizeof k + 2, oldp, oldlenp);
    }
    /* {0,3} is name -> MIB: a name the kernel lacks but this file answers gets its synthetic MIB */
    if (mib && n == 2 && mib[0] == 0 && mib[1] == 3 && newp && newlen && newlen < sizeof nm) {
        memcpy(nm, newp, newlen); nm[newlen] = 0;
        int kind, i = ai_lookup(nm, &kind);
        if (kind == AI_HIDE) { errno = ENOENT; return -1; }
        rc = sysctl(mib, n, oldp, oldlenp, newp, newlen);
        if (rc == 0 || i < 0 || (kind != AI_INT && kind != AI_STR)) return rc;
        int s[2] = { (int)AI_SYNTH_TOP, i };
        return ai_out(s, sizeof s, oldp, oldlenp);
    }
    /* hw (6), machdep (7) and the sysctl node's own dynamic names (0.100 and up) are looked up by name */
    if (!newp && mib && n >= 2 && (mib[0] == CTL_HW || mib[0] == CTL_MACHDEP || (mib[0] == 0 && mib[1] >= 100)) &&
        ai_mib_name(mib, n, nm, sizeof nm) && ai_answer(nm, oldp, oldlenp, &rc))
        return rc;
    return sysctl(mib, n, oldp, oldlenp, newp, newlen);
}

static int w_sysctlnametomib(const char *name, int *mibp, size_t *sizep) {
    int kind, i = ai_lookup(name, &kind);
    if (kind == AI_HIDE) { errno = ENOENT; return -1; }
    int rc = sysctlnametomib(name, mibp, sizep);
    if (rc == 0 || errno != ENOENT || i < 0 || (kind != AI_INT && kind != AI_STR)) return rc;
    if (!mibp || !sizep || *sizep < 2) { errno = ENOMEM; return -1; }
    mibp[0] = (int)AI_SYNTH_TOP; mibp[1] = i; *sizep = 2;
    return 0;
}

static int w_uname(struct utsname *u) {
    int rc = uname(u);
    if (rc == 0) snprintf(u->machine, sizeof u->machine, "arm64");
    return rc;
}

/* host_basic_info: max_cpus, avail_cpus, memory_size, cpu_type, cpu_subtype, ... (same layout on both) */
static kern_return_t w_host_info(host_t h, host_flavor_t f, host_info_t info, mach_msg_type_number_t *cnt) {
    kern_return_t kr = host_info(h, f, info, cnt);
    if (kr == KERN_SUCCESS && f == HOST_BASIC_INFO && info && cnt && *cnt >= 5) {
        host_basic_info_t bi = (host_basic_info_t)info;
        bi->cpu_type = AI_CPU_TYPE_ARM64;
        bi->cpu_subtype = AI_CPU_SUBTYPE_ARM64E;
    }
    return kr;
}

/* ── AppleSystemInfo: the two strings its x86_64 build cannot know ─────────────────────────────────────────────── */
static void *ai_sym(const char *lib, const char *s) {
    void *h = dlopen(lib, RTLD_LAZY | RTLD_GLOBAL);
    return h ? dlsym(h, s) : 0;
}
#define AI_ASI "/System/Library/PrivateFrameworks/AppleSystemInfo.framework/Versions/A/AppleSystemInfo"
#define AI_IOKIT "/System/Library/Frameworks/IOKit.framework/Versions/A/IOKit"
#define AI_CS "/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices"

/* IODeviceTree:/product "product-name" with a trailing " (...)" removed: "Mac mini (M6)" -> "Mac mini" */
static CFStringRef ai_product_name(void) {
    unsigned (*from)(unsigned, const char *) = ai_sym(AI_IOKIT, "IORegistryEntryFromPath");
    CFTypeRef (*prop)(unsigned, CFStringRef, CFAllocatorRef, unsigned) = ai_sym(AI_IOKIT, "IORegistryEntryCreateCFProperty");
    int (*rel)(unsigned) = ai_sym(AI_IOKIT, "IOObjectRelease");
    if (!from || !prop || !rel) return 0;
    unsigned e = from(0, "IODeviceTree:/product");
    if (!e) return 0;
    CFTypeRef d = prop(e, CFSTR("product-name"), kCFAllocatorDefault, 0);
    rel(e);
    if (!d) return 0;
    char b[128] = { 0 };
    if (CFGetTypeID(d) == CFDataGetTypeID()) {
        CFIndex l = CFDataGetLength(d);
        if (l > (CFIndex)sizeof b - 1) l = sizeof b - 1;
        memcpy(b, CFDataGetBytePtr(d), (size_t)l);
    } else if (CFGetTypeID(d) == CFStringGetTypeID()) {
        CFStringGetCString(d, b, sizeof b, kCFStringEncodingUTF8);
    }
    CFRelease(d);
    char *p = strstr(b, " (");
    if (p) *p = 0;
    return b[0] ? CFStringCreateWithCString(0, b, kCFStringEncodingUTF8) : 0;
}
/* the system's own UTType description for a model identifier (CoreTypes: Mac17,15 -> its desktop marketing name) */
static CFStringRef ai_model_description(const char *model) {
    CFStringRef (*pref)(CFStringRef, CFStringRef, CFStringRef) = ai_sym(AI_CS, "UTTypeCreatePreferredIdentifierForTag");
    CFStringRef (*desc)(CFStringRef) = ai_sym(AI_CS, "UTTypeCopyDescription");
    if (!pref || !desc || !model || !model[0]) return 0;
    CFStringRef m = CFStringCreateWithCString(0, model, kCFStringEncodingUTF8);
    CFStringRef uti = m ? pref(CFSTR("com.apple.device-model-code"), m, 0) : 0;
    if (m) CFRelease(m);
    if (!uti) return 0;
    CFStringRef d = CFStringHasPrefix(uti, CFSTR("dyn.")) ? 0 : desc(uti);   /* dyn.* = the system has no such model */
    CFRelease(uti);
    return d;
}
static CFStringRef ai_marketing_name(void) {
    CFStringRef s = ai_product_name();
    if (s) return s;
    char model[64]; size_t l = sizeof model;
    if (sysctlbyname("hw.model", model, &l, 0, 0) != 0) return 0;
    model[sizeof model - 1] = 0;
    return ai_model_description(model);
}

static CFStringRef w_ASI_GetCurrentCPUDescriptionWithFormat(int fmt) {
    static CFStringRef cached;                         /* a Get: the caller does not own it; built once, kept */
    CFStringRef c = __atomic_load_n(&cached, __ATOMIC_ACQUIRE);
    if (c) return c;
    char b[256];
    ai_brand(b, sizeof b);
    if (!strncmp(b, "Apple ", 6)) {
        CFStringRef n = CFStringCreateWithCString(0, b, kCFStringEncodingUTF8);
        CFStringRef exp = 0;
        if (n && !__atomic_compare_exchange_n(&cached, &exp, n, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { CFRelease(n); n = exp; }
        if (n) return n;
    }
    CFStringRef (*nat)(int) = ai_sym(AI_ASI, "ASI_GetCurrentCPUDescriptionWithFormat");
    return nat ? nat(fmt) : 0;
}
static CFStringRef w_ASI_CopyComputerModelName(int which) {
    if (which == 0) {
        char b[256];
        ai_brand(b, sizeof b);
        CFStringRef s = !strncmp(b, "Apple ", 6) ? ai_marketing_name() : 0;   /* +1 */
        if (s) return s;
    }
    CFStringRef (*nat)(int) = ai_sym(AI_ASI, "ASI_CopyComputerModelName");
    return nat ? nat(which) : 0;                       /* never NULL where the native answer is not */
}

/* ── the hook into host.c ─────────────────────────────────────────────────────────────────────────────────────── */
/* host.c a2x_late_wrapper: an identity call -> the Apple-silicon answer above; anything else -> 0 */
void *a2x_armident_wrapper(const char *nm) {
    if (!nm || !(nm[0] == 's' || nm[0] == 'u' || nm[0] == 'h' || nm[0] == 'A')) return 0;
    if (A2X_DBGENV("ARM2X86_NO_ARMIDENT")) return 0;
    static const struct { const char *n; void *f; } t[] = {
        { "sysctl", (void *)w_sysctl }, { "sysctlbyname", (void *)w_sysctlbyname },
        { "sysctlnametomib", (void *)w_sysctlnametomib }, { "uname", (void *)w_uname },
        { "host_info", (void *)w_host_info },
        { "ASI_GetCurrentCPUDescriptionWithFormat", (void *)w_ASI_GetCurrentCPUDescriptionWithFormat },
        { "ASI_CopyComputerModelName", (void *)w_ASI_CopyComputerModelName } };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) if (!strcmp(nm, t[i].n)) return t[i].f;
    return 0;
}

/* host.c exe_guest_wanted: a fat Apple bundle whose arm64 slice a hosted (arm64) process loads, as it would on Apple
     silicon, because its x86_64 slice branches on the build architecture. SPPlatformReporter's +isAppleSiliconMac is
     [self arch] hasPrefix:@"arm", and +arch is a constant per slice ("arm64" in the arm64e one), so the x86_64 slice
     always takes the Intel table: "Processor Name: Unknown", "Model Name: Mac". 1 = load the guest slice. */
int a2x_armident_guest_bundle(const char *path) {
    if (!path || A2X_DBGENV("ARM2X86_NO_ARMIDENT")) return 0;
    static const char *const want[] = {
        "/System/Library/SystemProfiler/SPPlatformReporter.spreporter/Contents/MacOS/SPPlatformReporter", 0 };
    int hit = 0;
    for (int k = 0; want[k] && !hit; k++) hit = !strcmp(path, want[k]);
    if (!hit) return 0;
    unsigned char h[4096];
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(h, 1, sizeof h, f);
    fclose(f);
    if (n < 8 || !(h[0] == 0xca && h[1] == 0xfe && h[2] == 0xba && h[3] == 0xbe)) return 0;   /* fat only */
    unsigned na = (unsigned)h[4] << 24 | h[5] << 16 | h[6] << 8 | h[7];
    for (unsigned i = 0; i < na && 8 + (size_t)(i + 1) * 20 <= n; i++) {
        const unsigned char *a = h + 8 + (size_t)i * 20;
        if (((unsigned)a[0] << 24 | a[1] << 16 | a[2] << 8 | a[3]) == AI_CPU_TYPE_ARM64) return 1;
    }
    return 0;
}

#ifdef ARMIDENT_SELFTEST
static int fails, arms, skips;
static void arm(int ok, const char *name, const char *got) {
    arms++; if (!ok) fails++;
    printf("%s %s  [%s]\n", ok ? "ok  " : "FAIL", name, got);
}
static void skip(const char *name, const char *why) { skips++; printf("SKIP %s  [%s]\n", name, why); }
static int nat_int(const char *n, int *v) { size_t l = sizeof *v; return sysctlbyname(n, v, &l, 0, 0); }
static int w_int(const char *n, int *v) { size_t l = sizeof *v; return w_sysctlbyname(n, v, &l, 0, 0); }
static void cfs(CFStringRef s, char *b, size_t n) { b[0] = 0; if (s) CFStringGetCString(s, b, (CFIndex)n, kCFStringEncodingUTF8); }

int main(void) {
    char b[400], s1[256], s2[256];
    int v = -1, w = -1, r1, r2, e1, e2;
    size_t l;

    /* the negative control: what every guest was told before this file */
    r1 = nat_int("hw.cputype", &v);
    snprintf(b, sizeof b, "rc %d hw.cputype %d", r1, v);
    arm(r1 == 0 && v == 7, " the native bind on this x86 kernel says CPU_TYPE_X86 (7): the old answer, still firing", b);
    int tr = 0; nat_int("sysctl.proc_translated", &tr);   /* under Rosetta the kernel itself is arm64 */
    errno = 0; r1 = nat_int("hw.optional.arm64", &v); e1 = errno;
    snprintf(b, sizeof b, "rc %d errno %d", r1, e1);
    if (!tr) arm(r1 != 0 && e1 == ENOENT, " the native bind has no hw.optional.arm64 at all", b);
    else skip(" the native bind has no hw.optional.arm64 at all", "Rosetta: the kernel under it is arm64");

    v = -1; r1 = w_int("hw.cputype", &v);
    snprintf(b, sizeof b, "rc %d 0x%x", r1, v);
    arm(r1 == 0 && v == AI_CPU_TYPE_ARM64, " the guest's sysctlbyname answers hw.cputype CPU_TYPE_ARM64", b);
    v = -1; r1 = w_int("hw.cpusubtype", &v);
    snprintf(b, sizeof b, "rc %d %d", r1, v);
    arm(r1 == 0 && v == AI_CPU_SUBTYPE_ARM64E, " hw.cpusubtype is ARM64E (2), the slice this engine runs", b);
    v = -1; r1 = w_int("hw.optional.arm64", &v);
    snprintf(b, sizeof b, "rc %d %d", r1, v);
    arm(r1 == 0 && v == 1, " hw.optional.arm64 is 1", b);
    errno = 0; r1 = w_int("hw.optional.x86_64", &v); e1 = errno; w = -1; r2 = nat_int("hw.optional.x86_64", &w);
    snprintf(b, sizeof b, "guest rc %d errno %d; native rc %d value %d", r1, e1, r2, w);
    arm(r1 != 0 && e1 == ENOENT && r2 == 0 && w == 1, " hw.optional.x86_64 is absent to the guest while the kernel says 1", b);
    errno = 0; r1 = w_int("hw.optional.avx2_0", &v); e1 = errno;
    snprintf(b, sizeof b, "rc %d errno %d", r1, e1);
    arm(r1 != 0 && e1 == ENOENT, " an x86 feature name (hw.optional.avx2_0) is absent, as on Apple silicon", b);
    errno = 0; r1 = w_int("hw.optional.arm.FEAT_SME", &v); e1 = errno;
    snprintf(b, sizeof b, "rc %d errno %d", r1, e1);
    arm(r1 != 0 && e1 == ENOENT, " no optional arm feature is promised (FEAT_SME absent)", b);

    v = -1; l = 0; r1 = w_sysctlbyname("sysctl.proc_translated", 0, &l, 0, 0); r2 = w_int("sysctl.proc_translated", &v);
    snprintf(b, sizeof b, "size query rc %d len %zu; read rc %d value %d", r1, l, r2, v);
    arm(r1 == 0 && l == 4 && r2 == 0 && v == 0, " sysctl.proc_translated is 0 and a NULL buffer is told its size", b);
    v = -1; r1 = w_int("machdep.ptrauth_enabled", &v);
    snprintf(b, sizeof b, "rc %d %d", r1, v);
    arm(r1 == 0 && v == 1, " machdep.ptrauth_enabled is 1", b);

    l = sizeof s1; r1 = w_sysctlbyname("hw.machine", s1, &l, 0, 0);
    int mib[2] = { CTL_HW, HW_MACHINE }; l = sizeof s2; r2 = w_sysctl(mib, 2, s2, &l, 0, 0);
    snprintf(b, sizeof b, "byname rc %d '%s'; numeric rc %d '%s'", r1, r1 ? "" : s1, r2, r2 ? "" : s2);
    arm(r1 == 0 && r2 == 0 && !strcmp(s1, "arm64") && !strcmp(s2, "arm64"),
        " hw.machine is arm64 by name AND by the numeric MIB {CTL_HW, HW_MACHINE}", b);
    char tiny[3]; l = sizeof tiny; errno = 0; r1 = w_sysctlbyname("hw.machine", tiny, &l, 0, 0); e1 = errno;
    snprintf(b, sizeof b, "rc %d errno %d len %zu", r1, e1, l);
    arm(r1 != 0 && e1 == ENOMEM && l == 6, " a short buffer gets ENOMEM and the needed length, like the kernel", b);

    int m3[CTL_MAXNAME]; size_t mn = CTL_MAXNAME;
    r1 = w_sysctlnametomib("hw.cputype", m3, &mn); v = -1; l = sizeof v;
    r2 = r1 ? -9 : w_sysctl(m3, (u_int)mn, &v, &l, 0, 0);
    snprintf(b, sizeof b, "nametomib rc %d len %zu; sysctl rc %d 0x%x", r1, mn, r2, v);
    arm(r1 == 0 && r2 == 0 && v == AI_CPU_TYPE_ARM64, " the kernel's own MIB for hw.cputype, read through sysctl(), is arm64", b);
    mn = CTL_MAXNAME; r1 = w_sysctlnametomib("hw.optional.arm64", m3, &mn); v = -1; l = sizeof v;
    r2 = r1 ? -9 : w_sysctl(m3, (u_int)mn, &v, &l, 0, 0);
    snprintf(b, sizeof b, "nametomib rc %d mib {0x%x,%d}; sysctl rc %d value %d", r1, m3[0], m3[1], r2, v);
    arm(r1 == 0 && ((uint32_t)m3[0] == AI_SYNTH_TOP || tr) && r2 == 0 && v == 1,
        " hw.optional.arm64, which the kernel lacks, gets a MIB that reads back 1 (Rosetta: the kernel's own)", b);
    mn = CTL_MAXNAME; errno = 0; r1 = w_sysctlnametomib("machdep.cpu.vendor", m3, &mn); e1 = errno;
    snprintf(b, sizeof b, "rc %d errno %d", r1, e1);
    arm(r1 != 0 && e1 == ENOENT, " a hidden name has no MIB either", b);

    l = sizeof s1; errno = 0; r1 = w_sysctlbyname("machdep.cpu.vendor", s1, &l, 0, 0); e1 = errno;
    l = sizeof s2; r2 = sysctlbyname("machdep.cpu.vendor", s2, &l, 0, 0);
    snprintf(b, sizeof b, "guest rc %d errno %d; native '%s'", r1, e1, r2 ? "?" : s2);
    arm(r1 != 0 && e1 == ENOENT && (r2 == 0 || tr), " machdep.cpu.vendor is absent to the guest (an x86 kernel has it)", b);
    l = sizeof s1; r1 = w_sysctlbyname("machdep.cpu.brand_string", s1, &l, 0, 0);
    l = sizeof s2; r2 = sysctlbyname("machdep.cpu.brand_string", s2, &l, 0, 0);
    snprintf(b, sizeof b, "guest '%s' native '%s'", s1, s2);
    arm(r1 == 0 && r2 == 0 && !strcmp(s1, s2), " the brand string is the kernel's own (the identity extension sets it)", b);

    const char *same[] = { "hw.ncpu", "hw.physicalcpu", "hw.logicalcpu", "hw.packages" };
    int okc = 1; b[0] = 0;
    for (int k = 0; k < 4; k++) {
        v = w = -2; r1 = w_int(same[k], &v); r2 = nat_int(same[k], &w);
        okc &= r1 == 0 && r2 == 0 && v == w;
        snprintf(b + strlen(b), sizeof b - strlen(b), "%s %d/%d ", same[k], v, w);
    }
    arm(okc, " core and package counts are the machine's own: they size thread pools", b);
    int64_t mem = 0, nmem = 0; l = sizeof mem; r1 = w_sysctlbyname("hw.memsize", &mem, &l, 0, 0);
    l = sizeof nmem; r2 = sysctlbyname("hw.memsize", &nmem, &l, 0, 0);
    snprintf(b, sizeof b, "%lld / %lld", (long long)mem, (long long)nmem);
    arm(r1 == 0 && r2 == 0 && mem == nmem, " hw.memsize is the machine's own", b);

    l = sizeof s2; r2 = sysctlbyname("hw.perflevel0.name", s2, &l, 0, 0);
    l = sizeof s1; r1 = w_sysctlbyname("hw.perflevel0.name", s1, &l, 0, 0);
    snprintf(b, sizeof b, "native rc %d '%s' -> guest rc %d '%s'", r2, r2 ? "" : s2, r1, r1 ? "" : s1);
    if (r2 == 0 && !strcmp(s2, "Standard"))
        arm(r1 == 0 && !strcmp(s1, "Performance"), " the x86 kernel's one perflevel 'Standard' reads 'Performance'", b);
    else
        arm(r1 == r2 && (r1 || !strcmp(s1, s2)), " a perflevel name other than 'Standard' is the kernel's own", b);

    errno = 0; v = 99; r1 = w_sysctlbyname("hw.cputype", 0, 0, &v, sizeof v); e1 = errno;
    errno = 0; r2 = sysctlbyname("hw.cputype", 0, 0, &v, sizeof v); e2 = errno;
    snprintf(b, sizeof b, "guest rc %d errno %d; native rc %d errno %d", r1, e1, r2, e2);
    arm(r1 == r2 && e1 == e2 && r1 != 0, " a write goes to the kernel untouched (and is refused there)", b);

    struct utsname u1, u2;
    r1 = w_uname(&u1); r2 = uname(&u2);
    snprintf(b, sizeof b, "guest '%s' native '%s' sysname '%s'", u1.machine, u2.machine, u1.sysname);
    arm(r1 == 0 && r2 == 0 && !strcmp(u1.machine, "arm64") && !strcmp(u2.machine, "x86_64") && !strcmp(u1.sysname, u2.sysname),
        " uname: the guest sees arm64, a native call in the same process still sees x86_64", b);
    host_basic_info_data_t hb, hn; mach_msg_type_number_t c1 = HOST_BASIC_INFO_COUNT, c2 = HOST_BASIC_INFO_COUNT;
    kern_return_t k1 = w_host_info(mach_host_self(), HOST_BASIC_INFO, (host_info_t)&hb, &c1);
    kern_return_t k2 = host_info(mach_host_self(), HOST_BASIC_INFO, (host_info_t)&hn, &c2);
    snprintf(b, sizeof b, "guest 0x%x/%d native 0x%x/%d max_cpus %d/%d", hb.cpu_type, hb.cpu_subtype, hn.cpu_type,
             hn.cpu_subtype, hb.max_cpus, hn.max_cpus);
    arm(!k1 && !k2 && hb.cpu_type == AI_CPU_TYPE_ARM64 && hn.cpu_type == 7 && hb.max_cpus == hn.max_cpus,
        " host_info: arm64 to the guest, x86 to native, core count unchanged", b);

    /* the x86-process control: nothing above changed what native code (or any x86 process) is told */
    v = -1; r1 = nat_int("hw.cputype", &v);
    snprintf(b, sizeof b, "hw.cputype %d", v);
    arm(r1 == 0 && v == 7, " after every guest call, a native read still says x86: x86 code is untouched", b);

    /* families: measured rows assert the measurement, the derived row asserts the derivation */
    struct { const char *brand; uint32_t fam, sub; const char *src; } fr[] = {
        { "Apple M1 Pro", 0x1b588bb3, 4, "measured" }, { "Apple M4", 0x6f5129ac, 2, "measured" },
        { "Apple M6", 0x6d0ccb0c, 2, "measured" }, { "Apple M5 Ultra", 0xf76c5b1a, 5, "derived, kernel table" },
        { "Apple M5", 0x1d5a87e8, 2, "derived, kernel table" },
        { "Intel(R) Xeon(R) CPU E5-1650 v2 @ 3.50GHz", 0, 0, "not Apple: unknown" }, { "Apple M7", 0, 2, "no row: unknown" } };
    for (unsigned k = 0; k < sizeof fr / sizeof fr[0]; k++) {
        uint32_t f = ai_family_for(fr[k].brand), sb = ai_subfamily_for(fr[k].brand);
        snprintf(b, sizeof b, "0x%08x / %u (%s)", f, sb, fr[k].src);
        snprintf(s1, sizeof s1, " '%s' -> family 0x%08x subfamily %u", fr[k].brand, fr[k].fam, fr[k].sub);
        arm(f == fr[k].fam && sb == fr[k].sub, s1, b);
    }
    g_brand_override = "Apple M5 Ultra";
    v = w = -1; r1 = w_int("hw.cpufamily", &v); r2 = w_int("hw.cpusubfamily", &w);
    snprintf(b, sizeof b, "rc %d 0x%x, rc %d %d", r1, (unsigned)v, r2, w);
    arm(r1 == 0 && r2 == 0 && (uint32_t)v == 0xf76c5b1a && w == 5, " with an M5 Ultra brand, hw.cpufamily/subfamily are SOTRA / HC_HD", b);

    /* AppleSystemInfo */
    cfs(w_ASI_GetCurrentCPUDescriptionWithFormat(0), s1, sizeof s1);
    snprintf(b, sizeof b, "'%s'", s1);
    arm(!strcmp(s1, "Apple M5 Ultra"), " ASI CPU description is the Apple brand ('Unknown' natively on an x86 kernel)", b);
    CFStringRef d = ai_model_description("Mac17,15");
    cfs(d, s1, sizeof s1); if (d) CFRelease(d);
    if (s1[0]) arm(!strcmp(s1, "Mac Studio"), " this system maps Mac17,15 to 'Mac Studio'", s1);
    else skip(" this system maps Mac17,15 to 'Mac Studio'", "this OS's CoreTypes predates Mac17,15 (27.2 has it)");
    d = ai_model_description("Mac99,99"); cfs(d, s1, sizeof s1); if (d) CFRelease(d);
    arm(!s1[0], " an unknown model identifier has no description (no invented name)", s1[0] ? s1 : "none");
    char model[64]; l = sizeof model; sysctlbyname("hw.model", model, &l, 0, 0);
    CFStringRef mn0 = w_ASI_CopyComputerModelName(0), mn1 = w_ASI_CopyComputerModelName(1);
    cfs(mn0, s1, sizeof s1); cfs(mn1, s2, sizeof s2);
    snprintf(b, sizeof b, "hw.model %s: (0) '%s' (1) '%s'", model, s1, s2);
    arm(mn0 && mn1 && s1[0] && !strcmp(s2, model), " ASI model name: (0) a name, never NULL; (1) the model identifier", b);
    if (mn0) CFRelease(mn0);
    if (mn1) CFRelease(mn1);
    g_brand_override = 0;

    /* the hook itself */
    snprintf(b, sizeof b, "sysctlbyname %p malloc %p", a2x_armident_wrapper("sysctlbyname"), a2x_armident_wrapper("malloc"));
    arm(a2x_armident_wrapper("sysctlbyname") == (void *)w_sysctlbyname && !a2x_armident_wrapper("malloc") &&
        !a2x_armident_wrapper("sysctlbyname_ext") && !a2x_armident_wrapper(0), " only the named calls are rebound", b);
    setenv("ARM2X86_NO_ARMIDENT", "1", 1);
    void *off = a2x_armident_wrapper("sysctlbyname");
    int offb = a2x_armident_guest_bundle("/System/Library/SystemProfiler/SPPlatformReporter.spreporter/Contents/MacOS/SPPlatformReporter");
    unsetenv("ARM2X86_NO_ARMIDENT");
    arm(!off && !offb && a2x_armident_wrapper("sysctlbyname"), " ARM2X86_NO_ARMIDENT=1 turns the layer off, and only while set",
        off ? "still on" : "off, then on again");

    const char *pr = "/System/Library/SystemProfiler/SPPlatformReporter.spreporter/Contents/MacOS/SPPlatformReporter";
    const char *dr = "/System/Library/SystemProfiler/SPDisplaysReporter.spreporter/Contents/MacOS/SPDisplaysReporter";
    struct stat st;
    if (stat(pr, &st) == 0) {
        int a = a2x_armident_guest_bundle(pr), z = a2x_armident_guest_bundle(dr), t = a2x_armident_guest_bundle("/bin/ls");
        snprintf(b, sizeof b, "platform %d displays %d /bin/ls %d", a, z, t);
        /* on an OS whose SPPlatformReporter has no arm64 slice the predicate must say 0: the file decides */
        arm(z == 0 && t == 0, " only SPPlatformReporter is asked for its guest slice; displays and /bin/ls are not", b);
        printf("info SPPlatformReporter guest slice wanted here: %d (1 needs an arm64 slice in the file)\n", a);
    } else skip(" guest-bundle predicate", "no SPPlatformReporter on this system");

    printf("%d arms, %d failed, %d skipped\n", arms, fails, skips);
    return fails ? 1 : 0;
}
#endif
