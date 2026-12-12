/* Bind the guest's resilient Equatable and Hashable requirements before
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

static void bind_hash_witnesses(void) {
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
        if (count != 1 && count != 4) continue;
        if (im->swift_const_end - p < 20 + count * 8) continue;
        if (!hash_requirement(desc, count == 1 ? eq : hash)) continue;
        unsigned k = 0;
        for (; k < count; k++)
            if (!hash_requirement(desc + 5 + 2*k, count == 1 ? equal : methods[k])) break;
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
            n++;
        }
    }
    if (n && A2X_DBGENV("ARM2X86_HOST_TRACE"))
        fprintf(a2x_errf(), "[host] bound %u relative Swift hash/equality witnesses\n", n);
}

/* Swift copies generic value witness templates out of the image. A later
   fault at the copy cannot safely rewrite it. Recognize the complete arm64e
   witness prefix in the original chain: eight address-diverse IA pointers
   with the Swift ABI discriminators, consecutive links up to the last one.
   Bind initializeWithTake and get/storeEnumTagSinglePayload. For menu
   updates also bind destroy and initializeWithCopy. The latter two are
   called for each dictionary element, including through Optional's
   value witnesses. All take pointer/integer arguments and return at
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
        for (k = 1; k < 8; k++) {
#if !defined(A2X_SWIFT_CELLS)
            if (k < 4) continue;
#endif
            if (k == 3 || k == 5 || (chain[k] & (1ULL << 62))) continue; /* never touch imports */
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

static void bind_swift_witnesses(void) {
    const struct image *im = &g_img[0];
    if (!im->swift_text || !g_nfstart || A2X_DBGENV("A2X_CELLS_OFF")) return;
    for (unsigned i = 0; i < g_nimg; i++)
        if (img_overlaps(i, A2X_NEAR_AT, A2X_NEAR_AT + A2X_NEAR_LEN)) return;
    bind_hash_witnesses();
    bind_value_witnesses(im, im->swift_vwt[0]);
    bind_value_witnesses(im, im->swift_vwt[1]);
}
