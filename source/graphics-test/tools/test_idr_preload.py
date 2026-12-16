#!/usr/bin/env python3
"""idr_preload must not allocate while the thread is pinned (xkpi/override/src/linux_idr.c, made by xkpi/fork_linux_idr.py).
Here a pin is a critical section with interrupts off, and a sleepable allocation inside one hangs or panics. The function is
cut out of the file at a git revision (default: working tree) and run against a model that counts allocations made while
pinned, and checks that the function returns pinned with the cache of the CPU it ended on locked. LinuxKPI's stock file
(allocates pinned) must FAIL: the negative control.
  usage: test_idr_preload.py [rev | path to a linux_idr.c]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
REL = "xkpi/override/src/linux_idr.c"
rev = sys.argv[1] if len(sys.argv) > 1 else None
if rev and pathlib.Path(rev).is_file():
    text = pathlib.Path(rev).read_text()
elif rev:
    text = subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{REL}"], capture_output=True, text=True, check=True).stdout
else:
    text = (ROOT / REL).read_text()
a = text.index("void\nidr_preload(gfp_t gfp_mask)")
b = text.index("\n}\n", a) + 3
func = text[a:b]
H = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MAX_IDR_FREE 4
#define M_ZERO 1
#define M_IDR 0
typedef int gfp_t;
struct idr_layer { struct idr_layer *ary[1]; };
struct linux_idr_cache { int lock; struct idr_layer *head; int count; };
static struct linux_idr_cache caches[2];
static int cpu, pins, locked_cpu = -1, alloc_while_pinned, allocs;
#define DPCPU_GET(x) (caches[cpu])
static void sched_pin(void) { pins++; }
static void sched_unpin(void) { pins--; cpu = 1 - cpu; }        /* the thread may resume on the other CPU */
static void spin_lock(int *l) { locked_cpu = cpu; }
static void spin_unlock(int *l) { locked_cpu = -1; }
static void *malloc_model(size_t n, int t, int f) { allocs++; if (pins > 0) alloc_while_pinned++; return calloc(1, n); }
#define malloc(n, t, f) malloc_model(n, t, f)
''' + func + r'''
int main(void)
{
    idr_preload(0);
    printf("allocs %d\npinned_allocs %d\npins_after %d\nlocked_cpu_is_current %d\n", allocs, alloc_while_pinned, pins, locked_cpu == cpu);
    printf("cache_current %d\n", caches[cpu].count);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as td:
    d = pathlib.Path(td)
    (d / "t.c").write_text(H)
    r = subprocess.run(["cc", "-w", "-o", str(d / "t"), str(d / "t.c")], capture_output=True, text=True)
    if r.returncode:
        print("FAIL could not compile:\n" + r.stderr[:800])
        sys.exit(1)
    g = {}
    for line in subprocess.run([str(d / "t")], capture_output=True, text=True).stdout.splitlines():
        k, v = line.split()
        g[k] = int(v)
bad = 0
def check(n, ok):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + n)
check("the cache of the CPU the thread ends on is full (four layers) although it moved while unpinned", g["cache_current"] == 4 and g["allocs"] >= 4)
check("no allocation happens while the thread is pinned", g["pinned_allocs"] == 0)
check("the function returns pinned once, holding the lock of the CPU it ended on", g["pins_after"] == 1 and g["locked_cpu_is_current"] == 1)
print("PASS" if not bad else f"{bad} FAILED")
sys.exit(1 if bad else 0)
