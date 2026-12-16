#!/usr/bin/env python3
"""fork_xe_mtl.py on Intel's 6.14 xe_ggtt.c and xe_gsc.c (usage: test_fork_xe_mtl.py <dir holding the v6.14 files>):
the scanout keeper runs once, right before xe_ggtt_initial_clear in xe_ggtt_init; the GSC line sits in gsc_work before the
LOAD_FAIL decision; a second run, a tree without rel-29-nmx's runtime-PM edit, and a changed anchor all stop loudly
and leave the files as they were."""
import pathlib, shutil, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
UP = pathlib.Path(sys.argv[1])
PM_OLD = "bool xe_pm_runtime_get_if_active(struct xe_device *xe)\n{\n\treturn pm_runtime_get_if_active(xe->drm.dev) > 0;\n}\n"
PM_NEW = "bool xe_pm_runtime_get_if_active(struct xe_device *xe)\n{\n\tpm_runtime_get_noresume(xe->drm.dev);\n\treturn true;\n}\n"
fails = 0
def arm(name, ok, detail=""):
    global fails
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f" ({detail})"))
    fails += not ok
def tree(pm):
    d = pathlib.Path(tempfile.mkdtemp())
    for f in ("xe_ggtt.c", "xe_gsc.c"):
        shutil.copy(UP / f, d / f)
    (d / "xe_pm.c").write_text(pm)
    return d
def run(d):
    return subprocess.run([sys.executable, "-I", str(ROOT / "xkpi/fork_xe_mtl.py"), str(d)], capture_output=True, text=True)

d = tree(PM_NEW); r = run(d); g = (d / "xe_ggtt.c").read_text(); s = (d / "xe_gsc.c").read_text()
arm("applies on the 6.14 files", r.returncode == 0, r.stderr[-300:])
fn = g[g.index("int xe_ggtt_init(struct xe_ggtt *ggtt)\n{"):]; fn = fn[:fn.index("\n}\n")]
arm("one keeper call, inside xe_ggtt_init, directly before the initial clear",
    g.count("\tnmx_xe_reserve_boot_scanout(ggtt);\n") == 1 and
    "\tnmx_xe_reserve_boot_scanout(ggtt);\n\txe_ggtt_initial_clear(ggtt);\n" in fn)
wk = s[s.index("static void gsc_work(struct work_struct *work)"):]; wk = wk[:wk.index("\n}\n")]
arm("GSC line inside gsc_work, before the LOAD_FAIL decision",
    s.count("nmx: GSC firmware is loaded") == 1 and wk.index("nmx: GSC firmware") < wk.index("XE_UC_FIRMWARE_LOAD_FAIL"))
before = g; r2 = run(d)
arm("a second run stops and changes nothing", r2.returncode != 0 and (d / "xe_ggtt.c").read_text() == before)
d2 = tree(PM_OLD); r3 = run(d2)
arm("a tree without the runtime-PM prerequisite stops, naming it",
    r3.returncode != 0 and "b40ac47" in (r3.stderr + r3.stdout) and (d2 / "xe_ggtt.c").read_text() == (UP / "xe_ggtt.c").read_text())
d3 = tree(PM_NEW); (d3 / "xe_gsc.c").write_text((UP / "xe_gsc.c").read_text().replace("ret = gsc_upload_and_init(gsc);", "ret = gsc_upload_and_init(gsc); ", 1))
r4 = run(d3)
arm("negative: a changed GSC anchor stops the fork", r4.returncode != 0 and "AssertionError" in r4.stderr)
for x in (d, d2, d3):
    shutil.rmtree(x)
print(f"{fails} failed")
sys.exit(1 if fails else 0)
