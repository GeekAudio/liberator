#!/usr/bin/env python3
"""Check independent patches without changing the input repo. Optionally export one tree."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent
INDEX = json.loads((ROOT / "manifest.json").read_text(encoding="utf-8"))
BASE = INDEX["base"]


def git(directory, *args, data=None, env=None):
    return subprocess.check_output(
        ["git", "-C", str(directory), *args], input=data, env=env
    ).decode().strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", type=Path, help="local Liberator Git repository containing Beta 12")
    parser.add_argument("component", nargs="?", choices=sorted(INDEX["patches"]))
    parser.add_argument("output", type=Path, nargs="?", help="a NEW directory for the selected component")
    args = parser.parse_args()
    if bool(args.component) != bool(args.output):
        parser.error("supply both component and output, or neither")
    if args.output and (args.output.exists() or args.output.is_symlink()):
        parser.error("output already exists")
    if any(os.environ.get(k) for k in ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_OBJECT_DIRECTORY")):
        parser.error("run outside custom Git environments")
    objects = Path(git(args.repo, "rev-parse", "--git-common-dir"))
    objects = (args.repo / objects / "objects").resolve(strict=True)
    if os.pathsep in str(objects):
        parser.error("unsupported character in object directory")
    git(args.repo, "cat-file", "-e", BASE + "^{commit}")
    names = [args.component] if args.component else sorted(INDEX["patches"])
    with tempfile.TemporaryDirectory(prefix="liberator-") as temp:
        env = dict(os.environ, GIT_ALTERNATE_OBJECT_DIRECTORIES=str(objects),
                   GIT_NO_REPLACE_OBJECTS="1")
        git(temp, "init", "-q", "--template=")
        def run(*args, data=None):
            return git(temp, *args, data=data, env=env)
        for name in names:
            spec = INDEX["patches"][name]
            patch = (ROOT / "patches" / (name + ".patch")).read_bytes()
            if hashlib.sha256(patch).hexdigest() != spec["sha256"]:
                raise SystemExit(name + " SHA-256 mismatch")
            run("read-tree", BASE)
            run("apply", "--cached", "--whitespace=error", "-", data=patch)
            tree = run("write-tree")
            if tree != spec["tree"]:
                raise SystemExit(name + " unexpected tree " + tree)
            if args.output:
                args.output.mkdir()
                run("checkout-index", "-a", "--prefix=" + str(args.output.resolve()) + os.sep)
            run("apply", "--cached", "-R", "-", data=patch)
            if run("write-tree") != run("rev-parse", BASE + "^{tree}"):
                raise SystemExit(name + " reverse check failed")
            print("OK", name, tree)


if __name__ == "__main__":
    main()
