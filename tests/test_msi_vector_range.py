"""A PCI message controller with no base vector number cannot carry MSI, and the refusal says why.

The platform start makes the controller through IOPCIFamily's IOPCIPlatformInitialize with base 0x70 (read from
IOPCIFamily's code in the macOS 27 collections), so this path is a guard. The data word of an x86 MSI is the vector
itself (GetMessagedInterruptAddress: data = source & 0xff), so sources from 0 would raise processor exception vectors.
The arms check that it refuses and that the line names the controller and what it carried.
"""
import os
import re
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "realmac27", "kext", "A2XACPIPlatform", "port", "cpuint.cpp")
EXPERT = os.path.join(ROOT, "realmac27", "kext", "A2XACPIPlatform", "port", "expert.cpp")


def read(path):
    with open(path, encoding="utf-8") as fh:
        return fh.read()


class VectorRange(unittest.TestCase):
    def setUp(self):
        self.text = read(SRC)

    def test_a_controller_without_a_base_vector_is_refused(self):
        self.assertIn("if (!hb || !hc || !count) {", self.text)

    def test_the_refusal_names_the_controller_and_what_it_carried(self):
        self.assertIn("getMetaClass()->getClassName()", self.text)
        self.assertIn("no base vector number", self.text)
        self.assertIn("no vector count", self.text)

    def test_the_refusal_says_why_a_zero_base_cannot_work(self):
        # the next person to look at this must not "fix" it by accepting base 0
        self.assertIn("whose sources start at 0", self.text)
        self.assertIn("exception vector", self.text)

    def test_the_message_data_really_is_the_vector(self):
        # the reason above only holds because of this line in the platform function
        self.assertIn("m->data    = source & 0xff;", read(EXPERT))

    def test_the_message_address_is_the_x86_format_apple_programs(self):
        self.assertIn("0xfee00000ULL | ((UInt64)(fBSPApicID & 0xff) << 12)", read(EXPERT))

    def test_the_dispatch_claims_by_the_base_so_a_zero_base_would_swallow_other_vectors(self):
        self.assertIn("if (msi && raw - fMSIBase < fMSICount)", self.text)

    def test_the_boot_processor_limit_assumes_a_real_base(self):
        # limitMessagesToBootCPU compares the base against 0x100; with a base of 0 it would withhold nothing
        self.assertIn("if (!msi || fMSIBase >= 0x100 || fMSIBase + fMSICount <= 0x100) return;", self.text)


if __name__ == "__main__":
    unittest.main()
