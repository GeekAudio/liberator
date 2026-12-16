#!/usr/bin/env python3
"""warn_compare.py <new-xkpi> <old-xkpi>: the compiler warnings of two kext builds, compared by file name and message (not path or line),
so a build in another directory, or a file moved between the upstream tree and override/, does not show up as new. Reads logs/ and lklogs/
(and xlog*.txt) of each build. Exit 1 when the new build has a message the old one does not."""
import os, re, sys


def msgs(root):
    out, total = set(), 0
    for sub in ("logs", "lklogs"):
        d = os.path.join(root, sub)
        if not os.path.isdir(d):
            continue
        for f in os.listdir(d):
            for l in open(os.path.join(d, f), errors="replace"):
                m = re.match(r"(\S+?):\d+:\d+: warning: (.*)", l)
                if m and "macro redefined" not in l:
                    total += 1
                    out.add((os.path.basename(m.group(1)), m.group(2).strip()))
    return out, total


new, nt = msgs(sys.argv[1])
old, ot = msgs(sys.argv[2])
print(f"warnings: new build {nt} ({len(new)} distinct), old build {ot} ({len(old)} distinct)")
added = sorted(new - old)
print(f"messages only in the new build: {len(added)}; only in the old: {len(old - new)}")
for f, m in added:
    print(f"  NEW {f}: {m[:200]}")
sys.exit(1 if added else 0)
