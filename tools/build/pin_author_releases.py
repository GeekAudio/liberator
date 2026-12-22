#!/usr/bin/env python3
"""Moves the build-repo rows of p1401/components.json onto the authors' own GitHub releases.

    python3 tools/build/pin_author_releases.py            report only: what each build-repo row would become
    python3 tools/build/pin_author_releases.py --apply    rewrite p1401/components.json (only rows that qualify)

A third-party kext is fetched from the author's own release, pinned by tag and sha256, unmodified and credited. A row
whose `via` is dortania-build points at Dortania's build of the author's commit instead. For each such row this asks
GitHub (`gh api repos/<repo>/releases/tags/<tag>`) for the author's release of the same tag and takes the asset of the
same name: its download URL, its size and its sha256 (the digest GitHub records for the asset). A row changes only when
the tag has a release, the asset is in it, and the asset has a sha256 digest; anything else is left as it is and said,
so no row is ever pinned to a hash nobody read. Needs the gh tool and network: run it where both are allowed.
"""
import hashlib
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, HERE)
from p1401 import components  # noqa: E402

SHA = re.compile(r"[0-9a-f]{64}\Z")


def gh_release(repo, tag):
    """The release JSON for repo at tag, or None when there is none."""
    r = subprocess.run(["gh", "api", f"repos/{repo}/releases/tags/{tag}"], capture_output=True, text=True, timeout=60)
    if r.returncode != 0:
        return None
    return json.loads(r.stdout)


def hash_url(url):
    """(sha256, size) of the bytes at url, downloaded here; raises OSError when the download fails."""
    r = subprocess.run(["curl", "-fsSL", "--max-time", "300", url], capture_output=True, timeout=330)
    if r.returncode != 0 or not r.stdout:
        raise OSError(f"could not download {url} (curl rc={r.returncode})")
    return hashlib.sha256(r.stdout).hexdigest(), len(r.stdout)


def plan(rows, release=gh_release, hasher=None):
    """[(row id, "change"|"keep", why, new fields or None)] for every row whose via is dortania-build."""
    out = []
    for r in rows:
        if r.get("via") != "dortania-build":
            continue
        rel = release(r["repo"], r["tag"]) if r.get("repo") and r.get("tag") else None
        # some authors name the same release "v<version>" (VoodooI2C tags v2.9.1 for the build repo's 2.9.1)
        if not rel and r.get("repo") and r.get("tag") and not str(r["tag"]).startswith("v"):
            rel = release(r["repo"], "v" + r["tag"])
        if not rel:
            out.append((r["id"], "keep", f"{r.get('repo')} has no release for tag {r.get('tag')}", None))
            continue
        asset = next((a for a in rel.get("assets") or [] if a.get("name") == r.get("asset")), None)
        if not asset:
            out.append((r["id"], "keep", f"the release has no asset named {r.get('asset')}", None))
            continue
        digest = str(asset.get("digest") or "")
        sha = digest[len("sha256:"):] if digest.startswith("sha256:") else ""
        url = asset.get("browser_download_url") or ""
        if not url.startswith("https://github.com/" + r["repo"] + "/releases/download/"):
            out.append((r["id"], "keep", f"the asset URL is not on the author's release page ({url})", None))
            continue
        if not SHA.match(sha):
            if hasher is None:
                out.append((r["id"], "keep", "the asset has no sha256 digest recorded (run with --hash to download and hash it)", None))
                continue
            # No digest from GitHub: hash the bytes here, and move the row only when they equal the build-repo copy.
            try:
                sha, size = hasher(url)
            except OSError as e:
                out.append((r["id"], "keep", str(e), None))
                continue
            if sha != r.get("sha256"):
                out.append((r["id"], "keep", f"the author's asset hashes {sha} ({size} bytes) but the build-repo copy is "
                                             f"{r.get('sha256')} ({r.get('size')} bytes): different bytes", None))
                continue
        new = {"url": url, "sha256": sha, "size": int(asset.get("size") or 0) or None, "via": None}
        out.append((r["id"], "change", f"{r['asset']} from the author's {r['tag']} release", new))
    return out


def apply(path, release=gh_release, steps=None, hasher=None):
    """Rewrites the list at path. Returns (changed, kept) counts; writes nothing when no row changes."""
    with open(path, encoding="utf-8") as fh:
        doc = json.load(fh)
    steps = steps if steps is not None else plan(doc["components"], release, hasher)
    by_id = {r["id"]: r for r in doc["components"]}
    changed = 0
    for rid, what, _why, new in steps:
        if what == "change":
            by_id[rid].update(new)
            changed += 1
    if changed:
        tmp = path + ".new"
        with open(tmp, "w", encoding="utf-8") as fh:
            json.dump(doc, fh, indent=1)
            fh.write("\n")
        try:
            components.load(tmp)
        except components.ComponentError:
            os.remove(tmp)
            raise
        os.replace(tmp, path)
    return changed, len(steps) - changed


def main(argv):
    path = components.PATH
    with open(path, encoding="utf-8") as fh:
        rows = json.load(fh)["components"]
    hasher = hash_url if "--hash" in argv else None
    steps = plan(rows, hasher=hasher)
    for rid, what, why, _new in steps:
        print(f"{what.upper():6} {rid}: {why}")
    n = sum(1 for s in steps if s[1] == "change")
    print(f"{n} of {len(steps)} build-repo rows can move to the author's release")
    if "--apply" in argv:
        changed, kept = apply(path, steps=steps)
        print(f"wrote {path}: {changed} changed, {kept} left as they were")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
