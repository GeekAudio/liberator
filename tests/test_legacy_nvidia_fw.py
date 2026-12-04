"""RNV-N7 offline arms: the manifest matches the research list, a wrong sha256 leaves the chip display-only, and a chip
without signed firmware downloads nothing."""
import hashlib
import os
import pathlib
import tempfile
import unittest

from p1401 import legacy_nvidia_fw as fw

LIST = pathlib.Path(__file__).resolve().parents[4] / "research-1202/coverage/nvidia_legacy_firmware.sha256"


class Manifest(unittest.TestCase):
    def test_counts_match_the_pinned_list_header(self):
        files = sum(len(v) for v in fw.MANIFEST["chips"].values())
        self.assertEqual((len(fw.MANIFEST["chips"]), files), (12, 133))
        self.assertEqual(sum(f["bytes"] for v in fw.MANIFEST["chips"].values() for f in v), 1003122)
        self.assertEqual(fw.MANIFEST["tag"], "20261124")
        self.assertEqual(fw.MANIFEST["commit"], "c46910a4cbd8332ac45205424c5383dfbcb99ac5")

    def test_every_entry_is_a_hex_sha_under_its_own_chip(self):
        for chip, files in fw.MANIFEST["chips"].items():
            for f in files:
                self.assertRegex(f["sha256"], r"^[0-9a-f]{64}$")
                self.assertTrue(f["path"].startswith("nvidia/%s/" % chip), f["path"])


class Check(unittest.TestCase):
    def stage(self, chip, mutate=None):
        d = tempfile.mkdtemp()
        for f in fw.needed(chip):
            p = os.path.join(d, f["path"])
            os.makedirs(os.path.dirname(p), exist_ok=True)
            # the staged bytes are made to the pinned size; their sha256 is forced through a patched manifest below
            with open(p, "wb") as fh:
                fh.write(b"x" * f["bytes"])
        return d

    def test_a_chip_without_signed_firmware_needs_no_download(self):
        for chip in ("gm107", "gk104", "gm108"):
            self.assertEqual(fw.needed(chip), [])
            self.assertEqual(fw.check(chip, "/nonexistent")[0], fw.NO_FILES_NEEDED)

    def test_missing_files_leave_the_chip_display_only(self):
        self.assertEqual(fw.check("gp104", tempfile.mkdtemp())[0], fw.DISPLAY_ONLY)

    def test_wrong_sha256_leaves_the_chip_display_only(self):
        d = self.stage("gm200")
        state, why = fw.check("gm200", d)       # right sizes, wrong bytes
        self.assertEqual(state, fw.DISPLAY_ONLY)
        self.assertIn("sha256 differs", why)

    def test_wrong_size_is_named(self):
        d = self.stage("gm200")
        first = fw.needed("gm200")[0]["path"]
        with open(os.path.join(d, first), "ab") as fh:
            fh.write(b"y")
        self.assertIn("wrong size", fw.check("gm200", d)[1])

    def test_verified_files_pass_when_they_match_the_pin(self):
        # a one-chip manifest built from the staged bytes proves the OK arm (the control for the arms above)
        d = tempfile.mkdtemp()
        data = b"signed"
        p = os.path.join(d, "nvidia/gx999/a.bin")
        os.makedirs(os.path.dirname(p))
        with open(p, "wb") as fh:
            fh.write(data)
        saved = fw.MANIFEST
        fw.MANIFEST = {"tag": "T", "commit": "c", "chips": {"gx999": [
            {"path": "nvidia/gx999/a.bin", "sha256": hashlib.sha256(data).hexdigest(), "bytes": len(data)}]}}
        try:
            self.assertEqual(fw.check("gx999", d)[0], fw.OK)
        finally:
            fw.MANIFEST = saved

    @unittest.skipUnless(LIST.exists(), "research list not present in this checkout")
    def test_manifest_is_exactly_the_research_list(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location(
            "gen", pathlib.Path(__file__).resolve().parents[1] / "tools/build/gen_legacy_fw_manifest.py")
        gen = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(gen)
        self.assertEqual(gen.build(LIST.read_text()), fw.MANIFEST)


if __name__ == "__main__":
    unittest.main()
