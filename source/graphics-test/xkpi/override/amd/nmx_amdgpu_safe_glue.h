/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/* Safe attach: what the forked amdgpu sources and the kext call (nmx_amdgpu_safe_glue.c). */
#ifndef NMX_AMDGPU_SAFE_GLUE_H
#define NMX_AMDGPU_SAFE_GLUE_H

struct amdgpu_device;

/* amdgpu_device_ip_early_init, after discovery: preflight, firmware check, block wrapping; nonzero stops the attach */
int nmx_amdgpu_safe_early(struct amdgpu_device *adev);
/* amdgpu_device_init's reset on init: 0 = amdgpu may reset; then _reset_done with the reset's result */
int nmx_amdgpu_safe_reset_gate(struct amdgpu_device *adev);
void nmx_amdgpu_safe_reset_done(struct amdgpu_device *adev, int r);
/* the bodies of psp_wait_for and __smu_cmn_poll_stat */
int nmx_amdgpu_safe_psp_wait(struct amdgpu_device *adev, uint32_t reg, uint32_t val, uint32_t mask, bool changed);
uint32_t nmx_amdgpu_safe_smu_poll(struct amdgpu_device *adev, uint32_t reg);

/* from the kext (C linkage): console 0 elsewhere, 1 on this GPU, 2 unknown; level is the opt-in level;
   allow_native lets the attach proceed on an ID Apple's own driver runs (nmxamd_native=1); registry_device is
   the registry's device-id, which a spoof may have changed (0 = none); attach_end says whether the attach worked */
void nmx_amdgpu_safe_set_policy(int console, int level, int allow_native, int registry_device);
void nmx_amdgpu_safe_attach_end(int ok);
/* hang limits (nmx_hang_policy.h): hang_ms 0 keeps amdgpu's job timeouts, force_recovery 0 keeps its recovery choice */
void nmx_amdgpu_set_hang_policy(unsigned hang_ms, int force_recovery);
extern void (*nmx_amdgpu_stage_hook)(const char *line);

#endif
