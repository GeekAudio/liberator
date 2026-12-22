"""WIF-W5: ForbiddenItlwm is offered only on a macOS build its author lists."""
import re
import unittest

from p1401 import forbidden_itlwm as f


class Gate(unittest.TestCase):
    def test_listed_builds_are_offered_with_the_right_family(self):
        self.assertIn("Tahoe", f.offer("26.7.2", "25G332")[0])
        self.assertIn("Sequoia", f.offer("15.8.3", "24G419")[0])
        self.assertIn("Sequoia", f.offer("15.7.9", "24G000")[0])

    def test_unlisted_builds_are_not_offered(self):
        for v, b in (("26.8", "25H1"), ("26.6", "25G100"), ("15.9", "24H1"), ("14.8.9", "23J1"), ("27.0", "26A1"), ("", ""), ("x", "")):
            self.assertIsNone(f.offer(v, b), v)

    def test_a_beta_passes_only_on_its_exact_build(self):
        self.assertIsNotNone(f.offer("26.7.4", "25G422"))
        self.assertIsNone(f.offer("26.7.4", "25G999"))

    def test_pins_are_well_formed_and_the_conflict_is_declared(self):
        for row in f.PINS.values():
            self.assertTrue(re.fullmatch(r"[0-9a-f]{64}", row[2]) and re.fullmatch(r"[0-9a-f]{64}", row[5]))
            self.assertTrue(f.url(row[0]).startswith("https://github.com/retropineaple/ForbiddenItlwm/releases/download/"))
        self.assertIn("AirportItlwm", f.CONFLICTS)


if __name__ == "__main__":
    unittest.main()
