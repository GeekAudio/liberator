#!/usr/bin/env python3
"""A clean copy of xkpi/ builds without links someone made by hand.

The first build of this tree on a clean copy compiled 19 of 193 xe sources: 174 failed with "'uapi/drm/xe_drm.h' file not
found", because obj-xe/gen/uapi (a link to Linux 6.14's uapi headers) existed only in the author's build directory. Same for
fbroot/ and i915. tree-setup.sh makes them. With --old the build scripts of the revision before the change are checked.
  usage: test_tree_setup.py [--old]
"""
import os, pathlib, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
OLD_REV = "c556c91"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def show(rev, path):
    return subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"], check=True, capture_output=True, text=True).stdout


def main():
    old = "--old" in sys.argv
    if old:
        xe = show(OLD_REV, "xkpi/all-xe.sh")
        check("all-xe.sh makes the obj-xe/gen/uapi link xe's includes need", "obj-xe/gen/uapi" in xe or "tree-setup" in xe)
        check("the build scripts run a tree setup before compiling",
              all("tree-setup" in show(OLD_REV, f"xkpi/{f}") for f in ("all.sh", "all-i915.sh", "all-xe.sh")))
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    for f in ("all.sh", "all-i915.sh", "all-xe.sh"):
        check(f"{f} runs tree-setup.sh before compiling", "./tree-setup.sh || exit 1" in (ROOT / "xkpi" / f).read_text())
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        k, v = t / "up/kpi", t / "up/linux-6.14"
        for d in ("freebsd-src/sys/compat/linuxkpi", "freebsd-src/sys/contrib/dev/acpica", "drm-kmod/drivers/gpu/drm/i915"):
            (k / d).mkdir(parents=True)
        (v / "include/uapi/drm").mkdir(parents=True)
        (v / "include/uapi/drm/xe_drm.h").write_text("/* uapi */\n")
        x = t / "xkpi"
        x.mkdir()
        shutil.copy(ROOT / "xkpi/tree-setup.sh", x)
        shutil.copy(ROOT / "xkpi/apply-patches.sh", x)      # tree-setup.sh runs it (no patches in this stand-in)
        # the scripts name the trees; the real ones are rewritten to the stand-ins
        (x / "cc.sh").write_text(f"K={k}\n")
        (x / "cc-xe.sh").write_text(f"V={v}\n")
        os.chmod(x / "tree-setup.sh", 0o755)
        r = subprocess.run([str(x / "tree-setup.sh")], capture_output=True, text=True)
        check("tree-setup.sh succeeds on a clean copy", r.returncode == 0, r.stderr.strip())
        check("obj-xe/gen/uapi reaches the xe uapi header", (x / "obj-xe/gen/uapi/drm/xe_drm.h").read_text() == "/* uapi */\n")
        check("fbroot, and the i915 link, reach their trees",
              (x / "fbroot/compat/linuxkpi").resolve() == (k / "freebsd-src/sys/compat/linuxkpi").resolve()
              and (x / "fbroot/contrib/dev/acpica").resolve() == (k / "freebsd-src/sys/contrib/dev/acpica").resolve()
              and (x / "i915").resolve() == (k / "drm-kmod/drivers/gpu/drm/i915").resolve())
        check("each tree's state is printed (not a git checkout here)", r.stdout.count("is not a git checkout") == 3, r.stdout.strip()[:80])
        r2 = subprocess.run([str(x / "tree-setup.sh")], capture_output=True, text=True)
        check("a second run changes nothing and succeeds", r2.returncode == 0)
        shutil.rmtree(v)
        shutil.rmtree(x / "obj-xe")
        r3 = subprocess.run([str(x / "tree-setup.sh")], capture_output=True, text=True)
        check("a missing upstream tree stops the build and names it", r3.returncode == 1 and "xe_drm.h" in r3.stderr,
              r3.stderr.strip()[:80])
        check("and creates no dangling link", not (x / "obj-xe/gen/uapi").exists() and not (x / "obj-xe/gen/uapi").is_symlink())
    # the real scripts keep the trees where tree-setup looks
    cc, ccxe = (ROOT / "xkpi/cc.sh").read_text(), (ROOT / "xkpi/cc-xe.sh").read_text()
    check("cc.sh and cc-xe.sh still define K= and V= on a line of their own",
          any(l.startswith("K=") for l in cc.splitlines()) and any(l.startswith("V=") for l in ccxe.splitlines()))
    print(f"current: {'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)


main()
