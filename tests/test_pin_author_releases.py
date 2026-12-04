"""tools/build/pin_author_releases.py: a build-repo row moves to the author's own release only when the tag has a release, the
asset is in it, and GitHub recorded a sha256 for it. The GitHub calls are replaced by fixtures."""
import copy
import json
import os
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
sys.path[0:0] = [os.path.join(HERE, "tools", g) for g in ("build", "check", "corpus")]
import pin_author_releases as pin  # noqa: E402
from p1401 import components  # noqa: E402

SHA = "b" * 64


def row(name, tag, via="dortania-build", repo=None, asset=None):
    repo = repo or f"acidanthera/{name}"
    asset = asset or f"{name}-{tag}-RELEASE.zip"
    return {"id": f"{name.lower()}-{tag}", "name": name, "repo": repo, "tag": tag, "commit": "c" * 40, "asset": asset,
            "member": None, "url": f"https://github.com/dortania/build-repo/releases/download/{name}-abc/{asset}", "sha256": "a" * 64,
            "size": 1, "spdx": "BSD-3-Clause", "tier": "T1", "author": "acidanthera", "source_url": f"https://github.com/{repo}",
            "darwin_min": None, "darwin_max": None, "kind": "kext", "pending": False, "note": None, "via": via}


def asset(name, repo, tag, digest=f"sha256:{SHA}", size=123, url=None):
    return {"name": name, "size": size, "digest": digest,
            "browser_download_url": url or f"https://github.com/{repo}/releases/download/{tag}/{name}"}


