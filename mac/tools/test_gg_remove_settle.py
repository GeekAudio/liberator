"""Remove never waits without limit on the disks: a bare sync waited on every disk of the Mac and held Remove for over five
minutes when one was busy (forever on a dead network share). settle() lets sync run at most GG_SETTLE_SECS."""
import os, pathlib, subprocess, sys, tempfile, time
ROOT = pathlib.Path(__file__).resolve().parent.parent
gg = (ROOT / "Resources/nullmoth-golden-gate.sh").read_text()
fails = []
def arm(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else "  " + str(detail)[:300]))
    if not ok: fails.append(name)
i = gg.index("  settle() {"); j = gg.index("return 0; }", i) + len("return 0; }")
fn = gg[i:j]
arm("the remove step calls settle, not a bare sync", "\n    settle\n" in gg and "\n    sync\n" not in gg)
for label, body, limit in (("hangs", "sleep 600", 8), ("fast", "exit 0", 3)):
    with tempfile.TemporaryDirectory() as td:
        s = pathlib.Path(td, "sync"); s.write_text("#!/bin/bash\n" + body + "\n"); s.chmod(0o755)
        t0 = time.time()
        r = subprocess.run(["/bin/bash", "-c", fn + "\nsettle; echo DONE"], capture_output=True, text=True, timeout=60,
                           env=dict(os.environ, PATH=f"{td}:/usr/bin:/bin", GG_SETTLE_SECS="3"))
        dt = time.time() - t0
        if label == "hangs":
            arm(f"a sync that never returns holds settle for the limit only ({dt:.1f} s, limit 3 s)", "DONE" in r.stdout and dt < limit, r.stdout + r.stderr)
        else:
            arm(f"control: a quick sync returns at once ({dt:.1f} s)", "DONE" in r.stdout and dt < limit, r.stdout + r.stderr)
print("all passed" if not fails else f"{len(fails)} failed")
sys.exit(1 if fails else 0)
