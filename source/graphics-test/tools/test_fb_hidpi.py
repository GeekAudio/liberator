#!/usr/bin/env python3
"""HiDPI scaled modes through plane scaling (nmx_fb_modes.h, nmx_fb_bridge.c, nmx_fb.cpp).
Host arms for the scaled-mode table, source arms for the wiring. With --old the revision before this change is checked.
  usage: test_fb_hidpi.py [--old]"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
INC = ROOT / "xkpi/bsdcompat/include"
OLD = "--old" in sys.argv
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def show(rel):
    if OLD:
        return subprocess.run(["git", "-C", str(ROOT), "show", f"HEAD~:{rel}"], capture_output=True, text=True).stdout
    return (ROOT / rel).read_text()


hdr = show("xkpi/bsdcompat/include/nmx_fb_modes.h")
check("the table has a scaled-mode flag and an add function", "NMX_FB_MODE_SCALED" in hdr and "nmx_modes_add_hidpi" in hdr)
if "nmx_modes_add_hidpi" in hdr:
    C = r'''
#include <stdio.h>
#include <string.h>
#include "nmx_fb_modes.h"
static struct nmx_fb_mode mk(uint32_t w, uint32_t h, uint32_t clk, uint32_t ht, uint32_t vt, uint32_t flags) {
    struct nmx_fb_mode m; memset(&m, 0, sizeof m); m.width = w; m.height = h; m.pclk_khz = clk; m.htotal = ht; m.vtotal = vt; m.flags = flags;
    m.refresh_mhz = nmx_mode_refresh_mhz(clk, ht, vt, flags, 1); return m; }
int main(void) {
    struct nmx_fb_modes t; t.n = 0;
    struct nmx_fb_mode native = mk(3840, 2160, 533250, 4000, 2222, NMX_FB_MODE_PREFERRED);
    nmx_modes_add(&t, &native, 7680, 4320);
    int n = nmx_modes_add_hidpi(&t, &native, 7680, 4320);
    printf("added=%d total=%u\n", n, t.n);
    for (uint32_t i = 0; i < t.n; i++)
        printf("m %ux%u flags=%u target=%ux%u pclk=%u\n", t.m[i].width, t.m[i].height, t.m[i].flags, t.m[i].target_w, t.m[i].target_h, t.m[i].pclk_khz);
    uint32_t bw, bh; nmx_hidpi_buffer(3840, 2160, &bw, &bh); printf("buffer=%ux%u\n", bw, bh);
    /* a table that is too small a buffer for the larger sizes */
    struct nmx_fb_modes u; u.n = 0; nmx_modes_add(&u, &native, 3840, 2160);
    printf("small_buffer_added=%d\n", nmx_modes_add_hidpi(&u, &native, 3840, 2160));
    /* a real mode of a scaled size already exists */
    struct nmx_fb_modes v; v.n = 0; nmx_modes_add(&v, &native, 7680, 4320);
    struct nmx_fb_mode real = mk(3072, 1728, 330000, 3300, 1800, 0); real.refresh_mhz = native.refresh_mhz; nmx_modes_add(&v, &real, 7680, 4320);
    nmx_modes_add_hidpi(&v, &native, 7680, 4320);
    int dupes = 0; for (uint32_t i = 0; i < v.n; i++) if (v.m[i].width == 3072 && v.m[i].height == 1728) dupes++;
    printf("real_wins=%d\n", dupes == 1 && !(v.m[1].flags & NMX_FB_MODE_SCALED) );
    struct nmx_fb_mode s = t.m[1]; struct nmx_fb_modes w; w.n = 0; printf("scaled_of_scaled=%d\n", nmx_modes_add_hidpi(&w, &s, 7680, 4320));
    struct nmx_fb_mode tiny = mk(480, 300, 20000, 600, 320, NMX_FB_MODE_PREFERRED); struct nmx_fb_modes x; x.n = 0; nmx_modes_add(&x, &tiny, 7680, 4320);
    printf("tiny=%d\n", nmx_modes_add_hidpi(&x, &tiny, 7680, 4320));
    return 0; }
'''
    with tempfile.TemporaryDirectory() as t:
        src = pathlib.Path(t) / "t.c"; src.write_text(C)
        exe = pathlib.Path(t) / "t"
        subprocess.run(["cc", "-std=c11", "-Wall", f"-I{INC}", str(src), "-o", str(exe)], check=True)
        out = subprocess.run([str(exe)], capture_output=True, text=True).stdout
    check("a 4K native mode gets four scaled siblings", "added=4 total=5" in out, out.splitlines()[0])
    check("each scaled entry is flagged, keeps the target size and drops the preferred mark",
          "m 3072x1728 flags=8 target=3840x2160" in out and "m 4608x2592 flags=8 target=3840x2160" in out and "m 3840x2160 flags=1 target=0x0" in out)
    check("the scaled sizes keep the native aspect ratio and even dimensions", all(
        abs(int(w) * 2160 - int(h) * 3840) <= 3840 and int(w) % 2 == 0 and int(h) % 2 == 0 for w, h in [l.split()[1].split("x") for l in out.splitlines() if l.startswith("m ") and "flags=8" in l]))
    check("the buffer must be 133 percent of the native size", "buffer=5107x2872" in out)
    check("sizes the buffer cannot hold are not offered", "small_buffer_added=2" in out, "only the 80 and 90 percent sizes fit a native-size buffer")
    check("a real mode of a scaled size is kept, the scaled copy is not added", "real_wins=1" in out)
    check("a scaled mode is never scaled again", "scaled_of_scaled=0" in out)
    check("an output whose scaled sizes would all be under 640 wide gets nothing", "tiny=0" in out)

br = show("xkpi/override/src/nmx_fb_bridge.c")
check("the bridge offers scaled modes only with nmxfb_hidpi", "g_hidpi" in br and "nmx_fb_hidpi_options" in br)
check("a scaled mode is set on the output's real mode of the target size", "want->target_w" in br)
check("the primary plane then reads the buffer and scales it by atomic commit", "scale_primary(" in br and "ps->src_w = src_w << 16" in br and "ps->crtc_w = ms->mode->hdisplay" in br)
check("a refused scale puts the real mode back (the existing failure path)", br.find("scale_primary(fb, want.width") != -1 and "back to each output's own mode" in br)
check("per-output framebuffers do not get scaled modes (they cannot scale yet)", "collect_filtered(drm, conn" in br and br.count("if (g_hidpi) {") == 1)
fb = show("xkpi/xnu/nmx_fb.cpp")
check("macOS is told a scaled entry is valid for HiRes", "kDisplayModeValidForHiResFlag" in fb and '"nmxfb_hidpi"' in fb)
sys.exit(1 if bad else 0)
