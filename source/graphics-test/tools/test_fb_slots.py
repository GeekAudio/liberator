#!/usr/bin/env python3
"""Independent displays: each lit output gets its own buffer and its own framebuffer, so macOS has an extended desktop.

Host arms run nmx_fb_slots.h (a monitor that stays plugged in keeps its slot; new ones take the lowest free slot; one that
goes away drains until its framebuffer is out of macOS; more than four are left unlit). Source arms check the order of
events on both sides. With --old the revision before this feature is checked: its bridge had one buffer for all outputs,
so every extra monitor was a mirror.
  usage: test_fb_slots.py [--old]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
INC = ROOT / "xkpi/bsdcompat/include"
BEFORE = "c790e76"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


C = r'''
#include <stdio.h>
#include <string.h>
#include "nmx_fb_slots.h"
static void show(const char *tag, struct nmx_slots *s, int *a, uint32_t n, uint32_t add, uint32_t rem) {
    printf("%s assign=", tag); for (uint32_t i = 0; i < n; i++) printf("%d,", a[i]);
    printf(" add=%x rem=%x state=", add, rem); for (int i = 0; i < NMX_FB_MAXOUT; i++) printf("%d", s->state[i]); printf("\n"); }
int main(void) {
    struct nmx_slots s; memset(&s, 0, sizeof s); int a[8]; uint32_t add, rem;
    uint32_t t1[] = { 41, 52 };               /* laptop panel and one monitor */
    nmx_slots_reconcile(&s, t1, 2, a, &add, &rem); show("start", &s, a, 2, add, rem);
    uint32_t t2[] = { 52, 41, 63 };           /* a third monitor; the order the driver lists them in changed */
    nmx_slots_reconcile(&s, t2, 3, a, &add, &rem); show("third", &s, a, 3, add, rem);
    uint32_t t3[] = { 41, 63 };               /* the second monitor unplugged */
    nmx_slots_reconcile(&s, t3, 2, a, &add, &rem); show("unplug", &s, a, 2, add, rem);
    uint32_t t4[] = { 41, 63, 74 };           /* a new one while slot 1 is still draining: it must not take slot 1 */
    nmx_slots_reconcile(&s, t4, 3, a, &add, &rem); show("whiledraining", &s, a, 3, add, rem);
    s.state[1] = NMX_SLOT_EMPTY;              /* the kext released it */
    uint32_t t5[] = { 41, 63, 74, 85 };
    nmx_slots_reconcile(&s, t5, 4, a, &add, &rem); show("fourth", &s, a, 4, add, rem);
    uint32_t t6[] = { 41, 63, 74, 85, 96 };   /* a fifth has nowhere to go */
    nmx_slots_reconcile(&s, t6, 5, a, &add, &rem); show("fifth", &s, a, 5, add, rem);
    /* a larger monitor on connector 41 (slot 0, 1920x1080 buffer): the slot drains and the connector gets a new one */
    struct nmx_slots s2; memset(&s2, 0, sizeof s2);
    uint32_t r1[] = { 41, 63 }; nmx_slots_reconcile(&s2, r1, 2, a, &add, &rem);
    int g1 = nmx_slot_regrow(&s2, 0, 1920, 1080, 1920, 1080), g2 = nmx_slot_regrow(&s2, 0, 1920, 1080, 1280, 720),
        g3 = nmx_slot_regrow(&s2, 0, 1920, 1080, 3840, 2160);
    printf("regrow same=%d smaller=%d larger=%d state0=%d\n", g1, g2, g3, s2.state[0]);
    nmx_slots_reconcile(&s2, r1, 2, a, &add, &rem); show("regrown", &s2, a, 2, add, rem);
    int g4 = nmx_slot_regrow(&s2, 1, 1920, 1080, 1920, 1081), g5 = nmx_slot_regrow(&s2, 0, 1, 1, 9999, 9999);
    printf("regrow2 wider-by-height=%d draining-slot=%d\n", g4, g5);
    uint32_t t7[] = { 41, 63, 74, 85, 41 };   /* a repeat */
    uint32_t t8[] = { 0 };
    nmx_slots_reconcile(&s, t8, 0, a, &add, &rem); show("none", &s, a, 0, add, rem);
    return 0;
}
'''


def show(rev, path):
    return subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"], capture_output=True, text=True).stdout


def main():
    old = "--old" in sys.argv
    if old:
        br = show(BEFORE, "xkpi/override/src/nmx_fb_bridge.c")
        check("every lit output gets its own scan-out buffer", "nmx_fb_open_outputs" in br and "struct nmx_out" in br)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        (t / "s.c").write_text(C)
        r = subprocess.run(["cc", "-std=gnu11", "-w", f"-I{INC}", "-o", str(t / "s"), str(t / "s.c")], capture_output=True, text=True)
        if r.returncode:
            sys.exit(r.stderr[:2000])
        out = subprocess.run([str(t / "s")], capture_output=True, text=True).stdout
    kv = {l.split(" ")[0]: l for l in out.splitlines()}
    check("two outputs take slots 0 and 1, both new", kv["start"] == "start assign=0,1, add=3 rem=0 state=1100", kv["start"])
    check("a monitor that stays keeps its slot even when the driver lists the outputs in another order; the new one takes slot 2",
          kv["third"] == "third assign=1,0,2, add=4 rem=0 state=1110", kv["third"])
    check("an unplugged monitor's slot drains; the others are untouched",
          kv["unplug"] == "unplug assign=0,2, add=0 rem=2 state=1210", kv["unplug"])
    check("a new monitor does not take a slot that is still draining (its framebuffer is still in macOS)",
          kv["whiledraining"] == "whiledraining assign=0,2,3, add=8 rem=0 state=1211", kv["whiledraining"])
    check("once the draining slot is released the next monitor takes it", kv["fourth"] == "fourth assign=0,2,3,1, add=2 rem=0 state=1111", kv["fourth"])
    check("a fifth monitor is left without a slot and nothing else moves",
          kv["fifth"] == "fifth assign=0,2,3,1,-1, add=0 rem=0 state=1111", kv["fifth"])
    check("with no output lit every slot drains", kv["none"] == "none assign= add=0 rem=f state=2222", kv["none"])
    check("a larger monitor on the same connector drains its slot (the framebuffer is replaced), a smaller or equal one does not",
          kv["regrow"] == "regrow same=0 smaller=0 larger=1 state0=2", kv["regrow"])
    check("the connector then takes a new slot with a new buffer, and the old slot stays draining",
          kv["regrown"] == "regrown assign=2,1, add=4 rem=0 state=2110", kv["regrown"])
    check("a taller buffer need also regrows, and a slot that is already draining is not drained twice",
          kv["regrow2"] == "regrow2 wider-by-height=1 draining-slot=0", kv["regrow2"])
    br = (ROOT / "xkpi/override/src/nmx_fb_bridge.c").read_text()
    check("the bridge asks before reconcile whether a connector's slot is too small for the monitor now on it",
          br.index("nmx_slot_regrow(&fb->slots") < br.index("nmx_slots_reconcile(&fb->slots, now, n, assign"))
    check("each CRTC scans out its own output's buffer, and a connector without a slot is switched off",
          "ms->fb = fb->outs[sl].buffer->fb;" in br and "drm_mode_destroy(drm, ms->mode);\n            ms->mode = NULL;" in br)
    check("a removed output's buffer is freed only by the release call, after its framebuffer is out of macOS",
          br.count("out_free(&fb->outs[slot]);") == 1 and "fb->slots.state[slot] != NMX_SLOT_DRAINING" in br)
    kx = (ROOT / "xkpi/xnu/nmx_fb.cpp").read_text()
    i = kx.index("} else if (st == NMX_SLOT_DRAINING) {")
    seg = kx[i:i + 400]
    check("the framebuffer manager terminates a drained output's framebuffer before it releases the buffer",
          seg.index("terminate(kIOServiceSynchronous)") < seg.index("nmx_fb_out_release"))
    rel = br[br.index("int nmx_fb_out_release"):]
    check("a draining slot is marked empty only after its buffer is freed, so a hotplug cannot reuse it half way",
          rel.index("out_free(&fb->outs[slot]);") < rel.index("fb->slots.state[slot] = NMX_SLOT_EMPTY;"))
    check("a slot whose buffer is not ready is reported empty, so no framebuffer is made over half a buffer",
          "st == NMX_SLOT_ACTIVE && !fb->outs[slot].info.ok" in br)
    check("independent outputs are opt-in (nmxfb_outputs=1 or the GPU property)", 'PE_parse_boot_argn("nmxfb_outputs"' in kx and "nullmoth-fb-outputs" in kx)
    print(f"current: {'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)


main()
