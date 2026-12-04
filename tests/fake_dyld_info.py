#!/usr/bin/env python3
"""A canned dyld_info for tests/test_fdump_natives.py: two images (A links B and libSystem; B links C; libSystem
re-exports D) with the output shapes the real tool printed on the PC. Anything it does not know prints nothing."""
import sys
a = sys.argv[1:]
img = a[-1]
def hdr(): print(f"{img} [x86_64]:")
if "-all_dyld_cache" in a:
    print("/lib/A [x86_64h]:\n    -segments:\n        unslid-addr    segment   section        sect-size  seg-size   init/max-prot\n        0x1000    __TEXT                             4KB     r.x/r.x\n        0x2000    __DATA_CONST                       4KB     rw./rw.")
elif "-linked_dylibs" in a:
    hdr()
    print({"/lib/A": "    /lib/B\n    /usr/lib/libSystem.B.dylib", "/lib/B": "    /lib/C", "/usr/lib/libSystem.B.dylib": "    /usr/lib/system/libD.dylib"}.get(img, ""))
elif "-section_bytes" in a and "__stubs" in a:
    hdr(); print("(__TEXT,__stubs) section:\n0x5000: FF 25 FA 0F 00 00 ")
elif "-section_bytes" in a and "__text" in a:
    hdr(); print("(__TEXT,__text) section:\n_f:\n0x4000: C3 ")
elif "-section_bytes" in a:
    hdr(); print("(__DATA_CONST,__got) section:\n0x6000: 00 70 00 00 00 00 00 00 ")
elif "-segments" in a:
    hdr(); print("    -segments:\n        0x1000    __TEXT                             4KB     r.x/r.x\n        0x2000    __DATA_CONST                       4KB     rw./rw.\n        0x2100           __got               8\n        0x2200           __const             64")
elif "-function_starts" in a:
    hdr(); print("    -function_starts:\n        0x7000  _CFEqual")
elif "-exports" in a or "-imports" in a or "-fixups" in a:
    hdr(); print("    -x:")
