#!/usr/bin/env python3
"""Late frames raise the integrated GPU's minimum clock and a quiet spell puts it back (nmx_freq_floor.h, nmx_kext.cpp,
nmx_fb_bridge.c, override/i915/nmx_i915_floor.c).
  usage: test_freq_floor.py [--old]  (with --old the kext source of the revision before this change is checked)"""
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
#include <string.h>
#include "nmx_freq_floor.h"
int main(void) {
    struct nmx_floor s; memset(&s, 0, sizeof s);
    printf("one_late=%d\n", nmx_floor_late(&s, 1, 1000));
    printf("two_late=%d\n", nmx_floor_late(&s, 1, 1100));
    printf("third_raises=%d\n", nmx_floor_late(&s, 1, 1200));
    printf("fourth_again=%d\n", nmx_floor_late(&s, 1, 1300));
    printf("tick_early=%d\n", nmx_floor_tick(&s, 2500));
    printf("tick_late_releases=%d raised=%d\n", nmx_floor_tick(&s, 3400), s.raised);
    printf("tick_after=%d\n", nmx_floor_tick(&s, 9000));
    memset(&s, 0, sizeof s);
    nmx_floor_late(&s, 1, 0); nmx_floor_late(&s, 1, 700);   /* too far apart: the window restarts */
    printf("spread_no_raise=%d\n", nmx_floor_late(&s, 1, 1400) == NMX_FLOOR_NONE && !s.raised);
    memset(&s, 0, sizeof s);
    printf("burst_raises=%d\n", nmx_floor_late(&s, 5, 50));
    printf("zero_report=%d\n", nmx_floor_late(&s, 0, 60));
    memset(&s, 0, sizeof s); nmx_floor_late(&s, 3, 0);
    nmx_floor_late(&s, 1, 1900);   /* a late frame near the end holds it longer */
    printf("held_by_late=%d\n", nmx_floor_tick(&s, 3000));
    printf("released_later=%d\n", nmx_floor_tick(&s, 3950));
    printf("target=%u %u %u %u\n", nmx_floor_target_mhz(100, 1100, 50), nmx_floor_target_mhz(100, 1100, 0),
           nmx_floor_target_mhz(100, 1100, 500), nmx_floor_target_mhz(0, 0, 50));
    printf("backwards=%u\n", nmx_floor_target_mhz(1200, 1100, 50));
    return 0;
}
'''
with tempfile.TemporaryDirectory() as t:
    src = pathlib.Path(t) / "t.c"; src.write_text(C)
    exe = pathlib.Path(t) / "t"
    subprocess.run(["cc", "-std=c11", "-Wall", f"-I{INC}", str(src), "-o", str(exe)], check=True)
    out = subprocess.run([str(exe)], capture_output=True, text=True).stdout
check("one or two late frames do not raise the clock", "one_late=0" in out and "two_late=0" in out)
check("the third late frame inside the window raises it, once", "third_raises=1" in out and "fourth_again=0" in out)
check("the floor is held until a quiet two seconds have passed", "tick_early=0" in out and "tick_late_releases=2 raised=0" in out and "tick_after=0" in out)
check("late frames spread over more than the window do not add up", "spread_no_raise=1" in out)
check("a burst of late frames in one report raises it at once", "burst_raises=1" in out and "zero_report=0" in out)
check("a late frame restarts the quiet period", "held_by_late=0" in out and "released_later=2" in out)
check("the target clock is the requested share of the range, clamped to 1-100 percent", "target=600 110 1100 0" in out, out.split("target=")[1].split()[0:4].__str__())
check("an inverted range gives no target", "backwards=0" in out)

if "--old" in sys.argv:
    src = subprocess.run(["git", "-C", str(ROOT), "show", "HEAD~:xkpi/xnu/nmx_kext.cpp"], capture_output=True, text=True).stdout
else:
    src = (ROOT / "xkpi/xnu/nmx_kext.cpp").read_text()
bridge = (ROOT / "xkpi/override/src/nmx_fb_bridge.c").read_text()
i915 = (ROOT / "xkpi/override/i915/nmx_i915_floor.c")
check("the kext takes the report only with nmxintel_floor, from any client, capped at 16 frames a report",
      '"nmxintel_floor"' in src and '"nullmoth-frame-late"' in src and "n > 16 ? 16 : n" in src
      and "kIOClientPrivilegeAdministrator" not in src[src.find('"nullmoth-frame-late"'):src.find('"nullmoth-frame-late"') + 900])
check("the kext publishes nullmoth-floor-percent only when the floor is armed (the plugin looks for it)", 'setProperty("nullmoth-floor-percent"' in src)
check("the kext's timer is taken away under the device lock and freed after it is dropped (test_floor_stop.py models the order)",
      "floorStopping_ = true" in src and src.find("floorStopping_ = true") < src.find("thread_call_free(call)"))
check("the bridge asks i915 through a weak reference (the AMD kext has none)", "nmx_i915_gpu_floor(struct drm_device *drm, int raise, unsigned int percent) __attribute__((weak))" in bridge)
check("i915's own minimum-frequency setter does the work, and the old value is put back",
      i915.exists() and "intel_rps_set_min_frequency" in i915.read_text() and "g_saved_min" in i915.read_text())
sys.exit(1 if bad else 0)
