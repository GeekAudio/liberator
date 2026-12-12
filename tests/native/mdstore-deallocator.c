#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#ifdef NATIVE_MDSTORE_PROBE
#define NATIVE_PROBE
#include "block-boundary.c"
#include <dlfcn.h>
__attribute__((constructor)) static void load_metadata(void) {
    assert(
        dlopen("/System/Library/PrivateFrameworks/MetadataUtilities.framework/Versions/A/MetadataUtilities",
               RTLD_LAZY | RTLD_GLOBAL));
}
#else
#include <CoreFoundation/CoreFoundation.h>
#include <stdlib.h>
extern void FaultProbeBegin(void);
extern unsigned FaultProbeEnd(void);
extern CFTypeRef _MDStoreOIDArrayCreateWithDeallocator(CFAllocatorRef, const void *, uint32_t,
                                                       void (^)(void));
int main(void) {
    __block unsigned released = 0;
    CFTypeRef objects[40];
    FaultProbeBegin();
    for (unsigned i = 0; i < 40; i++) {
        uint64_t *bytes = calloc(2, sizeof *bytes);
        assert(bytes);
        objects[i] = _MDStoreOIDArrayCreateWithDeallocator(NULL, bytes, 2, ^{
          free(bytes);
          released++;
        });
        assert(objects[i]);
    }
    assert(!released);
    for (unsigned i = 0; i < 40; i++)
        CFRelease(objects[i]);
    unsigned faults = FaultProbeEnd();
    printf("Real MDStore deallocator: releases=%u recoverable_faults=%u\n", released, faults);
    fflush(stdout);
    assert(released == 40 && faults == 0);
    puts("PASS: real MetadataUtilities ownership and 40 deferred deallocator lifetimes");
}
#endif
