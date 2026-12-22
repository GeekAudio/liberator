/*
 * test_nmx_match: which controllers NMXAudio takes (nmx_match.h).
 * cc -O1 -Wall -I../xnuinc test_nmx_match.c -o test_nmx_match && ./test_nmx_match
 * -DNMX_MATCH_OLD takes every audio function the way 2.7.1 to 2.8 did, and must FAIL the arms that name a codec stack
 * already in charge of an onboard controller: that is the negative control.
 */
#include <stdio.h>
#include <string.h>
#include "nmx_match.h"

static int fails;
static void arm(const char *name, int ok, const char *detail)
{
    printf("%s  %s%s%s\n", ok ? "ok  " : "FAIL", name, detail ? " - " : "", detail ? detail : "");
    fails += !ok;
}

static int take(unsigned vendor, int layout, int alc, int arg, int prop, const char **why)
{
#ifdef NMX_MATCH_OLD
    (void)vendor; (void)layout; (void)alc; (void)arg; (void)prop; *why = "class match";
    return 1;
#else
    nmx_match_in in = { vendor, layout, alc, arg, prop };
    return nmx_match_decide(&in, why);
#endif
}

int main(void)
{
    const char *w;
    char d[128];
    int r;

    r = take(0x10de, 0, 0, -1, -1, &w);
    arm("the NVIDIA HDMI/DP function is taken", r == 1, w);
    r = take(0x10de, 1, 1, -1, -1, &w);
    arm("the NVIDIA function is taken even on a machine that runs another codec stack on its onboard audio", r == 1, w);
    r = take(0x8086, 1, 0, -1, -1, &w);
    snprintf(d, sizeof d, "%s", w);
    arm("an Intel controller with only a layout-id is taken: AppleHDA is gone and nothing else reads it", r == 1, d);
    r = take(0x8086, 1, 1, -1, -1, &w);
    arm("an Intel controller with a layout-id and alcverbs on the boot line (a patched AppleALC stack) is left alone", r == 0, w);
    r = take(0x8086, 0, 1, -1, -1, &w);
    arm("an onboard controller with alcverbs/alcid on the boot line is left alone", r == 0, w);
    r = take(0x1022, 1, 0, -1, -1, &w);
    arm("an AMD controller with only a layout-id is taken", r == 1, w);
    r = take(0x8086, 0, 0, -1, -1, &w);
    arm("an onboard controller nothing else is set up for is still taken (macOS 26 has no HD Audio driver)", r == 1, w);
    r = take(0x8086, 1, 1, 1, -1, &w);
    arm("nmxaudio=1 takes every controller", r == 1, w);
    r = take(0x8086, 0, 0, 2, -1, &w);
    arm("nmxaudio=2 takes the NVIDIA function only", r == 0, w);
    r = take(0x10de, 0, 0, 2, -1, &w);
    arm("nmxaudio=2 still takes the NVIDIA function", r == 1, w);
    r = take(0x10de, 0, 0, 0, -1, &w);
    arm("nmxaudio=0 takes nothing", r == 0, w);
    r = take(0x8086, 1, 1, -1, 1, &w);
    arm("a controller's own nmx-audio=1 takes it despite a layout-id", r == 1, w);
    r = take(0x10de, 0, 0, -1, 0, &w);
    arm("a controller's own nmx-audio=0 leaves it alone, NVIDIA included", r == 0, w);

    printf("%d failed\n", fails);
    return fails != 0;
}
