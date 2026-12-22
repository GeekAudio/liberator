#!/usr/bin/env python3
"""AMD telemetry: unit conversions are amdgpu's own (host), and the kext exposes the readings read-only for AMD only.
  usage: test_sensors.py [--old]    (--old: the revision before telemetry, which exposed no sensor at all)
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
INC = ROOT / "xkpi/bsdcompat/include"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


C = r'''
#include <stdio.h>
#include "nmx_sensors.h"
int main(void) {
    printf("mhz %u %u %u\n", nmx_sens_mhz(240000), nmx_sens_mhz(99), nmx_sens_mhz(0));
    printf("power %u %u %u %u\n", nmx_sens_power_mw(0), nmx_sens_power_mw(45 << 8), nmx_sens_power_mw((45 << 8) | 0x80), nmx_sens_power_mw((7 << 8) | 0xff));
    struct nmx_sensors a = { 0, 0, 0, 0, 0, 0, 45500, 0 }, b = a, c = a; b.power_mw = 45499; c.power_mw = 0;
    nmx_sens_coarsen(&a); nmx_sens_coarsen(&b); nmx_sens_coarsen(&c);
    printf("coarse %u %u %u\n", a.power_mw, b.power_mw, c.power_mw);
    printf("cache %d %d %d %d\n", nmx_sens_cache_ok(5999999999ull, 5000000000ull), nmx_sens_cache_ok(6000000000ull, 5000000000ull),
           nmx_sens_cache_ok(100, 0), nmx_sens_cache_ok(4000000000ull, 5000000000ull));
    return 0; }
'''


PRE = "31b8848"        # the revision before the review fixes (probe open to any process, no lock across the read)


def review_checks(kx, sens):
    probe = kx[kx.index('d->getObject("nullmoth-sensors-probe")'):]
    probe = probe[:probe.index("return kIOReturnSuccess;" + chr(10) + "    }") + 40]
    check("the probe is for administrators and refuses anyone else before it reads anything",
          "clientHasPrivilege(current_task(), kIOClientPrivilegeAdministrator)" in probe
          and probe.index("clientHasPrivilege") < probe.index("nmx_telemetry"))
    check("a reading is reused for a second and its power is rounded to a watt",
          "nmx_sens_cache_ok(now, sensAt_)" in probe and "nmx_sens_coarsen(&sens_)" in probe)
    check("dev_ and attach_ are checked and the device read with the device lock held the whole time",
          probe.index("IOLockLock(devLock_)") < probe.index("dev_ != nullptr && attach_ == 1") < probe.index("nmx_telemetry(dev_")
          < probe.index("IOLockUnlock(devLock_)"))
    stop = kx[kx.index("void NMXGPU::stop("):]
    stop = stop[:stop.index("IOService::stop(provider);")]
    check("stop() clears dev_ and sets attach_ -1 under the device lock, before the device is detached",
          stop.rindex("IOLockLock(devLock_)", 0, stop.index("dev_ = nullptr")) < stop.index("dev_ = nullptr") < stop.index("attach_ = -1")
          < stop.index("IOLockUnlock(devLock_)", stop.index("attach_ = -1")) < stop.index("nmx_port_detach("))
    ps = kx[kx.index("IOReturn NMXGPU::setPowerState"):]
    ps = ps[:ps.index("return kIOPMAckImplied;" + chr(10) + "}")]
    check("a power transition holds the device lock from start to finish, so a sensor read cannot overlap it",
          ps.index("IOLockLock(devLock_)") < ps.index("nmx_port_power(dev_") < ps.rindex("IOLockUnlock(devLock_)")
          and ps.count("IOLockUnlock(devLock_)") == ps.count("return kIOPMAckImplied;"))
    check("the port holds a reference on the DRM device across the read, so an unplug or detach waits",
          "drm_dev_enter(drm, &idx)" in sens and sens.count("drm_dev_exit(idx)") >= 3)
    check("a GPU reset cannot run during the read, and none is started during one (the reset domain's read lock)",
          "down_read_trylock(&adev->reset_domain->sem)" in sens and sens.count("up_read(&adev->reset_domain->sem)") >= 2)
    check("the suspend flag is read under the power-management mutex",
          sens.index("mutex_lock(&adev->pm.mutex)") < sens.index("adev->in_suspend") < sens.index("mutex_unlock(&adev->pm.mutex)"))


def main():
    old = "--old" in sys.argv
    if "--pre-review" in sys.argv:
        kx = subprocess.run(["git", "-C", str(ROOT), "show", f"{PRE}:xkpi/xnu/nmx_kext.cpp"], capture_output=True, text=True).stdout
        sens = subprocess.run(["git", "-C", str(ROOT), "show", f"{PRE}:xkpi/override/amd/nmx_amdgpu_sensors.c"], capture_output=True, text=True).stdout
        try:
            review_checks(kx, sens)
        except ValueError as e:
            check("the review fixes exist in this revision", False, str(e))
        print(f"before the review fixes: {bad} failing")
        sys.exit(1 if bad else 0)
    kx = (ROOT / "xkpi/xnu/nmx_kext.cpp").read_text() if not old else subprocess.run(
        ["git", "-C", str(ROOT), "show", "c790e76:xkpi/xnu/nmx_kext.cpp"], capture_output=True, text=True).stdout
    check("the GPU service answers a read-only sensor probe", "nullmoth-sensors-probe" in kx)
    if old:
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        (t / "s.c").write_text(C)
        r = subprocess.run(["cc", "-std=gnu11", "-w", f"-I{INC}", "-o", str(t / "s"), str(t / "s.c")], capture_output=True, text=True)
        if r.returncode:
            sys.exit(r.stderr[:2000])
        out = subprocess.run([str(t / "s")], capture_output=True, text=True).stdout.splitlines()
    check("a clock of 240000 (10 kHz units) is 2400 MHz, as amdgpu's dump prints value/100", out[0] == "mhz 2400 0 0", out[0])
    check("average power is 24.8 fixed-point watts: 45 W, 45.5 W, 7.996 W, 0",
          out[1] == "power 0 45000 45500 7996", out[1])
    sens = (ROOT / "xkpi/override/amd/nmx_amdgpu_sensors.c").read_text()
    check("power is rounded to a whole watt (45.5 W -> 46, 45.499 -> 45, 0 -> 0)", out[2] == "coarse 46000 45000 0", out[2])
    check("a reading is reused for under a second, not at a second, not when never taken, not if the clock went back",
          out[3] == "cache 1 0 0 0", out[3])
    review_checks(kx, sens)
    for what in ("GPU_TEMP", "GPU_LOAD", "GFX_SCLK", "GFX_MCLK", "VDDGFX", "GPU_AVG_POWER"):
        check(f"the sensor {what} is read through amdgpu's power-management interface", f"AMDGPU_PP_SENSOR_{what}" in sens)
    check("telemetry only reads: no register write, no sensor set, no power-state call",
          not any(w in sens for w in ("WREG", "amdgpu_dpm_set", "amdgpu_dpm_force", "_store", "write_sensor")))
    check("a GPU that is not amdgpu, or is suspended, is refused, not read",
          'strcmp(drm->driver->name, "amdgpu") != 0' in sens and "adev->in_suspend" in sens)
    probe = kx[kx.index("nullmoth-sensors-probe"):]
    probe = probe[:probe.index("return kIOReturnSuccess;" + chr(10) + "    }") + 40]
    check("the kext answers only for an AMD GPU whose attach finished", "AMD_VENDOR" in probe and "attach_ == 1" in probe)
    print(f"current: {'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)


main()
