"""The local APIC that PCI messages (MSI) and the I/O APICs are aimed at is the boot processor's own (msidest.h).

The arms are msidest_selftest.c, compiled and run here on the host as build-kext.sh does: each case of the rule, and
a negative control that the old rule (the MADT's first enabled Local APIC entry only) fails the cases it must - a MADT
that lists its processors only as x2APIC entries, and one whose first enabled entry is not the boot processor."""
import os
import shutil
import subprocess
import tempfile
import unittest

PORT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "realmac27", "kext", "A2XACPIPlatform", "port")


@unittest.skipUnless(shutil.which("xcrun") or shutil.which("cc"), "no C compiler on this host")
class MessageDestination(unittest.TestCase):
    def run_selftest(self, header=None):
        with tempfile.TemporaryDirectory() as td:
            # the selftest and the rule are compiled from a copy, so a broken rule can be put beside the selftest
            shutil.copy(os.path.join(PORT, "msidest_selftest.c"), td)
            with open(os.path.join(td, "msidest.h"), "w") as fh:
                fh.write(header if header is not None else open(os.path.join(PORT, "msidest.h")).read())
            exe = os.path.join(td, "st")
            cc = ["xcrun", "clang"] if shutil.which("xcrun") else ["cc"]
            subprocess.run(cc + ["-O1", "-Wall", "-I" + td, os.path.join(td, "msidest_selftest.c"), "-o", exe], check=True, timeout=120)
            return subprocess.run([exe], capture_output=True, text=True, timeout=30)

    def test_every_arm_passes_and_the_old_rule_fails_where_it_must(self):
        r = self.run_selftest()
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("msidest selftest passed (6 arms)", r.stdout)

    def test_the_arms_go_red_when_the_rule_is_the_old_one(self):
        with open(os.path.join(PORT, "msidest.h")) as fh:
            text = fh.read()
        old = "    if (ownKnown && own <= 0xff) { *dest = own; return madtKnown && madt == own ? A2X_DEST_MADT : A2X_DEST_OWN; }\n"
        self.assertIn(old, text)
        r = self.run_selftest(text.replace(old, ""))
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("FAIL a MADT with processors only as x2APIC entries", r.stdout)


if __name__ == "__main__":
    unittest.main()
