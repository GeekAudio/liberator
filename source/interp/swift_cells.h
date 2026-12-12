/* A resolved Swift layout stores an absolute function pointer, often in
   a dynamically instantiated record. These pointers do not pass through
   the normal argument bridge. Only recognize the x86_64 Swift call sites
   whose register use and value-witness signatures were checked on 26B123. */
#include <sys/sysctl.h>

enum a2x_cell_kind {
    CELL_NONE, CELL_RELATIVE, CELL_SINGLE, CELL_MULTI, CELL_MULTI_REG,
    CELL_GET_R15, CELL_GET_R12, CELL_STORE_R12
};
static int g_swift_layout_known;
static unsigned g_swift_cell_n;

static void a2x_swift_layout_init(void) {
#if defined(__x86_64__) && defined(A2X_SWIFT_CELLS)
    char version[32];
    size_t size = sizeof version;
    g_swift_layout_known = sysctlbyname("kern.osversion", version, &size, NULL, 0) == 0
        && size == sizeof("26B123") && !memcmp(version, "26B123", size);
#endif
}

/* Called with the return PC already attributed to libswiftCore. Require
   both the enclosing function and the exact call form. The return offset
   is relative to that function, independent of the shared cache slide. */
static int a2x_swift_cell_kind(const Dl_info *di, unsigned long ret) {
    const char *s = di->dli_sname;
    const unsigned char *pc = (const unsigned char *)ret;
    unsigned long delta = ret - (unsigned long)di->dli_saddr;
    if (g_swift_layout_known && di->dli_saddr && delta >= 5) {
        if (strstr(s, "singlePayloadEnumFNResolved") && (delta == 0x2b || delta == 0x39)
            && !memcmp(pc-2, "\xff\x10", 2)) return CELL_SINGLE;
        if (strstr(s, "multiPayloadEnumFNResolved")) {
            if (delta == 0x46 && !memcmp(pc-2, "\xff\x10", 2)) return CELL_MULTI;
            if (delta == 0x51 && !memcmp(pc-2, "\xff\xd1", 2)) return CELL_MULTI_REG;
        }
        if (!strcmp(s, "$sSNsSxRzSZ6StrideRpzrlE5IndexOwxxTm") && delta == 0x21
            && !memcmp(pc-4, "\x41\xff\x57\x30", 4)) return CELL_GET_R15;
        if (!strcmp(s, "$sSNsSxRzSZ6StrideRpzrlE5IndexOwcpTm")) {
            if (delta == 0x29 && !memcmp(pc-5, "\x41\xff\x54\x24\x30", 5)) return CELL_GET_R12;
            if (delta == 0x6f && !memcmp(pc-5, "\x41\xff\x54\x24\x38", 5)) return CELL_STORE_R12;
        }
    }
    return strstr(s, "PayloadEnumFN") ? CELL_RELATIVE : CELL_NONE;
}

static int stop_rd(unsigned long, unsigned long *);

/* The fault path has already checked the exact guest function entry.
   For resolved enum tags, rax and the layout reader must name the same
   slot, with the expected tag kind in the preceding layout word.
   For value witnesses, validate the table against the type metadata
   argument before selecting getEnumTagSinglePayload (6) or
   storeEnumTagSinglePayload (7). */
static unsigned long a2x_swift_slot(int kind, const _STRUCT_X86_THREAD_STATE64 *ss, unsigned long tgt) {
    unsigned long word;
    if (kind == CELL_SINGLE || kind == CELL_MULTI || kind == CELL_MULTI_REG) {
        unsigned long cell = ss->__rax;
        if (kind == CELL_MULTI_REG && ss->__rcx != tgt) return 0;
        if (cell < 8 || (cell & 7) || !stop_rd(ss->__rsi, &word) || word != cell
            || !stop_rd(cell - 8, &word) || (word >> 56) != (kind == CELL_SINGLE ? 18 : 21)) return 0;
        return cell;
    }
    unsigned long table = kind == CELL_GET_R15 ? ss->__r15 : ss->__r12;
    unsigned long meta = kind == CELL_STORE_R12 ? ss->__rcx : ss->__rdx;
    if (!table || (table & 7) || table > ~0UL - 56 || meta < 8
        || !stop_rd(meta - 8, &word) || word != table) return 0;
    switch (kind) {
        case CELL_GET_R15: case CELL_GET_R12: return table + 48;
        case CELL_STORE_R12: return table + 56;
        default: return 0;
    }
}

/* Only a private, already writable data slot in the translated process.
   Never change page permissions. Another thread may already have installed
   the canonical callback while this thread was entering the interpreter. */
static void a2x_swift_cell_redirect(int kind, const _STRUCT_X86_THREAD_STATE64 *ss, unsigned long tgt) {
    if (g_swift_cell_n >= 8192) return;
    unsigned long cell = a2x_swift_slot(kind, ss, tgt);
    if (!cell || (cell & 7) || cell > ~0UL - 8) return;
    if (cell >= A2X_GUEST_BASE && cell < A2X_GUEST_BASE + A2X_GUEST_LEN
        && (!guest_mapped(cell, 8) || !a2x_pg_sealed
            || a2x_pg_sealed[(cell - A2X_GUEST_BASE) >> A2X_PG_SHIFT])) return;
    mach_vm_address_t start = cell;
    mach_vm_size_t size = 0;
    mach_port_t object = MACH_PORT_NULL;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    kern_return_t kr = mach_vm_region(mach_task_self(), &start, &size, VM_REGION_BASIC_INFO_64,
                                     (vm_region_info_t)&info, &count, &object);
    if (MACH_PORT_VALID(object)) mach_port_deallocate(mach_task_self(), object);
    if (kr != KERN_SUCCESS || start > cell || size < 8 || cell - start > size - 8
        || info.shared || info.protection != (VM_PROT_READ | VM_PROT_WRITE)) return;
    unsigned long *slot = (unsigned long *)cell;
    if (__atomic_load_n(slot, __ATOMIC_ACQUIRE) != tgt) return;
    unsigned long cb = __arm2x86_cb(tgt);
    if (cb && cb != tgt && __atomic_compare_exchange_n(slot, &tgt, cb, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
        g_swift_cell_n++;
}
