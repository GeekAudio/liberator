"""Ath10kMac (QCA6174 / QCA9377 Wi-Fi) is a T2 author-fetch: pinned, licence read, gated on its two PCI ids, never mirrored."""
import json
import pathlib
import unittest

from p1401 import community, components, licenses
from tests.test_community import machine, SEQUOIA, TAHOE

ROOT = pathlib.Path(__file__).resolve().parents[1]
URL = "https://github.com/jonasw8/Ath10kMac/releases/download/v0.0.96/Ath10kMac-0.0.96-x86_64.zip"
SHA = "21cdac54c11b7b13d8e46d000d5c78fe3106a39bc830236c82f361666d051697"


class Ath10kMac(unittest.TestCase):
    def test_mirror_json_does_not_name_it(self):
        text = (ROOT / "p1401/mirror.json").read_text()
        self.assertNotIn("Ath10kMac", text)
        self.assertNotIn("jonasw8", text)
        self.assertNotIn(SHA, text)

    def test_it_is_a_pinned_t2_row_with_the_authors_gpl3(self):
        rows = [r for r in json.loads((ROOT / "p1401/components.json").read_text())["components"] if r["name"] == "Ath10kMac"]
        self.assertEqual(len(rows), 1)
        r = rows[0]
        self.assertEqual((r["tier"], r["spdx"], r["tag"], r["url"], r["sha256"], r["size"]), ("T2", "GPL-3.0", "v0.0.96", URL, SHA, 1334407))
        self.assertEqual(licenses.project("jonasw8/Ath10kMac")[1]["license"], "GPL-3.0")
        self.assertIn("untested", r["note"])

    def test_only_the_two_pci_ids_bring_it_and_only_with_the_opt_in(self):
        for pid in ("168C-003E", "168C-0042"):
            add, _ = community.chosen(machine(Network=[pid]), SEQUOIA, experimental=True)
            self.assertEqual([d["name"] for d in add], ["Ath10kMac"], pid)
            add, said = community.chosen(machine(Network=[pid]), TAHOE, experimental=False)
            self.assertEqual(add, [])
        add, _ = community.chosen(machine(Network=["168C-0034"]), SEQUOIA, experimental=True)
        self.assertEqual(add, [])

    def test_the_macos_26_line_says_untested(self):
        d = next(x for x in community.DRIVERS if x["name"] == "Ath10kMac")
        self.assertIn("macOS 26 is untested", d["what"])
        self.assertEqual(community.build_for(d, TAHOE), (URL, 1334407, SHA))

    def test_notice_names_it(self):
        self.assertIn("Ath10kMac", (ROOT / "NOTICE.md").read_text())


if __name__ == "__main__":
    unittest.main()
