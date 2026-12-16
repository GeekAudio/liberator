#!/usr/bin/env python3
"""AV1 film grain synthesis (video/nmx_filmgrain.h): properties that need nothing else, and, with DAV1D_DIR (a dav1d source tree
built with meson into DAV1D_DIR/bld, static, bitdepths 8 and 16), a sample-for-sample comparison against dav1d's implementation on
random parameter sets and frames (tools/filmgrain_oracle.c).
  usage: test_filmgrain.py [--old]     (--old: the revision before video/nmx_filmgrain.h existed fails)
"""
import os, pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "abbc6be"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


C = r'''
#include <stdio.h>
#include "nmx_filmgrain.h"
int main(void) {
    uint8_t lut[256]; int v[3] = { 20, 100, 200 }, s[3] = { 0, 255, 64 };
    nmx_fg_scaling_lut(3, v, s, lut);
    printf("lut %d %d %d %d %d %d\n", lut[0], lut[19], lut[20], lut[60], lut[100], lut[255]);
    nmx_fg_scaling_lut(0, v, s, lut);
    printf("lut0 %d %d\n", lut[0], lut[255]);
    struct nmx_fg_rng r = { 1 }; int a = nmx_fg_rand(&r, 8), b = nmx_fg_rand(&r, 8), c2 = nmx_fg_rand(&r, 11);
    printf("rng %d %d %d reg=%u\n", a, b, c2, r.reg);
    /* identity: no scaling points means no change */
    struct nmx_fg p; memset(&p, 0, sizeof p); p.bit_depth = 8; p.seed = 1234;
    uint8_t y[64 * 64], c[64 * 32], y0[64 * 64], c0[64 * 32];
    for (int i = 0; i < 64 * 64; i++) y[i] = y0[i] = (uint8_t)(i * 7); for (int i = 0; i < 64 * 32; i++) c[i] = c0[i] = (uint8_t)(i * 3);
    nmx_fg_apply(&p, 64, 64, y, 64, c, 64);
    printf("noop %d %d\n", memcmp(y, y0, sizeof y) == 0, memcmp(c, c0, sizeof c) == 0);
    /* grain changes the picture, is deterministic, and stays inside the restricted range when asked */
    p.num_y = 2; p.y_value[0] = 0; p.y_value[1] = 255; p.y_scaling[0] = 100; p.y_scaling[1] = 100; p.grain_scaling_minus_8 = 0; p.clip_to_restricted_range = 1;
    p.ar_coeff_shift_minus_6 = 0; for (int i = 0; i < 24; i++) p.ar_y_plus_128[i] = 128;
    uint8_t y1[64 * 64], y2[64 * 64];
    memcpy(y1, y0, sizeof y1); memcpy(y2, y0, sizeof y2);
    nmx_fg_apply(&p, 64, 64, y1, 64, c, 64); nmx_fg_apply(&p, 64, 64, y2, 64, c, 64);
    int changed = 0, lo = 255, hi = 0; for (int i = 0; i < 64 * 64; i++) { changed += y1[i] != y0[i]; if (y1[i] < lo) lo = y1[i]; if (y1[i] > hi) hi = y1[i]; }
    printf("grain changed=%d same=%d lo=%d hi=%d\n", changed > 1000, memcmp(y1, y2, sizeof y1) == 0, lo, hi);
    p.seed = 99; memcpy(y2, y0, sizeof y2); nmx_fg_apply(&p, 64, 64, y2, 64, c, 64);
    printf("seed %d\n", memcmp(y1, y2, sizeof y1) != 0);
    return 0;
}
'''


def main():
    old = "--old" in sys.argv
    if old:
        r = subprocess.run(["git", "-C", str(ROOT), "cat-file", "-e", f"{BEFORE}:video/nmx_filmgrain.h"], capture_output=True)
        check("the film grain synthesis exists (video/nmx_filmgrain.h)", r.returncode == 0)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        (d / "t.c").write_text(C)
        r = subprocess.run(["cc", "-O1", "-w", f"-I{ROOT / 'video'}", "-o", str(d / "t"), str(d / "t.c")], capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-1500:]); sys.exit(1)
        (d / "cc.cpp").write_text('#include "nmx_filmgrain.h"\nint main() { struct nmx_fg p = {}; p.bit_depth = 8; unsigned char y[16 * 16] = {}, c[16 * 8] = {}; return nmx_fg_apply(&p, 16, 16, y, 16, c, 16); }\n')
        r = subprocess.run(["c++", "-std=c++17", "-Wall", "-Werror", f"-I{ROOT / 'video'}", "-o", str(d / "cc"), str(d / "cc.cpp")], capture_output=True, text=True)
        check("the header also compiles as C++ (the VideoToolbox and kext glue may include it) and runs", r.returncode == 0 and subprocess.run([str(d / "cc")]).returncode == 0, r.stderr[-300:])
        out = {l.split()[0]: l.split()[1:] for l in subprocess.run([str(d / "t")], capture_output=True, text=True).stdout.splitlines()}
        check("the scaling function: the first point's value before it, linear between points, the last point's value after (0, 0, 0 at 20, 255 at 100)",
              out["lut"][0] == "0" and out["lut"][2] == "0" and out["lut"][4] == "255" and out["lut"][5] == "64", " ".join(out["lut"]))
        check("no scaling points gives a zero table", out["lut0"] == ["0", "0"])
        check("the generator is the specification's 16-bit LFSR (taps 0, 1, 3, 12) and returns the top bits", out["rng"] == ["128", "64", "256", "reg=8192"], " ".join(out["rng"]))
        check("no scaling points: the frame is not changed", out["noop"] == ["1", "1"])
        check("grain changes most samples, is the same for the same seed, and stays inside the restricted range 16..235",
              out["grain"][0] == "changed=1" and out["grain"][1] == "same=1" and int(out["grain"][2][3:]) >= 16 and int(out["grain"][3][3:]) <= 235, " ".join(out["grain"]))
        check("a different seed gives different grain", out["seed"] == ["1"])
        dd = os.environ.get("DAV1D_DIR", "")
        if dd and (pathlib.Path(dd) / "bld/src/libdav1d.a").exists():
            exe = d / "fgo"
            r = subprocess.run(["cc", "-O1", "-w", f"-I{dd}", f"-I{dd}/bld", f"-I{dd}/include", f"-I{dd}/bld/include", f"-I{ROOT / 'video'}", "-o", str(exe),
                                str(ROOT / "tools/filmgrain_oracle.c"), f"{dd}/bld/src/libdav1d.a", "-lpthread"], capture_output=True, text=True)
            if r.returncode:
                print(r.stderr[-1500:]); sys.exit(1)
            o = subprocess.run([str(exe), "400"], capture_output=True, text=True).stdout.splitlines()
            cases = [l for l in o if l.startswith("case")]
            changed = [l for l in cases if " changed=0 " not in l]
            check("against dav1d: 400 random 8 and 10 bit frames and parameter sets are identical sample for sample (all planes)",
                  len(cases) == 400 and o[-1].startswith("ALLSAME"), o[-1])
            check("and the comparison is not vacuous: most cases changed the luma", len(changed) > 250, f"{len(changed)} of {len(cases)}")
        else:
            print("note: DAV1D_DIR not set (a dav1d tree built into DAV1D_DIR/bld): the comparison with dav1d was not run")
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


main()
