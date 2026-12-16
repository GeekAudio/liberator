#!/usr/bin/env python3
"""The bounded commit-fence wait (xkpi/patches/drm-kmod-i915-fencewait.patch): the loop the patch adds to
intel_atomic_commit_fence_wait is cut out of the patch and run against a model of a fence and of time.
Arms: a fence that signals after 30 ms ends the wait at 30 ms; a fence that never signals ends it at the bound (the fence
timeout or two seconds, whichever is shorter) and the commit goes on; an already-signalled fence costs nothing; the
unmodified sleeping call is gone. The revision before the patch must FAIL (negative control).
  usage: test_i915_fencewait.py [patch file]
"""
import pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
path = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "xkpi/patches/drm-kmod-i915-fencewait.patch"
text = path.read_text() if path.exists() else ""
added = [l[1:] for l in text.splitlines() if l.startswith("+") and not l.startswith("+++")]
removed = [l[1:] for l in text.splitlines() if l.startswith("-") and not l.startswith("---")]
body = "\n".join(added)
bad = 0


def check(n, ok):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + n)


out = {}
if "dma_fence_is_signaled" in body:
    # the added hunk starts at the comment and ends with the "break" block; wrap it in the model
    start = body.index("/*")
    hunk = body[start:]
    with tempfile.TemporaryDirectory() as td:
        d = pathlib.Path(td)
        model = r'''
#include <stdio.h>
#include <stdbool.h>
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define msecs_to_jiffies(m) ((unsigned long)(m))
#define time_before(a, b) ((long)((a) - (b)) < 0)
#define drm_notice(d, ...) (notices++)
static unsigned long jiffies, fence_timeout, signal_at;
static int notices;
struct fence { int x; };
static bool dma_fence_is_signaled(struct fence *f) { return jiffies >= signal_at; }
static void msleep(int ms) { jiffies += ms; }
static unsigned long i915_fence_timeout(void *i) { return fence_timeout; }
struct plane_state { struct fence *fence; };
static int run(unsigned long at, unsigned long timeout, int *broke)
{
    struct fence fence; struct plane_state st = { &fence }, *new_plane_state = &st;
    void *i915 = 0; int ret = 0; int *drm_dummy = 0; (void)drm_dummy;
    jiffies = 0; signal_at = at; fence_timeout = timeout; notices = 0; *broke = 0;
    do {
HUNK
        goto done;
    } while (0);
    return 0;
done:
    return (int)jiffies;
}
int main(void)
{
    int broke;
    int a = run(30, 15000, &broke), na = notices;
    int b = run(1000000, 500, &broke), nb = notices;
    int c = run(1000000, 15000, &broke), nc = notices;
    int e = run(0, 15000, &broke), ne = notices;
    printf("signal30 %d %d\nnever_short %d %d\nnever_long %d %d\nalready %d %d\n", a, na, b, nb, c, nc, e, ne);
    return 0;
}
'''
        hunk2 = hunk.replace("&i915->drm", "0").replace("break;", "goto done;")
        (d / "t.c").write_text(model.replace("HUNK", hunk2))
        r = subprocess.run(["cc", "-w", "-o", str(d / "t"), str(d / "t.c")], capture_output=True, text=True)
        if r.returncode:
            print("FAIL could not compile the added loop:\n" + r.stderr[:700]); sys.exit(1)
        for line in subprocess.run([str(d / "t")], capture_output=True, text=True).stdout.splitlines():
            k, a, b = line.split()
            out[k] = (int(a), int(b))
    check("a fence that signals after 30 ms ends the wait there, silently", out["signal30"] == (30, 0))
    check("a fence that never signals ends it at the fence timeout when that is under two seconds, with a notice", out["never_short"] == (500, 1))
    check("and at two seconds when the fence timeout is longer, with a notice", out["never_long"] == (2000, 1))
    check("an already-signalled fence costs nothing", out["already"] == (0, 0))
else:
    check("the patch adds the bounded wait", False)
check("the unbounded sleeping call is removed", any("dma_fence_wait_timeout" in l for l in removed))
print("PASS" if not bad else f"{bad} FAILED")
sys.exit(1 if bad else 0)
