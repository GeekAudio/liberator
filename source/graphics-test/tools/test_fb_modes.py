#!/usr/bin/env python3
"""The display bridge offers macOS the modes of the connected outputs, and tells it when they change.

Three parts, all on the host:
  1. nmx_fb_modes.h (the table: refresh rate, duplicates, order, default, change detection) compiled and run;
  2. the DRM side's mode_from_drm() and collect_outputs() cut out of override/src/nmx_fb_bridge.c and run against stub
     connectors (connected and not, preferred and interlaced modes, an EDID blob, a buffer smaller than some modes);
  3. what the IOKit side (xnu/nmx_fb.cpp) answers macOS with, checked in its source: the table, the EDID, the connect
     interrupt. With --old these are checked against the revision before the change, where a field report said the
     built-in screen offered "3072x1920 is the only resolution I can choose".
  usage: test_fb_modes.py [--old]
"""
import pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
OLD_REV = "c556c91"
INC = ROOT / "xkpi/bsdcompat/include"

TABLE_C = r'''
#include <stdio.h>
#include <string.h>
#include "nmx_fb_modes.h"
static struct nmx_fb_mode mk(uint32_t w, uint32_t h, uint32_t clk, uint32_t ht, uint32_t vt, uint32_t flags) {
    struct nmx_fb_mode m; memset(&m, 0, sizeof m); m.width = w; m.height = h; m.pclk_khz = clk; m.htotal = ht; m.vtotal = vt;
    m.flags = flags; m.refresh_mhz = nmx_mode_refresh_mhz(clk, ht, vt, flags, 1); return m; }
int main(void) {
    struct nmx_fb_modes t; t.n = 0;
    struct nmx_fb_mode a;
    a = mk(1920, 1080, 148500, 2200, 1125, 0);   printf("refresh 1080p60=%u\n", a.refresh_mhz);
    a = mk(1920, 1080, 148352, 2200, 1125, 0);   printf("refresh 1080p59.94=%u\n", a.refresh_mhz);
    printf("refresh interlaced 1080i=%u\n", nmx_mode_refresh_mhz(74250, 2200, 1125, NMX_FB_MODE_INTERLACED, 1));
    printf("refresh doublescan 640x480=%u\n", nmx_mode_refresh_mhz(25175, 800, 525, NMX_FB_MODE_DOUBLESCAN, 1));
    printf("refresh zero clock=%u\n", nmx_mode_refresh_mhz(0, 2200, 1125, 0, 1));
    /* a laptop panel: 2880x1800 at 90 Hz preferred, its 60 Hz sibling, a smaller size, and an external 4K */
    struct nmx_fb_mode p = mk(2880, 1800, 550800, 3000, 2040, NMX_FB_MODE_PREFERRED);
    struct nmx_fb_mode p60 = mk(2880, 1800, 367200, 3000, 2040, 0);
    struct nmx_fb_mode s = mk(1920, 1200, 193650, 2592, 1245, 0);
    struct nmx_fb_mode k = mk(3840, 2160, 533280, 4000, 2222, 0);
    int c1 = nmx_modes_add(&t, &s, 3840, 2160), c2 = nmx_modes_add(&t, &p60, 3840, 2160), c3 = nmx_modes_add(&t, &p, 3840, 2160),
        c4 = nmx_modes_add(&t, &k, 3840, 2160);
    printf("added=%d%d%d%d n=%u\n", c1, c2, c3, c4, t.n);
    nmx_modes_sort(&t);
    printf("order=%ux%u@%u,%ux%u@%u,%ux%u@%u,%ux%u@%u\n", t.m[0].width, t.m[0].height, t.m[0].refresh_mhz / 1000,
           t.m[1].width, t.m[1].height, t.m[1].refresh_mhz / 1000, t.m[2].width, t.m[2].height, t.m[2].refresh_mhz / 1000,
           t.m[3].width, t.m[3].height, t.m[3].refresh_mhz / 1000);
    printf("default id=%u (%ux%u)\n", nmx_modes_default_id(&t), t.m[nmx_modes_default_id(&t) - 1].width,
           t.m[nmx_modes_default_id(&t) - 1].height);
    printf("find 2880x1800@60=%u\n", nmx_modes_find(&t, 2880, 1800, 60000));
    printf("find 2880x1800@90=%u\n", nmx_modes_find(&t, 2880, 1800, 90000));
    printf("find 1234x567=%u\n", nmx_modes_find(&t, 1234, 567, 0));
    return 0;
}
'''

