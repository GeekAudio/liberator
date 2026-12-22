#!/usr/bin/env python3
"""A GPU that woke from hibernation is looked at before it is resumed (nmx_wake_policy.h, xnu/nmx_kext.cpp).
  usage: test_wake_policy.py [--old]  (with --old the kext source of the revision before this change is checked)"""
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
#include "nmx_wake_policy.h"
int main(void) {
    printf("warm=%d\n", nmx_wake_verdict(0x1002, 0x1002, 0x0007));
    printf("cold_nomaster=%d\n", nmx_wake_verdict(0x1002, 0x1002, 0x0002));
    printf("cold_nomem=%d\n", nmx_wake_verdict(0x1002, 0x1002, 0x0004));
    printf("cold_zero=%d\n", nmx_wake_verdict(0x1002, 0x1002, 0x0000));
    printf("gone_ff=%d\n", nmx_wake_verdict(0xffff, 0x1002, 0xffff));
    printf("gone_other=%d\n", nmx_wake_verdict(0x8086, 0x1002, 0x0007));
    printf("fix=%04x\n", nmx_wake_command_for_cold(0x0400));
    printf("fix_keeps=%d\n", (nmx_wake_command_for_cold(0x0400) & 0x0400) != 0);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as t:
    src = pathlib.Path(t) / "t.c"; src.write_text(C)
    exe = pathlib.Path(t) / "t"
    subprocess.run(["cc", "-std=c11", "-Wall", f"-I{INC}", str(src), "-o", str(exe)], check=True)
    out = subprocess.run([str(exe)], capture_output=True, text=True).stdout
check("a device with decode and bus mastering on is WARM (resumed as before)", "warm=0" in out)
check("a device with either bit clear is COLD", "cold_nomaster=1" in out and "cold_nomem=1" in out and "cold_zero=1" in out)
check("a device that reads all ones is GONE, not resumed", "gone_ff=2" in out)
check("a different vendor answering at the address is GONE too", "gone_other=2" in out)
check("the cold fix sets exactly the two bits and keeps the others", "fix=0406" in out and "fix_keeps=1" in out)
src = subprocess.run(["git", "-C", str(ROOT), "show", "HEAD~:xkpi/xnu/nmx_kext.cpp"], capture_output=True, text=True).stdout if "--old" in sys.argv \
    else (ROOT / "xkpi/xnu/nmx_kext.cpp").read_text()
check("the kext checks the device only with nmxamd_wake=1", '"nmxamd_wake"' in src and "wakeChecks()" in src)
check("the check happens before the resume reaches the port", "nmx_wake_verdict(" in src and src.find("nmx_wake_verdict(") < src.find("int err = nmx_port_power(dev_, on)"))
check("a GONE device stays suspended so the next wake tries again", 'setProperty("nullmoth-wake", "gone")' in src)
sys.exit(1 if bad else 0)
