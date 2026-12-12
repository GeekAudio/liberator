/* Swift instantiates a writable key path once, then calls the
   captured getter and setter for every projection and writeback. Relative
   addresses copied into the native object no longer have a patchable
   image cell. Bind only the arm64e single-component pattern with two
   direct accessors and no captured arguments, before instantiation. */
static void bind_keypath_accessors(const struct image *im) {
    const struct section64 *types = im->keypath_types, *cache = im->keypath_cache;
    if (!types || !cache || cache->size < 8 || !im->swift_const || (im->swift_const & 7)) return;
    unsigned bound = 0;
    int32_t r[10];
    for (uintptr_t p = im->swift_const; p < im->swift_const_end &&
         im->swift_const_end - p >= sizeof r; p += 8) {
        memcpy(r, (const void *)p, sizeof r);
        /* Cache, reserved, root and leaf type references, optional KVC
           string, buffer header, computed component, ID, get, set. */
        if (r[1] || (uint32_t)r[5] != 0x80000010u) continue;
        int32_t component = r[6];
#if defined(A2X_CONTROL_CENTER)
        /* ControlCenter also projects value types through mutating
           setters. The base remains an indirect argument in both cases. */
        component &= ~0x00800000;
#endif
        if (component != 0x02400000 && component != 0x02400001) continue;
        uintptr_t slot = p + r[0];
        if ((slot & 7) || slot - (cache->addr + im->slide) > cache->size - 8) continue;
        uintptr_t typeref = types->addr + im->slide;
        if (!(r[2] & 1) || !(r[3] & 1) ||
            p + 8 + (r[2] & ~1) - typeref >= types->size ||
            p + 12 + (r[3] & ~1) - typeref >= types->size) continue;
        /* The ID is used for equality. Check it but leave it unchanged. */
        unsigned i;
        for (i = 7; i < 10; ++i) {
            uintptr_t fn = p + i * 4 + r[i];
            if ((fn & 3) || fn < im->swift_text || fn >= im->swift_text_end ||
                !is_function_start(fn)) break;
        }
        if (i != 10) continue;
        for (i = 8; i < 10; ++i) {
            uintptr_t cell = p + i * 4, fn = cell + r[i];
            uintptr_t stub = swift_witness_stub(im, fn);
            if (!stub || stub == fn) break;
            long delta = (long)stub - (long)cell;
            if (delta < INT32_MIN || delta > INT32_MAX) break;
            r[i] = (int32_t)delta;
        }
        if (i != 10) continue;
        memcpy((void *)(p + 32), r + 8, 8);
        ++bound;
        p += sizeof r - 8;
    }
    if (bound && A2X_DBGENV("ARM2X86_HOST_TRACE"))
        fprintf(a2x_errf(), "[host] bound %u Swift key path pairs\n", bound);
}
