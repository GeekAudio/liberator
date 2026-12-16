#!/usr/bin/env python3
"""kext_error.py names every libkern kext error as the SDK's OSKextLib.h does, and the field's -603946985 as a start failure.
Exit 2 (UNKNOWN, not a pass) when no SDK header can be found.
"""
import glob, pathlib, re, subprocess, sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import kext_error as k

sdk = subprocess.run(["xcrun", "--show-sdk-path"], capture_output=True, text=True).stdout.strip()
hdrs = glob.glob(sdk + "/System/Library/Frameworks/Kernel.framework/Headers/libkern/OSKextLib.h")
if not hdrs:
    print("UNKNOWN: no OSKextLib.h in the SDK")
    sys.exit(2)
h = open(hdrs[0]).read()
pairs = re.findall(r"#define (kOSKextReturn\w+)\s+libkern_kext_err\((0x[0-9a-f]+)\)", h)
bad = 0
for n, c in pairs:
    ok = k.decode(0xDC008000 + int(c, 16))[1] == n
    bad += not ok
    if not ok:
        print(f"FAIL {n} (0x{int(c, 16):x}) decodes as {k.decode(0xDC008000 + int(c, 16))[1]}")
print(("ok   " if not bad else "FAIL ") + f"all {len(pairs)} libkern kext errors in the SDK header decode to their names")
ok = k.decode(-603946985)[1] == "kOSKextReturnStartStopError"
bad += not ok
print(("ok   " if ok else "FAIL ") + "-603946985 (Lunar Lake report, 'start/stop routine failed') is kOSKextReturnStartStopError")
ok = k.decode(-5)[1] is None and k.decode(0)[1] is None
bad += not ok
print(("ok   " if ok else "FAIL ") + "a number that is not a libkern kext error is not given a name")
sys.exit(1 if bad else 0)
