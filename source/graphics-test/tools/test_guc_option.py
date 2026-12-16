#!/usr/bin/env python3
"""The nmxi915_guc boot argument (xkpi/override/i915/nmx_guc_option.h), run on the host, and its wiring.
Why it exists: i915 returns -EIO ("Enabling uc failed (-5)") for any GuC bring-up failure and never for HuC, so the knob
chooses how much GuC to use. Arms: absent gives i915's own choice; -1..3 pass; anything else is ignored; 0 and 2 are
flagged as unusable on Meteor Lake and later (graphics 12.70) and fine before; the module applies the value before
probing and the kext glue reads the boot argument. A revision before the header existed must FAIL (negative control).
  usage: test_guc_option.py [rev]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
rev = sys.argv[1] if len(sys.argv) > 1 else None


def show(path):
    if rev:
        r = subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"], capture_output=True, text=True)
        return r.stdout if r.returncode == 0 else ""
    p = ROOT / path
    return p.read_text() if p.exists() else ""


hdr = show("xkpi/override/i915/nmx_guc_option.h")
mod, kext = show("xkpi/override/i915/i915_module.c"), show("xkpi/xnu/nmx_kext.cpp")
bad = 0


def check(n, ok):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + n)


T = r'''
#include <stdio.h>
#include "nmx_guc_option.h"
int main(void)
{
    printf("absent %d\n", nmx_guc_option(0, 3));
    printf("passed");
    for (int v = -1; v <= 3; v++) printf(" %d", nmx_guc_option(1, v));
    printf("\n");
    printf("ignored %d %d %d\n", nmx_guc_option(1, -2), nmx_guc_option(1, 4), nmx_guc_option(1, 100000));
    printf("platform %d %d %d %d %d %d\n", nmx_guc_option_breaks_platform(0, 1270), nmx_guc_option_breaks_platform(1, 1270),
           nmx_guc_option_breaks_platform(2, 1270), nmx_guc_option_breaks_platform(3, 1270),
           nmx_guc_option_breaks_platform(-1, 1270), nmx_guc_option_breaks_platform(0, 1220));
    return 0;
}
'''
out = {}
if not hdr:
    check("the option header exists", False)
else:
    with tempfile.TemporaryDirectory() as td:
        d = pathlib.Path(td)
        (d / "nmx_guc_option.h").write_text(hdr)
        (d / "t.c").write_text(T)
        r = subprocess.run(["cc", "-w", "-o", str(d / "t"), str(d / "t.c")], capture_output=True, text=True)
        if r.returncode:
            print("FAIL could not compile:\n" + r.stderr[:500])
            sys.exit(1)
        for line in subprocess.run([str(d / "t")], capture_output=True, text=True).stdout.splitlines():
            head, _, rest = line.partition(" ")
            out[head] = rest
    check("an absent argument leaves i915's own choice (-2 = untouched)", out["absent"] == "-2")
    check("-1, 0, 1, 2 and 3 pass unchanged", out["passed"] == "-1 0 1 2 3")
    check("out-of-range values are ignored", out["ignored"] == "-2 -2 -2")
    check("choices without GuC submission are flagged on Meteor Lake and later, and only there",
          out["platform"] == "1 0 1 0 0 0")
check("the module applies the value before any device is probed",
      "i915_apply_guc_option" in mod and "i915_modparams.enable_guc = chosen" in mod
      and "{ .init = i915_apply_guc_option }," in mod
      and mod.index("{ .init = i915_check_nomodeset },") < mod.index("{ .init = i915_apply_guc_option },")
      < mod.index("{ .init = i915_active_module_init"))
check("the module warns (and changes nothing else) when the value leaves GuC submission off",
      "nmx_guc_option_breaks_platform(chosen, 1270)" in mod and "cannot run without it" in mod
      and mod.index("i915_modparams.enable_guc = chosen") < mod.index("nmx_guc_option_breaks_platform(chosen, 1270)"))
check("the kext glue reads the boot argument", 'extern "C" int nmx_xnu_bootarg_int' in kext and "PE_parse_boot_argn(name" in kext)
print("PASS" if not bad else f"{bad} FAILED")
sys.exit(1 if bad else 0)
