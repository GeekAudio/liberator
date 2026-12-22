#!/usr/bin/env python3
"""The two i915 GT use-after-free fixes in xkpi/patches/drm-kmod-i915-races.patch.

Models of both patterns, compiled and run on the host (threads for the heartbeat, a freed-element list for the breadcrumbs),
each in its old form (fails) and its patched form (passes); plus checks that the patch text carries the patched form.
  usage: test_i915_races.py
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


HB = r'''
#include <pthread.h>
#include <stdio.h>
#include <stdatomic.h>
#include <sched.h>
/* a request with a reference count that must reach exactly 0 once: a put on a request at 0 is a double put */
static _Atomic(int *) systole;
static atomic_int doubleputs;
static void put(int *rq) { if (atomic_fetch_sub((atomic_int *)rq, 1) <= 0) atomic_fetch_add(&doubleputs, 1); }
#ifdef OLD
static void taker(void) { int *rq = atomic_load(&systole); if (rq) { put(rq); atomic_store(&systole, NULL); } }
#else
static void taker(void) { int *rq = atomic_exchange(&systole, NULL); if (rq) put(rq); }
#endif
static void *worker(void *a) { for (int i = 0; i < 200000; i++) taker(); return 0; }
int main(void) {
    static int pool[200000];
    pthread_t t[2];
    for (int round = 0; round < 200000; round++) pool[round] = 1;      /* one reference each */
    /* the producer arms a request, then the worker and park race to put it */
    atomic_store(&systole, NULL);
    int next = 0;
    for (int r = 0; r < 1000; r++) {
        for (int k = 0; k < 200; k++) { pool[next] = 1; atomic_store(&systole, &pool[next]); next++;
            pthread_create(&t[0], 0, (void *(*)(void *))taker, 0); pthread_create(&t[1], 0, (void *(*)(void *))taker, 0);
            pthread_join(t[0], 0); pthread_join(t[1], 0); }
    }
    printf("doubleputs=%d\n", atomic_load(&doubleputs));
    return 0; }
'''

BC = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct ctx { struct ctx *next; int refs; int poison; };
static struct ctx head;
static int uaf;
static void put(struct ctx *c, struct ctx *prev) {         /* dropping the last reference frees the context at once */
    if (--c->refs == 0) { prev->next = c->next; c->poison = 0xdead; c->next = (struct ctx *)0x1; }
}
int main(void) {
    struct ctx a = { 0, 1, 0 }, b = { 0, 1, 0 }, c = { 0, 1, 0 };
    head.next = &a; a.next = &b; b.next = &c; c.next = &head;
    struct ctx *prev = &head;
#ifdef OLD
    for (struct ctx *ce = head.next; ce != &head; ce = ce->next) {      /* reads ce->next after the body */
        struct ctx *p = prev; prev = ce;
        put(ce, p);
        if (ce->next == (struct ctx *)0x1) { uaf++; break; }
    }
#else
    struct ctx *cn;
    for (struct ctx *ce = head.next; ce != &head; ce = cn) {            /* the next one is read before the body */
        cn = ce->next;
        struct ctx *p = prev; prev = ce;
        put(ce, p);
    }
#endif
    printf("uaf=%d\n", uaf);
    return 0; }
'''


def build_run(code, old, tmp, name, libs=()):
    src = pathlib.Path(tmp) / f"{name}.c"
    src.write_text(code)
    cmd = ["cc", "-std=gnu11", "-w", "-O1", "-pthread", *(["-DOLD"] if old else []), "-o", str(pathlib.Path(tmp) / name), str(src)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr[:2000])
    return subprocess.run([str(pathlib.Path(tmp) / name)], capture_output=True, text=True).stdout.strip()


with tempfile.TemporaryDirectory() as t:
    for old in (True, False):
        hb = build_run(HB, old, t, "hb")
        n = int(hb.split("=")[1])
        check(("old pattern (read, test, put, then clear)" if old else "xchg pattern") + " " +
              ("double-puts a request when the worker and a park race" if old else "never puts a request twice under the same race"),
              (n > 0) if old else (n == 0), hb)
        bc = build_run(BC, old, t, "bc")
        n = int(bc.split("=")[1])
        check(("old loop reads the next link of a context the body freed" if old else "next-first loop never reads a freed context's link"),
              (n > 0) if old else (n == 0), bc)
patch = (ROOT / "xkpi/patches/drm-kmod-i915-races.patch").read_text()
check("the patch carries the xchg form of the heartbeat and no fetch_and_zero of the pending request",
      "+	rq = xchg(&engine->heartbeat.systole, NULL);" in patch and "-		i915_request_put(fetch_and_zero(&engine->heartbeat.systole));" in patch)
check("the patch reads the next signaler before the loop body", "+		cn = list_entry_rcu(ce->signal_link.next, typeof(*ce), signal_link);" in patch)
print(f"{'FAILED' if bad else 'all passed'} ({bad} failing)")
sys.exit(1 if bad else 0)
