#!/usr/bin/env python3
"""The clone-minor table of the DRM device nodes (xkpi/xnu/nmx_minor_table.h), run on the host.
devfs clones a minor for every lookup, stat(2) included, and then reports the minor free again. A minor that was never
opened must come back at that report; an open one stays until its close. The header is taken from a git revision
(default: the working tree); a revision before the table existed must FAIL (negative control). The device-node glue
must also use the table and check the interrupt flag after each entry point.
  usage: test_minor_table.py [rev]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
rev = sys.argv[1] if len(sys.argv) > 1 else None


def show(path):
    r = subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"], capture_output=True, text=True) if rev else None
    if rev:
        return r.stdout if r.returncode == 0 else None
    p = ROOT / path
    return p.read_text() if p.exists() else None


hdr, glue = show("xkpi/xnu/nmx_minor_table.h"), show("xkpi/xnu/nmx_devfs.cpp")
bad = 0


def check(name, ok):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name)


TEST = r'''
#include <stdio.h>
#include <stdlib.h>
#include "nmx_minor_table.h"
int main(void)
{
    struct nmx_minor_table *t = calloc(1, sizeof(*t));
    nmx_minor_init(t);
    /* 1: a million lookups that never open (stat) must not use the table up */
    long fails = 0;
    for (long i = 0; i < 1000000; i++) {
        int m = nmx_minor_alloc(t, 3);
        if (m < 0) { fails++; continue; }
        nmx_minor_free(t, m);
    }
    printf("stat_failures=%ld\n", fails);
    /* 2: an open minor survives devfs's free report and belongs to close() */
    int m = nmx_minor_alloc(t, 5);
    nmx_minor_opened(t, m);
    nmx_minor_free(t, m);
    printf("open_survives=%d node=%d\n", t->node_of[m] != 0, nmx_minor_node(t, m));
    nmx_minor_released(t, m);
    printf("close_frees=%d\n", t->node_of[m] == 0);
    /* 3: a failed open frees at once */
    m = nmx_minor_alloc(t, 1);
    nmx_minor_released(t, m);
    printf("failed_open_frees=%d\n", t->node_of[m] == 0);
    /* 4: with every minor held open the next lookup is refused, not wrapped onto a live one */
    int held = 0;
    for (;;) { int k = nmx_minor_alloc(t, 2); if (k < 0) break; nmx_minor_opened(t, k); held++; }
    printf("held=%d refused=%d\n", held, nmx_minor_alloc(t, 2));
    /* 5: minors below the node range are never handed out or freed */
    nmx_minor_free(t, 3);
    printf("low_minor_node=%d\n", nmx_minor_node(t, 3));
    return 0;
}
'''
if hdr is None:
    check("the minor table header exists", False)
else:
    with tempfile.TemporaryDirectory() as td:
        d = pathlib.Path(td)
        (d / "nmx_minor_table.h").write_text(hdr)
        (d / "t.c").write_text(TEST)
        r = subprocess.run(["cc", "-w", "-O1", "-I", str(d), "-o", str(d / "t"), str(d / "t.c")], capture_output=True, text=True)
        out = dict(kv.split("=") for kv in subprocess.run([str(d / "t")], capture_output=True, text=True).stdout.replace("\n", " ").split()) if r.returncode == 0 else {}
        check("a million lookups that are never opened do not exhaust the table", out.get("stat_failures") == "0")
        check("an open minor survives devfs's free report", out.get("open_survives") == "1" and out.get("node") == "5")
        check("close frees the minor", out.get("close_frees") == "1")
        check("a failed open frees the minor at once", out.get("failed_open_frees") == "1")
        check("with every minor held open the next lookup is refused", out.get("held") == str(65536 - 256) and out.get("refused") == "-1")
        check("a minor below the node range is never treated as an open", out.get("low_minor_node") == "-1")
check("the device-node glue allocates and frees through the table",
      glue is not None and "nmx_minor_alloc(&g_minors" in glue and "nmx_minor_free(&g_minors" in glue and "g_open_node" not in glue)
check("the device-node glue checks the interrupt flag after open, close, ioctl and read",
      glue is not None and all(f'irq_check("{w}"' in glue for w in ("open", "close", "ioctl", "read")))
print("PASS" if not bad else f"{bad} FAILED")
sys.exit(1 if bad else 0)
