"""Dependency rows: in-tree builds, pinned build inputs, the licence-permission list and the written pin decisions."""
import os
import re
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from p1401 import components, validate  # noqa: E402


class InTree(unittest.TestCase):
    def test_every_in_tree_build_hashes_to_its_row(self):
        self.assertEqual(components.in_tree_mismatches(), [])

    def test_a_changed_or_missing_file_is_reported(self):
        t = tempfile.mkdtemp()
        os.makedirs(os.path.join(t, "p1401"))
        for r in components.load_in_tree():
            with open(os.path.join(t, r["path"]), "wb") as fh:
                fh.write(b"changed")
        self.assertEqual(len(components.in_tree_mismatches(t)), 2)
        self.assertEqual(len(components.in_tree_mismatches(os.path.join(t, "nothing"))), 2)

    def test_the_rows_match_the_table_the_validator_uses(self):
        rows = {os.path.basename(r["path"]): r["sha256"] for r in components.load_in_tree()}
        for name, sha in validate.NULLMOTH_OC.values():
            self.assertEqual(rows[name], sha)
        self.assertEqual(len(rows), len(validate.NULLMOTH_OC))

    def test_each_row_names_its_upstream_commit_and_date(self):
        for r in components.load_in_tree():
            self.assertRegex(r["source_commit"], r"^[0-9a-f]{7,40}$")
            self.assertRegex(r["commit_date"], r"^\d{4}-\d\d-\d\d$")
            self.assertIn(r["source_commit"], r["used_when"])


class PinnedBuildInputs(unittest.TestCase):
    def test_the_wifi_kext_build_checks_out_the_sdk_at_a_recorded_commit(self):
        with open(os.path.join(HERE, "tools", "build", "build_mtkwlan.sh")) as fh:
            text = fh.read()
        sha = re.search(r"^SDK_SHA=([0-9a-f]{40})", text, re.M).group(1)
        self.assertLess(text.index('checkout -q "$SDK_SHA"'), text.index("echo \"MacKernelSDK $(git"))
        self.assertIn("is not at $SDK_SHA", text)
        with open(os.path.join(HERE, "vendor", "smcsuperio", "build.sh")) as fh:
            self.assertIn("SDK=" + sha, fh.read())


class LicencePermission(unittest.TestCase):
    def test_rows_with_no_stated_licence_and_no_permission_are_listed_not_dropped(self):
        asked = components.needs_permission()
        self.assertIn("AMD_Vanilla-patches", asked)
        self.assertNotIn("Lilu", asked)

    def test_a_recorded_permission_takes_a_row_off_the_list(self):
        rows = [dict(r) for r in components.load()]
        for r in rows:
            if r["name"] == "AMD_Vanilla-patches":
                r["permission_url"] = "https://example.invalid/reply"
        self.assertNotIn("AMD_Vanilla-patches", components.needs_permission(rows))


class Decisions(unittest.TestCase):
    def test_every_newer_upstream_has_a_written_decision(self):
        with open(os.path.join(HERE, "docs", "PINNED-DECISIONS.md")) as fh:
            text = fh.read()
        for name in ("WhateverXe", "Hardware Sniffer", "OpCore Simplify", "NVIDIA open GPU kernel modules", "OpenCore", "MacKernelSDK"):
            self.assertRegex(text, r"\| " + re.escape(name) + r"[^|]*\|[^|]*\|[^|]*\| (hold|follow the feed|pinned) \|")


if __name__ == "__main__":
    unittest.main()
