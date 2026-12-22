"""Pre-Turing NVIDIA cards get a notice that names them and says what the PC gets (GPU-G5, steps 2-3)."""
import unittest

from p1401 import nvidia_legacy as nl


def gpu(pid):
    return {"Manufacturer": "NVIDIA", "Device ID": "10DE-" + pid, "Device Type": "Discrete GPU"}


class Legacy(unittest.TestCase):
    def test_the_field_ids_get_a_named_notice(self):
        for pid, fam in (("0FC6", "Kepler"), ("128B", "Kepler"), ("1401", "Maxwell"), ("1D01", "Pascal")):
            with self.subTest(pid=pid):
                n = nl.note("GeForce", gpu(pid))
                self.assertTrue(n.startswith("Graphics:"), n)   # the Windows app shows only notices that start so
                self.assertIn(fam, n)
                self.assertIn("no graphics acceleration", n)
                self.assertNotIn("coming", n)                   # the notice never promises a future driver

    def test_only_kepler_points_at_the_community_patch_set(self):
        self.assertIn(nl.OCLP_URL, nl.note("GTX 650", gpu("0FC6")))
        for pid in ("1401", "1D01"):
            self.assertNotIn("OpenCore", nl.note("GTX", gpu(pid)))

    def test_turing_and_newer_get_no_older_notice(self):
        for pid in ("1E02", "1FBC", "2189", "2D85", "2684"):     # 1FBC = the Quadro T1200 that was once refused
            with self.subTest(pid=pid):
                self.assertIsNone(nl.note("RTX", gpu(pid)))

    def test_other_vendors_and_bad_ids_are_skipped(self):
        self.assertIsNone(nl.note("x", {"Device ID": "1002-0FC6"}))
        self.assertIsNone(nl.note("x", {"Device ID": "10DE-ZZZZ"}))
        self.assertIsNone(nl.note("x", {"Device ID": "10DE-0000"}))
        self.assertIsNone(nl.note("x", {}))

    def test_an_unlisted_id_below_turing_is_still_named_pre_turing(self):
        n = nl.note("Old card", gpu("06C8"))
        self.assertIn("older NVIDIA GPU", n)
        self.assertNotIn("OpenCore", n)

    def test_notes_follow_scan_order(self):
        rep = {"GPU": {"A": gpu("0FC6"), "B": gpu("1E02"), "C": gpu("1D01")}}
        got = nl.notes(rep)
        self.assertEqual(len(got), 2)
        self.assertIn("Kepler", got[0])
        self.assertIn("Pascal", got[1])


class NouveauIdClass(unittest.TestCase):
    """RNV-N11 arms: the companion id file picks the legacy path for pre-Turing ids and leaves Turing+ to NVRM."""
    def path_for(self, pid):
        import json
        import os
        with open(os.path.join(os.path.dirname(nl.__file__), "nvidia_nouveau_ids.json")) as fh:
            d = json.load(fh)
        dev = int(pid, 16)
        if dev >= int(d["turing_first"], 16):
            return "nvrm"
        return "nouveau" if any(int(r["lo"], 16) <= dev <= int(r["hi"], 16) for r in d["ranges"]) else "none"

    def test_ids_choose_the_right_driver_path(self):
        for pid, want in (("0FC6", "nouveau"), ("128B", "nouveau"), ("1401", "nouveau"), ("1D01", "nouveau"),
                          ("1E02", "nvrm"), ("1FBC", "nvrm")):
            with self.subTest(pid=pid):
                self.assertEqual(self.path_for(pid), want)

    def test_the_file_is_the_same_table_the_notice_uses(self):
        import json
        import os
        with open(os.path.join(os.path.dirname(nl.__file__), "nvidia_nouveau_ids.json")) as fh:
            d = json.load(fh)
        self.assertEqual([(int(r["lo"], 16), int(r["hi"], 16), r["family"]) for r in d["ranges"]], list(nl._RANGES))


if __name__ == "__main__":
    unittest.main()
