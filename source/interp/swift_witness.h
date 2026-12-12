/* Bind verified resilient protocol requirements before
   swift_registerProtocolConformances. Swift builds the actual witness tables
   outside the mapped image. The absolute-cell fast path cannot reach them, and
   AnyHashable otherwise takes a fetch fault on every comparison and hash.
   Only the loader's private copy of the relative entries is changed. */
static int hash_requirement(const int32_t *field, const void *symbol) {
    /* RelativeIndirectablePointer to a bound protocol or requirement descriptor. */
    if (!symbol || !(*field & 1)) return 0;
    uintptr_t slot = (uintptr_t)field + (*field & ~1);
    if ((slot & 7) || !img_has(0, slot) || !img_has(0, slot + 7)) return 0;
    const void *bound;
    memcpy(&bound, (const void *)slot, sizeof bound);
    return bound == symbol;
}

/* The existing layout-string redirect keeps its full allocation. If there
   is no room, native callers still take the normal fault path. */
static unsigned long swift_witness_stub(const struct image *im, uintptr_t fn) {
    if ((fn & 3) || fn < im->swift_text || fn >= im->swift_text_end || !is_function_start(fn)) return fn;
    return __arm2x86_cb_near(fn, NEAR_SLOTS - A2X_RELCELL_MAX);
}

static void bind_resilient_witnesses(void) {
    const struct image *im = &g_img[0];
    const struct objc_secs *o = &im->objc;
    if (!o->nsw_proto || !im->swift_const || (o->sw_proto & 3) ||
        !img_has(0, o->sw_proto) || o->nsw_proto > im->vmend - o->sw_proto) return;

    const void *eq = dlsym(RTLD_DEFAULT, "$sSQMp");
    const void *hash = dlsym(RTLD_DEFAULT, "$sSHMp");
    const void *equal = dlsym(RTLD_DEFAULT, "$sSQ2eeoiySbx_xtFZTq");
    const void *methods[] = {
        dlsym(RTLD_DEFAULT, "$sSHSQTb"), /* associated conformance, not code */
        dlsym(RTLD_DEFAULT, "$sSH9hashValueSivgTq"),
        dlsym(RTLD_DEFAULT, "$sSH4hash4intoys6HasherVz_tFTq"),
        dlsym(RTLD_DEFAULT, "$sSH13_rawHashValue4seedS2i_tFTq")
    };
#if defined(A2X_CONTROL_CENTER)
    /* EnvironmentKey uses an associated type followed by defaultValue
       (an indirect result) and _valuesEqual. Never redirect the type. */
    const void *env = dlsym(RTLD_DEFAULT, "$s7SwiftUI14EnvironmentKeyMp");
    const void *env_methods[] = {
        dlsym(RTLD_DEFAULT, "$s5Value7SwiftUI14EnvironmentKeyPTl"),
        dlsym(RTLD_DEFAULT, "$s7SwiftUI14EnvironmentKeyP12defaultValue0F0QzvgZTq"),
        dlsym(RTLD_DEFAULT, "$s7SwiftUI14EnvironmentKeyP12_valuesEqualySb5ValueQz_AFtFZTq")
    };
    unsigned env_bound = 0;
#endif
    unsigned n = 0;
    const int32_t *list = (const int32_t *)o->sw_proto;
    for (size_t i = 0; i < o->nsw_proto / 4; i++) {
        uintptr_t p = (uintptr_t)&list[i] + list[i];
        if ((p & 3) || p < im->swift_const || p > im->swift_const_end || im->swift_const_end - p < 20) continue;
        int32_t *desc = (int32_t *)p;
        /* No conditional requirements or retroactive context. The resilient
           requirement count follows the four-word conformance header. */
        if (desc[2] || desc[3] != 0x30000) continue;
        unsigned count = desc[4];
#if defined(A2X_CONTROL_CENTER)
        const void *protocol;
        const void **requirements;
        switch (count) {
            case 1: protocol = eq; requirements = &equal; break;
            case 4: protocol = hash; requirements = methods; break;
            case 3: protocol = env; requirements = env_methods; break;
            default: continue;
        }
#else
        if (count != 1 && count != 4) continue;
#endif
        if (im->swift_const_end - p < 20 + count * 8) continue;
#if defined(A2X_CONTROL_CENTER)
        if (!hash_requirement(desc, protocol)) continue;
#else
        if (!hash_requirement(desc, count == 1 ? eq : hash)) continue;
#endif
        unsigned k = 0;
        for (; k < count; k++)
#if defined(A2X_CONTROL_CENTER)
            if (!hash_requirement(desc + 5 + 2*k, requirements[k])) break;
#else
            if (!hash_requirement(desc + 5 + 2*k, count == 1 ? equal : methods[k])) break;
#endif
        if (k != count) continue;
        for (k = count == 1 ? 0 : 1; k < count; k++) {
            int32_t *cell = desc + 6 + 2*k;
            uintptr_t fn = (uintptr_t)cell + *cell;
            if (!*cell) continue;
            long delta = (long)A2X_NEAR_AT - (long)cell;
            if (delta < INT32_MIN || delta > INT32_MAX - (long)A2X_NEAR_LEN) continue;
            unsigned long stub = swift_witness_stub(im, fn);
            if (!stub || stub == fn) continue;
            *cell = (int32_t)((long)stub - (long)cell);
#if defined(A2X_CONTROL_CENTER)
            if (count == 3) { env_bound++; continue; }
#endif
            n++;
        }
    }
#if defined(A2X_CONTROL_CENTER)
    if (env_bound && A2X_DBGENV("ARM2X86_HOST_TRACE"))
        fprintf(a2x_errf(), "[host] bound %u SwiftUI environment witnesses\n", env_bound);
#endif
    if (n && A2X_DBGENV("ARM2X86_HOST_TRACE"))
        fprintf(a2x_errf(), "[host] bound %u relative Swift hash/equality witnesses\n", n);
}

