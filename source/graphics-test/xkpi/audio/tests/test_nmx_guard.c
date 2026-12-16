/*
 * test_nmx_guard: boot sequences through the NMXAudio boot guard (nmx_guard.h) against a fake NVRAM.
 * cc -O1 -Wall -I../xnuinc test_nmx_guard.c -o test_nmx_guard && ./test_nmx_guard
 * -DNMX_GUARD_OLD drives the guard as it shipped in 2.7 (no clear on a clean shutdown) and must FAIL the
 * clean-restart arms: that is the negative control.
 */
#include <stdio.h>
#include <string.h>
#include "nmx_guard.h"

static int nvram_marker;
static int m_set(void *c) { (void)c; return nvram_marker; }
static void m_write(void *c, int on) { (void)c; nvram_marker = on; }
static const nmx_guard_io io = { m_set, m_write, NULL };

/* how one boot ends */
enum { CLEAN_EARLY, CLEAN_LATE, PANIC_EARLY, PANIC_LATE };
/* one boot: returns 1 when audio came up (not parked) */
static int boot(int ends)
{
    int state = NMX_GUARD_UNCHECKED;
    int up = nmx_guard_check(&state, &io) != NMX_GUARD_PARKED;
    nmx_guard_check(&state, &io);                      /* a second controller attaching: decides nothing new */
    if (ends == CLEAN_LATE || ends == PANIC_LATE) nmx_guard_settle(&state, &io);     /* two minutes up */
#ifndef NMX_GUARD_OLD
    if (ends == CLEAN_EARLY || ends == CLEAN_LATE) nmx_guard_settle(&state, &io);    /* systemWillShutdown */
#endif
    return up;
}

static int fails;
static void arm(const char *name, int ok, const char *detail)
{
    printf("%s  %s%s%s\n", ok ? "ok  " : "FAIL", name, detail ? " - " : "", detail ? detail : "");
    fails += !ok;
}

int main(void)
{
    char d[96];
    nvram_marker = 0; boot(CLEAN_EARLY); int a = boot(CLEAN_LATE);
    snprintf(d, sizeof d, "second boot audio %s", a ? "on" : "PARKED");
    arm("a clean restart 60 s into a boot does not park audio on the next boot", a, d);

    nvram_marker = 0; boot(CLEAN_EARLY); boot(CLEAN_EARLY); a = boot(CLEAN_LATE);
    snprintf(d, sizeof d, "third boot audio %s", a ? "on" : "PARKED");
    arm("two quick clean restarts in a row still leave audio on", a, d);

    nvram_marker = 0; boot(PANIC_EARLY); a = boot(CLEAN_LATE);
    snprintf(d, sizeof d, "boot after the panic: audio %s", a ? "ON (guard did not fire)" : "parked");
    arm("a panic inside the first two minutes parks audio on the next boot", !a, d);

    nvram_marker = 0; boot(PANIC_EARLY); boot(CLEAN_LATE); a = boot(CLEAN_LATE);
    snprintf(d, sizeof d, "two boots after the panic: audio %s", a ? "on" : "PARKED");
    arm("the boot after a parked one tries audio again", a, d);

    nvram_marker = 0; boot(PANIC_LATE); a = boot(CLEAN_LATE);
    snprintf(d, sizeof d, "boot after a late panic: audio %s", a ? "on" : "PARKED");
    arm("a panic after two minutes up does not park audio (it was not audio start)", a, d);

    nvram_marker = 0; boot(CLEAN_LATE);
    snprintf(d, sizeof d, "marker after the boot: %d", nvram_marker);
    arm("a normal boot leaves no marker behind", nvram_marker == 0, d);

    { int s = NMX_GUARD_PARKED; nvram_marker = 0; int r = nmx_guard_settle(&s, &io);
      snprintf(d, sizeof d, "settle returned %d, marker %d", r, nvram_marker);
      arm("a parked boot never clears or sets anything at shutdown", r == 0 && nvram_marker == 0, d); }

    { int s = NMX_GUARD_ARMED; nvram_marker = 1; int r1 = nmx_guard_settle(&s, &io); nvram_marker = 1; int r2 = nmx_guard_settle(&s, &io);
      snprintf(d, sizeof d, "first %d, second %d", r1, r2);
      arm("the clear happens once (two-minute timer and shutdown racing)", r1 == 1 && r2 == 0, d); }

    printf("%d failed\n", fails);
    return fails != 0;
}