TABLE2_C = r'''
#include <stdio.h>
#include <string.h>
#include "nmx_fb_modes.h"
static struct nmx_fb_mode mk(uint32_t w, uint32_t h, uint32_t clk, uint32_t ht, uint32_t vt, uint32_t flags) {
    struct nmx_fb_mode m; memset(&m, 0, sizeof m); m.width = w; m.height = h; m.pclk_khz = clk; m.htotal = ht; m.vtotal = vt;
    m.flags = flags; m.refresh_mhz = nmx_mode_refresh_mhz(clk, ht, vt, flags, 1); return m; }
int main(void) {
    struct nmx_fb_modes t; t.n = 0;
    struct nmx_fb_mode cvt = mk(2560, 1440, 295726, 3328, 1481, 0);          /* CVT, 60 Hz */
    struct nmx_fb_mode rb = mk(2560, 1440, 241699, 2720, 1481, NMX_FB_MODE_PREFERRED);   /* reduced blanking, 60 Hz */
    nmx_modes_add(&t, &cvt, 4096, 4096);
    nmx_modes_add(&t, &rb, 4096, 4096);
    printf("dup n=%u clock=%u preferred=%u\n", t.n, t.m[0].pclk_khz, t.m[0].flags & NMX_FB_MODE_PREFERRED);
    struct nmx_fb_modes u; u.n = 0;
    struct nmx_fb_mode rb2 = mk(2560, 1440, 241699, 2720, 1481, 0);
    nmx_modes_add(&u, &rb2, 4096, 4096);
    nmx_modes_add(&u, &cvt, 4096, 4096);                                      /* higher clock: dropped */
    printf("dup2 n=%u clock=%u\n", u.n, u.m[0].pclk_khz);
    struct nmx_fb_modes v; v.n = 0;
    struct nmx_fb_mode i = mk(1920, 1080, 74250, 2200, 1125, NMX_FB_MODE_INTERLACED);
    struct nmx_fb_mode big = mk(7680, 4320, 2000000, 8000, 4400, 0);
    struct nmx_fb_mode slow = mk(800, 600, 1000, 1056, 628, 0);
    struct nmx_fb_mode empty = mk(0, 0, 1, 1, 1, 0);
    printf("reject interlaced=%d bigger-than-buffer=%d below-20Hz=%d empty=%d\n", nmx_modes_add(&v, &i, 4096, 4096),
           nmx_modes_add(&v, &big, 4096, 4096), nmx_modes_add(&v, &slow, 4096, 4096), nmx_modes_add(&v, &empty, 4096, 4096));
    struct nmx_fb_modes w; w.n = 0; int taken = 0;
    for (uint32_t k = 0; k < 100; k++) { struct nmx_fb_mode m = mk(640 + k * 16, 480 + k * 8, 30000 + k, 900, 600, 0); taken += nmx_modes_add(&w, &m, 4096, 4096); }
    printf("cap taken=%d n=%u\n", taken, w.n);
    /* change detection */
    struct nmx_fb_modes a, b; a.n = b.n = 0;
    struct nmx_fb_mode m1 = mk(1920, 1080, 148500, 2200, 1125, NMX_FB_MODE_PREFERRED), m2 = mk(1280, 720, 74250, 1650, 750, 0);
    nmx_modes_add(&a, &m1, 4096, 4096); nmx_modes_add(&a, &m2, 4096, 4096); nmx_modes_sort(&a);
    b = a;
    printf("same differ=%d\n", nmx_modes_differ(&a, &b));
    b.m[0].pclk_khz += 5;      /* timing only */
    printf("timing-only differ=%d\n", nmx_modes_differ(&a, &b));
    b = a; b.m[1].refresh_mhz = 50000;
    printf("refresh differ=%d\n", nmx_modes_differ(&a, &b));
    b = a; b.n = 1;
    printf("unplugged differ=%d\n", nmx_modes_differ(&a, &b));
    b = a; b.m[0].flags &= ~NMX_FB_MODE_PREFERRED; b.m[1].flags |= NMX_FB_MODE_PREFERRED;
    printf("default moved differ=%d\n", nmx_modes_differ(&a, &b));
    return 0;
}
'''


