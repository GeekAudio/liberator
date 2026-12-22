/*
 * Brightness mapping between macOS's logical range and a panel backlight register. Pure functions over plain types, shared
 * by the IOKit side (xnu/nmx_fb.cpp) and the host test (tools/test_fb_brightness.py).
 *
 * macOS drives a display's brightness as an integer from 0 to 65535 (IODisplay's brightness and linear-brightness
 * parameters). The GPU's backlight register counts from 0 to a period the driver reads from the hardware. The lowest
 * logical step must not switch the panel off, so the register never goes below the same floor the driver's own
 * backlight writer uses (a twentieth of the period, plus one): logical 0 is the dimmest lit level, 65535 the period.
 * The idea of offering the panel as a native macOS brightness control comes from luuumi-dev/nullarc; this is our own code.
 */
#ifndef NMX_BRIGHTNESS_H
#define NMX_BRIGHTNESS_H

#include <stdint.h>

#define NMX_BL_LOGICAL_MAX 0xFFFFu
#define NMX_BL_FLOOR(period) ((period) / 20u + 1u)

/* register value for a logical level; 0 when the panel's period is unknown */
static inline uint32_t nmx_bl_logical_to_reg(uint32_t logical, uint32_t period)
{
    uint32_t floor_;
    uint64_t span;

    if (period == 0)
        return 0;
    floor_ = NMX_BL_FLOOR(period);
    if (floor_ >= period)
        return period;
    if (logical > NMX_BL_LOGICAL_MAX)
        logical = NMX_BL_LOGICAL_MAX;
    span = period - floor_;
    return floor_ + (uint32_t)(((uint64_t)logical * span + NMX_BL_LOGICAL_MAX / 2) / NMX_BL_LOGICAL_MAX);
}

/* logical level for a register value read back from the hardware; a value under the floor reads as 0 */
static inline uint32_t nmx_bl_reg_to_logical(uint32_t reg, uint32_t period)
{
    uint32_t floor_;
    uint64_t span;

    if (period == 0)
        return 0;
    floor_ = NMX_BL_FLOOR(period);
    if (floor_ >= period || reg <= floor_)
        return 0;
    if (reg >= period)
        return NMX_BL_LOGICAL_MAX;
    span = period - floor_;
    return (uint32_t)(((uint64_t)(reg - floor_) * NMX_BL_LOGICAL_MAX + span / 2) / span);
}

#endif
