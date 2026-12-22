"""The kit generator's may-be-tried list for macOS 27 equals the one kit/v3-kit.json carries, and a manifest made with it
keeps every kept component (Beta 8 shipped a generated manifest whose list had fallen behind the repo's: three kept
drivers were dropped without a proof line and 17 could not be tried on macOS 27)."""
import json, os, sys, unittest
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "build"))
import v3_kit  # noqa: E402


class May27(unittest.TestCase):
    def setUp(self):
        with open(os.path.join(ROOT, "kit", "v3-kit.json")) as fh:
            self.repo = json.load(fh)

    def test_generator_list_has_every_repo_entry(self):
        missing = sorted(set(self.repo.get("may_27") or []) - set(v3_kit.MAY_27))
        self.assertEqual(missing, [], f"generator MAY_27 lacks {missing}")

    def test_generated_manifest_keeps_kept_components(self):
        m = dict(self.repo); m["may_27"] = list(v3_kit.MAY_27)
        self.assertEqual(v3_kit.check_kept(m), [])

    def test_negative_the_old_two_entry_list_drops_kept_components(self):
        m = dict(self.repo); m["may_27"] = ["SMCSuperIO.kext", "NVMeFix.kext"]
        dropped = set(v3_kit.check_kept(m))
        self.assertTrue({"AMDRyzenCPUPowerManagement.kext", "AppleALCU.kext", "BrcmPatchRAM2.kext"} <= dropped, sorted(dropped))


if __name__ == "__main__":
    unittest.main()
