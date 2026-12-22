#!/usr/bin/env python3
"""macOS brightness reaches the panel backlight register (nmx_brightness.h, nmx_fb.cpp).

Host arms for the mapping, source arms for the wiring. With --old the framebuffer source of the revision before this change
is checked: it had no brightness parameter, so the slider and the brightness keys did nothing on a laptop panel.
  usage: test_fb_brightness.py [--old]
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
#include "nmx_brightness.h"
int main(void) {
    const uint32_t periods[] = { 255, 1000, 4096, 65535, 100000, 3 };
    int monotonic = 1, roundtrip = 1, inrange = 1;
    for (unsigned p = 0; p < sizeof periods / sizeof *periods; p++) {
        uint32_t per = periods[p], prev = 0;
        for (uint32_t l = 0; l <= 65535; l += 17) {
            uint32_t r = nmx_bl_logical_to_reg(l, per);
            if (r < prev) monotonic = 0;
            if (r > per || r < NMX_BL_FLOOR(per)) inrange = 0;
            prev = r;
            uint32_t back = nmx_bl_logical_to_reg(nmx_bl_reg_to_logical(r, per), per);
            if (back != r) roundtrip = 0;
        }
    }
    printf("monotonic=%d inrange=%d roundtrip=%d\n", monotonic, inrange, roundtrip);
    printf("zero_logical_is_lit=%d\n", nmx_bl_logical_to_reg(0, 1000) == NMX_BL_FLOOR(1000) && NMX_BL_FLOOR(1000) > 0);
    printf("max_logical_is_period=%d\n", nmx_bl_logical_to_reg(65535, 1000) == 1000);
    printf("over_range_clamps=%d\n", nmx_bl_logical_to_reg(0xFFFFFFFFu, 1000) == 1000);
    printf("unknown_period=%d\n", nmx_bl_logical_to_reg(30000, 0) == 0 && nmx_bl_reg_to_logical(5, 0) == 0);
    printf("below_floor_reads_zero=%d\n", nmx_bl_reg_to_logical(0, 1000) == 0 && nmx_bl_reg_to_logical(NMX_BL_FLOOR(1000), 1000) == 0);
    printf("half=%u\n", nmx_bl_logical_to_reg(32768, 1000));
    return 0;
}
'''
with tempfile.TemporaryDirectory() as t:
    src = pathlib.Path(t) / "t.c"
    src.write_text(C)
    exe = pathlib.Path(t) / "t"
    subprocess.run(["cc", "-std=c11", "-Wall", f"-I{INC}", str(src), "-o", str(exe)], check=True)
    out = dict(l.split("=") for l in subprocess.run([str(exe)], capture_output=True, text=True).stdout.split())
check("the register never falls under the floor or over the period, whatever the period", out["inrange"] == "1")
check("a brighter logical level never gives a dimmer register", out["monotonic"] == "1")
check("what the hardware reads back maps to the same register again", out["roundtrip"] == "1")
check("logical 0 is the dimmest lit level, never off", out["zero_logical_is_lit"] == "1")
check("logical 65535 is the full period", out["max_logical_is_period"] == "1")
check("a value above the range is clamped", out["over_range_clamps"] == "1")
check("an unknown period maps to nothing instead of dividing by zero", out["unknown_period"] == "1")
check("a register under the floor reads as the lowest logical level", out["below_floor_reads_zero"] == "1")
check("the middle of the range is a middle register", 450 <= int(out["half"]) <= 560, out["half"])

if "--old" in sys.argv:
    rev = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD~"], capture_output=True, text=True).stdout.strip()
    fb = subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:xkpi/xnu/nmx_fb.cpp"], capture_output=True, text=True).stdout
else:
    fb = (ROOT / "xkpi/xnu/nmx_fb.cpp").read_text()
check("the framebuffer has a display parameter handler for brightness", "IODisplayParameterHandler" in fb and "gIODisplayBrightnessKey" in fb)
check("the linear brightness key is offered too (CoreBrightness sets that one)", "gIODisplayLinearBrightnessKey" in fb)
check("the handler maps with the tested header", '#include "nmx_brightness.h"' in fb and "nmx_bl_logical_to_reg(" in fb)
check("the register is read back and published, never assumed", "nullmoth-backlight-probe" in fb and "nullmoth-backlight-level" in fb)
check("it sits behind nmxfb_backlight and is absent from a panel the GPU does not drive", "nmxfb_backlight" in fb and "nullmoth-fb-backlight" in fb)
check("the handler is named backlight so AppleBacklightDisplay finds it", 'setName("backlight")' in fb)
sys.exit(1 if bad else 0)
