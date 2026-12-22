"""A start that never goes quiet says which services are holding it.

WindowServer parks in IOKitWaitQuiet until the registry goes quiet. One machine (i5-12400F with an RTX 4060) got
through ACPI, PCI, USB and the NVIDIA bring-up, published heads, started WindowServer - and then showed a black
screen for ever, because every ACPI processor nub sat at busy 1. The census that names such services existed but
needed a2xbusydump=2 on the kernel command line, which no machine in the field has, so a report from a stuck start
carried nothing about what was holding it.

The arms read the platform kext: one census, armed on every start, and silent on a machine that goes quiet.
"""
import os
import re
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXPERT = os.path.join(ROOT, "realmac27", "kext", "A2XACPIPlatform", "port", "expert.cpp")


class QuietCheck(unittest.TestCase):
    def setUp(self):
        with open(EXPERT, encoding="utf-8") as fh:
            self.text = fh.read()
        m = re.search(r"static void A2XQuietCheck\(void \*, wait_result_t\)\n\{(.+?)\n\}", self.text, re.S)
        self.assertTrue(m, "there is no automatic quiet check")
        self.body = m.group(1)

    def test_it_is_started_on_every_boot_not_behind_a_boot_argument(self):
        m = re.search(r"\{   // the one census above, on every start\n\s*thread_t t;\n\s*if \(kernel_thread_start\(A2XQuietCheck",
                      self.text)
        self.assertTrue(m, "the check is not started, or is started only under a boot argument")
        # and the line that starts it must not sit inside a PE_parse_boot_argn test
        start = self.text.index("kernel_thread_start(A2XQuietCheck")
        window = self.text[max(0, start - 400):start]
        self.assertNotIn("PE_parse_boot_argn", window.split("{   // the one census above")[-1])

    def test_a_machine_that_goes_quiet_logs_nothing(self):
        self.assertIn("if (busy) {", self.body)
        self.assertNotIn("IOLog", self.body.split("if (busy) {")[0])

    def test_the_census_is_bounded(self):
        self.assertIn("A2XStuckCensus(12)", self.body)
        census = re.search(r"static void A2XStuckCensus\(int max\)\n\{(.+?)\n\}", self.text, re.S)
        self.assertTrue(census)
        self.assertIn("n < max", census.group(1))

    def test_it_waits_long_enough_for_a_healthy_start(self):
        m = re.search(r"IOSleep\((\d+) \* 1000\);", self.body)
        self.assertTrue(m, "the check does not wait")
        self.assertGreaterEqual(int(m.group(1)), 60)   # a healthy start takes up to ~41 s in the field reports
        self.assertLessEqual(int(m.group(1)), 300)     # and the report has to be written while the user is still there

    def test_the_line_says_what_waits_on_it(self):
        self.assertIn("WindowServer waits for it", self.text)

    def test_only_a_leaf_is_named(self):
        # a parent is busy because its child is; naming the parent would point at the wrong service
        census = re.search(r"static void A2XStuckCensus\(int max\)\n\{(.+?)\n\}", self.text, re.S).group(1)
        self.assertIn("if (busyChild) continue;", census)

    def test_the_census_has_one_definition(self):
        # it used to be written inline inside the boot-argument dump; two copies drift apart
        self.assertEqual(len(re.findall(r"static void A2XStuckCensus", self.text)), 1)
        self.assertEqual(len(re.findall(r'IOLog\("ACPI:   stuck ', self.text)), 1)


if __name__ == "__main__":
    unittest.main()
