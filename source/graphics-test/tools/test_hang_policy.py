#!/usr/bin/env python3
"""A hung AMD job must not hold WindowServer for a minute (nmx_hang_policy.h, nmx_amdgpu_safe_glue.c, nmx_kext.cpp).
Host arms for the parameter string amdgpu parses, source arms for the wiring. With --old the kext source of the revision
before this change is checked: no boot-arg, so amdgpu's 10 s / 60 s timeouts and the recovery-off ASICs stood.
  usage: test_hang_policy.py [--old]"""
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
#include <stdlib.h>
#include "nmx_hang_policy.h"
/* the parse loop of amdgpu_device_get_job_timeout_settings: comma separated, in the order gfx compute sdma video */
static int parse(const char *in, long t[4]) {
    char buf[64]; strncpy(buf, in, sizeof buf - 1); buf[sizeof buf - 1] = 0;
    char *p = buf, *tok; int idx = 0;
    while ((tok = strsep(&p, ",")) && *tok) { if (idx > 3) return -1; t[idx++] = strtol(tok, NULL, 10); }
    return idx;
}
int main(void) {
    char b[NMX_HANG_PARAM_MAX]; long t[4];
    size_t n = nmx_hang_timeout_param(3000, b, sizeof b);
    printf("3000=%s len=%zu\n", b, n);
    int k = parse(b, t); printf("fields=%d %ld %ld %ld %ld\n", k, t[0], t[1], t[2], t[3]);
    nmx_hang_timeout_param(0, b, sizeof b); printf("zero_empty=%d\n", b[0] == 0);
    nmx_hang_timeout_param(10, b, sizeof b); printf("low=%s\n", b);
    nmx_hang_timeout_param(4000000000u, b, sizeof b); printf("high=%s\n", b);
    char small[8]; size_t m = nmx_hang_timeout_param(3000, small, sizeof small); printf("small=%zu empty=%d\n", m, small[0] == 0);
    printf("rec=%d %d\n", nmx_hang_recovery_param(1), nmx_hang_recovery_param(0));
    return 0;
}
'''
with tempfile.TemporaryDirectory() as t:
    src = pathlib.Path(t) / "t.c"; src.write_text(C)
    exe = pathlib.Path(t) / "t"
    subprocess.run(["cc", "-std=gnu11", "-Wall", f"-I{INC}", str(src), "-o", str(exe)], check=True)
    out = subprocess.run([str(exe)], capture_output=True, text=True).stdout
check("3000 ms becomes the four timeouts amdgpu reads", "3000=3000,3000,3000,3000 len=19" in out and "fields=4 3000 3000 3000 3000" in out, out.splitlines()[0])
check("not asked for (0) leaves amdgpu's defaults", "zero_empty=1" in out)
check("a limit under half a second is raised, so a slow frame is not reset", "low=500,500,500,500" in out)
check("a limit over a minute is lowered to a minute", "high=60000,60000,60000,60000" in out)
check("a buffer that is too small gets nothing, not a cut-off string", "small=0 empty=1" in out)
check("forcing recovery is 1 and the default stays amdgpu's automatic -1", "rec=1 -1" in out)

if "--old" in sys.argv:
    rev = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD~"], capture_output=True, text=True).stdout.strip()
    show = lambda f: subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{f}"], capture_output=True, text=True).stdout
    kext, glue = show("xkpi/xnu/nmx_kext.cpp"), show("xkpi/override/amd/nmx_amdgpu_safe_glue.c")
else:
    kext, glue = (ROOT / "xkpi/xnu/nmx_kext.cpp").read_text(), (ROOT / "xkpi/override/amd/nmx_amdgpu_safe_glue.c").read_text()
check("the kext reads both boot-args before the attach", '"nmxamd_hang_ms"' in kext and '"nmxamd_recover"' in kext and kext.index("nmx_amdgpu_set_hang_policy(hang") < kext.index("dev_ = nmx_port_attach(pci_)"))
check("the glue writes amdgpu's lockup_timeout and gpu_recovery parameters", "amdgpu_lockup_timeout" in glue and "amdgpu_gpu_recovery" in glue)
check("nothing is written for a request of 0", "if (hang_ms != 0)" in glue and "if (force_recovery)" in glue)
sys.exit(1 if bad else 0)
