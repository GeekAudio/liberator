#!/usr/bin/env python3
"""Choosing a tiled or compressed scan-out modifier from the plane's list (nmx_scanout_modifier.h). Selection logic only:
the allocation that would use it is not part of this change."""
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
#include "nmx_scanout_modifier.h"
#define P(x) (unsigned long long)(x)
int main(void) {
    uint64_t gen12[] = { NMX_MOD_LINEAR, NMX_MOD_X_TILED, NMX_MOD_Y_TILED, NMX_MOD_Y_TILED_GEN12_RC_CCS, NMX_MOD_4_TILED };
    uint64_t dg2[] = { NMX_MOD_LINEAR, NMX_MOD_4_TILED, NMX_MOD_4_TILED_DG2_RC_CCS };
    uint64_t lin[] = { NMX_MOD_LINEAR };
    printf("linear_unless_producer=%llu\n", P(nmx_scanout_modifier(dg2, 3, 0, 1, 1, 8, 3840)));
    printf("linear_unless_opt_in=%llu\n", P(nmx_scanout_modifier(dg2, 3, 1, 0, 1, 8, 3840)));
    printf("tile4=%d\n", nmx_scanout_modifier(dg2, 3, 1, 1, 0, 8, 3840) == NMX_MOD_4_TILED);
    printf("ccs=%d\n", nmx_scanout_modifier(dg2, 3, 1, 1, 1, 8, 3840) == NMX_MOD_4_TILED_DG2_RC_CCS);
    printf("no_ccs_10bit=%d\n", nmx_scanout_modifier(dg2, 3, 1, 1, 1, 10, 3840) == NMX_MOD_4_TILED);
    printf("no_ccs_small=%d\n", nmx_scanout_modifier(dg2, 3, 1, 1, 1, 8, 1024) == NMX_MOD_4_TILED);
    printf("gen12_tile4_over_y=%d\n", nmx_scanout_modifier(gen12, 5, 1, 1, 0, 8, 2560) == NMX_MOD_4_TILED);
    printf("gen12_ccs_y=%d\n", nmx_scanout_modifier(gen12, 5, 1, 1, 1, 8, 2560) == NMX_MOD_Y_TILED_GEN12_RC_CCS);
    printf("only_listed=%llu\n", P(nmx_scanout_modifier(lin, 1, 1, 1, 1, 8, 3840)));
    printf("empty=%llu null=%llu\n", P(nmx_scanout_modifier(dg2, 0, 1, 1, 1, 8, 3840)), P(nmx_scanout_modifier(0, 3, 1, 1, 1, 8, 3840)));
    uint64_t x[] = { NMX_MOD_X_TILED };
    printf("x_only=%d\n", nmx_scanout_modifier(x, 1, 1, 1, 0, 8, 1920) == NMX_MOD_X_TILED);
    printf("codes=%d\n", NMX_MOD_4_TILED == 0x100000000000009ull && NMX_MOD_Y_TILED_CCS == 0x100000000000004ull);
    return 0; }
'''
with tempfile.TemporaryDirectory() as t:
    src = pathlib.Path(t) / "t.c"; src.write_text(C)
    exe = pathlib.Path(t) / "t"
    subprocess.run(["cc", "-std=c11", "-Wall", f"-I{INC}", str(src), "-o", str(exe)], check=True)
    out = subprocess.run([str(exe)], capture_output=True, text=True).stdout
check("linear unless the producer writes tiled", "linear_unless_producer=0" in out)
check("linear unless the user opted in", "linear_unless_opt_in=0" in out)
check("Tile4 is chosen when the plane lists it", "tile4=1" in out)
check("compression only with its own opt-in, 8 bits per colour and a wide enough buffer",
      "ccs=1" in out and "no_ccs_10bit=1" in out and "no_ccs_small=1" in out)
check("Tile4 beats Y-tiled on a plane that lists both", "gen12_tile4_over_y=1" in out)
check("on a plane that lists Tile4 and compressed Y, Tile4 wins even with compression wanted (CCS only pairs with its own tiling)",
      "gen12_ccs_y=0" in out)
check("a modifier the plane does not list is never returned", "only_listed=0" in out and "empty=0 null=0" in out)
check("X-tiled is the last tiled fallback", "x_only=1" in out)
check("the codes match the kernel's (fourcc_mod_code(INTEL, n))", "codes=1" in out)
sys.exit(1 if bad else 0)
