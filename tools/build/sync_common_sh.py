#!/usr/bin/env python3
"""Keeps the verbatim copies of kit/lib/common.sh blocks inside the installers equal to the source.
  python3 tools/build/sync_common_sh.py          rewrite every marked block from kit/lib/common.sh
  python3 tools/build/sync_common_sh.py --check  exit 1 when a copy differs (tests/test_common_sh.py runs this)"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LIB = ROOT / "kit/lib/common.sh"
MARK = re.compile(r"^# >>> common\.sh (\w+)\n(.*?)^# <<< common\.sh \1\n", re.S | re.M)


def blocks(text):
    return {m.group(1): m.group(0) for m in MARK.finditer(text)}


def users():
    out = []
    for p in sorted(ROOT.rglob("*.sh")):
        rel = p.relative_to(ROOT)
        if rel.parts[0] in ("upstream", "vendor") or p == LIB:
            continue
        if ">>> common.sh" in p.read_text(errors="replace"):
            out.append(p)
    return out


def main(check):
    src = blocks(LIB.read_text())
    bad = []
    for p in users():
        text = p.read_text()
        new = MARK.sub(lambda m: src[m.group(1)] if m.group(1) in src else m.group(0), text)
        for name in blocks(text):
            if name not in src:
                bad.append(f"{p.relative_to(ROOT)}: unknown block {name}")
        if new != text:
            bad.append(f"{p.relative_to(ROOT)}: differs from kit/lib/common.sh")
            if not check:
                p.write_text(new)
    for b in bad:
        print(b)
    return 1 if (bad and check) else 0


if __name__ == "__main__":
    sys.exit(main("--check" in sys.argv))
