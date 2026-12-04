#!/usr/bin/env python3
"""Lists every `2>/dev/null` in the installer scripts and sorts it into probe (a read-only question whose failure is an
answer) or ACTION (a write, copy, mount, download, boot or kernel-collection change whose error text is thrown away).
  python3 tools/check/audit_stderr.py            summary per script, then the ACTION lines
  python3 tools/check/audit_stderr.py --json     the same as JSON
The classification is by the command word on the line; a line with both kinds counts as ACTION."""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ["mac/Resources/nullmoth-setup.sh", "kit/laydown/lay-down-27.sh", "kit/driver_apple/install-apple.sh"]
ACTION = re.compile(
    r"(?<![\w-])(cp|mv|rm|ln|ditto|mkdir|chown|chmod|chflags|touch|tee|dd|tar|unzip|curl|bless|csrutil|codesign|"
    r"kmutil\s+(create|install|load|unload|trigger)|diskutil\s+(unmount|unmountDisk|mount|erase\w*|apfs\s+(add|delete|resize)\w*|"
    r"partitionDisk|repair\w*|eject)|hdiutil\s+(attach|create|detach|convert)|launchctl\s+(bootstrap|bootout|load|unload|kickstart)|"
    r"nvram\s+[A-Za-z0-9:-]+=|pkgutil\s+--expand\w*|plutil\s+-(replace|insert|remove|convert)|PlistBuddy[^|;]*-c\s+\S?(Set|Add|Delete)|"
    r"sed\s+-i|rsync|xattr\s+-[a-z]*[cdw]|install\s+-|mount\s|umount|scutil\s+--set|pmset\s+-a|spctl\s+--\w+)\b")


def classify(line):
    code = line.split("#", 1)[0] if not re.search(r"['\"].*#.*['\"]", line) else line
    code = re.sub(r"(command\s+-v|type\s+-\w+|which)\s+\S+", "", code)   # asking whether a tool exists is a probe
    return "ACTION" if ACTION.search(code) else "probe"


def audit():
    out = {}
    for rel in SCRIPTS:
        rows = []
        for n, line in enumerate((ROOT / rel).read_text(errors="replace").splitlines(), 1):
            if "2>/dev/null" in line and not line.lstrip().startswith("#"):
                rows.append({"line": n, "kind": classify(line), "text": line.strip()[:150]})
        out[rel] = rows
    return out


if __name__ == "__main__":
    res = audit()
    if "--json" in sys.argv:
        print(json.dumps(res, indent=1))
        sys.exit(0)
    for rel, rows in res.items():
        a = [r for r in rows if r["kind"] == "ACTION"]
        print(f"{rel}: {len(rows)} redirects, {len(a)} ACTION, {len(rows) - len(a)} probe")
    for rel, rows in res.items():
        for r in rows:
            if r["kind"] == "ACTION":
                print(f"  {rel}:{r['line']}: {r['text']}")
