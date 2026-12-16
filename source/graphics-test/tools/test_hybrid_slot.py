#!/usr/bin/env python3
"""A hybrid laptop's NVIDIA head 4 is the primary panel only: with independent outputs a second monitor on the AMD/Intel GPU
is an ordinary output and does not answer the NVIDIA driver's scan-out request.
  usage: test_hybrid_slot.py
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


CPP = r'''
#include <cstdio>
#include "nmx_hybrid.h"
int main() {
    printf("%d %d %d %d %d\n", nmx_hybrid_level_for_slot(1, -1), nmx_hybrid_level_for_slot(1, 0), nmx_hybrid_level_for_slot(1, 1),
           nmx_hybrid_level_for_slot(1, 3), nmx_hybrid_level_for_slot(0, 0));
    NMXVramRequest r = {}; r.version = NMX_HYBRID_VRAM_ABI;
    int lvl = nmx_hybrid_level_for_slot(1, 2);
    printf("second=%d\n", nmx_hybrid_scanout_reply(lvl, &r, 0x1000, 1920, 1080, 7680));
    lvl = nmx_hybrid_level_for_slot(1, 0);
    printf("primary=%d\n", nmx_hybrid_scanout_reply(lvl, &r, 0x1000, 1920, 1080, 7680));
    return 0; }
'''

with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t)
    (t / "h.cpp").write_text(CPP)
    r = subprocess.run(["c++", "-std=c++17", "-w", f"-I{ROOT / 'xkpi/xnu'}", "-o", str(t / "h"), str(t / "h.cpp")], capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr[:2000])
    out = subprocess.run([str(t / "h")], capture_output=True, text=True).stdout.splitlines()
check("hybrid applies to the shared buffer (-1) and the primary slot (0), not to slots 1 and up, and not when off", out[0] == "1 1 0 0 0", out[0])
check("a second output answers the scan-out request with 'off', the primary with ok", out[1] == f"second={-3}" and out[2] == "primary=0", f"{out[1]} {out[2]}")
fb = (ROOT / "xkpi/xnu/nmx_fb.cpp").read_text()
check("the framebuffer decides hybrid through its slot", "nmx_hybrid_level_for_slot(nmx_hybrid_level(present, lv), fSlot)" in fb)
check("the slot is set before the framebuffer starts (the manager calls setSlot first)",
      fb.index("fb->setSlot(sl)") < fb.index("fb->start(m->gpu)"))
print(f"{'FAILED' if bad else 'all passed'} ({bad} failing)")
sys.exit(1 if bad else 0)
