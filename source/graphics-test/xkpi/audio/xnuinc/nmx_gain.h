/*
 * Software output gain for outputs whose codec path has no volume of its own, as a pure function (tests/test_nmx_gain.c).
 *
 * An HDMI or DisplayPort converter usually has no output amplifier, so the volume the engine sent to the codec's mixer
 * changed nothing: the slider moved and the loudness stayed. The engine scales the samples itself instead. The scale
 * follows the volume control's declared range, -64 dB at 1 to 0 dB at 100, 0.64 dB a step, and 0 is silence.
 * There is no libm in the kernel, so the table is built by repeated multiplication.
 */
#ifndef NMX_GAIN_H
#define NMX_GAIN_H

#define NMX_GAIN_STEPS 101

/* 10 ^ (0.64 / 20) */
#define NMX_GAIN_STEP_RATIO 1.07646f

static inline void nmx_gain_table(float t[NMX_GAIN_STEPS])
{
    t[100] = 1.0f;
    for (int i = 99; i >= 1; i--)
        t[i] = t[i + 1] / NMX_GAIN_STEP_RATIO;
    t[0] = 0.0f;
}

static inline float nmx_gain_for(const float t[NMX_GAIN_STEPS], unsigned level, int muted)
{
    if (muted)
        return 0.0f;
    return t[level > 100 ? 100 : level];
}

#endif
