"""APL-AF6: the kit may not ship an Apple binary that has no route listed. Checked in both directions: a planted unlisted
Apple bundle must fail, a listed one must pass. NULLMOTH_B7_KIT=<folder> adds the real Beta 7 kit as a positive control."""
import os
import plistlib
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
sys.path[0:0] = [os.path.join(HERE, "tools", g) for g in ("build", "check", "corpus")]
import v3_kit  # noqa: E402


def plant(root, name, ident):
    path = os.path.join(root, "Kexts", name, "Contents")
    os.makedirs(path)
    with open(os.path.join(path, "Info.plist"), "wb") as fh:
        plistlib.dump({"CFBundleIdentifier": ident}, fh)


class AppleCensus(unittest.TestCase):
    def test_an_apple_bundle_with_no_route_is_caught(self):
        with tempfile.TemporaryDirectory() as tmp:
            plant(tmp, "AppleMystery.kext", "com.apple.driver.AppleMystery")
            hits = v3_kit.apple_code_scan(tmp)
            self.assertEqual(len(hits), 1)
            self.assertEqual(len(v3_kit.unrouted(hits)), 1)

    def test_an_apple_bundle_with_a_route_passes(self):
        with tempfile.TemporaryDirectory() as tmp:
            plant(tmp, "AppleRTC.kext", "com.apple.driver.AppleRTC")
            hits = v3_kit.apple_code_scan(tmp)
            self.assertEqual(len(hits), 1)
            self.assertEqual(v3_kit.unrouted(hits), [])

    def test_the_repo_kit_folder_ships_no_unrouted_apple_binary(self):
        kit = os.path.join(HERE, "kit")
        self.assertTrue(os.path.isdir(kit))
        self.assertEqual(v3_kit.unrouted(v3_kit.apple_code_scan(kit)), [])

    def test_the_real_beta7_kit_has_every_hit_routed(self):
        kit = os.environ.get("NULLMOTH_B7_KIT")
        if not kit:
            self.skipTest("NULLMOTH_B7_KIT not set: this arm did not run")
        hits = v3_kit.apple_code_scan(kit)
        # AppleRTC (bundle and binary), the Apple-signed auxkcload, the DriverKit cache: its six patch files are in OWN_DELTAS
        self.assertGreaterEqual(len(hits), 4)
        self.assertEqual(v3_kit.unrouted(hits), [])

    def test_the_beta8_kit_carries_no_apple_item(self):
        kit = os.environ.get("NULLMOTH_B8_KIT")
        if not kit:
            self.skipTest("NULLMOTH_B8_KIT not set: this arm did not run")
        self.assertEqual(v3_kit.apple_code_scan(kit), [])

    def test_a_patch_file_not_in_own_deltas_is_still_a_hit(self):
        import tempfile  # noqa: PLC0415
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, "driver", "kc"))
            with open(os.path.join(d, "driver", "kc", "other.delta"), "wb") as fh:
                fh.write(b"BSDIFF40" + bytes(24))
            hits = v3_kit.apple_code_scan(d)
            self.assertEqual(len(hits), 1, hits)
            self.assertEqual(v3_kit.apple_code_scan(d, own_deltas={"driver/kc/other.delta": "test"}), [])

    def test_the_census_doc_names_every_route(self):
        with open(os.path.join(HERE, "docs", "apple-binaries-census.md")) as fh:
            doc = fh.read()
        for key in v3_kit.APPLE_ROUTES:
            self.assertIn(key, doc, key)


if __name__ == "__main__":
    unittest.main()
