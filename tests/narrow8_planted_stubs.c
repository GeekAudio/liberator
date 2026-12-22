/* Link helpers for tests/narrow8_planted.c: the engine symbols vararg.c references but the test never calls.
   Weak, so a real definition (when this is ever linked beside the engine) wins and nothing here can shadow it. */
#include <stdio.h>
struct a64_x86va;
__attribute__((weak)) FILE *a2x_errf(void) { return stderr; }
__attribute__((weak)) int a64_valist_fixup(const char *name, unsigned long *xs, struct a64_x86va *va) { return 0; }
