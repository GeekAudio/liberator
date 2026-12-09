#!/usr/bin/env python3
"""uploadMetaHeader (Sources/SavedReports.swift) replaces three copies of the X-Meta construction that each ended in
try!. Compiles the real function on its own and checks the header decodes to the consent/notes/batch JSON, uses the
URL-safe alphabet without padding, and survives quotes and backslashes in the notes (what a user typed)."""
import base64
import json
import pathlib
import subprocess
import sys
import tempfile
import sys as _sys, pathlib as _pl; _sys.path.insert(0, str(_pl.Path(__file__).resolve().parents[2] / "mac" / "tools")); from mac_source import read_swift  # noqa: E402,E401

ROOT = pathlib.Path(__file__).resolve().parents[1]
src = (ROOT / "Sources/SavedReports.swift").read_text()
fails = 0


def arm(name, ok, detail=""):
    global fails
    print(("ok   " if ok else "FAIL ") + name + (f" ({detail})" if detail else ""))
    fails += not ok


users = [read_swift(ROOT / "Sources" / f) for f in ("main.swift", "ReachedDesktop.swift", "TesterLane.swift")]
arm("no force-try is left on an upload header", all("try! JSONSerialization" not in t for t in users))
arm("the three uploaders use the shared header", all("uploadMetaHeader(" in t for t in users))
slice_ = src.split("// meta-begin", 1)[1].split("// meta-end", 1)[0].split("\n", 1)[1]
harness = "import Foundation\n" + slice_ + '''
print(uploadMetaHeader(notes: "q\\"uote \\\\ back ~~~???", batch: "b1") ?? "nil")
print(uploadMetaHeader(notes: "n", batch: "b2", reporter: "abababababababababababababababab") ?? "nil")
'''
with tempfile.TemporaryDirectory() as d:
    f = pathlib.Path(d) / "main.swift"; f.write_text(harness)
    exe = pathlib.Path(d) / "t"
    subprocess.run(["xcrun", "swiftc", "-Onone", str(f), "-o", str(exe)], check=True, capture_output=True, timeout=300)
    out, out2 = (subprocess.run([str(exe)], capture_output=True, text=True, timeout=60).stdout.strip().splitlines() + ["", ""])[:2]
arm("the header has no padding or +/ characters", out != "nil" and not any(c in out for c in "+/="), out)
doc = json.loads(base64.urlsafe_b64decode(out + "=" * (-len(out) % 4)))
arm("it decodes to consent, the notes with quotes and backslashes intact, and the batch",
    doc == {"consent": True, "notes": 'q"uote \\ back ~~~???', "batch": "b1"}, str(doc))
doc2 = json.loads(base64.urlsafe_b64decode(out2 + "=" * (-len(out2) % 4)))
arm("a reporter token rides in the header when given (and is left out when empty, the line above)",
    doc2 == {"consent": True, "notes": "n", "batch": "b2", "reporter": "ab" * 16}, str(doc2))
print(f"{fails} failed")
sys.exit(1 if fails else 0)
