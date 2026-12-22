"""RPL-S2: X79/C600 say no AVX2, W790 and C620/C621 say untested, everything else says nothing."""
import unittest

from p1401 import hedt_platform


def raw(chip="", name="", code=""):
    return {"Motherboard": {"Chipset": chip, "Name": name}, "CPU": {"Codename": code}}


class Hedt(unittest.TestCase):
    def test_x79_and_c600_say_no_avx2(self):
        for r in (raw("X79"), raw("C602"), raw(name="ASUS P9X79 WS"), raw(code="Ivy Bridge-E")):
            self.assertIn("no AVX2", hedt_platform.note(r))

    def test_w790_and_c621_are_untested(self):
        for r in (raw("W790"), raw("C621")):
            self.assertIn("untested", hedt_platform.note(r))

    def test_other_platforms_say_nothing(self):
        for r in (raw("X99"), raw("X299"), raw("Z790", code="Raptor Lake"), raw("X570"), {}):
            self.assertEqual(hedt_platform.note(r), "")

    def test_a_chipset_name_that_only_contains_the_letters_is_not_matched(self):
        self.assertEqual(hedt_platform.note(raw("TRX40", "Pro WS X790-ACE")), "")


if __name__ == "__main__":
    unittest.main()