class Pin(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="pin-")
        self.path = os.path.join(self.tmp, "components.json")
        self.rows = [row("Lilu", "1.7.3"), row("WhateverGreen", "1.7.2"), row("VirtualSMC", "1.3.9"), row("CpuTscSync", "CpuTscSync-17db149"),
                     row("Kept", "1.0", via=None)]
        with open(self.path, "w") as fh:
            json.dump({"schema": 1, "components": self.rows}, fh, indent=1)

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def releases(self, repo, tag):
        a = "acidanthera"
        table = {
            (f"{a}/Lilu", "1.7.3"): {"assets": [asset("Lilu-1.7.3-RELEASE.zip", f"{a}/Lilu", "1.7.3", size=777)]},
            (f"{a}/WhateverGreen", "1.7.2"): {"assets": [asset("WhateverGreen-1.7.2-DEBUG.zip", f"{a}/WhateverGreen", "1.7.2")]},
            (f"{a}/VirtualSMC", "1.3.9"): {"assets": [asset("VirtualSMC-1.3.9-RELEASE.zip", f"{a}/VirtualSMC", "1.3.9", digest=None)]},
        }
        return table.get((repo, tag))

    def test_a_release_with_the_asset_and_a_sha256_moves_the_row(self):
        steps = {s[0]: s for s in pin.plan(self.rows, self.releases)}
        what, why, new = steps["lilu-1.7.3"][1:]
        self.assertEqual(what, "change")
        self.assertEqual(new["sha256"], SHA)
        self.assertEqual(new["size"], 777)
        self.assertEqual(new["url"], "https://github.com/acidanthera/Lilu/releases/download/1.7.3/Lilu-1.7.3-RELEASE.zip")
        self.assertIsNone(new["via"])

    def test_a_missing_release_a_missing_asset_and_a_missing_digest_each_keep_the_row_and_say_why(self):
        steps = {s[0]: s for s in pin.plan(self.rows, self.releases)}
        self.assertEqual(steps["cputscsync-CpuTscSync-17db149"][1], "keep")
        self.assertIn("no release for tag", steps["cputscsync-CpuTscSync-17db149"][2])
        self.assertIn("no asset named", steps["whatevergreen-1.7.2"][2])
        self.assertIn("no sha256 digest", steps["virtualsmc-1.3.9"][2])

    def test_a_release_tagged_with_a_v_prefix_is_found(self):
        row = dict(self.rows[0], id="voodooi2c-2.9.1", repo="VoodooI2C/VoodooI2C", tag="2.9.1", asset="VoodooI2C-2.9.1.zip")
        rel = {("VoodooI2C/VoodooI2C", "v2.9.1"): {"assets": [asset("VoodooI2C-2.9.1.zip", "VoodooI2C/VoodooI2C", "v2.9.1")]}}
        steps = pin.plan([row], lambda repo, tag: rel.get((repo, tag)))
        self.assertEqual(steps[0][1], "change", steps)
        self.assertIn("/releases/download/v2.9.1/", steps[0][3]["url"])
        # the plain tag is still asked first, and a missing release under both names still keeps the row
        self.assertEqual(pin.plan([row], lambda repo, tag: None)[0][1], "keep")

    def test_a_row_that_is_not_a_build_repo_row_is_not_looked_at(self):
        called = []
        pin.plan(self.rows, lambda repo, tag: called.append(repo))
        self.assertNotIn("acidanthera/Kept", called)

    def test_an_asset_url_off_the_authors_release_page_is_refused(self):
        def rel(repo, tag):
            return {"assets": [asset("Lilu-1.7.3-RELEASE.zip", repo, tag, url="https://example.com/Lilu.zip")]}
        steps = pin.plan([row("Lilu", "1.7.3")], rel)
        self.assertEqual(steps[0][1], "keep")

    def test_a_malformed_digest_is_not_taken_for_a_hash(self):
        def rel(repo, tag):
            return {"assets": [asset("Lilu-1.7.3-RELEASE.zip", repo, tag, digest="sha256:zz")]}
        self.assertEqual(pin.plan([row("Lilu", "1.7.3")], rel)[0][1], "keep")

    def test_apply_rewrites_only_the_rows_that_qualify_and_the_file_still_loads(self):
        before = copy.deepcopy(self.rows)
        changed, kept = pin.apply(self.path, self.releases)
        self.assertEqual((changed, kept), (1, 3))
        rows = {r["id"]: r for r in components.load(self.path)}
        self.assertEqual(rows["lilu-1.7.3"]["sha256"], SHA)
        for rid in ("whatevergreen-1.7.2", "virtualsmc-1.3.9", "kept-1.0"):
            self.assertEqual(rows[rid], next(r for r in before if r["id"] == rid))

    def test_apply_with_nothing_to_change_leaves_the_file_byte_for_byte(self):
        with open(self.path, "rb") as fh:
            keep = fh.read()
        self.assertEqual(pin.apply(self.path, lambda repo, tag: None), (0, 4))
        with open(self.path, "rb") as fh:
            self.assertEqual(fh.read(), keep)
        self.assertFalse(os.path.exists(self.path + ".new"))


class Hashing(unittest.TestCase):
    def rel(self, repo, tag):
        return {"assets": [asset("Lilu-1.7.3-RELEASE.zip", repo, tag, digest=None)]}

    def test_an_asset_with_no_digest_is_kept_unless_hashing_is_asked_for(self):
        self.assertEqual(pin.plan([row("Lilu", "1.7.3")], self.rel)[0][1], "keep")

    def test_hashed_bytes_equal_to_the_build_repo_copy_move_the_row(self):
        step = pin.plan([row("Lilu", "1.7.3")], self.rel, hasher=lambda url: ("a" * 64, 5))[0]
        self.assertEqual(step[1], "change")
        self.assertEqual(step[3]["sha256"], "a" * 64)

    def test_hashed_bytes_that_differ_keep_the_row_and_name_both_hashes(self):
        step = pin.plan([row("Lilu", "1.7.3")], self.rel, hasher=lambda url: ("c" * 64, 9))[0]
        self.assertEqual(step[1], "keep")
        self.assertIn("different bytes", step[2])
        self.assertIn("c" * 64, step[2])
        self.assertIn("a" * 64, step[2])

    def test_a_failed_download_keeps_the_row(self):
        def boom(url):
            raise OSError("could not download")
        self.assertEqual(pin.plan([row("Lilu", "1.7.3")], self.rel, hasher=boom)[0][1], "keep")


if __name__ == "__main__":
    unittest.main()
