#!/usr/bin/env python3
"""xkpi/fork_xe.py makes Intel's Linux 6.14 xe usable on a Panther Lake SR-IOV virtual function under macOS.
Applies the fork script, as committed at a git revision or as in the working tree, to a pristine copy of 6.14's xe
directory and checks what the forked source says. Every arm is a named sentence; the "pristine" arms prove each
predicate is false before the fork, so none can pass vacuously.
  usage: test_xe_ptl_fork.py [--rev REV] [xe-dir]     (REV, or a path to an older fork_xe.py, must FAIL: the negative control)
         xe-dir is the argument or $XE_SRC (drivers/gpu/drm/xe of a Linux 6.14 tree); exit 2 (UNKNOWN) without it
"""
import os, pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def rd(d, n):
    return (d / n).read_text()


def arms(d):
    """name -> predicate over a tree; each reads its files when called"""
    return {
        "Panther Lake enables the SR-IOV VF path":
            lambda: re.search(r"PLATFORM\(PANTHERLAKE\),[^}]*\.has_sriov = true", rd(d, "xe_pci.c"), re.S) is not None,
        "xe's PCI driver is named drmn so LinuxKPI offers it the display device":
            lambda: 'xe_pci_driver = {\n\t.name = "drmn"' in rd(d, "xe_pci.c"),
        "the VF GMD_ID read maps the root GT's MMIO before talking to the GuC":
            lambda: "xe_gt_mmio_init(gt);\n\t\txe_guc_comm_init_early(&gt->uc.guc);" in rd(d, "xe_pci.c"),
        "the media GSI offset is cleared after the media GMD_ID read":
            lambda: "gt->mmio.adj_offset = 0;" in rd(d, "xe_pci.c"),
        "a G2H wait polls the reply handler while interrupts are not installed":
            lambda: "xe_guc_ct_irq_handler(ct);\n\t\t\tret = wait_event_timeout" in rd(d, "xe_guc_ct.c"),
        "the G2H completion flag is read and written once":
            lambda: "WRITE_ONCE(g2h_fence->done, true)" in rd(d, "xe_guc_ct.c")
            and rd(d, "xe_guc_ct.c").count("READ_ONCE(g2h_fence.done)") >= 3,
        "runtime-PM get_if_active and get_if_in_use report the device awake":
            lambda: "pm_runtime_get_if_active(xe->drm.dev) > 0" not in rd(d, "xe_pm.c")
            and "pm_runtime_get_if_in_use(xe->drm.dev) > 0" not in rd(d, "xe_pm.c"),
        "reclaim-time resume is safe on SR-IOV parts":
            lambda: "return !xe->d3cold.capable;" in rd(d, "xe_pm.c"),
        "a VF skips the driver FLR":
            lambda: "if (IS_SRIOV_VF(xe))\n\t\treturn true;" in rd(d, "xe_device.c"),
        "a VF resets through the GuC instead of the PF-only GT reset":
            lambda: "xe_gt_sriov_vf_reset(gt)" in rd(d, "xe_gt.c")
            and "int xe_gt_sriov_vf_reset" in rd(d, "xe_gt_sriov_vf.c")
            and "xe_gt_sriov_vf_reset" in rd(d, "xe_gt_sriov_vf.h"),
        "memory-based interrupts always dispatch the user and GuC-to-host handlers":
            lambda: "if (memirq_received(memirq, status, ilog2(GT_RENDER_USER_INTERRUPT)" not in rd(d, "xe_memirq.c")
            and "if (memirq_received(memirq, status, ilog2(GUC_INTR_GUC2HOST)" not in rd(d, "xe_memirq.c"),
        "Xe3 render workarounds 14026781792, 22021007897 and 14024681466 are in the context table":
            lambda: all(f'XE_RTP_NAME("{w}")' in rd(d, "xe_wa.c") for w in ("14026781792", "22021007897", "14024681466"))
            and all(r in rd(d, "regs/xe_gt_regs.h") for r in
                    ("DIS_TE_PATCH_CTRL", "SBE_PUSH_CONSTANT_BEHIND_FIX_ENABLE", "FAST_CLEAR_VALIGN_FIX",
                     "XEHP_COMMON_SLICE_CHICKEN4")),
    }


def main():
    rev = None
    a = sys.argv[1:]
    if a[:1] == ["--rev"]:
        rev, a = a[1], a[2:]
    src = pathlib.Path(a[0] if a else os.environ.get("XE_SRC", "/nonexistent"))
    if not (src / "xe_pci.c").exists():
        print(f"UNKNOWN: no xe source at {src}")
        sys.exit(2)
    with tempfile.TemporaryDirectory() as td:
        td = pathlib.Path(td)
        shutil.copytree(src, td / "pristine", ignore=shutil.ignore_patterns("tests"))
        shutil.copytree(td / "pristine", td / "forked")
        script = td / "fork_xe.py"
        if rev and os.path.isfile(rev):
            script.write_text(pathlib.Path(rev).read_text())
        elif rev:
            r = subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:xkpi/fork_xe.py"], capture_output=True, text=True)
            if r.returncode:
                print("UNKNOWN: " + r.stderr.strip())
                sys.exit(2)
            script.write_text(r.stdout)
        else:
            shutil.copy(ROOT / "xkpi/fork_xe.py", script)
        r = subprocess.run([sys.executable, "-I", str(script), str(td / "forked")], capture_output=True, text=True)
        check("the fork script applies to pristine 6.14 (every anchor found, counts asserted)", r.returncode == 0,
              r.stderr.strip().splitlines()[-1] if r.returncode else "")
        before, after = arms(td / "pristine"), arms(td / "forked")
        for name, pred in before.items():
            check("pristine 6.14 lacks: " + name, not pred())
        for name, pred in after.items():
            try:
                ok = bool(pred())
            except Exception:  # a missing marker is a failed arm, never a crash
                ok = False
            check(name, ok)
    print("PASS" if not bad else f"{bad} FAILED")
    sys.exit(1 if bad else 0)


main()
