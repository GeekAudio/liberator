#!/usr/bin/env python3
"""The macOS 27 lay-down stops before anything is written when SIP's filesystem protection is on (the Preboot folder
write failed with "mkdir: Operation not permitted" after the system volume was copied). Cuts the real preflight block
out of kit/laydown/lay-down-27.sh and runs it with a stand-in csrutil, so the test cannot drift from the script.

Arms: SIP fully on (refused), custom SIP with filesystem protection on (refused), the 0xA03 state the 1401 builder
writes (Filesystem Protections: disabled, allowed), SIP fully off (allowed), an unreadable csrutil (goes on, says
UNKNOWN). A control checks that the refusal text names the setting and the Recovery command.
Run on the mini: python3 mac/tools/test_laydown_sip.py [repo root]"""
import os
import pathlib
import subprocess
import sys
import tempfile

root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[2])
script = (root / "kit/laydown/lay-down-27.sh").read_text()
BEGIN, END = "# SIP preflight begin\n", "# SIP preflight end\n"
assert script.count(BEGIN) == 1 and script.count(END) == 1, "the SIP preflight block is missing from lay-down-27.sh"
block = script[script.index(BEGIN):script.index(END) + len(END)]
# the two helpers the block calls, taken from the script itself
system_stop = next(l for l in script.splitlines() if l.startswith("system_stop() {"))
note = next(l for l in script.splitlines() if l.startswith("note() {"))

FULL_ON = "System Integrity Protection status: enabled.\n"
FS_ON = ("System Integrity Protection status: unknown (Custom Configuration).\n\nConfiguration:\n"
         "\tApple Internal: disabled\n\tKext Signing: disabled\n\tFilesystem Protections: enabled\n")
A03 = ("System Integrity Protection status: unknown (Custom Configuration).\n\nConfiguration:\n"
       "\tApple Internal: disabled\n\tKext Signing: disabled\n\tFilesystem Protections: disabled\n"
       "\tDebugging Restrictions: enabled\n")
FULL_OFF = "System Integrity Protection status: disabled.\n"
fails = 0


def run(csr_text, csrutil_works=True):
    with tempfile.TemporaryDirectory() as d:
        b = pathlib.Path(d)
        body = 'cat "$CSR_FILE"' if csrutil_works else "exit 1"
        (b / "csrutil").write_text(f"#!/bin/sh\n{body}\n")
        os.chmod(b / "csrutil", 0o755)
        (b / "csr.txt").write_text(csr_text)
        (b / "t.sh").write_text(f"{note}\n{system_stop}\n{block}\necho REACHED-NEXT-CHECK\n")
        env = dict(os.environ, PATH=f"{b}:/usr/bin:/bin", CSR_FILE=str(b / "csr.txt"))
        r = subprocess.run(["/bin/bash", str(b / "t.sh")], capture_output=True, text=True, env=env, timeout=30)
        return r.returncode, r.stdout


def check(name, ok, detail=""):
    global fails
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else "  " + detail))
    fails += not ok


for label, text in (("SIP fully on", FULL_ON), ("custom SIP with filesystem protection on", FS_ON)):
    rc, out = run(text)
    check(f"{label}: refused with exit 3 before the next check", rc == 3 and "REACHED-NEXT-CHECK" not in out
          and out.startswith("SYSTEM:") and "RESULT system" in out, f"rc={rc} out={out[:120]}")
    check(f"{label}: the notice names the setting and the Recovery command",
          "filesystem protection" in out and "csrutil enable --without fs" in out and "Recovery" in out
          and "Nothing was changed" in out, out[:200])

rc, out = run(A03)
check("the 0xA03 state (Filesystem Protections: disabled) is allowed", rc == 0 and "REACHED-NEXT-CHECK" in out
      and "SYSTEM:" not in out, f"rc={rc} out={out[:120]}")
rc, out = run(FULL_OFF)
check("SIP fully off is allowed", rc == 0 and "REACHED-NEXT-CHECK" in out and "SYSTEM:" not in out)
rc, out = run("", csrutil_works=False)
check("an unreadable csrutil goes on and says UNKNOWN", rc == 0 and "REACHED-NEXT-CHECK" in out and "UNKNOWN" in out
      and "SYSTEM:" not in out, f"rc={rc} out={out[:160]}")

# the checker must be able to fail: a block with the refusal cut out lets the fully-on arm through
broken = block.replace("system_stop", "echo skipped #")
with tempfile.TemporaryDirectory() as d:
    b = pathlib.Path(d)
    (b / "csrutil").write_text(f"#!/bin/sh\nprintf '%s' '{FULL_ON.strip()}'\n"); os.chmod(b / "csrutil", 0o755)
    (b / "t.sh").write_text(f"{note}\n{system_stop}\n{broken}\necho REACHED-NEXT-CHECK\n")
    r = subprocess.run(["/bin/bash", str(b / "t.sh")], capture_output=True, text=True,
                       env=dict(os.environ, PATH=f"{b}:/usr/bin:/bin"), timeout=30)
    check("control: without the refusal the fully-on arm reaches the next check", "REACHED-NEXT-CHECK" in r.stdout
          and "SYSTEM:" not in r.stdout)
sys.exit(1 if fails else 0)
