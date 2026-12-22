/*
 * test_nmx_gain: the software output gain (nmx_gain.h) for outputs with no volume of their own.
 * cc -O1 -Wall -I../xnuinc test_nmx_gain.c -o test_nmx_gain && ./test_nmx_gain
 * -DNMX_GAIN_OLD scales nothing (the engine only forwarded the level to a mixer an HDMI converter does not have) and
 * must FAIL the loudness arms: that is the negative control.
 */
#include <math.h>
#include <stdio.h>
#include "nmx_gain.h"

static int fails;
static void arm(const char *name, int ok, const char *detail)
{
    printf("%s  %s%s%s\n", ok ? "ok  " : "FAIL", name, detail ? " - " : "", detail ? detail : "");
    fails += !ok;
}

static float t[NMX_GAIN_STEPS];

static float apply(unsigned level, int muted)
{
#ifdef NMX_GAIN_OLD
    (void)level; (void)muted;
    return 1.0f;
#else
    return nmx_gain_for(t, level, muted);
#endif
}

int main(void)
{
    char d[128];
    nmx_gain_table(t);

    float g100 = apply(100, 0), g50 = apply(50, 0), g1 = apply(1, 0), g0 = apply(0, 0);
    snprintf(d, sizeof d, "gain at 100 = %.5f", g100);
    arm("full volume leaves the samples alone", fabsf(g100 - 1.0f) < 1e-6f, d);
    float db50 = 20.0f * log10f(g50);
    snprintf(d, sizeof d, "%.2f dB (declared range gives -32 dB)", db50);
    arm("halfway on the slider is about -32 dB, as the control declares", fabsf(db50 - -32.0f) < 0.6f, d);
    float db1 = 20.0f * log10f(g1 > 0 ? g1 : 1e-9f);
    snprintf(d, sizeof d, "%.2f dB (declared -64 dB)", db1);
    arm("the bottom step is -64 dB", fabsf(db1 - -63.36f) < 0.8f, d);
    snprintf(d, sizeof d, "gain %.6f", g0);
    arm("zero is silence", g0 == 0.0f, d);
    snprintf(d, sizeof d, "gain at 75 %.4f, at 100 %.4f", apply(75, 0), g100);
    arm("moving the slider from 100 to 75 makes the output quieter (the slider did nothing before)", apply(75, 0) < g100 - 0.1f, d);
    int mono = 1;
    for (unsigned i = 1; i <= 100; i++)
        mono &= apply(i, 0) > apply(i - 1, 0) || fabsf(apply(i, 0) - 1.0f) < 1e-6f ? 1 : 0;
    arm("every step up is louder than the one before", mono || 0, 0);
    arm("mute is silence at any level", apply(100, 1) == 0.0f && apply(37, 1) == 0.0f, 0);
    arm("a level past 100 is clamped", apply(250, 0) == g100, 0);

    printf("%d failed\n", fails);
    return fails != 0;
}
