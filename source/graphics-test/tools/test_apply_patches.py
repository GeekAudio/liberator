#!/usr/bin/env python3
"""The port's changes to drm-kmod's i915 are in this repository, not only in one build machine's working tree.

The first build manifest of the build machine's tree (build_manifest.py) listed six modified files in drm-kmod that no repository
held: 212 inserted lines that keep the firmware's boot screen alive, skip a panel power-cycle wait that timed out device
init, and name the probe stage that fails. xkpi/patches/drm-kmod-i915.patch is that diff; apply-patches.sh applies it.
  usage: test_apply_patches.py [<drm-kmod git checkout>]      (default: K= in xkpi/cc.sh)
         --old checks the revision before the change, which has no patch: the live tree cannot be rebuilt from upstream
Exit 2 (UNKNOWN) when the drm-kmod checkout is not on this machine.
"""
import os, pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def sh(*a, **k):
    return subprocess.run(list(map(str, a)), capture_output=True, text=True, **k)


def main():
    old = "--old" in sys.argv
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if args:
        live = pathlib.Path(args[0])
    else:
        k = re.search(r"^K=(.*)$", (ROOT / "xkpi/cc.sh").read_text(), re.M).group(1)
        live = pathlib.Path(k) / "drm-kmod"
    if not (live / ".git").exists():
        print(f"UNKNOWN: no drm-kmod checkout at {live}")
        sys.exit(2)
    patches = sorted((ROOT / "xkpi/patches").glob("drm-kmod-*.patch"))
    patch = patches[0]
    if old:
        r = sh("git", "-C", ROOT, "show", "c556c91:xkpi/patches/drm-kmod-i915.patch")
        if sh("git", "-C", ROOT, "rev-parse", "c556c91").returncode == 0:      # needs this repository's history
            check("the repository held the changes the build tree carries", r.returncode == 0)
        modified = sh("git", "-C", live, "status", "--porcelain", "--untracked-files=no").stdout.split("\n")
        check("the build tree has no changes beyond upstream", not [m for m in modified if m.strip()],
              f"{len([m for m in modified if m.strip()])} modified files")
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    head = sh("git", "-C", live, "rev-parse", "HEAD").stdout.strip()
    for pt in patches:
        base = re.search(r"^Base: .* at ([0-9a-f]{40}) ", pt.read_text(), re.M).group(1)
        check(f"{pt.name} names the commit of the drm-kmod tree the build uses", base == head, f"{base[:8]} vs {head[:8]}")
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        tree = t / "kpi/drm-kmod"
        tree.mkdir(parents=True)
        arc = subprocess.run(["git", "-C", str(live), "archive", "HEAD", "drivers/gpu/drm/i915"], capture_output=True)
        subprocess.run(["tar", "-x", "-C", str(tree)], input=arc.stdout, check=True)
        x = t / "xkpi"
        (x / "patches").mkdir(parents=True)
        shutil.copy(ROOT / "xkpi/apply-patches.sh", x)
        for pt in patches:
            shutil.copy(pt, x / "patches")
        (x / "cc.sh").write_text(f"K={t / 'kpi'}\n")
        os.chmod(x / "apply-patches.sh", 0o755)
        r = sh(x / "apply-patches.sh")
        check("the patch applies to pristine upstream", r.returncode == 0 and "applied" in r.stdout, (r.stdout + r.stderr).strip()[:100])
        files = sorted({f for pt in patches for f in re.findall(r"^diff --git a/(\S+) b/", pt.read_text(), re.M)})
        modified = [m[3:] for m in sh("git", "-C", live, "status", "--porcelain", "--untracked-files=no").stdout.splitlines()]
        if modified:
            same = [f for f in files if (tree / f).read_bytes() == (live / f).read_bytes()]
            check("pristine plus the patch is byte for byte the tree the kext was built from", len(same) == len(files),
                  f"{len(same)} of {len(files)} files")
            check("the build tree has no change the patch lacks", sorted(modified) == sorted(files), str(sorted(set(modified) ^ set(files))[:3]))
        else:
            print("note: the live tree is pristine (patch not applied there); the equality arms were skipped")
        r2 = sh(x / "apply-patches.sh")
        check("a second run is a no-op", r2.returncode == 0 and "already applied" in r2.stdout)
        # a tree that has drifted: one context line changed in a patched file
        victim = tree / "drivers/gpu/drm/i915/i915_driver.c"
        text = victim.read_text()
        victim.write_text(text.replace("intel_vgpu_detect(i915);", "intel_vgpu_detect(i915); /* drift */"))
        before = {f: (tree / f).read_bytes() for f in files}
        # take the patch back out of the other files first so the drift is the only difference
        subprocess.run(["git", "-C", str(tree), "apply", "-R", "--include=drivers/gpu/drm/i915/display/*", str(patch)],
                       capture_output=True)
        r3 = sh(x / "apply-patches.sh")
        check("a tree that no longer matches stops the build and names the patch",
              r3.returncode == 1 and "drm-kmod-i915.patch" in r3.stderr, r3.stderr.strip()[:90])
        after = {f: (tree / f).read_bytes() for f in files if f.startswith("drivers/gpu/drm/i915/gem")}
        check("and changes nothing (the patch is applied whole or not at all)",
              all(after[f] == before[f] for f in after))
    print(f"current: {'FAILED' if bad else 'all passed'} ({bad} failing)")
    sys.exit(1 if bad else 0)


main()
