"""The NVIDIA driver checkout the app/driver contract tests read, and the guard that it is a released one.

The tests assert on driver source (NVRM.cpp, package scripts, boot-argument names). On a working branch those files differ from
the release, and a test then fails with an unrelated message ("found too few names", a missing code line). resolve() finds the
tree the way every test did (NULLMOTH_DRIVER, else a sibling driver-29 or driver folder), prints its branch and commit, and stops
with one plain message unless that commit is contained in origin/main. NULLMOTH_DRIVER_ANY=1 allows a deliberate branch test."""
import os
import pathlib
import subprocess

MISSING = pathlib.Path("/nonexistent")


class WrongDriverTree(AssertionError):
    pass


def _git(root, *args):
    r = subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True)
    return r.returncode, r.stdout.strip()


def describe(root):
    """(branch or 'detached', short sha) of a checkout, or (None, None) when it is not a git checkout."""
    rc, sha = _git(root, "rev-parse", "--short", "HEAD")
    if rc != 0:
        return None, None
    _, branch = _git(root, "branch", "--show-current")
    return branch or "detached", sha


def require_origin_main(root, environ=None):
    """Prints which driver tree is under test and raises WrongDriverTree unless HEAD is contained in origin/main."""
    environ = os.environ if environ is None else environ
    root = pathlib.Path(root)
    if root == MISSING:
        return root              # no tree at all: the test's own read fails with its own message, as before
    branch, sha = describe(root)
    if sha is None:
        raise WrongDriverTree(f"driver tree {root} is not a git checkout: set NULLMOTH_DRIVER to a clean origin/main checkout")
    print(f"[driver tree under test: {branch}@{sha}]")
    if environ.get("NULLMOTH_DRIVER_ANY") == "1":
        return root
    rc, _ = _git(root, "merge-base", "--is-ancestor", "HEAD", "origin/main")
    if rc != 0:
        raise WrongDriverTree(f"driver tree is {branch}@{sha}, not origin/main; set NULLMOTH_DRIVER to a clean origin/main "
                              "checkout (or NULLMOTH_DRIVER_ANY=1 to test a branch on purpose)")
    return root


def resolve(anchor, environ=None):
    """The driver checkout for a test file at `anchor` (its __file__), guarded. Same search as the old per-test line."""
    environ = os.environ if environ is None else environ
    named = environ.get("NULLMOTH_DRIVER")
    if named:
        root = pathlib.Path(named)
    else:
        here = pathlib.Path(anchor).resolve()
        root = next((p for p in (here.parents[3] / n for n in ("driver-29", "driver")) if p.is_dir()), MISSING)
    return require_origin_main(root, environ)
