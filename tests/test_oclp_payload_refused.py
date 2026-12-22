"""OCLP's payloads folder holds Apple's own kexts (tier T4). The download path refuses those addresses, the three Wi-Fi kexts
the upstream builder picks from it are switched off with one plain notice, and Dortania's open-source releases still work."""
import types
import unittest

from p1401 import policy

RAW = "https://raw.githubusercontent.com/dortania/OpenCore-Legacy-Patcher/main/payloads/Kexts/Wifi/"
GH = "https://github.com/dortania/OpenCore-Legacy-Patcher/raw/refs/heads/main/payloads/Kexts/Wifi/"
URLS = {
    "AirPortBrcmNIC-Tahoe": RAW + "AirPortBrcmNIC-Tahoe-v1.0.0.zip",
    "AirPortAtheros40-Tahoe": RAW + "AirPortAtheros40-Tahoe-v1.0.0.zip",
    "corecaptureElCap": GH + "corecaptureElCap-v1.0.2.zip",
}


def kext(name, checked=True):
    return types.SimpleNamespace(name=name, checked=checked)


class Refused(unittest.TestCase):
    def test_each_ocl_payload_address_is_refused(self):
        for name, url in URLS.items():
            self.assertIn("payloads folder", policy.t4_refusal(url) or "", name)

    def test_the_old_policy_would_have_let_them_through(self):
        # the old rule matched only the two package names; this arm fails on that rule
        old = lambda u: next((n for n in policy.T4_PACKAGES if n.lower() in u.lower()), None)  # noqa: E731
        for url in URLS.values():
            self.assertIsNone(old(url))
            self.assertIsNotNone(policy.t4_refusal(url))

    def test_dortania_open_source_releases_and_the_acidanthera_payloads_still_download(self):
        for url in ("https://github.com/dortania/build-repo/releases/download/Lilu-0515f40/Lilu-1.7.3-RELEASE.zip",
                    "https://github.com/dortania/OpenCore-Legacy-Patcher/releases/download/2.4.1/OpenCore-Patcher.pkg",
                    "https://github.com/dortania/OpenCore-Legacy-Patcher/raw/main/payloads/Kexts/Acidanthera/AMFIPass-v1.4.1-RELEASE.zip"):
            self.assertIsNone(policy.t4_refusal(url), url)

    def test_the_kexts_still_fetched_for_the_downgrade_builds_are_listed_and_not_refused(self):
        # open decision, written down: these are Apple binaries too, refused later once the downgrade builds have another source
        for name in policy.OCLP_PAYLOAD_PENDING:
            self.assertIsNone(policy.t4_refusal(RAW + name + "-v1.0.0.zip"), name)


class Dropped(unittest.TestCase):
    def test_each_kext_is_switched_off_with_the_one_notice(self):
        for name in URLS:
            ks, notes = [kext(name), kext("Lilu")], []
            self.assertEqual(policy.drop_oclp_payload_kexts(ks, notes), [name])
            self.assertFalse(ks[0].checked)
            self.assertTrue(ks[1].checked, "an unrelated kext stays on")
            self.assertEqual(len(notes), 1)
            self.assertIn("USB or PCIe Wi-Fi adapter", notes[0])

    def test_three_kexts_give_one_notice_and_none_means_no_notice(self):
        ks, notes = [kext(n) for n in URLS], []
        self.assertEqual(len(policy.drop_oclp_payload_kexts(ks, notes)), 3)
        self.assertEqual(len(notes), 1)
        notes = []
        self.assertEqual(policy.drop_oclp_payload_kexts([kext("Lilu"), kext("AirPortBrcmNIC-Tahoe", checked=False)], notes), [])
        self.assertEqual(notes, [])

    def test_the_engine_calls_it(self):
        import os
        src = open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "p1401/engine.py")).read()
        self.assertEqual(src.count("drop_oclp_payload_kexts(o.k.kexts, h.notices)"), 1)


if __name__ == "__main__":
    unittest.main()
