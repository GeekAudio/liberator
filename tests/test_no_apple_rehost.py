"""SLD-L4real: Apple code only from the user's own disk. The download path refuses patch packages that rehost Apple's
binaries; no URL in the shipped component lists names one; the one-sentence promise is in the Mac app and NOTICE.md."""
import json
import os
import re
import unittest

from p1401 import downloads, policy

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
UI = "Liberator never ships Apple software. Parts that must come from Apple are read from your own Mac or downloaded from Apple's servers onto it."


def read(*p):
    with open(os.path.join(ROOT, *p), encoding="utf-8") as fh:
        return fh.read()


class NoRehost(unittest.TestCase):
    def test_a_patch_package_address_is_refused_by_the_download_path(self):
        class F:
            request_headers = {}
            ssl_context = None
        for url in ("https://github.com/dortania/PatcherSupportPkg/releases/download/1.0/Universal-Binaries.dmg",
                    "https://github.com/dortania/MetallibSupportPkg/releases/download/1/x.dmg"):
            self.assertIsNotNone(policy.t4_refusal(url))
            with self.assertRaises(downloads.DownloadError) as c:
                downloads.make_request(F(), url)
            self.assertIn("never downloads it", str(c.exception))

    def test_control_an_ordinary_release_address_is_not_refused(self):
        self.assertIsNone(policy.t4_refusal("https://github.com/acidanthera/Lilu/releases/download/1.7.1/Lilu-1.7.1-RELEASE.zip"))

    def test_no_shipped_component_list_names_such_a_package(self):
        bad = []
        for rel in ("p1401/components.json", "kit/v3-kit.json", "kit/kept-components.json"):
            path = os.path.join(ROOT, rel)
            if not os.path.exists(path):
                continue
            text = read(rel)
            for name in policy.T4_PACKAGES:
                if name.lower() in text.lower():
                    bad.append((rel, name))
        self.assertEqual(bad, [])

    def test_the_promise_is_in_the_mac_app_and_in_notice(self):
        self.assertIn(UI, read("mac", "Resources", "index.html"))
        self.assertIn("Liberator never ships Apple software.", read("NOTICE.md"))
        self.assertIn("never fetched or bundled", re.sub(r"\s+", " ", read("NOTICE.md")))


if __name__ == "__main__":
    unittest.main()
