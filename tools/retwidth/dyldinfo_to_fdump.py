#!/usr/bin/env python3
"""Turn `dyld_info -section_bytes __TEXT __text <image>` output into retwidth2 input lines: "sym EXEC addr hex"
(the WHOLE function body: from its label to the next label; --cap N limits it, --only NAMES keeps just the
names listed one per line). dyld_info prints one "_symbol:" label per function (local symbols included)
followed by "0xADDR: HH HH .." rows. Usage: dyldinfo_to_fdump.py dump.txt [more.txt ...] > natives.fdump
A dump with no function read is an error (UNKNOWN, never an empty success)."""
import re, sys
def convert(lines, cap=0, only=None):
    out, name, addr, buf = [], None, None, bytearray()
    def flush():
        if name is not None and buf:
            nm = name[1:] if name.startswith('_') else name
            if only is None or nm in only:
                out.append(f"{nm} EXEC {addr:x} {bytes(buf[:cap] if cap else buf).hex()}")
    for line in lines:
        m = re.match(r"^(\S+):\s*$", line)
        if m and not line.startswith("0x") and not line.startswith("("):
            flush(); name, addr, buf = m.group(1), None, bytearray(); continue
        m = re.match(r"^0x([0-9A-Fa-f]+):\s+((?:[0-9A-Fa-f]{2}\s*)+)$", line)
        if m and name is not None:
            if addr is None: addr = int(m.group(1), 16)
            if not cap or len(buf) < cap: buf += bytes.fromhex(m.group(2).replace(" ", ""))
    flush()
    return out
if __name__ == "__main__":
    args = sys.argv[1:]; cap = 0; only = None
    if "--cap" in args:
        i = args.index("--cap"); cap = int(args[i + 1]); del args[i:i + 2]
    if "--only" in args:
        i = args.index("--only"); only = set(open(args[i + 1]).read().split()); del args[i:i + 2]
    rows = []
    for p in args:
        rows += convert(open(p, errors="replace").read().splitlines(), cap, only)
    if not rows:
        sys.exit("dyldinfo_to_fdump: no function read from the input (UNKNOWN, not an empty result)")
    print("\n".join(rows))
