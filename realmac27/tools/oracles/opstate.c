#include <stdio.h>
#include <dlfcn.h>
int main(void) {
    void *h = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_NOW);
    unsigned long (*st)(int) = (unsigned long (*)(int))dlsym(h, "CGSServerOperationState");
    int (*mc)(void) = (int (*)(void))dlsym(h, "CGSMainConnectionID");
    if (!st || !mc) { printf("symbols missing %p %p\n", (void *)st, (void *)mc); return 1; }
    (void)mc();
    for (int k = 0; k < 8; k++) { unsigned long v = st(k); printf("state %d = 0x%lx (low byte %lu)\n", k, v, v & 0xff); }
    return 0;
}
