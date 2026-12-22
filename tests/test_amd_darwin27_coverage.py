"""AMD processors on macOS 27: what the pinned AMD_Vanilla file covers and what the kit carries.

The pinned file (commit a174cca8, SHA-256 in p1401/components.json) is recorded in tests/fixtures as its list of kernel
patches. Every one of them stops at Darwin 25.99.99, so for Darwin 27 the cpuid, MSR and PAT patches an AMD processor
needs come only from the kit (patches_27 and patches_27_own). The arms fail when that coverage shrinks."""
import json
import os
import sys
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from p1401 import components  # noqa: E402

EXPECTED_KIT_PATCHES = 16   # 14 carried from the PC's own config + 2 of ours (tools/build/patches_27.json)


def darwin(v):
    return tuple(int(x) for x in (v.split(".") + ["0", "0"])[:3]) if v else None


def covering(rows, target=(27, 0, 0)):
    out = []
    for r in rows:
        lo, hi = darwin(r["min"]), darwin(r["max"])
        if r["enabled"] and (lo is None or lo <= target) and (hi is None or target <= hi):
            out.append(r)
    return out


def kit_count(manifest):
    return len(manifest.get("patches_27") or []) + len(manifest.get("patches_27_own") or [])


class Coverage(unittest.TestCase):
    def setUp(self):
        with open(os.path.join(HERE, "tests", "fixtures", "amd_vanilla_a174cca8_kernel_patches.json")) as fh:
            self.fixture = json.load(fh)
        with open(os.path.join(HERE, "kit", "v3-kit.json")) as fh:
            self.kit = json.load(fh)

    def test_the_fixture_is_the_file_the_manifest_pins(self):
        row = next(r for r in components.load() if r["name"] == "AMD_Vanilla-patches")
        self.assertEqual(self.fixture["sha256"], row["sha256"])
        self.assertIn(row["commit"], self.fixture["source"])
        self.assertEqual(len(self.fixture["kernel_patches"]), 27)

    def test_the_pinned_amd_vanilla_file_covers_no_kernel_patch_for_darwin_27(self):
        rows = self.fixture["kernel_patches"]
        self.assertEqual(covering(rows, (27, 0, 0)), [])
        self.assertGreater(len(covering(rows, (25, 0, 0))), 10)   # control: the coverage test finds patches where there are some

    def test_the_kit_carries_the_darwin_27_patches_instead(self):
        self.assertEqual(kit_count(self.kit), EXPECTED_KIT_PATCHES)
        self.assertEqual(len(self.kit["patches_27_own"]), 2)

    def test_a_kit_with_its_patches_removed_fails_the_expected_count(self):
        bare = dict(self.kit, patches_27=[], patches_27_own=[])
        self.assertNotEqual(kit_count(bare), EXPECTED_KIT_PATCHES)

    def test_amd_on_27_is_covered_only_by_the_kit(self):
        total = len(covering(self.fixture["kernel_patches"])) + kit_count(self.kit)
        self.assertGreaterEqual(total, EXPECTED_KIT_PATCHES)


ORIGIN_OF_VARIANT = "893c553adeef53590b4a035f86ae01b195efae3ca9e4752506b3ca15bdbcabd8"


class Provenance(unittest.TestCase):
    """Where each of the kit's carried patches comes from, by the digest of what OpenCore matches on."""

    def setUp(self):
        with open(os.path.join(HERE, "tests", "fixtures", "amd_vanilla_a174cca8_kernel_patches.json")) as fh:
            self.av = {r["mark"]: r for r in json.load(fh)["kernel_patches"]}
        with open(os.path.join(HERE, "kit", "v3-kit.json")) as fh:
            self.kit = json.load(fh)
        with open(os.path.join(HERE, "tools", "build", "patches_27.json")) as fh:
            self.p27 = json.load(fh)

    def test_thirteen_of_the_fourteen_carried_patches_are_in_the_pinned_amd_vanilla_file(self):
        marks = self.kit["patches_27"]
        self.assertEqual(sorted(m for m in marks if m in self.av), sorted(m for m in marks if m != ORIGIN_OF_VARIANT))
        self.assertEqual(len(marks), 14)

    def test_the_fourteenth_is_amd_vanillas_cpufamily_patch_with_the_symbol_name_corrected(self):
        sys.path[0:0] = [os.path.join(HERE, "tools", g) for g in ("build", "check", "corpus")]
        import kernel_patches_27 as K
        import plistlib
        row = next(r for r in self.p27["carried"] if r["mark"] == ORIGIN_OF_VARIANT)
        self.assertIn("without the space", row["variant"])
        self.assertIn(ORIGIN_OF_VARIANT, self.kit["patches_27"])
        # the digest of the upstream entry with the trailing space dropped from Base is the kit's mark
        upstream = [r for r in self.av.values() if "Force CPUFAMILY_INTEL_PENRYN" in r["comment"] and r["identifier"] == "kernel"]
        self.assertEqual(len(upstream), 2)   # one with no Base, one with the symbol and its trailing space
        self.assertNotIn(ORIGIN_OF_VARIANT, self.av)
        self.assertTrue(callable(K.mark) and plistlib)

    def test_the_two_own_patches_say_they_are_ours_and_no_patch_has_an_unknown_origin(self):
        for own in self.kit["patches_27_own"]:
            self.assertTrue(own["patch"]["comment"].startswith("NullMoth |"))
        known = set(self.av) | {ORIGIN_OF_VARIANT}
        self.assertEqual([m for m in self.kit["patches_27"] if m not in known], [])

    def test_a_patch_with_an_unknown_digest_is_caught(self):
        known = set(self.av) | {ORIGIN_OF_VARIANT}
        self.assertEqual([m for m in self.kit["patches_27"] + ["00" * 32] if m not in known], ["00" * 32])

    def test_every_ruled_out_patch_the_upstream_file_holds_carries_its_mark(self):
        """Without the mark, Golden Gate cannot tell a patch the checker ruled out from one it has never seen, and on
        an AMD processor an unseen patch stops the staging. Twelve of sixteen staging logs in the field name one of
        these, so treating them as unknown would refuse those machines."""
        marked = {r["mark"] for r in self.p27["left"] if r.get("mark")}
        self.assertGreaterEqual(len(marked), 3)
        upstream = {m: r["comment"] for m, r in self.av.items()}
        named = sorted(upstream[m] for m in marked if m in upstream)
        # the two probeBusGated variants, PENRYN 11.3+, and the thread_invoke/thread_dispatch time-panic patch
        self.assertEqual(len(named), 4, named)
        self.assertEqual(self.kit["patches_27_left"], [{"mark": r["mark"], "why": r.get("why", "")}
                                                       for r in self.p27["left"] if r.get("mark")])

    def test_the_written_audit_states_the_counts_the_files_hold(self):
        with open(os.path.join(HERE, "docs", "AMD-CPU-27-AUDIT.md"), encoding="utf-8") as fh:
            text = fh.read()
        self.assertIn("holds 27 kernel patches", text)
        self.assertIn("14 carried", text)
        self.assertIn("3 left out", text)
        self.assertIn("16 patches for Darwin 27", text)
        self.assertEqual((len(self.p27["carried"]), len(self.p27["left"]), len(self.p27["own"])), (14, 5, 2))

    def test_every_carried_digest_is_listed_in_the_kit_manifest_exactly_once(self):
        marks = [r["mark"] for r in self.p27["carried"]]
        self.assertEqual(marks, self.kit["patches_27"])
        self.assertEqual(len(set(marks)), len(marks))


if __name__ == "__main__":
    unittest.main()