/* Swift copies generic value witness templates out of the image. A later
   fault at the copy cannot safely rewrite it. Recognize the complete arm64e
   witness prefix in the original chain: eight address-diverse IA pointers
   with the Swift ABI discriminators, consecutive links up to the last one.
   The default bindings are initializeWithTake and get/storeEnumTagSinglePayload.
   Menu updates also exercise buffer initialization, destruction, copying
   and assignment. All eight take pointer/integer arguments and return at
   most one machine word. */
static void bind_value_witnesses(const struct image *im, const struct section64 *sc) {
    static const uint16_t diversity[] = { 0xda4a, 0x04f8, 0xe3ba, 0x8751, 0x48d8, 0xefda, 0x60f0, 0xa0d1 };
    if (!sc || sc->size < 88) return; /* eight functions, size, stride, flags */
    const uint8_t *raw = im->file + sc->offset;
    unsigned n = 0;
    for (size_t off = 0; off <= sc->size - 88; off += 8) {
        uint64_t chain[8];
        unsigned k;
        for (k = 0; k < 8; k++) {
            memcpy(&chain[k], raw + off + 8*k, 8);
            uint32_t hi = chain[k] >> 32;
            if ((hi & 0x8007ffffu) != (0x80010000u | diversity[k])) break;
            if (k < 7 && ((hi >> 19) & 0x7ff) != 1) break;
        }
        if (k != 8) continue;
        uintptr_t *table = (uintptr_t *)(sc->addr + im->slide + off);
        for (k = 0; k < 8; k++) {
#if !defined(A2X_SWIFT_CELLS)
            if (k < 4 || k == 5) continue;
#endif
            if (chain[k] & (1ULL << 62)) continue; /* never touch imports */
            uintptr_t fn = im->text_vmaddr + im->slide + (uint32_t)chain[k];
            if (table[k] != fn) continue; /* require an actual matching rebase */
            unsigned long stub = swift_witness_stub(im, fn);
            if (!stub || stub == fn) continue;
            table[k] = stub;
            n++;
        }
        off += 80;
    }
    if (n && A2X_DBGENV("ARM2X86_HOST_TRACE"))
        fprintf(a2x_errf(), "[host] bound %u Swift value witnesses\n", n);
}

#if defined(A2X_SWIFT_CELLS)
#include "objc_getters.h"
#include "swift_keypath.h"

/* A captured closure's deallocating destructor is called by the Swift
   runtime with swiftself. Recognize the local heap metadata in __const:
   authenticated destroy, null value witnesses, HeapLocalVariable kind,
   offset of the first capture, reference to the capture descriptor. */
static void bind_capture_destroy(const struct image *im) {
    const struct section64 *sc = im->swift_vwt[0], *desc = im->capture_desc;
    if (!sc || !desc || desc->size < 12) return;
    unsigned bound = 0;
    uint64_t r[5];
    for (size_t off = 0; off < sc->size && sc->size - off >= sizeof r; off += 8) {
        memcpy(r, im->file + sc->offset + off, sizeof r);
        /* IA, address diversity, 0xbbbf, next fixup four words away.
           Require an unauthenticated local pointer to the descriptor. */
        if ((r[0] >> 32) != 0x8021bbbf || r[1] || r[2] != 0x400 || r[3] != 16 ||
            r[4] >> 62 || (r[4] & 3)) continue;
        uintptr_t base = im->text_vmaddr + im->slide;
        uintptr_t descriptor = base + (r[4] & ((1ULL << 43) - 1));
        if (descriptor - (desc->addr + im->slide) > desc->size - 12) continue;
        uintptr_t *cell = (uintptr_t *)(sc->addr + im->slide + off);
        uintptr_t fn = base + (uint32_t)r[0];
        if (cell[0] != fn || cell[1] || cell[2] != 0x400 || cell[3] != 16 ||
            cell[4] != descriptor || (fn & 3) || fn < im->swift_text ||
            fn >= im->swift_text_end || !is_function_start(fn)) continue;
        /* As with the runtime absolute cell redirect, use a linked slot.
           Leave the limited relative range to Swift and Objective-C. */
        uintptr_t stub = __arm2x86_cb(fn);
        if (!stub || stub == fn) continue;
        cell[0] = stub;
        ++bound;
        off += sizeof r - 8;
    }
    if (bound && A2X_DBGENV("ARM2X86_HOST_TRACE"))
        fprintf(a2x_errf(), "[host] bound %u Swift capture destructors\n", bound);
}
#endif

static void bind_swift_witnesses(void) {
    const struct image *im = &g_img[0];
    if (!im->swift_text || !g_nfstart || A2X_DBGENV("A2X_CELLS_OFF")) return;
    for (unsigned i = 0; i < g_nimg; i++)
        if (img_overlaps(i, A2X_NEAR_AT, A2X_NEAR_AT + A2X_NEAR_LEN)) return;
    bind_resilient_witnesses();
    bind_value_witnesses(im, im->swift_vwt[0]);
    bind_value_witnesses(im, im->swift_vwt[1]);
#if defined(A2X_SWIFT_CELLS)
    bind_view_getters(im);
    bind_keypath_accessors(im);
    bind_capture_destroy(im);
#endif
}
