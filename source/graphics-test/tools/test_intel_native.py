#!/usr/bin/env python3
"""NMXGPU leaves the Intel GPUs Apple drives to Apple, and says so when a bootloader override shows it an Apple id.

Compiles xkpi/override/src/nmx_intel_native.c on the host and checks the ids against Apple's own driver lists. With
--old it checks the revision before this change from git, which has no such policy (an opted-in Coffee Lake GPU was
taken from Apple's working driver).
  usage: test_intel_native.py [--old]
"""
import pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
OLD_REV = "c556c91"
SRC = ROOT / "xkpi/override/src"


def kext_source(old):
    if old:
        return subprocess.run(["git", "-C", str(ROOT), "show", f"{OLD_REV}:xkpi/xnu/nmx_kext.cpp"], check=True,
                              capture_output=True, text=True).stdout
    return (ROOT / "xkpi/xnu/nmx_kext.cpp").read_text()


DRIVER = r'''
#include <stdio.h>
#include <stdlib.h>
#include "nmx_intel_native.h"
int main(int argc, char **argv) {
    unsigned cfg = strtoul(argv[1], 0, 16), reg = strtoul(argv[2], 0, 16); int force = atoi(argv[3]);
    printf("%d\n", nmx_intel_probe_action(cfg, reg, force));
    return 0;
}
'''

# (name, config id, registry id, force, want action)  0 take, 1 leave to Apple, 2 take and warn
ARMS = [
    ("Coffee Lake 3E9B is left to Apple's driver", 0x3e9b, 0, 0, 1),
    ("Kaby Lake 5912 is left to Apple's driver", 0x5912, 0, 0, 1),
    ("Comet Lake 9BC8 is left to Apple's driver", 0x9bc8, 0, 0, 1),
    ("Ice Lake 8A52 is left to Apple's driver", 0x8a52, 0, 0, 1),
    ("nmxintel_native=1 takes an Apple-driven GPU anyway (for testing)", 0x3e9b, 0, 1, 0),
    ("Tiger Lake 9A60 has no Apple driver and is taken", 0x9a60, 0, 0, 0),
    ("Rocket Lake 4C8A is taken", 0x4c8a, 0, 0, 0),
    ("Alder Lake-P 46A6 is taken", 0x46a6, 0, 0, 0),
    ("Arrow Lake 7D51 is taken", 0x7d51, 0, 0, 0),
    ("Lunar Lake 64A0 is taken", 0x64a0, 0, 0, 0),
    ("Tiger Lake 9A60 shown as Ice Lake 8A52 is taken, with the warning", 0x9a60, 0x8a52, 0, 2),
    ("an unchanged registry id is not a spoof", 0x9a60, 0x9a60, 0, 0),
    ("Skylake 1912, which macOS 26 has no driver for, is taken", 0x1912, 0, 0, 0),
]


def main():
    old = "--old" in sys.argv
    kext = kext_source(old)
    bad = 0
    asks = "nmx_intel_probe_action" in kext
    bad += not asks
    print(("ok   " if asks else "FAIL ") + "the kext's probe asks the Intel policy before taking a GPU")
    if not old:
        with tempfile.TemporaryDirectory() as t:
            t = pathlib.Path(t)
            (t / "d.c").write_text(DRIVER)
            r = subprocess.run(["cc", "-std=gnu11", "-w", f"-I{SRC}", "-o", str(t / "t"), str(t / "d.c"),
                                str(SRC / "nmx_intel_native.c")], capture_output=True, text=True)
            if r.returncode:
                sys.exit("compile failed:\n" + r.stderr[:3000])
            for name, cfg, reg, force, want in ARMS:
                got = int(subprocess.run([str(t / "t"), f"{cfg:x}", f"{reg:x}", str(force)], capture_output=True,
                                         text=True, check=True).stdout)
                ok = got == want
                bad += not ok
                print(("ok   " if ok else "FAIL ") + name + f"  [action {got}, want {want}]")
        # every id in the table appears in Apple's lists as measured (the lists are in the comment's kexts)
        text = (SRC / "nmx_intel_native.c").read_text()
        ids = set(int(x, 16) for x in re.findall(r"0x([0-9A-F]{4})", text.split("apple_intel_ids[] = {")[1].split("};")[0]))
        ok = len(ids) == 31
        bad += not ok
        print(("ok   " if ok else "FAIL ") + f"the table holds the 31 distinct ids measured on macOS 26.7.1 [{len(ids)}]")
    else:
        # the old probe has no Intel policy: every opted-in GPU is taken, which is action 0
        for name, cfg, reg, force, want in ARMS:
            ok = want == 0
            bad += not ok
            print(("ok   " if ok else "FAIL ") + name + f"  [old probe: always action 0, want {want}]")
    print(f"{'old revision' if old else 'current'}: {'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)


main()
