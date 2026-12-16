#!/usr/bin/env python3
"""licence_audit.py finds a GPL-only source in a compile list, and the real i915 list had one (intel_uncore_trace.c).
  usage: test_licence_audit.py [--old]      (--old checks the i915 build script of the revision before the exclusion)
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools/licence_audit.py"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def run(x, *lists):
    r = subprocess.run([sys.executable, str(TOOL), str(x), *lists], capture_output=True, text=True)
    return r.returncode, r.stdout


if "--old" in sys.argv:
    old = subprocess.run(["git", "-C", str(ROOT), "show", "c556c91:xkpi/all-i915.sh"], check=True, capture_output=True, text=True).stdout
    check("the i915 build leaves out the GPL-2.0-only trace file", "intel_uncore_trace.c" in old.split("EXCLUDE=")[1].split("\n")[0])
    print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)

check("the i915 build leaves out the GPL-2.0-only trace file",
      "intel_uncore_trace.c" in (ROOT / "xkpi/all-i915.sh").read_text().split("EXCLUDE=")[1].split("\n")[0])
with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t)
    files = {
        "mit.c": "/* SPDX-License-Identifier: MIT */\nint a;\n",
        "dual.c": "// SPDX-License-Identifier: GPL-2.0 OR MIT\nint a;\n",
        "dual2.c": "// SPDX-License-Identifier: GPL-2.0-only OR MIT\nint a;\n",
        "bsd.c": "/*\n * SPDX-License-Identifier: BSD-2-Clause\n */\nint a;\n",
        "gpl.c": "// SPDX-License-Identifier: GPL-2.0\nint a;\n",
        "gplplus.c": "// SPDX-License-Identifier: GPL-2.0-or-later\nint a;\n",
        "text_mit.c": "/* Permission is hereby granted, free of charge, to any person obtaining a copy */\nint a;\n",
        "text_gpl.c": "/* This program is free software; you can redistribute it under the GNU General Public License */\nint a;\n",
        "none.c": "int a;\n",
    }
    for n, c in files.items():
        (t / n).write_text(c)

    def lst(*names):
        (t / "l.txt").write_text("\n".join(str(t / n) for n in names) + "\n")
        return run(t, "l.txt")

    rc, out = lst("mit.c", "dual.c", "dual2.c", "bsd.c", "text_mit.c")
    check("MIT, BSD and GPL-or-MIT sources pass", rc == 0, out.strip())
    rc, out = lst("mit.c", "gpl.c")
    check("a GPL-2.0-only source fails the audit and is named", rc == 1 and "GPL-only" in out and "gpl.c" in out)
    rc, out = lst("gplplus.c")
    check("GPL-2.0-or-later without an MIT alternative fails", rc == 1)
    rc, out = lst("text_gpl.c")
    check("a GPL header with no SPDX line and no permissive grant fails", rc == 1)
    rc, out = lst("none.c")
    check("a file with no licence text is UNKNOWN (exit 2), not clean", rc == 2 and "UNKNOWN" in out)
    (t / "bad.txt").write_text("")
    rc, out = run(t, "missing.txt")
    check("an unreadable list is not a pass", rc == 2 and "UNREADABLE" in out)
print(f"current: {'FAILED' if bad else 'all passed'} ({bad} failing)")
sys.exit(1 if bad else 0)
