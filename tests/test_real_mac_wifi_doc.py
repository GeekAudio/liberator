"""docs/REAL-MAC-WIFI-27.md: its class counts match the OCLP model table when that table is on this machine, and the
brcmfmac claim is stated."""
import collections
import os
import re
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TABLE = os.path.expanduser("~/Work/apple/beta4/scratch-1116/smbios_data.py")
COUNTS = {"AirPortBrcm4360": 24, "AirPortBrcm4331": 13, "AirPortBrcm43224": 11, "AirPortAtheros40": 18,
          "AirportBrcmNIC": 33, "AppleBCMWLANBusInterfacePCIe": 32}


def read(*p):
    with open(os.path.join(HERE, *p), encoding="utf-8") as fh:
        return fh.read()


class Doc(unittest.TestCase):
    def test_the_document_states_each_class_count(self):
        text = read("docs", "REAL-MAC-WIFI-27.md")
        for name, n in COUNTS.items():
            self.assertRegex(text, r"\| " + name + r"[^|]*\| " + str(n) + r"(:| \|)", name)

    def test_the_document_records_the_decision_and_the_open_driver_gap(self):
        text = read("docs", "REAL-MAC-WIFI-27.md")
        self.assertIn("14e4:43a0", text)
        self.assertIn("pci14e4,4425", text)
        self.assertIn("no entry", text)

    @unittest.skipUnless(os.path.exists(TABLE), "the OCLP model table is not on this machine")
    def test_the_counts_match_the_model_table(self):
        parts = re.split(r'\n    "([A-Za-z]+[0-9]+,[0-9]+)": \{', open(TABLE, encoding="utf-8").read())
        seen = collections.Counter()
        for i in range(1, len(parts), 2):
            m = re.search(r'"Wireless Model": ([^\n]+),', parts[i + 1][:2500])
            if m:
                seen[m.group(1).replace("device_probe.", "").split(".")[-1]] += 1
        for name, n in COUNTS.items():
            self.assertEqual(seen[name], n, name)


if __name__ == "__main__":
    unittest.main()