def build_run(code, extra_inc=(), src_extra=(), tmp=None, args=()):
    src = tmp / "t.c"
    src.write_text(code)
    cmd = ["cc", "-std=gnu11", "-w", f"-I{INC}", *[f"-I{i}" for i in extra_inc], "-o", str(tmp / "t"), str(src), *src_extra]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit("compile failed:\n" + r.stderr[:3000])
    return subprocess.run([str(tmp / "t"), *args], capture_output=True, text=True, check=True).stdout


def table_results(tmp):
    out = build_run(TABLE_C, tmp=tmp) + build_run(TABLE2_C, tmp=tmp)
    return out


# ---- part 2: the DRM side's conversion and collection, cut from the bridge source and run on stub DRM objects ------------
def cut(text, header):
    a = text.index(header)
    return text[a:text.index("\n}\n", a) + 3]


BRIDGE_STUB = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "nmx_fb_modes.h"
static int g_hidpi;   /* the bridge's HiDPI switch (nmxfb_hidpi), off in this test */
#define DRM_MODE_FLAG_INTERLACE 1
#define DRM_MODE_FLAG_DBLSCAN 2
#define DRM_MODE_TYPE_PREFERRED 8
enum { connector_status_connected = 1, connector_status_disconnected = 2 };
struct list_head { struct list_head *next; };
struct drm_display_mode { struct list_head head; unsigned type, flags; int clock, hdisplay, hsync_start, hsync_end, htotal,
    vdisplay, vsync_start, vsync_end, vtotal, vscan; };
