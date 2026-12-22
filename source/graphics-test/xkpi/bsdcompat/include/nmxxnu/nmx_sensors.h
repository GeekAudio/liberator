/*
 * GPU sensor readings, read-only, in plain units. Conversions are those amdgpu's own power-management debug dump uses
 * (amdgpu_pm.c, amdgpu_debugfs_pm_info_pp): clocks are in 10 kHz units, temperature in millidegrees, average power is
 * watts in 24.8 fixed point. Pure functions, shared with the host test (tools/test_sensors.py).
 */
#ifndef NMX_SENSORS_H
#define NMX_SENSORS_H

#include <stdint.h>

#define NMX_SENS_TEMP 0x01
#define NMX_SENS_LOAD 0x02
#define NMX_SENS_SCLK 0x04
#define NMX_SENS_MCLK 0x08
#define NMX_SENS_VDDGFX 0x10
#define NMX_SENS_POWER 0x20
#define NMX_SENS_FAN 0x40

struct nmx_sensors {
    uint32_t valid;                 /* NMX_SENS_* of the fields below that were read */
    int32_t temp_mc;                /* millidegrees Celsius */
    uint32_t load_pct;
    uint32_t sclk_mhz, mclk_mhz;
    uint32_t vddgfx_mv;
    uint32_t power_mw;              /* average SoC power (including the CPU on an APU) */
    uint32_t fan_rpm;
};

static inline uint32_t nmx_sens_mhz(uint32_t v10khz) { return v10khz / 100; }
static inline uint32_t nmx_sens_power_mw(uint32_t q) { return (q >> 8) * 1000u + (q & 0xff) * 1000u / 256u; }

/*
 * Power draw follows what the CPU and GPU are doing closely enough to leak it to a process that only asks, so it is given
 * to administrators only, rounded to a whole watt, and not refreshed more than once a second: a reading is reused until
 * NMX_SENS_MIN_AGE_NS has passed.
 */
#define NMX_SENS_MIN_AGE_NS 1000000000ull

static inline void nmx_sens_coarsen(struct nmx_sensors *s)
{
    s->power_mw = (s->power_mw + 500u) / 1000u * 1000u;
}

/* 1 when the reading taken at last_ns (0 = never) is still the one to hand out at now_ns */
static inline int nmx_sens_cache_ok(uint64_t now_ns, uint64_t last_ns)
{
    return last_ns != 0 && now_ns >= last_ns && now_ns - last_ns < NMX_SENS_MIN_AGE_NS;
}

#endif
