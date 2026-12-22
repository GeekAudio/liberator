#!/usr/bin/env python3
"""Turn a copy of the NMX tree's NMXGPU kext source into the macOS 27 (Liberator) build.

    python3 patch_nmxgpu_darwin27.py <xkpi folder of a copy>          apply
    python3 patch_nmxgpu_darwin27.py <xkpi folder of a copy> --check  say whether it is applied, change nothing

The 2.x source refuses every kernel other than Darwin 24 and 25 in probe() and start(), ahead of every boot argument,
so the 2.x binary links against the macOS 27.2 collections and still never attaches there. Liberator and the 2.x line
carry separate drivers, so this build accepts Darwin 27 only, the mirror image of the 2.x rule.

Each change is anchored on an exact string that must occur the stated number of times; a count that does not match
stops before anything is written, and the file is replaced in one step.
"""
import os
import sys

FILE = "xnu/nmx_kext.cpp"
OLD_GATE = "    if (version_major != 24 && version_major != 25)\n"
NEW_GATE = "    if (version_major != NMX_DARWIN_MAJOR)\n"
OLD_PROBE_NOTE = "    /* the 2.x line supports macOS 15 (Darwin 24) and macOS 26 (Darwin 25) only; no boot-arg overrides it */\n"
NEW_PROBE_NOTE = ("    /* this build runs on macOS 27 (Darwin 27) only; the 2.x line for macOS 15 and 26 is a separate build, and no\n"
                  "       boot argument overrides either */\n")
OLD_INC = '#include "nmx_wake_policy.h"\n'
NEW_INC = ('#include "nmx_wake_policy.h"\n'
           "\n"
           "/* The one kernel major this build attaches on. Liberator (macOS 27) and the 2.x line (macOS 15 and 26) ship\n"
           "   separate builds, so each refuses the other's kernels instead of relying on the installer to keep them apart. */\n"
           "#ifndef NMX_DARWIN_MAJOR\n"
           "#define NMX_DARWIN_MAJOR 27\n"
           "#endif\n")
EDITS = [(OLD_INC, NEW_INC, 1), (OLD_PROBE_NOTE, NEW_PROBE_NOTE, 1), (OLD_GATE, NEW_GATE, 2)]


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    path = os.path.join(sys.argv[1], FILE)
    with open(path) as fh:
        text = fh.read()
    applied = NEW_GATE in text and OLD_GATE not in text
    if "--check" in sys.argv[2:]:
        print("applied" if applied else "not applied")
        return 0 if applied else 1
    if applied:
        print("already applied")
        return 0
    for old, new, count in EDITS:
        n = text.count(old)
        if n != count:
            sys.exit(f"STOP: {old.strip()[:60]!r} occurs {n} times, expected {count}; nothing written")
    for old, new, _ in EDITS:
        text = text.replace(old, new)
    tmp = path + ".tmp"
    with open(tmp, "w") as fh:
        fh.write(text)
    os.replace(tmp, path)
    print(f"patched {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
