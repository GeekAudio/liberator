/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Read-only GPU telemetry for the kext's "nullmoth-sensors-probe". FreeBSD's LinuxKPI has no hwmon, so amdgpu's hwmon
 * attributes (compiled out under #ifdef __linux__) never register; the same numbers come from amdgpu's power-management
 * sensor interface that its own debug dump reads. Nothing here writes to the GPU.
 */
#include <linux/kernel.h>
#include <drm/drm_drv.h>
#include "amdgpu.h"
#include "amdgpu_dpm.h"
#include "amdgpu_reset.h"
#include "nmx_port.h"

struct drm_device *nmx_drm_of(void *devp);

static int sensor(struct amdgpu_device *adev, enum amd_pp_sensors id, uint32_t *v)
{
	int size = sizeof(*v);

	*v = 0;
	return amdgpu_dpm_read_sensor(adev, id, (void *)v, &size);
}

int nmx_telemetry(void *devp, struct nmx_sensors *out)
{
	struct drm_device *drm = nmx_drm_of(devp);
	struct amdgpu_device *adev;
	uint32_t v;
	int rpm, idx;
	bool suspended;

	memset(out, 0, sizeof(*out));
	if (drm == NULL || drm->driver == NULL || strcmp(drm->driver->name, "amdgpu") != 0)
		return ENOTSUP;
	adev = drm_to_adev(drm);
	/*
	 * Held for the whole read: a reference on the DRM device (an unplug or detach waits), the reset domain's read lock (a GPU
	 * reset waits, and a read does not start during one), and the suspend flag read under the power-management mutex. A
	 * suspend or resume driven by macOS is excluded by the kext, which holds its device lock across the transition.
	 */
	if (!drm_dev_enter(drm, &idx))
		return ENODEV;
	if (adev->reset_domain == NULL || !down_read_trylock(&adev->reset_domain->sem)) {
		drm_dev_exit(idx);
		return EBUSY;
	}
	mutex_lock(&adev->pm.mutex);
	suspended = adev->in_suspend || !adev->pm.dpm_enabled;
	mutex_unlock(&adev->pm.mutex);
	if (suspended) {
		up_read(&adev->reset_domain->sem);
		drm_dev_exit(idx);
		return ENOTSUP;
	}
	if (!sensor(adev, AMDGPU_PP_SENSOR_GPU_TEMP, &v)) {
		out->temp_mc = (int32_t)v;
		out->valid |= NMX_SENS_TEMP;
	}
	if (!sensor(adev, AMDGPU_PP_SENSOR_GPU_LOAD, &v)) {
		out->load_pct = v;
		out->valid |= NMX_SENS_LOAD;
	}
	if (!sensor(adev, AMDGPU_PP_SENSOR_GFX_SCLK, &v)) {
		out->sclk_mhz = nmx_sens_mhz(v);
		out->valid |= NMX_SENS_SCLK;
	}
	if (!sensor(adev, AMDGPU_PP_SENSOR_GFX_MCLK, &v)) {
		out->mclk_mhz = nmx_sens_mhz(v);
		out->valid |= NMX_SENS_MCLK;
	}
	if (!sensor(adev, AMDGPU_PP_SENSOR_VDDGFX, &v)) {
		out->vddgfx_mv = v;
		out->valid |= NMX_SENS_VDDGFX;
	}
	if (!sensor(adev, AMDGPU_PP_SENSOR_GPU_AVG_POWER, &v)) {
		out->power_mw = nmx_sens_power_mw(v);
		out->valid |= NMX_SENS_POWER;
	}
	if (!amdgpu_dpm_get_fan_speed_rpm(adev, &rpm) && rpm >= 0) {
		out->fan_rpm = (uint32_t)rpm;
		out->valid |= NMX_SENS_FAN;
	}
	up_read(&adev->reset_domain->sem);
	drm_dev_exit(idx);
	return 0;
}
