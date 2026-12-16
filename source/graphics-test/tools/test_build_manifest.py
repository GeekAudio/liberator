#!/usr/bin/env python3
"""build_manifest.py ties a kext build to its exact inputs. Builds a small stand-in for the build machine's tree (one git
checkout with a local patch, one plain copy, source lists, objects, a failed compile) and checks the manifest.
  usage: test_build_manifest.py
"""
import json, os, pathlib, shutil, subprocess, sys, tempfile

TOOL = pathlib.Path(__file__).resolve().parent / "build_manifest.py"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def git(d, *a):
    env = dict(os.environ, GIT_AUTHOR_DATE="2026-01-01T00:00:00Z", GIT_COMMITTER_DATE="2026-01-01T00:00:00Z")
    subprocess.run(["git", "-C", str(d), "-c", "user.name=t", "-c", "user.email=t@t", *a], check=True,
                   capture_output=True, env=env)


def make(base):
    base = pathlib.Path(base)
    dk = base / "build/kpi/drm-kmod/drivers/gpu/drm/amd"
    dk.mkdir(parents=True)
    (dk / "a.c").write_text("int a;\n")
    (dk / "b.c").write_text("int b;\n")
    git(base / "build/kpi/drm-kmod", "init", "-q")
    git(base / "build/kpi/drm-kmod", "add", "-A")
    git(base / "build/kpi/drm-kmod", "commit", "-q", "-m", "x")
    fb = base / "build/kpi/freebsd-src/sys"
    fb.mkdir(parents=True)
    (fb / "c.c").write_text("int c;\n")
    x = base / "build/xkpi"
    for d in ("obj", "obj-i915", "logs"):
        (x / d).mkdir(parents=True)
    (x / "override/amd").mkdir(parents=True)
    (x / "override/amd/own.c").write_text("int own;\n")
    (x / "amd.flags").write_text("-DCONFIG_A\n-DCONFIG_B\n")
    d = str(dk)
    (x / "srcs.all").write_text(f"{d}/a.c\n{d}/b.c\n{base}/build/kpi/freebsd-src/sys/c.c\n")
    (x / "srcs.txt").write_text(f"{d}/a.c\n{d}/b.c\n{base}/build/kpi/freebsd-src/sys/c.c\n{x}/override/amd/own.c\n")
    for o in ("a", "b", "own", "stray"):
        (x / "obj" / f"{o}.o").write_bytes(o.encode() * 10)
    repo = base / "repo"
    (repo / "xkpi/override/amd").mkdir(parents=True)
    (repo / "xkpi/override/amd/own.c").write_text("int own;\n")
    (repo / "xkpi/all.sh").write_text("#!/bin/sh\n")
    (repo / "xkpi/patches").mkdir()
    (repo / "xkpi/patches/drm-kmod-x.patch").write_text("diff --git a/a b/a\n")
    return base


def run(base, *extra):
    out = pathlib.Path(base) / "m.json"
    r = subprocess.run([sys.executable, str(TOOL), "--src-root", str(base / "build"), "--xkpi", str(base / "build/xkpi"),
                        "--repo", str(base / "repo"), "--out", str(out), *extra], capture_output=True, text=True)
    return r.returncode, r.stderr, json.loads(out.read_text())


with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t)
    a = make(t / "one")
    rc, err, m = run(a)
    g = m["trees"]["drm-kmod"]["git"]
    check("a git tree is recorded with its exact commit and no local patch",
          g and len(g["commit"]) == 40 and g["modified"] == [] and g["remote"] == "none", str(g and g["commit"][:8]))
    check("a tree that is not a git checkout says so and its sources are hashed individually",
          m["trees"]["freebsd-src"]["git"] is None and "freebsd-src/sys/c.c" in m["sources"])
    check("a tree that is not there is null, not an invented record", m["trees"]["linux"] is None)
    check("sources are named by path inside their tree", "drm-kmod/drivers/gpu/drm/amd/a.c" in m["sources"]
          and "xkpi/override/amd/own.c" in m["sources"], str(sorted(m["sources"])[:2]))
    check("an object with no listed source and a source with no object are both named",
          m["objects_without_source"] == ["obj/stray.o"] and "freebsd-src/sys/c.c" in m["sources_without_object"])
    check("a clean build exits 0 apart from the stray object it names", rc == 0, err.strip())

    # a local patch to an upstream file shows up
    (a / "build/kpi/drm-kmod/drivers/gpu/drm/amd/a.c").write_text("int a = 1;\n")
    rc2, err2, m2 = run(a)
    check("a local patch to an upstream file is listed and changes the diff hash",
          m2["trees"]["drm-kmod"]["git"]["modified"] == ["drivers/gpu/drm/amd/a.c"]
          and m2["trees"]["drm-kmod"]["git"]["diff_sha256"] != g["diff_sha256"])
    check("only the patched source's hash changes", [k for k in m["sources"] if m["sources"][k] != m2["sources"][k]]
          == ["drm-kmod/drivers/gpu/drm/amd/a.c"])

    # the same inputs somewhere else give the same manifest
    b = make(t / "two")
    rcb, errb, mb = run(b)
    check("the same inputs in another directory give an identical manifest",
          json.dumps(m, sort_keys=True) == json.dumps(mb, sort_keys=True))

    # holes
    os.remove(a / "build/kpi/drm-kmod/drivers/gpu/drm/amd/b.c")
    (a / "build/xkpi/srcs.all").write_text((a / "build/xkpi/srcs.all").read_text() + "#MISSING amd/zzz.c\n")
    (a / "build/xkpi/logs/a.failed").write_text("")
    rc3, err3, m3 = run(a)
    check("a listed source that is not there is named", m3["unreadable_sources"] == ["drm-kmod/drivers/gpu/drm/amd/b.c"])
    check("a #MISSING line from the source lister is carried", m3["lists"]["srcs.all"]["missing_diagnostics"] == ["#MISSING amd/zzz.c"])
    check("a failed compile is named", m3["failed_compiles"] == ["logs/a"])
    check("a build with holes exits non-zero and says why", rc3 == 1 and "holes" in err3, err3.strip()[:100])
    check("the port's own files are hashed", "xkpi/override/amd/own.c" in m3["own"] and "xkpi/all.sh" in m3["own"])
    check("the patches to upstream are hashed with them", "xkpi/patches/drm-kmod-x.patch" in m3["own"])
print(f"{'FAILED' if bad else 'all passed'} ({bad} failing)")
sys.exit(1 if bad else 0)
