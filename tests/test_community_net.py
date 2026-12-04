"""The YT6801 pointer (p1401/community_net.py): shown only for the adapter, only on macOS 26, pinned, never installed."""
import json
import os
import re
import unittest

from p1401 import community_net, engine
from p1401.community import SEQUOIA, TAHOE

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def machine(*ids):
    return {"Network": {"Ethernet %d" % i: {"Device ID": d} for i, d in enumerate(ids)}}


class Pointer(unittest.TestCase):
    def test_a_yt6801_on_macos_26_gets_the_pinned_notice(self):
        (n,) = community_net.notes(machine("1F0A-6801"), TAHOE)
        self.assertIn("MiniYv", n)
        self.assertIn("GPL-2.0", n)
        self.assertIn("v1.0.13", n)
        self.assertIn("96841", n)
        self.assertIn("55ffb4b6886c64f0b0e01700ef7b9e02a48cd789f8b99741ab0c47dbe4344a1f", n)
        self.assertIn("does not host or install", n)
        self.assertIn("macOS 26 only", n)

    def test_other_macos_versions_get_nothing(self):
        for mv in (SEQUOIA, 26, "26.0.0", "", None):
            self.assertEqual(community_net.notes(machine("1F0A-6801"), mv), [], mv)

    def test_other_adapters_and_empty_scans_get_nothing(self):
        self.assertEqual(community_net.notes(machine("8086-10D3", "10EC-8168"), TAHOE), [])
        self.assertEqual(community_net.notes({}, TAHOE), [])
        self.assertEqual(community_net.notes(None, TAHOE), [])

    def test_the_match_is_case_insensitive_like_the_scan_writes_it(self):
        self.assertEqual(len(community_net.notes(machine("1f0a-6801"), TAHOE)), 1)

    def test_the_pin_is_a_release_asset_from_the_author_with_a_sha(self):
        for d in community_net.DRIVERS:
            url, size, sha = d["file"]
            self.assertTrue(url.startswith("https://github.com/%s/releases/download/%s/" % (d["repo"], d["tag"])), url)
            self.assertRegex(sha, r"^[0-9a-f]{64}$")
            self.assertGreater(size, 0)

    def test_it_is_not_in_the_kext_table_or_the_mirror(self):
        from p1401 import community
        self.assertFalse(any("YT6801" in d["name"] for d in community.DRIVERS))
        mirror = open(os.path.join(ROOT, "p1401", "mirror.json"), encoding="utf-8").read()
        self.assertNotIn("yt6801", mirror.lower())

    def test_licence_record_credit_and_engine_wiring(self):
        table = json.load(open(os.path.join(ROOT, "p1401", "licenses.json"), encoding="utf-8"))["projects"]
        self.assertEqual(table["MiniYv/yt6801-for-macOS"]["class"], "copyleft")
        self.assertIn("YT6801", open(os.path.join(ROOT, "NOTICE.md"), encoding="utf-8").read())
        self.assertIn("community_net.notes(hw, mv)", open(os.path.join(ROOT, "p1401", "engine.py"), encoding="utf-8").read())


if __name__ == "__main__":
    unittest.main()
