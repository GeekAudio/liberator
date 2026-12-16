#!/usr/bin/env python3
"""The framebuffer's timing range (nmx_timing_range in nmx_hdr.h): the limits and the dynamic-range modes macOS reads
before it offers HDR, and that the framebuffer publishes them only with nmxfb_hdr=1.
  usage: test_fb_range.py [--old]     (--old checks the framebuffer source of the revision before this change)
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
INC = ROOT / "xkpi/bsdcompat/include"
BEFORE = "5944147"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


C = r'''
#include <stdio.h>
#include <string.h>
#include "nmx_hdr.h"
static void add(struct nmx_fb_modes *t, uint32_t w, uint32_t h, uint32_t mhz, uint32_t pclk, uint32_t ht, uint32_t vt) {
    struct nmx_fb_mode *m = &t->m[t->n++];
    memset(m, 0, sizeof *m);
    m->width = w; m->height = h; m->refresh_mhz = mhz; m->pclk_khz = pclk; m->htotal = ht; m->vtotal = vt;
}
int main(void) {
    struct nmx_fb_modes t; memset(&t, 0, sizeof t);
    add(&t, 3840, 2160, 60000, 594000, 4400, 2250);
    add(&t, 1920, 1080, 120000, 297000, 2200, 1125);
    add(&t, 1280, 720, 59940, 74176, 1650, 750);
    struct nmx_range hdr = nmx_timing_range(&t, 1, 0x30335258, 0x07, 1);   /* 10-bit buffer, SDR+HDR+PQ, BT.2020 */
    struct nmx_range sdr = nmx_timing_range(&t, 0, 0, 0x07, 1);
    struct nmx_range hlg = nmx_timing_range(&t, 1, 0x30335258, 0x08, 0);   /* HLG only, no BT.2020 */
    struct nmx_range nobuf = nmx_timing_range(&t, 1, 0, 0x04, 1);          /* no 10-bit format */
    struct nmx_range none = nmx_timing_range(NULL, 1, 0x30335258, 0x04, 1);
    printf("hdr %u %u %u %u %llu %llu %u %u\n", hdr.dynamic_range, hdr.bits, hdr.colorimetry, hdr.pixel_encoding,
           (unsigned long long)hdr.min_pclk_hz, (unsigned long long)hdr.max_pclk_hz, hdr.min_fps, hdr.max_fps);
    printf("tot %u %u\n", hdr.max_htotal, hdr.max_vtotal);
    printf("sdr %u %u %u\n", sdr.dynamic_range, sdr.bits, sdr.colorimetry);
    printf("hlg %u %u %u\n", hlg.dynamic_range, hlg.bits, hlg.colorimetry);
    printf("nobuf %u %u\n", nobuf.dynamic_range, nobuf.bits);
    printf("none %u %u %llu\n", none.dynamic_range, none.max_fps, (unsigned long long)none.max_pclk_hz);
    return 0;
}
'''


def main():
    old = "--old" in sys.argv
    src = (subprocess.run(["git", "-C", str(ROOT), "show", f"{BEFORE}:xkpi/xnu/nmx_fb.cpp"], capture_output=True, text=True).stdout
           if old else (ROOT / "xkpi/xnu/nmx_fb.cpp").read_text())
    check("the framebuffer publishes IOFBTimingRange (kIOFBTimingRangeKey) when HDR is switched on",
          "kIOFBTimingRangeKey" in src and "void enableHdr(bool on) { fHdr = on; if (on) publishRange(); }" in src)
    check("the range carries supportedDynamicRangeModes from nmx_timing_range", "supportedDynamicRangeModes = r.dynamic_range" in src)
    if old:
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        (d / "r.c").write_text(C)
        subprocess.run(["cc", "-O1", "-Wall", f"-I{INC}", str(d / "r.c"), "-o", str(d / "r")], check=True)
        o = subprocess.run([str(d / "r")], capture_output=True, text=True, check=True).stdout.split("\n")
    out = {l.split()[0]: l.split()[1:] for l in o if l}
    check("a PQ display on a 10-bit buffer lists SDR and HDR10 (3), 8 and 10 bits (6), sRGB plus BT.2020 (0x102), RGB",
          out["hdr"][:4] == ["3", "6", "258", "1"], " ".join(out["hdr"]))
    check("the pixel-clock and frame-rate limits span the whole mode table",
          out["hdr"][4:] == ["74176000", "594000000", "60", "120"], " ".join(out["hdr"][4:]))
    check("the largest totals of the table are the range's maxima", out["tot"] == ["4400", "2250"], " ".join(out["tot"]))
    check("without HDR the range is plain SDR, 8 bit, sRGB", out["sdr"] == ["1", "2", "2"], " ".join(out["sdr"]))
    check("an HLG-only display on a 10-bit buffer stays SDR-only in the range (HDR10 needs PQ) and has no BT.2020",
          out["hlg"] == ["1", "6", "2"], " ".join(out["hlg"]))
    check("no 10-bit buffer, no HDR10 and no 10-bit claim", out["nobuf"] == ["1", "2"], " ".join(out["nobuf"]))
    check("an empty mode table gives zero limits and still a valid colour description", out["none"] == ["3", "0", "0"], " ".join(out["none"]))
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


main()
