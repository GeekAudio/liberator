/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * The integrated GPU's minimum clock, raised and put back through i915's own render-power-state code (nmx_freq_floor.h
 * decides when). On parts where the firmware's power manager (GuC SLPC) runs, intel_rps_set_min_frequency asks it; on
 * the others it writes the request itself, so nothing here touches a register.
 */
#include <linux/types.h>
#include <linux/errno.h>
#include "i915_drv.h"
#include "gt/intel_gt.h"
#include "gt/intel_rps.h"
#include "nmx_freq_floor.h"

static u32 g_saved_min;
static bool g_raised;

/* raise: lift the minimum clock `percent` of the way up the range (remembering the old one); otherwise put it back */
int nmx_i915_gpu_floor(struct drm_device *drm, int raise, unsigned int percent)
{
    struct drm_i915_private *i915;
    struct intel_rps *rps;
    int err;

    if (drm == NULL)
        return -ENODEV;
    i915 = to_i915(drm);
    rps = &to_gt(i915)->rps;
    if (!intel_rps_is_enabled(rps))
        return -ENOTSUP;
    if (raise) {
        u32 lo = intel_rps_get_min_frequency(rps);
        u32 want = nmx_floor_target_mhz(intel_rps_get_rpn_frequency(rps), intel_rps_get_rp0_frequency(rps), percent);

        if (want == 0 || want <= lo)
            return 0;
        if (!g_raised) {
            g_saved_min = lo;
            g_raised = true;
        }
        err = intel_rps_set_min_frequency(rps, want);
        return err;
    }
    if (!g_raised)
        return 0;
    g_raised = false;
    return intel_rps_set_min_frequency(rps, g_saved_min);
}
