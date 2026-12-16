#!/usr/bin/env python3
"""The inputs and outputs of one NMXGPU kext build, as a manifest anyone can check against their own build.

NMXGPU is built from sources that do not live in this repository: drm-kmod (amdgpu, i915, the DRM core, TTM), FreeBSD's
LinuxKPI, and Linux 6.14's xe. This repository holds what is the port's own (xkpi/override, xkpi/bsdcompat, xkpi/xnu, the
fork_*.py scripts that make anchored edits to upstream files, the flags and the source lists). The manifest ties the two
together so a released binary can be reproduced and audited:

  trees     each upstream tree: its git remote and exact commit, and the files that differ from that commit (the local
            patches), as a path list and a SHA-256 of `git diff`; a tree that is not a git checkout (a tarball, a
            copy) is reported as such with the SHA-256 of every file the build read
  flags     the compile flag file and each source list, with its SHA-256, its line count and the "#MISSING" lines
            srclist.py wrote for a source it could not find (a missing source is a silent hole in the driver)
  sources   every source the lists name, as a path inside its tree, with its SHA-256; a listed source that is not
            there is reported by name
  objects   every compiled object with its SHA-256, the source it came from, and the compiles that failed (a *.failed
            marker beside the log); objects with no listed source and sources with no object are listed too
  own       the SHA-256 of every file of this repository the build reads, the patches to upstream among them
            (xkpi/patches: with the commits above, the whole of what the build takes from outside this repository)
  kext      the linked kext's SHA-256 and size

Paths are written relative to the tree roots, so two builds on different machines compare equal when their inputs do.
  usage: build_manifest.py --src-root <dir holding kpi/ and linux-6.14> --xkpi <build copy of xkpi/> --repo <this repo>
                           [--objs obj,obj-i915,obj-xe] [--kext NMXGPU] [--out manifest.json]
"""
import argparse, hashlib, json, os, pathlib, subprocess, sys


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def git(tree, *args, strip=True):
    r = subprocess.run(["git", "-C", str(tree), *args], capture_output=True, text=True)
    if r.returncode != 0:
        return None
    return r.stdout.strip() if strip else r.stdout


def tree_record(root):
    root = pathlib.Path(root)
    rec = {"root": root.name}
    head = git(root, "rev-parse", "--show-toplevel") and git(root, "rev-parse", "HEAD")
    top = git(root, "rev-parse", "--show-toplevel")
    if head and top and pathlib.Path(top).resolve() == root.resolve():
        rec["git"] = {"remote": git(root, "remote", "get-url", "origin") or "none", "commit": head}
        changed = sorted(l[3:] for l in (git(root, "status", "--porcelain", "--untracked-files=no", strip=False) or "").splitlines())
        rec["git"]["modified"] = changed
        rec["git"]["diff_sha256"] = hashlib.sha256((git(root, "diff") or "").encode()).hexdigest()
    else:
        rec["git"] = None
        rec["note"] = "not a git checkout: the sha256 of every source the build read is in 'sources'"
    return rec


