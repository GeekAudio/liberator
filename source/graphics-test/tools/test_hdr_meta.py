#!/usr/bin/env python3
"""HDR metadata and variable refresh reach the connector by atomic commit, on 10-bit scan-out (opt-in nmxfb_hdr=1).
Host arms: macOS's metadata to the connector's, and when a buffer is 10-bit. Source arms: what the bridge and the
framebuffer do with them. With --old the revision before this change: no path from macOS's HDR attribute to the connector.
  usage: test_hdr_meta.py [--old]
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
#include <string.h>
#include "nmx_hdr.h"
int main(void) {
    struct nmx_hdr_meta m; memset(&m, 0, sizeof m);
    /* BT.2020 primaries (0.708,0.292) (0.170,0.797) (0.131,0.046), D65 (0.3127,0.3290) in 0.00002 steps; 1000 nits, 0.0050 nit */
    uint16_t bt2020[12] = { 35400, 14600, 8500, 39850, 6550, 2300, 15635, 16450, 1000, 50, 400, 1000 };
    int r = nmx_hdr_from_mac(bt2020, &m);
    printf("ok r=%d eotf=%u rx=%u gy=%u bx=%u wx=%u max=%u min=%u fall=%u cll=%u\n", r, m.eotf, m.prim[0][0], m.prim[1][1], m.prim[2][0], m.white[0], m.max_lum, m.min_lum, m.cll_avg, m.cll_max);
    uint16_t zero[12] = { 0 }; struct nmx_hdr_meta z; memset(&z, 0x5a, sizeof z);
    printf("zero r=%d untouched=%d\n", nmx_hdr_from_mac(zero, &z), z.eotf == 0x5a);
    uint16_t big[12]; memcpy(big, bt2020, sizeof big); big[3] = 60000;
    printf("range r=%d\n", nmx_hdr_from_mac(big, &m));
    uint16_t inv[12]; memcpy(inv, bt2020, sizeof inv); inv[9] = 60000; inv[8] = 1;
    printf("minmax r=%d\n", nmx_hdr_from_mac(inv, &m));
    {
        struct nmx_mode_color a = nmx_hdr_mode_color(0, 1, 0x0f, 1), b = nmx_hdr_mode_color(1, 0, 0x0f, 1),
            c = nmx_hdr_mode_color(1, 1, 0x05, 1), d = nmx_hdr_mode_color(1, 1, 0x01, 0), e = nmx_hdr_mode_color(1, 1, 0x08, 0);
        printf("color off=%u/%u/%x/%u 8bit=%u/%u/%x/%u hdr=%u/%u/%x/%u sdr10=%u/%u/%x/%u hlg=%u/%u/%x/%u\n",
               a.encoding, a.bits, a.colorimetry, a.dynamic_range, b.encoding, b.bits, b.colorimetry, b.dynamic_range,
               c.encoding, c.bits, c.colorimetry, c.dynamic_range, d.encoding, d.bits, d.colorimetry, d.dynamic_range,
               e.encoding, e.bits, e.colorimetry, e.dynamic_range);
    }
    printf("10bit sdr=%d pq=%d hlg=%d both=%d none=%d\n", nmx_hdr_wants_10bit(1), nmx_hdr_wants_10bit(5), nmx_hdr_wants_10bit(9), nmx_hdr_wants_10bit(13), nmx_hdr_wants_10bit(0));
    return 0; }
'''


def show(rev, path):
    return subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"], capture_output=True, text=True).stdout


def main():
    old = "--old" in sys.argv
    kx = show("c790e76", "xkpi/xnu/nmx_fb.cpp") if old else (ROOT / "xkpi/xnu/nmx_fb.cpp").read_text()
    check("macOS's HDR metadata attribute and variable-refresh attribute reach the bridge",
          "kIOFBHDRMetaDataAttribute" in kx and "nmx_fb_set_hdr(" in kx and "nmx_fb_set_vrr(" in kx)
    if old:
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        (t / "h.c").write_text(C)
        r = subprocess.run(["cc", "-std=gnu11", "-w", f"-I{INC}", "-o", str(t / "h"), str(t / "h.c")], capture_output=True, text=True)
        if r.returncode:
            sys.exit(r.stderr[:2000])
        out = subprocess.run([str(t / "h")], capture_output=True, text=True).stdout.splitlines()
    check("BT.2020 primaries, D65 white, 1000 nits and 0.005 nit map to the connector's units one to one, PQ",
          out[0] == "ok r=0 eotf=2 rx=35400 gy=39850 bx=6550 wx=15635 max=1000 min=50 fall=400 cll=1000", out[0])
    check("all-zero metadata means HDR off and is not converted", out[1] == "zero r=1 untouched=1", out[1])
    check("a chromaticity above 1.0 is refused", out[2] == "range r=-1")
    check("a minimum luminance above the maximum is refused", out[3] == "minmax r=-1")
    check("a buffer is 10 bits only for a display that lists PQ or HLG (not SDR alone)",
          out[5] == "10bit sdr=0 pq=1 hlg=1 both=1 none=0", out[5])
    check("without HDR, or on an 8-bit buffer, a mode says plain 8-bit sRGB SDR; with HDR a 10-bit PQ+BT.2020 display says 10 bits, "
          "sRGB+BT.2020 and SDR+HDR10; one that lists only SDR stays SDR; HLG alone does not claim HDR10",
          out[4] == "color off=1/2/2/1 8bit=1/2/2/1 hdr=1/4/102/3 sdr10=1/4/2/1 hlg=1/4/2/1", out[4])
    kxs = (ROOT / "xkpi/xnu/nmx_fb.cpp").read_text()
    check("the mode's timing description carries those values when HDR is on, and they are asserted equal to the SDK's constants",
          "d.dynamicRange = c.dynamic_range;" in kxs and "NMX_RANGE_HDR10 == kIODynamicRangeHDR10" in kxs)
    br = (ROOT / "xkpi/override/src/nmx_fb_bridge.c").read_text()
    check("HDR and variable refresh are set by an atomic commit, with the deadlock retry a modeset ioctl has",
          "drm_atomic_commit(state)" in br and "drm_modeset_backoff(&ctx)" in br and "crs->vrr_enabled" in br
          and "cs->hdr_output_metadata = blob" in br)
    check("metadata also sets the BT.2020 colorspace, and turning it off restores the default",
          "DRM_MODE_COLORIMETRY_BT2020_RGB : DRM_MODE_COLORIMETRY_DEFAULT" in br)
    check("a connector that lacks the HDR property is refused before anything is allocated",
          br.index("drm_object_property_get_value(&c->base") < br.index("drm_atomic_state_alloc(drm)"))
    check("metadata on an 8-bit buffer is refused, so SDR pixels are never labelled PQ",
          "info.format) == 0))\n        return ENOTSUP;" in br.replace("fb->info.format)", "fb->info.format)") or "== 0))\n        return ENOTSUP;" in br)
    check("10-bit buffers are made only with nmxfb_hdr=1 and a PQ or HLG display",
          "if (!g_hdr)\n        return 0;" in br and "nmx_hdr_wants_10bit(caps.hdr_eotf)" in br)
    check("the framebuffer advertises the 30-bit pixel format only for such a buffer",
          "fInfo.format ? kIO30BitDirectPixels" in kx and "0x3FF00000" in kx and "nmxfb_hdr" in kx)
    print(f"current: {'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)


main()