struct drm_property_blob { size_t length; void *data; };
struct drm_connector { struct { unsigned id; } base; int status; struct drm_property_blob *edid_blob_ptr; struct list_head modes_head; struct drm_connector *next; };
struct drm_device { struct { int mutex; } mode_config; struct drm_connector *connectors; };
struct drm_connector_list_iter { struct drm_connector *cur; };
#define mutex_lock(x) ((void)0)
#define mutex_unlock(x) ((void)0)
static void drm_connector_list_iter_begin(struct drm_device *d, struct drm_connector_list_iter *it) { it->cur = d->connectors; }
static void drm_connector_list_iter_end(struct drm_connector_list_iter *it) { (void)it; }
#define drm_client_for_each_connector_iter(c, it) for (; ((c) = (it)->cur) != NULL && ((it)->cur = (c)->next, 1);)
#define list_for_each_entry(d, lh, member) for ((d) = (struct drm_display_mode *)((lh)->next); (d); (d) = (struct drm_display_mode *)(d)->head.next)
'''

BRIDGE_MAIN = r'''
static struct drm_display_mode *dm(struct drm_connector *c, struct drm_display_mode *prev, int w, int h, int clock, int ht,
                                   int vt, unsigned type, unsigned flags, int vscan) {
    struct drm_display_mode *m = calloc(1, sizeof *m);
    m->hdisplay = w; m->vdisplay = h; m->clock = clock; m->htotal = ht; m->vtotal = vt; m->type = type; m->flags = flags;
    m->vscan = vscan; m->hsync_start = w + 8; m->hsync_end = w + 16; m->vsync_start = h + 3; m->vsync_end = h + 6;
    if (prev) prev->head.next = &m->head; else c->modes_head.next = &m->head;
    return m;
}
int main(void) {
    struct drm_device dev = { { 0 }, NULL };
    struct drm_connector edp = { {0}, connector_status_connected }, hdmi = { {0}, connector_status_connected },
        dp = { {0}, connector_status_disconnected };
    unsigned char edid[256]; memset(edid, 0xAA, sizeof edid); edid[0] = 0;
    struct drm_property_blob blob = { 256, edid }, small = { 64, edid };
    edp.edid_blob_ptr = &blob; hdmi.edid_blob_ptr = &small;
    edp.next = &hdmi; hdmi.next = &dp; dev.connectors = &edp;
    struct drm_display_mode *p;
    p = dm(&edp, NULL, 2880, 1800, 551000, 3000, 2040, DRM_MODE_TYPE_PREFERRED, 0, 0);
    p = dm(&edp, p, 2880, 1800, 367000, 3000, 2040, 0, 0, 0);
    p = dm(&edp, p, 1920, 1200, 193250, 2592, 1245, 0, 0, 0);
    p = dm(&hdmi, NULL, 3840, 2160, 297000, 4400, 2250, DRM_MODE_TYPE_PREFERRED, 0, 0);
    p = dm(&hdmi, p, 1920, 1080, 148500, 2200, 1125, 0, 0, 0);
    p = dm(&hdmi, p, 1920, 1080, 74250, 2200, 1125, 0, DRM_MODE_FLAG_INTERLACE, 0);
    p = dm(&dp, NULL, 5120, 2880, 1000000, 5200, 2950, DRM_MODE_TYPE_PREFERRED, 0, 0);   /* nothing is plugged in */
    struct nmx_fb_modes t; uint8_t e[512]; uint32_t el, no;
    collect_outputs(&dev, &t, e, &el, &no, 3840, 2400);
    printf("outputs=%u modes=%u edid=%u edid0=%02x\n", no, t.n, el, e[1]);
    printf("first=%ux%u@%u pref=%u\n", t.m[0].width, t.m[0].height, t.m[0].refresh_mhz / 1000, t.m[0].flags & 1);
    int have5k = 0, have1080i = 0, have1080 = 0, have4k = 0;
    for (uint32_t i = 0; i < t.n; i++) { have5k |= t.m[i].width == 5120; have4k |= t.m[i].width == 3840;
        have1080 |= t.m[i].width == 1920 && t.m[i].height == 1080; }
    printf("disconnected5k=%d 4k=%d 1080p=%d\n", have5k, have4k, have1080);
    struct nmx_fb_modes one; uint8_t e1[512] = { 0 }; uint32_t el1, no1;
    hdmi.base.id = 77; edp.base.id = 76; dp.base.id = 78;
    collect_filtered(&dev, 77, &one, e1, &el1, &no1, 3840, 2400);
    printf("only hdmi: outputs=%u modes=%u first=%ux%u edid=%u\n", no1, one.n, one.m[0].width, one.m[0].height, el1);
    collect_filtered(&dev, 78, &one, e1, &el1, &no1, 3840, 2400);
    printf("only unplugged: outputs=%u modes=%u\n", no1, one.n);
    collect_outputs(&dev, &t, e, &el, &no, 2880, 1800);
    printf("small buffer modes=%u first=%ux%u\n", t.n, t.m[0].width, t.m[0].height);
    struct nmx_fb_mode m; struct drm_display_mode vs; memset(&vs, 0, sizeof vs);
    vs.hdisplay = 1024; vs.vdisplay = 768; vs.clock = 65000; vs.htotal = 1344; vs.vtotal = 806; vs.vscan = 2;
    mode_from_drm(&m, &vs, 0);
    printf("vscan2 refresh=%u\n", m.refresh_mhz / 1000);
    vs.vscan = 0; vs.flags = DRM_MODE_FLAG_DBLSCAN; mode_from_drm(&m, &vs, 0);
    printf("dblscan refresh=%u\n", m.refresh_mhz / 1000);
    return 0;
}
'''


def bridge_results(tmp, text):
    code = (BRIDGE_STUB + cut(text, "static void mode_from_drm(") + "\n" + cut(text, "static void collect_filtered(") + "\n"
            + cut(text, "static void collect_outputs(") + BRIDGE_MAIN)
    # the real function iterates c->modes; the stub's list head field is modes_head
    code = code.replace("&c->modes", "&c->modes_head")
    return build_run(code, tmp=tmp)


# ---- part 3: what the IOKit side tells macOS --------------------------------------------------------------------------
def fb_source(old):
    if old:
        return subprocess.run(["git", "-C", str(ROOT), "show", f"{OLD_REV}:xkpi/xnu/nmx_fb.cpp"], check=True,
                              capture_output=True, text=True).stdout
    return (ROOT / "xkpi/xnu/nmx_fb.cpp").read_text()


def review_checks(fb, check, old, bridge_rev=None):
    # ---- part 4: races and leaks found in review (the table is rewritten by a hotplug while WindowServer reads it) ----
    def method(text, header):
        i = text.index(header)
        eol = text.index("\n", i)
        if text[i:eol].rstrip().endswith("}"):        # a one-line method
            return text[i:eol]
        j = text.index("\n    }\n", i) + 7
        return text[i:j]

    def count_fill(fb_text):
        """runs getDisplayModeCount then getDisplayModes with the table growing from 3 to 10 modes in between"""
        body = (method(fb_text, "IOItemCount getDisplayModeCount()") + "\n" + method(fb_text, "IOReturn getDisplayModes(")).replace(" override {", " {")
        code = ("#include <stdio.h>\n#include <stdint.h>\n#include <string.h>\ntypedef int IODisplayModeID; typedef unsigned IOItemCount;\n"
                "typedef int IOReturn; enum { kIOReturnSuccess = 0 }; typedef void IOLock;\n"
                "static void IOLockLock(IOLock *) {} static void IOLockUnlock(IOLock *) {}\n"
                "struct Info { struct { uint32_t n; } modes; };\n"
                "struct FB { Info fInfo; IOLock *fLock = 0; IOItemCount fReported = 1;\n" + body + "\n};\n"
                "int main() { FB fb; fb.fInfo.modes.n = 3; IOItemCount n = fb.getDisplayModeCount();\n"
                "  IODisplayModeID a[64]; for (int i = 0; i < 64; i++) a[i] = -7;\n"
                "  fb.fInfo.modes.n = 10;      /* a hotplug lands between the two calls */\n"
                "  fb.getDisplayModes(a);\n"
                "  int written = 0; for (int i = 0; i < 64; i++) if (a[i] != -7) written++;\n"
                "  printf(\"reported=%u written=%d\\n\", n, written);\n"
                "  printf(\"recount=%u\\n\", fb.getDisplayModeCount()); return 0; }\n")
        with tempfile.TemporaryDirectory() as t2:
            (pathlib.Path(t2) / "c.cpp").write_text(code)
            r = subprocess.run(["c++", "-std=c++17", "-w", "-o", str(pathlib.Path(t2) / "c"), str(pathlib.Path(t2) / "c.cpp")],
                               capture_output=True, text=True)
            if r.returncode:
                sys.exit("compile failed:\n" + r.stderr[:2000])
            return subprocess.run([str(pathlib.Path(t2) / "c")], capture_output=True, text=True).stdout

    out4 = count_fill(fb)
    check("a mode table that grows between the count and the fill never writes past the count macOS was given",
          "reported=3 written=3" in out4, out4.split("\n")[0])
    check("asking for the count again reports the larger table", "recount=10" in out4)
    bridge = (ROOT / "xkpi/override/src/nmx_fb_bridge.c").read_text() if not bridge_rev else subprocess.run(
        ["git", "-C", str(ROOT), "show", f"{bridge_rev}:xkpi/override/src/nmx_fb_bridge.c"], capture_output=True, text=True).stdout
    check("a hotplug's EDID copy starts from a zeroed stack buffer and copies only edid_len bytes",
          "uint8_t edid[512] = { 0 }" in bridge and "memcpy(fb->info.edid, edid, edid_len" in bridge)
    hp = bridge[bridge.find("static int bridge_hotplug"):] if "static int bridge_hotplug" in bridge else ""
    sn = bridge[bridge.find("void nmx_fb_set_notify"):] if "void nmx_fb_set_notify" in bridge else ""
    check("the notifier is called and cleared under the same lock, so a stop cannot race a notification",
          "mutex_lock(&fb->lock);\n            if (fb->notify != NULL)\n                fb->notify(fb->notify_arg);" in hp
          and "mutex_lock(&fbs[i].fb->lock);\n            fbs[i].fb->notify_arg = arg;" in sn)
    if not bridge_rev:
        readers = ["bool getMode(", "uint32_t defaultId()", "uint32_t edidLen()", "IOReturn getDDCBlock("]
        check("every reader of the mode table or EDID in the framebuffer takes the lock",
              all("IOLockLock(fLock)" in method(fb, r) or "IOLockLock(fLock)" in fb[fb.index(r):fb.index(r) + 330] for r in readers))
        check("the thread call that replaces the table takes the lock and keeps the buffer fields it must not change",
              "IOLockLock(me->fLock)" in method(fb, "static void changeFire(") and "me->fInfo = fresh" not in fb)


def main():
    old = "--old" in sys.argv
    bad = 0
    if "--pre-review" in sys.argv:        # the display files before the review fixes (d5de01c): only the review arms
        rev = "ddaf4f2"
        fbtext = subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:xkpi/xnu/nmx_fb.cpp"], check=True, capture_output=True, text=True).stdout
        failures = []
        review_checks(fbtext, lambda n, ok, d="": (print(("ok   " if ok else "FAIL ") + n + (f"  [{d}]" if d else "")), failures.append(n) if not ok else None), False, rev)
        print(f"before the review fixes: {len(failures)} failing")
        sys.exit(1 if failures else 0)

    def check(name, ok, detail=""):
        nonlocal bad
        bad += not ok
        print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))

    fb = fb_source(old)
    check("macOS is offered the table's modes, not a fixed count of one", "getDisplayModeCount() override { return 1; }" not in fb)
    check("the first connected output's EDID is served in 128-byte blocks numbered from one",
          "getDDCBlock" in fb and "(blockNumber - 1) * 128" in fb)
    check("the connect interrupt is fired when the bridge reports a changed table",
          "fConnect.proc(me->fConnect.target" in fb and "nmx_fb_set_notify" in fb)
    check("a mode switch reaches the DRM side", "nmx_fb_set_mode(fDev" in fb)
    review_checks(fb, check, old)
    if old:
        print("old revision: parts 1 and 2 do not exist there")
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)

    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        out = table_results(t)
        kv = {}
        for line in out.splitlines():
            k, _, v = line.partition("=")
            kv[k] = v
        check("1080p60 reads 60.000 Hz and 59.94 reads 59.940 Hz", kv["refresh 1080p60"] == "60000" and kv["refresh 1080p59.94"] == "59940",
              f"{kv['refresh 1080p60']} {kv['refresh 1080p59.94']}")
        check("an interlaced mode reports its field rate, double scan halves it",
              (kv["refresh interlaced 1080i"], kv["refresh doublescan 640x480"]) == ("60000", "29970"),
              f"{kv['refresh interlaced 1080i']} {kv['refresh doublescan 640x480']}")
        check("a zero pixel clock gives no refresh rate", kv["refresh zero clock"] == "0")
        check("four distinct modes are all taken", line_has(out, "added=1111 n=4"))
        check("the table is largest first, then the higher frame rate",
              line_has(out, "order=3840x2160@60,2880x1800@90,2880x1800@60,1920x1200@60"))
        check("macOS starts in the output's preferred mode (2880x1800), not the largest (3840x2160)",
              line_has(out, "default id=2 (2880x1800)"))
        check("a requested size and frame rate finds the closest mode", kv["find 2880x1800@60"] == "3" and kv["find 2880x1800@90"] == "2")
        check("a size no mode has finds nothing", kv["find 1234x567"] == "0")
        check("a reduced-blanking duplicate replaces the standard-blanking mode and keeps the preferred mark",
              line_has(out, "dup n=1 clock=241699 preferred=1"))
        check("a higher-clock duplicate of a mode already listed is dropped", line_has(out, "dup2 n=1 clock=241699"))
        check("interlaced, larger-than-buffer, below-20-Hz and empty modes are refused",
              line_has(out, "reject interlaced=0 bigger-than-buffer=0 below-20Hz=0 empty=0"))
        check("the table holds at most 48 modes", line_has(out, "cap taken=48 n=48"))
        check("an unchanged table is not a hotplug", line_has(out, "same differ=0"))
        check("a timing-only change is not a hotplug (macOS does not see timings in the list)", line_has(out, "timing-only differ=0"))
        check("a changed frame rate, an unplugged output and a moved default are hotplugs",
              line_has(out, "refresh differ=1") and line_has(out, "unplugged differ=1") and line_has(out, "default moved differ=1"))
        out2 = bridge_results(t, (ROOT / "xkpi/override/src/nmx_fb_bridge.c").read_text())
        check("only connected outputs count: two of three; the unplugged 5K output adds nothing",
              line_has(out2, "outputs=2 modes=5") and "disconnected5k=0" in out2)
        check("the EDID is the first connected output's (256 bytes, two blocks), not the second's 64-byte one",
              "edid=256 edid0=aa" in out2)
        check("every mode that fits the 3840x2400 buffer is listed once: 4K, the panel's two, 1920x1200, 1080p (the interlaced "
              "1080 duplicate of 1080p is refused)", "4k=1 1080p=1" in out2 and line_has(out2, "outputs=2 modes=5"))
        check("a buffer of 2880x1800 keeps the panel's modes and drops the 4K", line_has(out2, "small buffer modes=4 first=2880x1800"))
        check("one output's table holds only that connector's modes and EDID (the external 4K output: two modes, 64-byte EDID is too short)",
              "only hdmi: outputs=1 modes=2 first=3840x2160 edid=0" in out2)
        check("an unplugged connector asked for by id yields nothing", "only unplugged: outputs=0 modes=0" in out2)
        check("vscan 2 halves the frame rate and double scan halves it again",
              line_has(out2, "vscan2 refresh=30") and line_has(out2, "dblscan refresh=30"))
    print(f"current: {'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)


def line_has(out, s):
    return any(line.startswith(s) for line in out.splitlines())


main()