def read_list(path):
    lines = pathlib.Path(path).read_text().splitlines() if os.path.exists(path) else None
    return lines


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src-root", required=True)
    ap.add_argument("--xkpi", required=True)
    ap.add_argument("--repo", required=True)
    ap.add_argument("--objs", default="obj,obj-i915,obj-xe")
    ap.add_argument("--kext")
    ap.add_argument("--rev", help="the commit of this repository the build copy was made from")
    ap.add_argument("--out")
    ap.add_argument("--lists", default="srcs.all,srcs-i915.all,srcs-xe.all,srcs.txt,srcs-i915.txt,srcs-xe.txt")
    a = ap.parse_args()
    src_root = pathlib.Path(a.src_root).resolve()
    xkpi = pathlib.Path(a.xkpi).resolve()
    repo = pathlib.Path(a.repo).resolve()
    trees = {"drm-kmod": src_root / "kpi/drm-kmod", "freebsd-src": src_root / "kpi/freebsd-src",
             "linux": src_root / "linux-6.14"}

    man = {"format": 1, "repo_rev": a.rev, "trees": {}, "flags": {}, "lists": {}, "sources": {}, "unreadable_sources": [], "objects": {},
           "objects_without_source": [], "sources_without_object": [], "failed_compiles": [], "own": {}, "kext": None}

    def rel(p):
        """a source path as '<tree>/<path inside it>'; anything outside the trees is the port's own (xkpi)"""
        p = pathlib.Path(p).resolve()
        for name, root in trees.items():
            try:
                return name + "/" + str(p.relative_to(root))
            except ValueError:
                pass
        try:
            return "xkpi/" + str(p.relative_to(xkpi))
        except ValueError:
            pass
        try:
            return "xkpi/" + str(p.relative_to(src_root / "xkpi"))
        except ValueError:
            return str(p)

    # flags and source lists
    fl = xkpi / "amd.flags"
    if fl.exists():
        man["flags"]["amd.flags"] = {"sha256": sha256(fl), "lines": len(fl.read_text().splitlines())}
    listed = []
    for name in a.lists.split(","):
        lines = read_list(xkpi / name)
        if lines is None:
            man["lists"][name] = None
            continue
        missing = [l for l in lines if l.startswith("#MISSING")]
        paths = [l for l in lines if l.strip() and not l.startswith("#")]
        # hashed with the paths made relative to their trees: the lists name absolute paths of the machine that wrote them
        norm = "\n".join(rel(p) for p in paths) + "\n"
        man["lists"][name] = {"sha256": hashlib.sha256(norm.encode()).hexdigest(), "sources": len(paths),
                              "missing_diagnostics": missing}
        if name.endswith(".txt"):         # the .txt lists are what is compiled; the .all lists are what the Makefiles name
            listed += paths
    # every source: its path inside its tree and its hash
    for p in sorted(set(listed)):
        r = rel(p)
        pp = pathlib.Path(p)
        if not pp.exists():
            man["unreadable_sources"].append(r)
            continue
        man["sources"][r] = sha256(pp)
    # trees
    for name, root in trees.items():
        if root.exists():
            man["trees"][name] = tree_record(root)
        else:
            man["trees"][name] = None
    # objects and failures
    obj_by_stem = {}
    for d in a.objs.split(","):
        od = xkpi / d
        if not od.is_dir():
            continue
        for o in sorted(od.glob("*.o")):
            man["objects"][d + "/" + o.name] = sha256(o)
            obj_by_stem.setdefault(o.stem, []).append(d + "/" + o.name)
    src_stems = {pathlib.Path(r).stem for r in man["sources"]}
    man["objects_without_source"] = sorted(o for s, os_ in obj_by_stem.items() if s not in src_stems for o in os_)
    man["sources_without_object"] = sorted(r for r in man["sources"] if pathlib.Path(r).stem not in obj_by_stem)
    for logs in sorted(xkpi.glob("logs*")):
        for f in sorted(logs.glob("*.failed")):
            man["failed_compiles"].append(logs.name + "/" + f.stem)
    # this repository's own build inputs
    for sub in ("xkpi/override", "xkpi/bsdcompat", "xkpi/xnu", "xkpi/kext", "xkpi/patches"):
        for f in sorted((repo / sub).rglob("*")):
            if f.is_file() and not f.name.startswith("."):
                man["own"][str(f.relative_to(repo))] = sha256(f)
    for f in sorted((repo / "xkpi").glob("*")):
        if f.is_file() and f.suffix in (".py", ".sh", ".flags", ".txt", ".all"):
            man["own"][str(f.relative_to(repo))] = sha256(f)
    if a.kext and os.path.exists(a.kext):
        man["kext"] = {"sha256": sha256(a.kext), "bytes": os.path.getsize(a.kext)}
    text = json.dumps(man, indent=1, sort_keys=True) + "\n"
    if a.out:
        tmp = a.out + ".tmp"
        open(tmp, "w").write(text)
        os.replace(tmp, a.out)
    else:
        sys.stdout.write(text)
    # a manifest with holes is not a clean build: say so in the exit status
    bad = bool(man["unreadable_sources"] or man["failed_compiles"] or any(
        v and v["missing_diagnostics"] for v in man["lists"].values()))
    if bad:
        sys.stderr.write("manifest written, but the build has holes: %d unreadable sources, %d failed compiles, %d "
                         "#MISSING diagnostics\n" % (len(man["unreadable_sources"]), len(man["failed_compiles"]),
                                                     sum(len(v["missing_diagnostics"]) for v in man["lists"].values() if v)))
    sys.exit(1 if bad else 0)


main()
