#!/usr/bin/env python3
"""macOS gamma tables reach the CRTC gamma LUT (nmx_fb_gamma.h, nmx_fb_bridge.c, nmx_fb.cpp).

Host arms for the table conversion (8 and 16 bit, one ramp or three, stretched to the LUT size), and source arms for the
two ends of the path. With --old the framebuffer source of the revision before gamma support is checked: it accepted the
tables and threw them away.
  usage: test_fb_gamma.py [--old]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
INC = ROOT / "xkpi/bsdcompat/include"
BEFORE = "c790e76"       # the framebuffer before this change (the history was reworded; the subject is "Tests follow ...")
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


C = r'''
#include <stdio.h>
#include <string.h>
#include "nmx_fb_gamma.h"
int main(void) {
    uint16_t r[1024], g[1024], b[1024];
    /* 16-bit identity ramp of 256 entries, three channels, to a 256-entry LUT: unchanged */
    uint16_t id[3 * 256]; for (int c = 0; c < 3; c++) for (int i = 0; i < 256; i++) id[c * 256 + i] = i * 257;
    int rc = nmx_gamma_expand(id, 3, 256, 16, r, g, b, 256);
    int same = 1; for (int i = 0; i < 256; i++) same &= r[i] == i * 257 && g[i] == i * 257 && b[i] == i * 257;
    printf("identity rc=%d same=%d\n", rc, same);
    /* the same ramp to a 1024-entry LUT: ends stay exact, monotonic */
    rc = nmx_gamma_expand(id, 3, 256, 16, r, g, b, 1024);
    int mono = 1; for (int i = 1; i < 1024; i++) mono &= r[i] >= r[i - 1];
    printf("stretch rc=%d first=%u last=%u mono=%d mid=%u\n", rc, r[0], r[1023], mono, r[512]);
    /* a 1024-entry source into 256 */
    uint16_t big[1024]; for (int i = 0; i < 1024; i++) big[i] = i * 64 + (i * 63) / 1023;
    rc = nmx_gamma_expand(big, 1, 1024, 16, r, g, b, 256);
    printf("shrink rc=%d first=%u last=%u rgb_equal=%d\n", rc, r[0], r[255], r[100] == g[100] && g[100] == b[100]);
    /* 8-bit entries are widened by replication: 0xFF -> 0xFFFF */
    uint8_t e8[256]; for (int i = 0; i < 256; i++) e8[i] = i;
    rc = nmx_gamma_expand(e8, 1, 256, 8, r, g, b, 256);
    printf("eight rc=%d last=%u at128=%u\n", rc, r[255], r[128]);
    /* three different ramps stay different */
    uint16_t rgb[3 * 4] = { 0, 100, 200, 300, 0, 1000, 2000, 3000, 0, 10, 20, 30 };
    nmx_gamma_expand(rgb, 3, 4, 16, r, g, b, 4);
    printf("channels r3=%u g3=%u b3=%u\n", r[3], g[3], b[3]);
    /* bad tables write nothing */
    for (int i = 0; i < 4; i++) r[i] = 0xBEEF;
    int e1 = nmx_gamma_expand(NULL, 3, 256, 16, r, g, b, 256), e2 = nmx_gamma_expand(id, 2, 256, 16, r, g, b, 256),
        e3 = nmx_gamma_expand(id, 3, 1, 16, r, g, b, 256), e4 = nmx_gamma_expand(id, 3, 256, 12, r, g, b, 256),
        e5 = nmx_gamma_expand(id, 3, 256, 16, r, g, b, 1), e6 = nmx_gamma_expand(id, 3, 99999, 16, r, g, b, 256);
    printf("bad %d %d %d %d %d %d untouched=%d\n", e1, e2, e3, e4, e5, e6, r[0] == 0xBEEF);
    return 0;
}
'''


def show(rev, path):
    return subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"], capture_output=True, text=True).stdout


def main():
    old = "--old" in sys.argv
    fb = show(BEFORE, "xkpi/xnu/nmx_fb.cpp") if old else (ROOT / "xkpi/xnu/nmx_fb.cpp").read_text()
    check("the framebuffer hands macOS's gamma ramps to the bridge (with nmxfb_gamma=1)",
          "nmx_fb_set_gamma(fDev, data, channels, count, width)" in fb and "nmxfb_gamma" in fb)
    check("both setGammaTable overloads are connected, not accepted and dropped",
          fb.count("return applyGamma(") == 2 and "setGammaTable(UInt32, UInt32, UInt32, void *) override { return kIOReturnSuccess; }" not in fb)
    if old:
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    br = (ROOT / "xkpi/override/src/nmx_fb_bridge.c").read_text()
    check("the bridge programs the LUT of every lit CRTC that has one, under the modeset locks",
          "crtc->funcs->gamma_set(" in br and "drm_modeset_lock_all_ctx" in br and "crtc->gamma_size < 2" in br)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        (t / "g.c").write_text(C)
        r = subprocess.run(["cc", "-std=gnu11", "-w", f"-I{INC}", "-o", str(t / "g"), str(t / "g.c")], capture_output=True, text=True)
        if r.returncode:
            sys.exit(r.stderr[:2000])
        out = subprocess.run([str(t / "g")], capture_output=True, text=True).stdout
    kv = {l.split(" ")[0]: l for l in out.splitlines()}
    check("an identity ramp of the LUT's own size comes out unchanged", "rc=0 same=1" in kv["identity"])
    check("a ramp stretched to a bigger LUT keeps its exact ends and stays monotonic",
          "first=0 last=65535 mono=1" in kv["stretch"], kv["stretch"])
    check("a ramp shrunk to a smaller LUT keeps its exact ends; one ramp serves all three colours",
          "first=0 last=65535 rgb_equal=1" in kv["shrink"], kv["shrink"])
    check("8-bit entries are widened by replication, so 0xFF is full white", "last=65535 at128=32896" in kv["eight"], kv["eight"])
    check("three different ramps stay different", "r3=300 g3=3000 b3=30" in kv["channels"], kv["channels"])
    check("a bad table (no data, two channels, one entry, 12 bits, size 1, too long) is refused and writes nothing",
          kv["bad"] == "bad -1 -1 -1 -1 -1 -1 untouched=1", kv["bad"])
    print(f"current: {'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)


main()
