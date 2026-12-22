#!/usr/bin/env python3
"""No GPL-only source is compiled into NMXGPU.kext.

NMXGPU is MIT/BSD code from drm-kmod, FreeBSD and Linux (amdgpu, i915, xe, the DRM core) plus the port's own sources.
GPL-2.0-only files in those trees are tracepoint glue, KUnit tests and the like; they must stay out of the compile lists
(NMXNPU is the GPL kext, with its own lists). This reads the lists the build compiled (srcs.txt, srcs-i915.txt,
srcs-xe.txt) and reports every source whose licence is GPL without an MIT or BSD alternative.
A file with no SPDX line is judged by its header text: a GPL mention with no MIT/BSD grant fails; no licence text at all
is reported as UNKNOWN, not as clean.
  usage: licence_audit.py <xkpi dir> [list ...]        exit 0 clean, 1 GPL-only found, 2 UNKNOWN files or lists unreadable
"""
import pathlib, re, sys

GPL = re.compile(r"\bGPL\b|GNU General Public|GPL-[0-9]")
# the grants the sources actually carry: MIT/X11 ("Permission is hereby granted"), the Intel/VMware HPND wording
# ("Permission to use, copy, modify, distribute, and sell this software"), BSD, ISC; __FBSDID marks FreeBSD project files
# (drm-kmod's module glue), which are BSD-licensed by the project's rules
PERMISSIVE = re.compile(r"\bMIT\b|\bBSD\b|Permission is hereby granted|Permission to use, copy, modify, distribute|"
                        r"Redistribution and use|\bISC\b|\bApache\b|PolyForm|Zlib|zlib|public domain|__FBSDID", re.I)


def judge(path):
    head = "".join(open(path, errors="replace").readlines()[:80])
    spdx = re.search(r"SPDX-License-Identifier:\s*([^\n*]*?)\s*(?:\*/)?\s*$", head, re.M)
    if spdx:
        expr = spdx.group(1)
        if GPL.search(expr) and not PERMISSIVE.search(expr):
            return "gpl-only", expr
        return "ok", expr
    if GPL.search(head) and not PERMISSIVE.search(head):
        return "gpl-only", "header text"
    if PERMISSIVE.search(head):
        return "ok", "header text"
    return "unknown", "no licence text in the first 80 lines"


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    x = pathlib.Path(sys.argv[1])
    lists = sys.argv[2:] or ["srcs.txt", "srcs-i915.txt", "srcs-xe.txt"]
    gpl, unknown, n = [], [], 0
    for name in lists:
        p = x / name
        if not p.exists():
            print(f"UNREADABLE list {p}")
            return 2
        for line in p.read_text().splitlines():
            f = line.strip()
            if not f or f.startswith("#") or not pathlib.Path(f).exists():
                continue
            n += 1
            verdict, why = judge(f)
            if verdict == "gpl-only":
                gpl.append((f, why))
            elif verdict == "unknown":
                unknown.append((f, why))
    for f, why in gpl:
        print(f"GPL-only {f}: {why}")
    for f, why in unknown:
        print(f"UNKNOWN {f}: {why}")
    print(f"{n} sources checked: {len(gpl)} GPL-only, {len(unknown)} with no licence text")
    return 1 if gpl else (2 if unknown else 0)


if __name__ == "__main__":
    sys.exit(main())
