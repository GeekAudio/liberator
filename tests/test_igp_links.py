"""IGP-I3 and IGP-I4: Meteor Lake and the AMD APU kexts are named and linked, never fetched or bundled."""
import json
import pathlib
import unittest

from p1401 import community_gpu, downloads, policy

ROOT = pathlib.Path(__file__).resolve().parents[1]


class Links(unittest.TestCase):
    def test_meteor_lake_7d55_gets_a_pointer_and_no_fetch(self):
        opts = community_gpu.options({"GPU": {"Intel Arc Graphics": {"Device ID": "8086-7D55"}}})
        x = [o for o in opts if o["project"] == "watchthelight-labs/WTLIntelGfx"]
        self.assertEqual([o["action"] for o in x], ["pointer"])
        self.assertTrue(x[0]["text"])

    def test_no_xegfx_pointer_on_a_card_that_is_not_listed(self):
        opts = community_gpu.options({"GPU": {"x": {"Device ID": "8086-9A49"}}})
        self.assertFalse([o for o in opts if o["project"] == "watchthelight-labs/WTLIntelGfx"])

    def test_nootedred_and_nootrx_stay_excluded(self):
        self.assertIn("NootedRed.kext", policy.EXCLUDED_KEXTS)
        self.assertIn("NootRX.kext", policy.EXCLUDED_KEXTS)

    def test_the_downloader_has_no_nootedred_path(self):
        src = pathlib.Path(downloads.__file__).read_text()
        self.assertNotIn("NootedRed", src)
        self.assertNotIn("NootRX", src)

    def test_the_mirror_still_holds_nootedred_objects_owner_decision_open(self):
        # recorded, not asserted as wanted: the mirror copy is the owner's call (BETA8 L1). If this count changes, the
        # decision was made and this arm and the plan row need updating together.
        s = json.dumps(json.load(open(ROOT / "p1401/mirror.json")))
        self.assertEqual(s.count("NootedRed"), 2)


if __name__ == "__main__":
    unittest.main()
